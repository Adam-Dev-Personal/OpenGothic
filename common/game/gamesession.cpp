#include "gamesession.h"
#include "mapnotetopics.h"
#include "mapquestnpcs.h"
#include "mapunveil.h"
#include "savegameheader.h"

#include <Tempest/Application>
#include <Tempest/File>
#include <Tempest/Log>
#include <Tempest/MemReader>
#include <Tempest/MemWriter>
#include <algorithm>
#include <cctype>
#include <unordered_map>

#include "utils/string_frm.h"
#include "worldstatestorage.h"
#include "world/objects/item.h"
#include "world/objects/npc.h"
#include "world/waypoint.h"
#include "world/world.h"
#include "serialize.h"
#include "camera.h"
#include "gothic.h"
#include "build.h"

using namespace Tempest;

// rate 14.5 to 1
const uint64_t GameSession::multTime=14500;
const uint64_t GameSession::divTime =1000;

void GameSession::HeroStorage::save(Npc& npc) {
  storage.clear();
  Tempest::MemWriter wr{storage};
  Serialize          sr{wr};
  sr.setEntry("hero");

  npc.save(sr,0,"/npc/");
  }

void GameSession::HeroStorage::putToWorld(World& owner, std::string_view wayPoint) const {
  if(storage.size()==0)
    return;
  Tempest::MemReader rd{storage};
  Serialize          sr{rd};
  sr.setEntry("hero");

  if(auto pl = owner.player()) {
    pl->load(sr,0,"/npc/");
    auto pos = owner.findPoint(wayPoint);
    if(pos==nullptr) {
       // freemine.zen
       pos = &owner.startPoint();
      }
    pl->attachToPoint(pos);
    } else {
    auto ptr = std::make_unique<Npc>(owner,-1,wayPoint);
    ptr->load(sr,0,"/npc/");
    owner.insertPlayer(std::move(ptr),wayPoint);
    }

  if(auto pl = owner.player()) {
    if(auto pos = pl->currentWayPoint()) {
      pl->setPosition (pos->position() );
      pl->setDirection(pos->direction());
      }
    if(pl->isInAir()) {
      pl->stopAnim("");
      pl->setAnim(Npc::Anim::Idle);
      }
    pl->clearSpeed();
    pl->updateTransform();
    }
  }


GameSession::GameSession(std::string file) {
  cam.reset(new Camera());

  Gothic::inst().setLoadingProgress(0);
  setupSettings();
  setTime(gtime(8,0));

  vm.reset(new GameScript(*this));
  initPerceptions();

  setWorld(std::unique_ptr<World>(new World(*this,std::move(file),true,[&](int v){
    Gothic::inst().setLoadingProgress(int(v*0.55));
    })));

  vm->initDialogs();
  Gothic::inst().setLoadingProgress(70);

  const bool testMode = false;
  if(!testMode)
    initScripts(true);

  std::string_view hero = testMode ? "PC_ROCKEFELLER" : Gothic::inst().defaultPlayer();
  //std::string_view hero = "PC_ROCKEFELLER";
  //std::string_view hero = "PC_HERO";
  //std::string_view hero = "FireGolem";
  //std::string_view hero = "Dragon_Undead";
  //std::string_view hero = "Wolf";
  //std::string_view hero = "Sheep";
  //std::string_view hero = "Giant_Bug";
  //std::string_view hero = "OrcWarrior_Rest";
  //std::string_view hero = "Snapper";
  //std::string_view hero = "Lurker";
  //std::string_view hero = "Scavenger";
  //std::string_view hero = "StoneGolem";
  //std::string_view hero = "Waran";
  //std::string_view hero = "FireWaran";
  //std::string_view hero = "Bloodfly";
  //std::string_view hero = "Gobbo_Skeleton";
  //std::string_view hero = "Swampshark";
  if(!Gothic::inst().isBenchmarkMode())
    wrld->createPlayer(hero);
  wrld->postInit();

  wrld->triggerOnStart(true);
  cam->reset(wrld->player());
  // a new playthrough (D-024): empty pins and waypoint, no file until the first change or save
  auto plan = MapStorage::planNewGame("");
  applyMapPlan(plan, false);
  Gothic::inst().setLoadingProgress(96);
  ticks = 1;
  // wrld->setDayTime(8,0);
  }

GameSession::GameSession(Serialize &fin, std::string_view slot) {
  Gothic::inst().setLoadingProgress(0);
  setupSettings();

  SaveGameHeader hdr;
  fin.setEntry("header");
  fin.read(hdr);
  fin.setGlobalVersion(hdr.version);

  {
  uint16_t wssSize=0;
  fin.read(wssSize);
  visitedWorlds.resize(wssSize);
  for(size_t i=0; i<wssSize; ++i)
    fin.read(visitedWorlds[i].name);
  for(size_t i=0; i<wssSize; ++i)
    visitedWorlds[i].load(fin);
  }

  std::string    wname;
  fin.setEntry("game/session");
  fin.read(ticks,wrldTime,wrldTimePart,wname);

  cam.reset(new Camera());
  vm.reset(new GameScript(*this));
  vm->initDialogs();

  if(true) {
    setWorld(std::unique_ptr<World>(new World(*this,wname,false,[&](int v){
      Gothic::inst().setLoadingProgress(int(v*0.55));
      })));
    wrld->load(fin);
    }

  Gothic::inst().setLoadingProgress(70);

  if(fin.setEntry("game/perc"))
    vm->loadPerc(fin); else
    initPerceptions();

  fin.setEntry("game/quests");
  vm->loadQuests(fin);

  fin.setEntry("game/daedalus");
  vm->loadVar(fin);

  if(auto hero = wrld->player())
    vm->setInstanceNPC("HERO",*hero);

  fin.setEntry("game/camera");
  cam->load(fin,wrld->player());

  // optional: saves of older builds and of upstream OpenGothic have no fog entry
  if(fin.setEntry("game/mapfog")) {
    std::string error;
    if(!fog.load(fin, error))
      Log::e("mapfog: ", error, "; keeping the cells read so far");
    }
  // optional as well: the player's own map pins (T2c)
  if(fin.setEntry("game/mappins")) {
    std::string error;
    if(!pins.load(fin, error))
      Log::e("mappins: ", error, "; keeping the pins read so far");
    }
  // optional as well: the discovered map zones (T15)
  if(fin.setEntry("game/mapzones")) {
    std::string error;
    if(!zones.load(fin, error))
      Log::e("mapzones: ", error, "; keeping the zones read so far");
    }
  // optional as well: the NPC tags of the map (T16)
  if(fin.setEntry("game/mapnpcs")) {
    std::string error;
    if(!npcs.load(fin, error))
      Log::e("mapnpcs: ", error, "; keeping the tags read so far");
    }
  // optional as well: the chests the hero has touched (T18)
  if(fin.setEntry("game/mapchests")) {
    std::string error;
    if(!chests.load(fin, error))
      Log::e("mapchests: ", error, "; keeping the chests read so far");
    }
  // the map sidecar and the playthrough file (D-024); reads only, a load never writes a file
  if(!slot.empty()) {
    auto plan = MapStorage::planLoad(std::string(slot));
    applyMapPlan(plan, true);
    } else {
    auto plan      = MapStorage::planNewGame("");
    plan.pinSource = MapStorage::PinSource::ZipSeed;
    plan.log       = "mapstorage: save without a slot: playthrough=" + plan.playthrough.id + " pins=zip seed";
    applyMapPlan(plan, false);
    }
  Gothic::inst().setLoadingProgress(96);
  }

GameSession::~GameSession() {
  // pins changed while the game was paused (map open, menu) or within the last 2 s, not written yet
  try {
    flushMapShared(true);
    }
  catch(...) {
    }
  }

void GameSession::save(Serialize &fout, std::string_view name, const Pixmap& screen) {
  SaveGameHeader hdr;
  hdr.version   = Serialize::Version::Current;
  hdr.name      = name;
  hdr.world     = wrld->name();
  {
  time_t now = std::time(nullptr);
  tm*    tp  = std::localtime(&now);
  hdr.pcTime = *tp;
  }
  hdr.wrldTime  = wrldTime;
  hdr.playTime  = ticks;
  hdr.isGothic2 = Gothic::inst().version().game;

  fout.setEntry("header");
  fout.write(hdr);
  {
  uint16_t wssSize = uint16_t(visitedWorlds.size());
  fout.write(wssSize);
  for(auto& i:visitedWorlds)
    fout.write(i.name);
  }

  fout.setEntry("preview.jpg");
  fout.write(std::tie(screen,"jpg"));

  fout.setEntry("game/session");
  fout.write(ticks,wrldTime,wrldTimePart,wrld->name());

  fout.setEntry("game/camera");
  cam->save(fout);
  Gothic::inst().setLoadingProgress(5);

  for(auto& i:visitedWorlds) {
    fout.setEntry("worlds/",i.name);
    i.save(fout);
    }
  Gothic::inst().setLoadingProgress(25);

  wrld->save(fout);
  Gothic::inst().setLoadingProgress(60);

  fout.setEntry("game/perc");
  vm->savePerc(fout);

  fout.setEntry("game/quests");
  vm->saveQuests(fout);

  fout.setEntry("game/daedalus");
  vm->saveVar(fout);

  // extra entry; readers locate entries by name, so upstream OpenGothic ignores it
  fout.setEntry("game/mapfog");
  fog.save(fout);
  fout.setEntry("game/mappins");
  pins.save(fout);
  fout.setEntry("game/mapzones");
  zones.save(fout);
  fout.setEntry("game/mapnpcs");
  npcs.save(fout);
  fout.setEntry("game/mapchests");
  chests.save(fout);
  Gothic::inst().setLoadingProgress(80);
  }

void GameSession::saveSlot(std::string_view slot, std::string_view name, const Pixmap& screen) {
  const std::string path(slot);
  const std::string tmp = path + ".tmp";
  try {
    Tempest::WFile f(tmp);
    Serialize      s(f);
    save(s, name, screen);
    }
  catch(...) {
    MapStorage::removeFile(tmp);
    throw;
    }

  MapStorage::SaveRequest req;
  req.savPath = path;
  req.tmpPath = tmp;
  req.writer  = appBuild;
  auto section = [&req](std::string_view id, const auto& store) {
    MapBytes b;
    store.save(b);
    req.sections.push_back({std::string(id), 1, MapSidecar::KeepIfUnknown, b.take()});
  };
  section(MapStorage::SecFog, fog);
  section(MapStorage::SecZones, zones);
  section(MapStorage::SecNpcs, npcs);
  section(MapStorage::SecChests, chests);
  section(MapStorage::SecMapItems, openedItems);
  section(MapStorage::SecHints, hints);
  section(MapStorage::SecTracked, tracked);
  req.keep = mapSidecarKeep;
  {
    MapBytes p, w;
    pins.save(p);
    waypoint.save(w);
    req.pins     = p.take();
    req.waypoint = w.take();
    }

  mapPlaythrough.dir = MapStorage::dirOf(path);
  const auto  rev0   = mapPlaythrough.revision;
  std::string log, warning;
  if(!MapStorage::commitSave(req, mapPlaythrough, log, &warning))
    throw std::runtime_error(log);
  if(mapPlaythrough.revision != rev0) {
    // only a written playthrough file clears the pending change; else the next tick tries again
    mapPinsRev     = pins.revision();
    mapWaypointRev = waypoint.revision();
    }
  mapStatus.revision = mapPlaythrough.revision;
  if(warning.empty()) {
    Log::i(log);
    mapStatus.sidecar      = MapStorage::stateId(MapStorage::SidecarState::Bound);
    mapStatus.mapDataSaved = true;
    mapStatus.lastError.clear();
    } else {
    // the save game is in place, map data is not (or only partly): say so, never silently
    Log::e(log);
    Log::e("mapstorage: map data not saved: ", warning);
    mapStatus.mapDataSaved = false;
    mapStatus.lastError    = warning;
    mapWarnPending         = true; // runs on the loading thread: printed by the next tick
    }
  }

void GameSession::applyMapPlan(MapStorage::LoadPlan& plan, bool fromSave) {
  for(auto& [id, payload] : plan.apply) {
    MapBytes    in(payload);
    std::string error;
    bool        ok = true;
    if(id == MapStorage::SecFog)
      ok = fog.load(in, error);
    else if(id == MapStorage::SecZones)
      ok = zones.load(in, error);
    else if(id == MapStorage::SecNpcs)
      ok = npcs.load(in, error);
    else if(id == MapStorage::SecChests)
      ok = chests.load(in, error);
    else if(id == MapStorage::SecMapItems)
      ok = openedItems.load(in, error);
    else if(id == MapStorage::SecHints)
      ok = hints.load(in, error);
    else if(id == MapStorage::SecTracked)
      ok = tracked.load(in, error);
    if(!ok)
      Log::e("mapstorage: sidecar section ", id, ": ", error, "; keeping what was read");
    }
  trackedLogRev = uint64_t(-1); // a quest that does not run in this save is dropped
  if(plan.hasPins) {
    MapBytes    in(plan.pins);
    std::string error;
    if(!pins.load(in, error))
      Log::e("mapstorage: pins: ", error, "; keeping the pins read so far");
    }
  else if(fromSave) {
    pins.clear();
    }
  if(plan.hasWaypoint) {
    MapBytes    in(plan.waypoint);
    std::string error;
    if(!waypoint.load(in, error))
      Log::e("mapstorage: waypoint: ", error);
    }
  Log::i(plan.log, " (", int(pins.total()), " pins)");

  mapPlaythrough        = std::move(plan.playthrough);
  mapSidecarKeep        = std::move(plan.keep);
  mapPinsRev            = pins.revision();
  mapWaypointRev        = waypoint.revision();
  mapStatus.sidecar     = fromSave ? MapStorage::stateId(plan.state) : "new";
  mapStatus.playthrough = mapPlaythrough.id;
  mapStatus.pinSource   = MapStorage::pinSourceId(plan.pinSource);
  mapStatus.seedSlot    = plan.seedSlot;
  mapStatus.revision    = mapPlaythrough.revision;
  mapStatus.mapDataSaved = true;
  mapStatus.lastError.clear();
  mapFlushFailed = false;
  }

// Writes the shared pins and waypoint after a change: at once after a quiet time, then at most every 2 s while
// they keep changing (dragging a pin), the last change at most 2 s later; force: now (session end).
void GameSession::flushMapShared(bool force) {
  if(pins.revision() == mapPinsRev && waypoint.revision() == mapWaypointRev)
    return;
  const auto now = std::chrono::steady_clock::now();
  if(!force && now - mapFlushAt < std::chrono::seconds(2))
    return;
  mapFlushAt          = now;
  const auto pinsRev  = pins.revision();
  const auto pointRev = waypoint.revision();
  MapBytes   p, w;
  pins.save(p);
  waypoint.save(w);
  std::string error;
  if(MapStorage::writePlaythrough(mapPlaythrough, p.bytes(), w.bytes(), appBuild, error)) {
    // the baseline moves only after a successful write, so a failed one is tried again
    mapPinsRev             = pinsRev;
    mapWaypointRev         = pointRev;
    mapStatus.revision     = mapPlaythrough.revision;
    mapStatus.mapDataSaved = true;
    mapStatus.lastError.clear();
    mapFlushFailed = false;
    if(!mapPlaythrough.warning.empty())
      Log::e("mapstorage: playthrough ", mapPlaythrough.id, ": ", mapPlaythrough.warning);
    return;
    }
  mapStatus.mapDataSaved = false;
  mapStatus.lastError    = error;
  if(!mapFlushFailed) {
    mapFlushFailed = true; // once per streak, not every 2 s
    Log::e("mapstorage: playthrough ", mapPlaythrough.id, " not written: ", error);
    mapWarnPending = true;
    }
  }

void GameSession::setupSettings() {
  const float soundVolume = Gothic::settingsSoundVolume();
  sound.setGlobalVolume(soundVolume);
  }

void GameSession::setWorld(std::unique_ptr<World> &&w) {
  if(wrld) {
    if(!isWorldKnown(wrld->name()))
      visitedWorlds.emplace_back(*wrld);
    }
  wrld = std::move(w);
  }

std::unique_ptr<World> GameSession::clearWorld() {
  if(wrld) {
    if(!isWorldKnown(wrld->name())) {
      visitedWorlds.emplace_back(*wrld);
      }
    }
  return std::move(wrld);
  }

void GameSession::changeWorld(std::string_view world, std::string_view wayPoint) {
  chWorld.zen = world;
  chWorld.wp  = wayPoint;
  }

void GameSession::exitSession() {
  exitSessionFlg=true;
  }

const VersionInfo& GameSession::version() const {
  return Gothic::inst().version();
  }

WorldView *GameSession::view() const {
  if(wrld)
    return wrld->view();
  return nullptr;
  }

Tempest::SoundEffect GameSession::loadSound(const Tempest::Sound &raw) {
  try {
    return sound.load(raw);
    }
  catch(std::bad_alloc&) {
    Tempest::Log::d("Exceeding OpenAL source limit");
    return Tempest::SoundEffect();
    }
  }

Npc* GameSession::player() {
  if(wrld)
    return wrld->player();
  return nullptr;
  }

void GameSession::updateListenerPos(const Camera::ListenerPos& lpos) {
  sound.setListenerPosition (lpos.pos);
  sound.setListenerDirection(lpos.front, lpos.up);
  }

void GameSession::setTime(gtime t) {
  wrldTime = t;
  }

void GameSession::tick(uint64_t dt) {
  wrld->scaleTime(dt);

  // apply ztime multiplyer
  dt = dt*timeMul + timeMulFract;
  timeMulFract = dt%1000;
  dt /= 1000;

  ticks+=dt;

  uint64_t add = dt*multTime + wrldTimePart;
  wrldTimePart = add%divTime;
  wrldTime.addMilis(add/divTime);

  vm->tick(dt);
  wrld->tick(dt);
  updateMapFog(dt);
  trackedQuest();
  flushMapShared(false);
  if(mapWarnPending.exchange(false))
    Gothic::inst().onPrint("Map data not saved");
  // std::this_thread::sleep_for(std::chrono::milliseconds(60));

  if(exitSessionFlg) {
    exitSessionFlg = false;
    Gothic::inst().clearGame();
    Gothic::inst().onSessionExit();
    return;
    }

  if(!chWorld.zen.empty()) {
    for(auto& c:chWorld.zen)
      c = char(std::tolower(c));
    size_t beg = chWorld.zen.rfind('\\');
    size_t end = chWorld.zen.rfind('.');

    std::string wname;
    if(beg!=std::string::npos && end!=std::string::npos)
      wname = chWorld.zen.substr(beg+1,end-beg-1);
    else if(end!=std::string::npos)
      wname = chWorld.zen.substr(0,end); else
      wname = chWorld.zen;

    const char *w = (beg!=std::string::npos) ? (chWorld.zen.c_str()+beg+1) : chWorld.zen.c_str();

    if(Resources::hasFile(w)) {
      string_frm name("LOADING_",wname,".TGA"); // format load-screen name, like "LOADING_OLDWORLD.TGA"

      Gothic::inst().startLoad(name,[this](std::unique_ptr<GameSession>&& game){
        auto ret = implChangeWorld(std::move(game),chWorld.zen,chWorld.wp);
        chWorld.zen.clear();
        return ret;
        });
      }
    }
  }

void GameSession::updateMapFog(uint64_t dt) {
  fogTimer += dt;
  auto pl = wrld->player();
  if(fogTimer < FogUpdatePeriod || pl == nullptr)
    return;
  fogTimer = 0;
  const auto pos = pl->position();
  fog.reveal(wrld->name(), pos, MapFog::RevealRadius);
  // map zones the hero stands in are discovered at the same pace (T15)
  zones.discover(wrld->name(), pos.x, pos.z);
  // the waypoint (L15-T3, D111 #7) goes away once the hero is within about 15 m of it, map open or closed;
  // flushMapShared() writes the change to the playthrough file
  if(waypoint.isReached(wrld->name(), pos.x, pos.z))
    waypoint.clear();
  }

// --- map NPC tags (T16, D-021) ---

void GameSession::tagTalkedNpc(Npc& player, Npc& npc, const std::vector<GameScript::DlgChoice>& choices) {
  // a dialog of the hero with another NPC; mobsi and self dialogs (player == npc) are not tags
  if(wrld == nullptr || &player == &npc || !player.isPlayer() || npc.isPlayer())
    return;
  MapNpcs::DialogFacts facts;
  facts.hostile = npc.isEnemy(player);
  for(auto& ch : choices) {
    facts.trade |= ch.isTrade;
    auto info = ch.handle != nullptr ? vm->findSymbol(ch.handle->symbol_index()) : nullptr;
    if(info != nullptr && MapNpcs::isTeachInfo(info->name()))
      facts.teach = true;
    }
  if(auto sym = vm->findSymbol(npc.instanceSymbol()))
    npcs.tag(wrld->name(), sym->name(), MapNpcs::classify(facts));
  }

void GameSession::tagFocusedNpc(Npc& npc) {
  // enemies: hostile humans the hero targets. Monsters and orcs share their instance (every "Wolf" is one), so a
  // tag by instance name would mark all of them.
  auto pl = wrld != nullptr ? wrld->player() : nullptr;
  if(pl == nullptr || &npc == pl || npc.isDead() || !npc.isHuman() || !npc.isEnemy(*pl))
    return;
  if(auto sym = vm->findSymbol(npc.instanceSymbol()))
    npcs.tag(wrld->name(), sym->name(), MapNpcs::Kind::Enemy);
  }

auto GameSession::mapNpcMarkers() -> std::vector<MapNpcMarker> {
  std::vector<MapNpcMarker> ret;
  if(wrld == nullptr)
    return ret;
  auto& tags = npcs.tags(wrld->name());
  if(tags.empty())
    return ret;
  // one pass over the NPCs of the world: instance symbol -> tag
  std::unordered_map<size_t, size_t> bySymbol;
  ret.resize(tags.size());
  for(size_t i = 0; i < tags.size(); ++i) {
    ret[i].tag      = &tags[i];
    const size_t id = vm->findSymbolIndex(tags[i].instance);
    if(id != size_t(-1))
      bySymbol.emplace(id, i);
    }
  for(uint32_t i = 0; i < wrld->npcCount(); ++i) {
    auto npc = wrld->npcById(i);
    if(npc == nullptr || npc->isPlayer())
      continue;
    auto it = bySymbol.find(npc->instanceSymbol());
    if(it == bySymbol.end())
      continue;
    // the first living NPC with that instance; a dead one only if none lives (its marker is hidden)
    auto& m = ret[it->second];
    if(m.npc == nullptr || (!m.shown && !npc->isDead())) {
      m.npc   = npc;
      m.shown = !npc->isDead();
      }
    }
  // quest NPCs (T17, D-023): the quest log is scanned only when the cache key changes; positions stay live
  updateQuestNpcs(ret);
  for(size_t i = 0; i < ret.size() && i < questNpcs.topic.size(); ++i)
    if(ret[i].shown && !questNpcs.topic[i].empty()) {
      ret[i].quest      = true;
      ret[i].questTopic = questNpcs.topic[i];
      }
  return ret;
  }

bool GameSession::isQuestRunning(std::string_view name) const {
  const QuestLog& log = vm->questLog();
  for(size_t i = 0; i < log.questCount(); ++i)
    if(auto& q = log.quest(i); q.name == name)
      return q.section == QuestLog::Mission && q.status == QuestLog::Status::Running;
  return false;
  }

auto GameSession::findNote(std::string_view name) const -> const QuestLog::Quest* {
  const QuestLog& log = vm->questLog();
  for(size_t i = 0; i < log.questCount(); ++i)
    if(auto& q = log.quest(i); q.name == name)
      return q.section == QuestLog::Note ? &q : nullptr;
  return nullptr;
  }

// drops a tracked quest that no longer runs, and a note topic the log does not have
void GameSession::checkTracked() {
  const uint64_t rev = vm->questLog().revision();
  if(rev == trackedLogRev)
    return;
  trackedLogRev    = rev;
  const auto& name = tracked.name();
  if(name.empty())
    return;
  const bool isNote = tracked.kind() == MapTrackedQuest::Kind::Note;
  if(isNote ? findNote(name) == nullptr : !isQuestRunning(name))
    tracked.set({});
  }

auto GameSession::trackedQuest() -> const std::string& {
  checkTracked();
  return tracked.name(MapTrackedQuest::Kind::Quest);
  }

auto GameSession::trackedNote() -> const std::string& {
  checkTracked();
  return tracked.name(MapTrackedQuest::Kind::Note);
  }

bool GameSession::trackQuest(std::string_view name) {
  return (name.empty() || isQuestRunning(name)) && tracked.set(name);
  }

bool GameSession::trackNote(std::string_view name) {
  const auto& notes = mapNotes();
  const bool  known = std::any_of(notes.begin(), notes.end(), [name](const MapNote& n) { return n.name == name; });
  return (name.empty() || known) && tracked.set(name, MapTrackedQuest::Kind::Note);
  }

auto GameSession::mapNotes() -> const std::vector<MapNote>& {
  const QuestLog& log = vm->questLog();
  auto&           c   = noteCache;
  if(wrld == nullptr) {
    c = MapNoteCache();
    return c.notes;
    }
  if(c.world == wrld.get() && c.worldName == wrld->name() && c.questRev == log.revision())
    return c.notes;
  c.world     = wrld.get();
  c.worldName = wrld->name();
  c.questRev  = log.revision();
  c.notes.clear();

  const auto world = MapPins::key(wrld->name());
  for(size_t i = log.questCount(); i > 0; --i) {
    auto& q = log.quest(i - 1);
    if(q.section != QuestLog::Note)
      continue;
    const auto n = MapNoteTopics::count(HintRuntime::table(), q.entry, world);
    if(n.entries > 0)
      c.notes.push_back(MapNote{q.name, n.entries, n.entriesHere});
    }
  return c.notes;
  }

auto GameSession::mapQuests() -> const std::vector<MapQuest>& {
  const QuestLog& log = vm->questLog();
  auto&           c   = questCache;
  if(wrld == nullptr) {
    c = MapQuestCache();
    return c.quests;
    }
  if(c.world == wrld.get() && c.worldName == wrld->name() && c.hintRev == hints.revision() &&
     c.questRev == log.revision())
    return c.quests;
  c.world     = wrld.get();
  c.worldName = wrld->name();
  c.hintRev   = hints.revision();
  c.questRev  = log.revision();
  c.quests.clear();

  const auto  world = MapPins::key(wrld->name());
  const auto* table = HintRuntime::table();
  for(size_t i = log.questCount(); i > 0; --i) {
    auto& q = log.quest(i - 1);
    if(q.section != QuestLog::Mission || q.status != QuestLog::Status::Running)
      continue;
    MapQuest m;
    m.name = q.name;
    for(auto& rec : hints.hints()) {
      const auto* hint = table != nullptr ? table->find(rec.id) : nullptr;
      if(!MapHintMarkers::isShown(hint, q.name, false))
        continue;
      ++m.hints;
      if(!MapHintMarkers::targetsFor(hint, rec.world, world, rec.target, false).empty())
        ++m.hintsHere;
      }
    c.quests.push_back(std::move(m));
    }
  return c.quests;
  }

auto GameSession::mapHintMarkers() -> const std::vector<MapHintMarker>& {
  static constexpr uint64_t RefreshMs = 1000; // items picked up, NPCs spawned or killed
  auto&                     c         = hintMarkers;
  if(wrld == nullptr) {
    c = HintMarkerCache();
    return c.markers;
    }
  const auto*       p       = hintRun.pending();
  const std::string pending = p != nullptr ? p->id : std::string();
  const bool        opened  = p != nullptr && p->mapOpened;
  const auto&       quest   = trackedQuest();
  const uint64_t    now     = Application::tickCount();
  if(c.valid && c.world == wrld.get() && c.hintRev == hints.revision() && c.npcCount == wrld->npcCount() &&
     c.pending == pending && c.openedFor == opened && c.trackedRev == tracked.revision() &&
     c.questRev == vm->questLog().revision() && now - c.time < RefreshMs) {
    // NPC positions are live; the id is checked against the instance, so a reused slot is not followed
    for(auto& m : c.markers)
      if(m.kind == MapHintMarkers::Kind::Npc && m.resolved)
        if(auto npc = wrld->npcById(m.npc); npc != nullptr && npc->instanceSymbol() == m.symbol) {
          m.x = npc->position().x;
          m.z = npc->position().z;
          }
    return c.markers;
    }
  c.valid    = true;
  c.world    = wrld.get();
  c.hintRev  = hints.revision();
  c.npcCount = wrld->npcCount();
  c.pending  = pending;
  c.openedFor  = opened;
  c.trackedRev = tracked.revision();
  c.questRev   = vm->questLog().revision(); // a new entry of the tracked note topic
  c.time     = now;
  c.markers.clear();

  const auto  world = MapPins::key(wrld->name());
  const auto* table = HintRuntime::table();
  auto        add   = [&c](const std::string& id, const std::string& key, bool isPending, bool fromTable) {
    MapHintMarkers::Target t;
    if(!MapHintMarkers::parse(key, t))
      return;
    MapHintMarker m;
    m.id      = id;
    m.target  = key;
    m.kind    = t.kind;
    m.pending = isPending;
    m.table   = fromTable;
    c.markers.push_back(std::move(m));
    };
  for(auto& rec : hints.hints()) {
    const bool  isPending = rec.id == pending;
    const auto* hint      = table != nullptr ? table->find(rec.id) : nullptr;
    // before the markers of one spot are merged below: a hidden hint must not take the place of a shown one
    if(!MapHintMarkers::isShown(hint, quest, isPending && opened))
      continue;
    for(auto& key : MapHintMarkers::targetsFor(hint, rec.world, world, rec.target, isPending))
      add(rec.id, key, isPending, hint != nullptr);
    }
  if(const auto* note = trackedNote().empty() ? nullptr : findNote(trackedNote()))
    for(auto* entry : MapNoteTopics::linked(table, note->entry))
      for(auto& key : MapNoteTopics::targets(*entry, world))
        add(entry->id, key, false, true);
  // the pending hint first: it keeps its flag and its marker when several hints point at one spot
  std::stable_sort(c.markers.begin(), c.markers.end(),
                   [](const MapHintMarker& a, const MapHintMarker& b) { return a.pending && !b.pending; });
  for(auto& m : c.markers)
    resolveHintMarker(m);

  const auto zoneKey = MapZones::key(wrld->name());
  auto       inside  = [&zoneKey](std::string_view id, float x, float z) {
    const auto* zone = MapZones::find(zoneKey, id);
    return zone != nullptr && MapZones::contains(zone->outline, x, z);
    };
  c.areas.clear();
  for(auto& a : MapHintMarkers::areas(c.markers, inside))
    if(const auto* zone = MapZones::find(zoneKey, a.zone))
      c.areas.push_back(MapHintArea{std::move(a), zone->outline, MapZones::triangulate(zone->outline)});

  MapHintMarkers::dedupe(c.markers);
  return c.markers;
  }

auto GameSession::mapHintAreas() -> const std::vector<MapHintArea>& {
  mapHintMarkers(); // refreshes the shared cache
  return hintMarkers.areas;
  }

void GameSession::resolveHintMarker(MapHintMarker& m) const {
  using Kind = MapHintMarkers::Kind;
  MapHintMarkers::Target t;
  if(!MapHintMarkers::parse(m.target, t))
    return;
  auto set = [&m](float x, float z) {
    m.x        = x;
    m.z        = z;
    m.resolved = true;
  };

  if(t.kind == Kind::Zone || t.kind == Kind::Place) {
    const auto* zone = MapZones::find(MapZones::key(wrld->name()), t.name);
    if(zone == nullptr)
      return;
    m.zone = std::string(zone->id);
    m.name = MapPins::labelToCp1252(zone->nameEn);
    set(zone->label.x, zone->label.z);
    m.approx = t.kind == Kind::Place;
    if(t.kind == Kind::Place)
      for(auto& place : zone->places) {
        auto key = MapHintMarkers::slug(place.nameEn);
        if(key.empty())
          key    = MapHintMarkers::slug(place.nameDe);
        if(key == t.extra) {
          m.name = MapPins::labelToCp1252(place.nameEn);
          set(place.pos.x, place.pos.z);
          m.approx = false;
          break;
          }
        }
    return;
    }

  if(t.kind == Kind::Waypoint || t.kind == Kind::Monster) {
    const auto* point = wrld->findPoint(t.extra, false);
    if(point == nullptr)
      return;
    set(point->position().x, point->position().z);
    if(t.kind == Kind::Monster) {
      const size_t id = vm->findSymbolIndex(t.name);
      if(id != size_t(-1))
        if(auto npc = wrld->findNpcByInstance(id))
          m.name = std::string(npc->displayName());
      }
    return;
    }

  const size_t id = vm->findSymbolIndex(t.name);
  if(id == size_t(-1))
    return;
  if(t.kind == Kind::Item) {
    // only items lying in the world have a position (not those in inventories or containers)
    if(auto item = wrld->findItemByInstance(id)) {
      m.name = std::string(item->displayName());
      set(item->position().x, item->position().z);
      }
    return;
    }
  for(uint32_t i = 0; i < wrld->npcCount(); ++i) {
    auto npc = wrld->npcById(i);
    if(npc == nullptr || npc->isPlayer() || npc->isDead() || npc->instanceSymbol() != id)
      continue;
    m.npc    = i;
    m.symbol = id;
    m.name   = std::string(npc->displayName());
    set(npc->position().x, npc->position().z);
    return;
    }
  }

void GameSession::updateQuestNpcs(const std::vector<MapNpcMarker>& markers) {
  const QuestLog& log = vm->questLog();
  auto&           c   = questNpcs;
  if(c.valid && c.world == wrld.get() && c.worldName == wrld->name() && c.npcCount == wrld->npcCount() &&
     c.questRev == log.revision() && c.tagRev == npcs.revision())
    return;
  c.world     = wrld.get();
  c.worldName = wrld->name();
  c.npcCount  = wrld->npcCount();
  c.questRev  = log.revision();
  c.tagRev    = npcs.revision();
  c.valid     = true;
  c.topic.assign(markers.size(), std::string());

  const auto names = npcNameCounts();
  for(size_t i = 0; i < markers.size(); ++i) {
    if(markers[i].npc == nullptr)
      continue;
    c.topic[i] = questTopicOf(log, markers[i].npc->displayName(), names);
    }
  }

auto GameSession::npcNameCounts() const -> std::unordered_map<std::string_view, size_t> {
  // display name -> NPCs of the world with it: a name several NPCs share is not matched
  std::unordered_map<std::string_view, size_t> names;
  for(uint32_t i = 0; i < wrld->npcCount(); ++i) {
    auto npc = wrld->npcById(i);
    if(npc != nullptr && !npc->isPlayer())
      ++names[npc->displayName()];
    }
  return names;
  }

std::string GameSession::questTopicOf(const QuestLog& log, std::string_view name,
                                      const std::unordered_map<std::string_view, size_t>& names) {
  auto it = names.find(name);
  if(!MapQuestNpcs::isMatchableName(name, it == names.end() ? 0 : it->second))
    return std::string();
  // the first running mission whose title or one of its entries names the NPC; notes and closed quests not
  for(size_t q = 0; q < log.questCount(); ++q) {
    auto& quest = log.quest(q);
    if(quest.section != QuestLog::Mission || quest.status != QuestLog::Status::Running)
      continue;
    bool hit = MapQuestNpcs::containsName(quest.name, name);
    for(size_t e = 0; !hit && e < quest.entry.size(); ++e)
      hit = MapQuestNpcs::containsName(quest.entry[e], name);
    if(hit)
      return quest.name;
    }
  return std::string();
  }

auto GameSession::mapUnveiledNpcs(const std::vector<MapNpcMarker>& tagged) -> std::vector<MapUnveiledNpc> {
  // L15-T5, D-029: derived from the opened map items and the NPCs of the world, never stored. The scan over every
  // NPC runs when the key changes and once a second otherwise; positions and the dead check stay live.
  std::vector<MapUnveiledNpc> ret;
  auto hero = wrld != nullptr ? wrld->player() : nullptr;
  if(hero == nullptr || openedItems.count() == 0)
    return ret;
  const auto items = MapUnveil::itemsFor(MapNpcs::key(wrld->name()), openedItems);
  if(items.empty())
    return ret;

  const QuestLog& log = vm->questLog();
  auto&           c   = unveiled;
  const auto      now = std::chrono::steady_clock::now();
  if(!(c.valid && c.world == wrld.get() && c.worldName == wrld->name() && c.npcCount == wrld->npcCount() &&
       c.openedRev == openedItems.revision() && c.questRev == log.revision() &&
       now - c.at < std::chrono::seconds(1))) {
    c.world      = wrld.get();
    c.worldName  = wrld->name();
    c.npcCount   = wrld->npcCount();
    c.openedRev  = openedItems.revision();
    c.questRev   = log.revision();
    c.at         = now;
    c.valid      = true;
    c.npcs.clear();
    c.topic.clear();
    const auto names = npcNameCounts();
    for(uint32_t i = 0; i < wrld->npcCount(); ++i) {
      auto npc = wrld->npcById(i);
      if(npc == nullptr)
        continue;
      MapUnveil::Facts f;
      f.isPlayer  = npc->isPlayer();
      f.isHuman   = npc->isHuman();
      f.isMonster = npc->isMonster();
      f.isDead    = npc->isDead();
      f.hostile   = !f.isPlayer && npc->isEnemy(*hero);
      if(!MapUnveil::eligible(f))
        continue;
      const auto pos = npc->position();
      if(!MapUnveil::coveredByAny(items, pos.x, pos.z))
        continue;
      c.npcs.push_back(npc);
      c.topic.push_back(questTopicOf(log, npc->displayName(), names));
      }
    }

  for(size_t i = 0; i < c.npcs.size(); ++i) {
    auto npc = c.npcs[i];
    if(npc->isDead())
      continue;
    bool isTagged = false;
    for(auto& t : tagged)
      if(t.npc == npc) {
        isTagged = true;
        break;
        }
    if(isTagged)
      continue;
    MapUnveiledNpc m;
    m.npc        = npc;
    m.quest      = !c.topic[i].empty();
    m.questTopic = c.topic[i];
    ret.push_back(std::move(m));
    }
  return ret;
  }

void GameSession::setTimeMultiplyer(float t) {
  timeMul = uint64_t(t*1000);
  }

auto GameSession::implChangeWorld(std::unique_ptr<GameSession>&& game,
                                  std::string_view world, std::string_view wayPoint) -> std::unique_ptr<GameSession> {
  size_t           cut = world.rfind('\\');
  std::string_view w   = world;
  if(cut!=std::string::npos)
    w = world.substr(cut+1);

  if(!Resources::hasFile(w)) {
    Log::i("World not found[",world,"]");
    return std::move(game);
    }

  HeroStorage hdata;
  if(auto hero = wrld->player())
    hdata.save(*hero);
  clearWorld();

  vm->resetVarPointers();

  const WorldStateStorage& wss = findStorage(w);
  // Update world name for non-empty wss in case we have a mixed-case world name - otherwise wss is empty for already visited world
  if(!wss.isEmpty())
    w = wss.name;

  auto loadProgress = [](int v) {
    Gothic::inst().setLoadingProgress(v);
    };

  initPerceptions();
  std::unique_ptr<World> ret = std::unique_ptr<World>(new World(*this,w,wss.isEmpty(),loadProgress));
  setWorld(std::move(ret));

  if(!wss.isEmpty()) {
    Tempest::MemReader rd {wss.storage.data(),wss.storage.size()};
    Serialize          fin{rd};
    wrld->load(fin);
    }

  initScripts(wss.isEmpty());

  if(1) {
    // put hero to world
    hdata.putToWorld(*game->wrld,wayPoint);
    }
  if(auto hero = wrld->player())
    vm->setInstanceNPC("HERO",*hero);

  wrld->triggerOnStart(wss.isEmpty());

  for(auto& i:visitedWorlds)
    if(i.compareName(wrld->name())){
      i = std::move(visitedWorlds.back());
      visitedWorlds.pop_back();
      break;
      }

  cam->reset(wrld->player());
  Log::i("Done loading world[",world,"]");
  return std::move(game);
  }

const WorldStateStorage& GameSession::findStorage(std::string_view name) {
  for(auto& i:visitedWorlds)
    if(i.compareName(name))
      return i;
  static WorldStateStorage wss;
  return wss;
  }

void GameSession::updateAnimation(uint64_t dt) {
  if(wrld)
    wrld->updateAnimation(dt);
  }

std::vector<GameScript::DlgChoice> GameSession::updateDialog(const GameScript::DlgChoice &dlg, Npc& player, Npc& npc) {
  return vm->updateDialog(dlg,player,npc);
  }

void GameSession::dialogExec(const GameScript::DlgChoice &dlg, Npc& player, Npc& npc) {
  return vm->exec(dlg,player,npc);
  }

std::string_view GameSession::messageFromSvm(std::string_view id, int voice) const {
  if(!vm)
    return "";
  return vm->messageFromSvm(id,voice);
  }

std::string_view GameSession::messageByName(std::string_view id) const {
  if(!vm)
    return "";
  return vm->messageByName(id);
  }

uint32_t GameSession::messageTime(std::string_view id) const {
  if(!vm)
    return 0;
  return vm->messageTime(id);
  }

auto GameSession::messageSound(std::string_view id, bool sync) const -> std::shared_ptr<const Tempest::Sound> {
  if(!vm)
    return std::make_shared<Tempest::Sound>();
  return vm->messageSound(id,sync);
  }

AiOuputPipe *GameSession::openDlgOuput(Npc &player, Npc &npc) {
  AiOuputPipe* ret=nullptr;
  Gothic::inst().openDialogPipe(player, npc, ret);
  return ret;
  }

bool GameSession::isNpcInDialog(const Npc& npc) const {
  return Gothic::inst().isNpcInDialog(npc);
  }

bool GameSession::isInDialog() const {
  return Gothic::inst().isInDialog();
  }

bool GameSession::isWorldKnown(std::string_view name) const {
  for(auto& i:visitedWorlds)
    if(i.name==name)
      return true;
  return false;
  }

void GameSession::initPerceptions() {
  // NOTE: world is null at this point and most scrip-api will be prone to crash
  if(vm->hasSymbolName("initPerceptions"))
    vm->getVm().call_function("initPerceptions");
  }

void GameSession::initScripts(bool firstTime) {
  auto wname = wrld->name();
  auto dot   = wname.rfind('.');
  auto name  = (dot==std::string::npos ? wname : wname.substr(0,dot));

  if(firstTime) {
    if(vm->hasSymbolName("startup_global"))
      vm->getVm().call_function("startup_global");

    string_frm startup("startup_", name);
    if(vm->hasSymbolName(startup))
      vm->getVm().call_function(startup);
    }

  if(vm->hasSymbolName("init_global"))
    vm->getVm().call_function("init_global");

  string_frm init("init_",name);
  if(vm->hasSymbolName(init))
    vm->getVm().call_function(init);

  wrld->resetPositionToTA();
  }
