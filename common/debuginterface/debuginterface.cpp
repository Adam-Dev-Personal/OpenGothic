#include "debuginterface.h"

#include <Tempest/Application>
#include <Tempest/Log>
#include <Tempest/MemWriter>
#include <Tempest/Pixmap>

#include <rapidjson/stringbuffer.h>
#include <rapidjson/writer.h>

#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <filesystem>
#include <memory>

#if defined(_WIN32)
#include <process.h>
#else
#include <unistd.h>
#endif

#include "game/gamescript.h"
#include "game/gamesession.h"
#include "game/questlog.h"
#include "ui/chapterscreen.h"
#include "ui/consolewidget.h"
#include "ui/dialogmenu.h"
#include "ui/gamemenu.h"
#include "ui/inventorymenu.h"
#include "ui/menuroot.h"
#include "ui/videowidget.h"
#include "world/objects/interactive.h"
#include "world/objects/item.h"
#include "world/objects/npc.h"
#include "world/waypoint.h"
#include "world/world.h"
#include "build.h"
#include "commandline.h"
#include "debugconnection.h"
#include "debugmanifest.h"
#include "gothic.h"
#include "mainwindow.h"
#include "wscodec.h"

#include "og_git_version.h" // generated in the build dir on every build, see cmake/og-git-version.cmake

#ifndef OPENGOTHIC_GIT_VERSION
#define OPENGOTHIC_GIT_VERSION "unknown"
#endif

using namespace Tempest;
using Writer = rapidjson::Writer<rapidjson::StringBuffer>;

static constexpr uint64_t DataIntervalMs  = 100;
static constexpr size_t   TopItems        = 20;
static constexpr uint64_t CommandTimeout  = 9000; // the hub expects every result within 10 s
static constexpr uint64_t DocumentTimeout = 3000;
static constexpr uint64_t ShotFrames      = 2;     // frames rendered between the last change and a screenshot
static constexpr uint64_t ShotSettleMs    = 150;   // and time: script menus lay themselves out on a 100 ms timer
static constexpr uint64_t SkipIntroMs     = 60000; // a timed-out navigate in_world still skips the intro for so long

static constexpr const char* MissingSaveHint =
  " does not exist in the working directory (dev run dir); see \"Dev save\" in docs/tech/debug-interface.md";

static const std::vector<std::string> Capabilities = {"navigate", "action", "setData", "screenshot"};

static const char* platformName() {
#if defined(__ANDROID__)
  return "android";
#elif defined(__IOS__)
  return "ios";
#elif defined(__APPLE__)
  return "macos";
#elif defined(_WIN32)
  return "windows";
#else
  return "linux";
#endif
  }

static uint16_t hubPort() {
  const char* env = std::getenv("WARFISH_DEV_PORT");
  if(env == nullptr)
    return 7430;
  const long port = std::strtol(env, nullptr, 10);
  if(port <= 0 || port > 65535)
    return 7430;
  return uint16_t(port);
  }

static std::string instanceName() {
  if(const char* env = std::getenv("OG_INSTANCE"); env != nullptr && env[0] != '\0')
    return DebugProtocol::validUtf8(env);
#if defined(_WIN32)
  return "pid" + std::to_string(_getpid());
#else
  return "pid" + std::to_string(getpid());
#endif
  }

static DebugProtocol::Reply fail(std::string error) {
  DebugProtocol::Reply r;
  r.error = std::move(error);
  return r;
  }

static DebugProtocol::Reply success(std::string result) {
  DebugProtocol::Reply r;
  r.ok     = true;
  r.result = std::move(result);
  return r;
  }

template<class W>
static void pressKey(W& widget, Tempest::Event::KeyType k) {
  Tempest::KeyEvent down(k);
  widget.keyDownEvent(down);
  Tempest::KeyEvent up(k, Tempest::Event::M_NoModifier, Tempest::Event::KeyUp);
  widget.keyUpEvent(up);
  }

template<class W>
static void pressEscape(W& widget) {
  pressKey(widget, Tempest::Event::K_ESCAPE);
  }

// Saves are written relative to the working directory; never write into the stable install's data dir (D-002).
static bool inStableDataDir() {
  std::error_code ec;
  std::string     cwd = std::filesystem::current_path(ec).generic_string();
  for(auto& c : cwd)
    c = char(std::tolower(static_cast<unsigned char>(c)));
  return ec || cwd.find("library/application support/opengothic") != std::string::npos;
  }

static void str(Writer& w, std::string_view s) {
  const std::string v = DebugProtocol::validUtf8(s);
  w.String(v.data(), rapidjson::SizeType(v.size()));
  }

static void key(Writer& w, const char* k) {
  w.Key(k);
  }

static std::string_view symbolName(World& world, size_t cls) {
  auto sym = world.script().findSymbol(cls);
  return sym == nullptr ? std::string_view() : std::string_view(sym->name());
  }

static void mapPin(Writer& w, size_t index, const MapPins::Pin& p) {
  w.StartObject();
  key(w, "index");
  w.Uint64(index);
  key(w, "type");
  str(w, MapPins::typeId(p.type));
  key(w, "label");
  str(w, p.label);
  key(w, "x");
  w.Int(int(std::lround(p.x)));
  key(w, "z");
  w.Int(int(std::lround(p.z)));
  w.EndObject();
  }

static void cellList(Writer& w, const std::vector<std::pair<std::string, Tempest::PointF>>& cells) {
  w.StartArray();
  for(auto& [cid, uv] : cells) {
    w.StartObject();
    key(w, "id");
    str(w, cid);
    key(w, "u");
    w.Double(double(uv.x));
    key(w, "v");
    w.Double(double(uv.y));
    w.EndObject();
    }
  w.EndArray();
  }

// {level, centerU, centerV, selectedZone, subMap, parent} of the open map's zoom and click-to-zoom state (L15-T4)
static void mapZoomState(Writer& w, const DocumentMenu& doc) {
  const auto& view = doc.zoomState();
  w.StartObject();
  key(w, "level");
  w.Double(double(view.zoom));
  key(w, "centerU");
  w.Double(double(view.cu));
  key(w, "centerV");
  w.Double(double(view.cv));
  key(w, "selectedZone");
  if(const auto zone = doc.selectedZoneId(); !zone.empty())
    str(w, zone);
  else
    w.Null();
  key(w, "selected");
  w.Bool(doc.hasSelection());
  key(w, "subMap");
  if(const auto item = doc.subMapItem(); !item.empty())
    str(w, item);
  else
    w.Null();
  key(w, "parent");
  w.Bool(!doc.subMapItem().empty());
  w.EndObject();
  }

// {world, x, z, label, distance} of the one map waypoint, or null; distance = x/z distance of the hero in world
// units, null in another world or without a hero
static void mapWaypoint(Writer& w, GameSession* game, World* world) {
  const auto* wp = game != nullptr && game->mapWaypoint().has() ? &*game->mapWaypoint().get() : nullptr;
  if(wp == nullptr) {
    w.Null();
    return;
    }
  w.StartObject();
  key(w, "world");
  str(w, wp->world);
  key(w, "x");
  w.Int(int(std::lround(wp->x)));
  key(w, "z");
  w.Int(int(std::lround(wp->z)));
  key(w, "label");
  str(w, wp->label);
  key(w, "distance");
  auto pl = world != nullptr ? world->player() : nullptr;
  if(pl != nullptr && wp->world == MapPins::key(world->name())) {
    const double dx = double(pl->position().x) - double(wp->x), dz = double(pl->position().z) - double(wp->z);
    w.Int(int(std::lround(std::sqrt(dx * dx + dz * dz))));
    }
  else {
    w.Null();
    }
  w.EndObject();
  }

DebugInterface::DebugInterface(const Ui& ui) : ui(ui) {
  if(!CommandLine::inst().isDebugInterfaceEnabled())
    return;

  product.id       = "opengothic";
  product.name     = "OpenGothic (fork)";
  product.version  = appBuild;
  product.build    = OPENGOTHIC_GIT_VERSION;
  product.platform = platformName();
  product.engine   = "opengothic";
  product.instance = instanceName();
  actionStates     = DebugProtocol::actionStates(DebugManifest::json());
  marvin.print.bind(this, &DebugInterface::onMarvinPrint);

  Gothic::inst().onStartGame.bind(this, &DebugInterface::onStartGame);
  Gothic::inst().onLoadGame.bind(this, &DebugInterface::onLoadGame);
  Gothic::inst().onSaveGame.bind(this, &DebugInterface::onSaveGame);
  Gothic::inst().onShowDocument.bind(this, &DebugInterface::onShowDocument);

  // MainWindow starts -nomenu sessions directly, without the onStartGame signal
  if(!CommandLine::inst().doStartMenu())
    loadingWorld = Gothic::inst().defaultWorld();

  connection.reset(new DebugConnection("127.0.0.1", hubPort()));
  }

DebugInterface::~DebugInterface() {
  if(connection == nullptr)
    return;
  connection.reset();
  Gothic::inst().onStartGame.ubind(this, &DebugInterface::onStartGame);
  Gothic::inst().onLoadGame.ubind(this, &DebugInterface::onLoadGame);
  Gothic::inst().onSaveGame.ubind(this, &DebugInterface::onSaveGame);
  Gothic::inst().onShowDocument.ubind(this, &DebugInterface::onShowDocument);
  }

void DebugInterface::onStartGame(std::string_view world) {
  loadingWorld = world;
  loadingSave.clear();
  }

void DebugInterface::onLoadGame(std::string_view save) {
  loadingWorld.clear();
  loadingSave = save;
  }

void DebugInterface::onSaveGame(std::string_view slot, std::string_view /*name*/) {
  loadingWorld.clear();
  loadingSave = slot;
  }

void DebugInterface::onShowDocument(const DocumentMenu::Show& doc) {
  documentIsMap = DebugProtocol::isMapBounds(doc.wbounds.w, doc.wbounds.h);
  documentFog   = doc.mapView && doc.fog;
  }

void DebugInterface::tick() {
  if(connection == nullptr)
    return;
  try {
    implTick();
    }
  catch(const std::exception& e) {
    if(!errorLogged)
      Log::e("debug-interface: ", e.what());
    errorLogged = true;
    }
  catch(...) {
    if(!errorLogged)
      Log::e("debug-interface: unknown error");
    errorLogged = true;
    }
  }

void DebugInterface::onMarvinPrint(std::string_view text) {
  marvinOutput.emplace_back(DebugProtocol::validUtf8(text));
  }

void DebugInterface::implTick() {
  std::vector<DebugConnection::Event> events;
  connection->poll(events);

  std::vector<DebugProtocol::Command> commands;
  for(auto& e : events) {
    switch(e.type) {
      case DebugConnection::EventType::Connected:
        Log::i("debug-interface: connected to debug-hub on port ", int(hubPort()), " as ", product.id, "@",
               product.instance);
        connected = true;
        needHello = true;
        needClips = false;
        commands.clear();
        pending.clear();
        break;
      case DebugConnection::EventType::Disconnected:
        Log::i("debug-interface: disconnected from debug-hub");
        connected = false;
        commands.clear();
        pending.clear();
        break;
      case DebugConnection::EventType::Text: {
        DebugProtocol::Command cmd;
        std::string            hubVersion;
        if(DebugProtocol::parseCommand(e.text, cmd))
          commands.push_back(std::move(cmd));
        else if(DebugProtocol::parseWelcome(e.text, hubVersion) && DebugManifest::hubSupportsClips(hubVersion))
          needClips = true;
        break;
        }
      }
    }
  if(!connected)
    return;

  ++frame;
  Replies replies;
  for(auto& c : commands)
    handle(c, replies);
  drivePending();

  DebugProtocol::Snapshot s;
  deriveState(s);
  auto disabled = disabledFor(s.state);
  finishPending(s.state, replies);

  const uint64_t now          = Application::tickCount();
  const bool     stateChanged = s.state != last.state || s.params != last.params || disabled != disabledActions;
  const bool     shotDue      = std::any_of(pending.begin(), pending.end(), [this](const Pending& p) { return isShotDue(p); });
  if(needHello || stateChanged || now - lastDataAt >= DataIntervalMs || !commands.empty() || !replies.empty() ||
     shotDue) {
    s.data          = buildData();
    lastDataAt      = now;
    disabledActions = std::move(disabled);
    if(needHello)
      connection->send(DebugProtocol::hello(product, Capabilities, DebugManifest::compatJson(), s, disabledActions));
    else if(stateChanged || s.data != last.data)
      connection->send(DebugProtocol::state(s, disabledActions));
    needHello = false;
    last      = s;
    }

  if(needClips && !needHello) {
    // D-017: hubs before 2.1 reject flows with "clip" steps, so the hello carries them as screenshots
    connection->send(DebugProtocol::manifest(DebugManifest::json()));
    needClips = false;
    }

  for(auto& r : replies)
    connection->send(DebugProtocol::result(r.first, r.second, last, disabledActions));

  for(size_t i = 0; i < pending.size();) {
    if(isShotDue(pending[i])) {
      sendShot(pending[i]);
      pending.erase(pending.begin() + ptrdiff_t(i));
      }
    else {
      ++i;
      }
    }
  }

auto DebugInterface::disabledFor(std::string_view state) const -> std::vector<std::string> {
  auto&      g     = Gothic::inst();
  World*     world = g.checkLoading() == Gothic::LoadState::Idle ? g.world() : nullptr;
  Npc*       pl    = world != nullptr ? g.player() : nullptr;
  const bool alive = pl != nullptr && !pl->isDead();

  std::vector<std::string> ret;
  for(auto& [id, states] : actionStates) {
    bool on = std::find(states.begin(), states.end(), state) != states.end();
    if(id == "heal")
      on = on && alive;
    else if(id == "quick_save")
      on = on && alive && world->currentCs() == nullptr && !ui.dialogs.isActive();
    else if(id == "dialog_choose")
      on = on && ui.dialogs.isChoiceMenuShown();
    else if(id == "dialog_skip")
      on = on && !ui.dialogs.isChoiceMenuShown();
    else if(id == "add_map_pin" || id == "remove_map_pin" || id == "map_waypoint")
      on = on && world != nullptr && g.gameSession() != nullptr;
    else if(id == "map_click")
      on = on && ui.document.hasPins();
    else if(id == "map_zoom" || id == "map_focus" || id == "map_back")
      on = on && ui.document.isMap();
    else if(id == "map_opened_item" || id == "track_quest")
      on = on && world != nullptr && g.gameSession() != nullptr;
    else if(id == "trigger_hint")
      on = on && world != nullptr && g.gameSession() != nullptr && HintRuntime::tableStatus().loaded;
    if(!on)
      ret.push_back(id);
    }
  return ret;
  }

bool DebugInterface::isShotDue(const Pending& p) const {
  return p.wait == Wait::Shot && frame >= p.frame && Application::tickCount() >= lastChangeAt + ShotSettleMs;
  }

bool DebugInterface::hasLongPending() const {
  return std::any_of(pending.begin(), pending.end(), [](const Pending& p) { return p.wait != Wait::Shot; });
  }

void DebugInterface::startPending(const DebugProtocol::Command& c, Wait wait, bool busy, uint64_t timeoutMs,
                                  std::string result) {
  Pending p;
  p.cmd      = c;
  p.wait     = wait;
  p.deadline = Application::tickCount() + timeoutMs;
  p.frame    = frame + ShotFrames;
  p.busy     = busy;
  p.result   = std::move(result);
  pending.push_back(std::move(p));
  }

void DebugInterface::handle(const DebugProtocol::Command& c, Replies& out) {
  // a command changes the screen: screenshots taken right after it must show the new frame
  for(auto& p : pending)
    if(p.wait == Wait::Shot)
      p.frame = std::max(p.frame, frame + ShotFrames);
  if(c.kind != "screenshot" && c.kind != "ping")
    lastChangeAt = Application::tickCount();

  DebugProtocol::Reply r;
  try {
    if(c.kind == "navigate" || c.kind == "action") {
      if(hasLongPending())
        r = fail(c.kind + ": another navigate or action is still running");
      else
        r = c.kind == "navigate" ? navigate(c) : action(c);
      }
    else if(c.kind == "setData") {
      r = setData(c);
      }
    else if(c.kind == "screenshot") {
      std::string error;
      if(!DebugProtocol::parseScreenshot(c, error))
        r = fail(error);
      else
        startPending(c, Wait::Shot, false, CommandTimeout, "null");
      }
    else {
      r = DebugProtocol::execute(c);
      }
    }
  catch(const std::exception& e) {
    r = fail(c.kind + ": " + e.what());
    }
  // empty result string: answered later through `pending`
  if(r.ok || !r.error.empty())
    out.emplace_back(c, std::move(r));
  }

void DebugInterface::closeOverlays() {
  if(ui.console.isActive())
    ui.console.close();
  if(ui.menu.isActive())
    ui.menu.closeAll();
  if(ui.document.isActive())
    ui.document.close();
  if(ui.inventory.isActive())
    ui.inventory.close();
  if(ui.chapter.isActive())
    pressEscape(ui.chapter);
  if(ui.video.isActive())
    pressEscape(ui.video);
  }

auto DebugInterface::navigate(const DebugProtocol::Command& c) -> DebugProtocol::Reply {
  DebugProtocol::Navigate nav;
  std::string             error;
  if(!DebugProtocol::parseNavigate(c, nav, error))
    return fail(error);

  auto&      g      = Gothic::inst();
  const bool idle   = g.checkLoading() == Gothic::LoadState::Idle;
  const bool inGame = idle && g.isInGame();
  World*     world  = inGame ? g.world() : nullptr;
  const auto what   = "navigate " + nav.state + ": ";

  // loading a save or starting a new game resets the dialog like any world change does
  const bool reload = nav.state == "in_world" && (nav.slot >= 0 || nav.newGame);
  if(ui.dialogs.isActive() && !reload)
    return fail(what + "a dialog is running; finish it (dialog_skip / dialog_choose) or load a save");

  if(nav.state == "main_menu") {
    if(!idle)
      return fail(what + "the game is loading or saving; wait for in_world or main_menu");
    if(inGame && ui.video.isActive())
      return fail(what + "a cutscene video is playing");
    if(world != nullptr && world->currentCs() != nullptr)
      return fail(what + "a cutscene is running");
    if(!inGame && !nav.menu.empty() && nav.menu != "main")
      return fail(what + "the status screen and quest log need a running game");

    if(!inGame) {
      // boot videos: skipping them is what Esc does
      if(ui.video.isActive())
        pressEscape(ui.video);
      if(!ui.menu.isActive())
        ui.menu.setMainMenu();
      }
    else {
      closeOverlays();
      auto key = KeyCodec::Escape;
      auto id  = g.menuMain();
      if(nav.menu == "status") {
        key = KeyCodec::Status;
        id  = "MENU_STATUS";
        }
      else if(nav.menu == "log") {
        key = KeyCodec::Log;
        id  = "MENU_LOG";
        }
      ui.menu.setMenu(id, key);
      ui.menu.showVersion(key == KeyCodec::Escape);
      if(auto pl = g.player())
        ui.menu.setPlayer(*pl);
      }
    startPending(c, Wait::MainMenu, false, CommandTimeout, R"({"state":"main_menu"})");
    return DebugProtocol::Reply{};
    }

  // in_world
  if(!idle) {
    if(nav.slot >= 0 || nav.newGame)
      return fail(what + "the game is already loading or saving");
    startPending(c, Wait::InWorld, true, CommandTimeout, R"({"state":"in_world"})");
    return DebugProtocol::Reply{};
    }
  if(world != nullptr && world->currentCs() != nullptr)
    return fail(what + "a cutscene is running");

  if(nav.slot >= 0) {
    const auto file = DebugProtocol::saveFile(nav.slot);
    if(!std::filesystem::exists(file))
      return fail(what + "save " + file + MissingSaveHint);
    closeOverlays();
    g.load(file);
    ui.menu.closeAll();
    startPending(c, Wait::InWorld, true, CommandTimeout, R"({"state":"in_world","save":")" + file + R"("})");
    return DebugProtocol::Reply{};
    }
  if(nav.newGame || !inGame) {
    closeOverlays();
    g.onStartGame(g.defaultWorld());
    ui.menu.closeAll();
    startPending(c, Wait::InWorld, true, CommandTimeout, R"({"state":"in_world","newGame":true})");
    return DebugProtocol::Reply{};
    }
  closeOverlays();
  startPending(c, Wait::InWorld, false, CommandTimeout, R"({"state":"in_world"})");
  return DebugProtocol::Reply{};
  }

static bool isItemInstance(GameScript& sc, size_t id) {
  auto sym = id == size_t(-1) ? nullptr : sc.findSymbol(id);
  if(sym == nullptr || sym->type() != zenkit::DaedalusDataType::INSTANCE || sym->address() == 0)
    return false;
  const zenkit::DaedalusSymbol* cls = sym;
  while(cls != nullptr && cls->parent() != uint32_t(-1))
    cls = sc.findSymbol(cls->parent());
  return cls != nullptr && cls != sym && cls->name() == "C_ITEM";
  }

auto DebugInterface::runMarvin(std::string_view command, std::string& error) -> std::string {
  marvinOutput.clear();
  auto& g = Gothic::inst();
  g.onPrint.bind(this, &DebugInterface::onMarvinPrint);
  const bool ok = marvin.exec(command);
  g.onPrint.ubind(this, &DebugInterface::onMarvinPrint);

  rapidjson::StringBuffer sb;
  Writer                  w(sb);
  w.StartArray();
  for(auto& i : marvinOutput)
    str(w, i);
  w.EndArray();
  if(!ok)
    error = "marvin: command failed or not recognised: \"" + DebugProtocol::validUtf8(command) + "\"" +
            (marvinOutput.empty() ? std::string() : ", output: " + std::string(sb.GetString()));
  return sb.GetString();
  }

auto DebugInterface::action(const DebugProtocol::Command& c) -> DebugProtocol::Reply {
  DebugProtocol::Action act;
  std::string           error;
  if(!DebugProtocol::parseAction(c, act, error))
    return fail(error);

  auto&       g     = Gothic::inst();
  const bool  idle  = g.checkLoading() == Gothic::LoadState::Idle;
  World*      world = idle ? g.world() : nullptr;
  Npc*        pl    = world != nullptr ? g.player() : nullptr;
  const auto  what  = act.id + ": ";
  const auto& id    = act.id;

  rapidjson::StringBuffer sb;
  Writer                  w(sb);

  if(id == "new_game" || id == "load_save") {
    if(!idle)
      return fail(what + "the game is already loading or saving");
    if(ui.dialogs.isActive())
      return fail(what + "a dialog is running");
    std::string file;
    if(id == "load_save") {
      file = DebugProtocol::saveFile(act.slot);
      if(!std::filesystem::exists(file))
        return fail(what + "save " + file + MissingSaveHint);
      }
    closeOverlays();
    if(id == "load_save")
      g.load(file);
    else
      g.onStartGame(g.defaultWorld());
    ui.menu.closeAll();
    // a new game skips the intro video like navigate in_world {newGame: true} does, unless asked to play it
    if(id == "new_game")
      skipUntil = act.intro ? 0 : Application::tickCount() + SkipIntroMs;
    w.StartObject();
    key(w, id == "load_save" ? "save" : "world");
    str(w, id == "load_save" ? file : std::string(g.defaultWorld()));
    if(id == "new_game") {
      key(w, "intro");
      w.Bool(act.intro);
      }
    w.EndObject();
    startPending(c, Wait::Loaded, true, CommandTimeout, sb.GetString());
    return DebugProtocol::Reply{};
    }

  if(id == "marvin") {
    auto output = runMarvin(act.text, error);
    if(!error.empty())
      return fail(error);
    w.StartObject();
    key(w, "command");
    str(w, act.text);
    key(w, "output");
    w.RawValue(output.data(), output.size(), rapidjson::kArrayType);
    w.EndObject();
    return success(sb.GetString());
    }

  if(id == "trigger_hint") {
    // the path a dialog line or a log entry takes (HintRuntime::trigger); DialogMenu shows banner and map
    auto game = g.gameSession();
    if(world == nullptr || game == nullptr)
      return fail(what + "no game is running");
    const auto& st = HintRuntime::tableStatus();
    if(!st.loaded)
      return fail(what + "hints are off: " + st.reason + " (" + DebugProtocol::validUtf8(st.path) + ")");
    const auto* h = HintRuntime::table()->find(act.text);
    if(h == nullptr)
      return fail(what + "\"" + DebugProtocol::validUtf8(act.text) + "\" is not in the hint table");
    const auto src = act.log ? HintRuntime::Source::Log : HintRuntime::Source::Dialog;
    if(h->source != src) {
      const std::string kind = h->source == HintRuntime::Source::Log ? "log" : "dialog";
      return fail(what + "\"" + DebugProtocol::validUtf8(act.text) + "\" is a " + kind + " hint");
      }
    const bool known  = game->mapHints().contains(act.text);
    const bool queued = !known && game->hintRuntime().trigger(*game, act.text, src);
    w.StartObject();
    key(w, "id");
    str(w, act.text);
    key(w, "unlocked");
    w.Bool(!known && game->mapHints().contains(act.text));
    key(w, "alreadyUnlocked");
    w.Bool(known);
    key(w, "banner");
    w.Bool(queued);
    w.EndObject();
    return success(sb.GetString());
    }

  if(id == "track_quest") {
    auto game = g.gameSession();
    if(world == nullptr || game == nullptr)
      return fail(what + "no game is running");
    // names go out as valid UTF-8, so they come back that way
    std::string name;
    auto        match = [&name, &act](const auto& list) {
      for(auto& i : list)
        if(!act.text.empty() && DebugProtocol::validUtf8(i.name) == act.text)
          name = i.name;
      };
    if(act.note)
      match(game->mapNotes());
    else
      match(game->mapQuests());
    if(name.empty() != act.text.empty() || !(act.note ? game->trackNote(name) : game->trackQuest(name))) {
      const char* reason = act.note ? "\" is not a listed note topic, see data.mapNotes.notes"
                                    : "\" is not a running quest, see data.mapQuests.quests";
      return fail(what + "\"" + act.text + reason);
      }
    const auto& tracked = act.note ? game->trackedNote() : game->trackedQuest();
    w.StartObject();
    key(w, "tracked");
    if(tracked.empty())
      w.Null();
    else
      str(w, tracked);
    key(w, "markers");
    w.Uint64(game->mapHintMarkers().size());
    w.EndObject();
    return success(sb.GetString());
    }

  if(id == "set_time") {
    if(world == nullptr)
      return fail(what + "no world is loaded");
    if(act.day >= 0)
      g.gameSession()->setTime(gtime(int64_t(act.day), act.hour, act.minute));
    else
      world->setDayTime(act.hour, act.minute);
    const auto t = world->time();
    w.StartObject();
    key(w, "day");
    w.Int64(t.day());
    key(w, "hour");
    w.Int64(t.hour());
    key(w, "minute");
    w.Int64(t.minute());
    w.EndObject();
    return success(sb.GetString());
    }

  if(id == "close_inventory") {
    if(!ui.inventory.isActive())
      return fail(what + "the inventory is not open");
    ui.inventory.close();
    return success("{}");
    }

  // a cutscene video (also one started by a dialog) is skipped with Esc, like the player does
  if(id == "dialog_skip" && ui.video.isActive()) {
    pressEscape(ui.video);
    return success(R"({"skipped":"video"})");
    }

  if(id == "add_map_pin" || id == "remove_map_pin") {
    auto game = g.gameSession();
    if(world == nullptr || game == nullptr)
      return fail(what + "no game is running");
    auto&        pins = game->mapPins();
    const auto   name = world->name();
    MapPins::Pin pin;
    size_t       index = 0;
    if(id == "add_map_pin") {
      pin.x     = act.x;
      pin.z     = act.z;
      pin.type  = MapPins::Type(act.type);
      pin.label = act.label;
      if(pins.isFull(name))
        return fail(what + "the map of " + std::string(name) + " already has " + std::to_string(MapPins::MaxPerWorld) +
                    " pins (the limit); remove one first");
      const int i = pins.add(name, pin);
      if(i < 0)
        return fail(what + "the pin was refused");
      index = size_t(i);
      pin   = pins.pins(name)[index];
      }
    else if(act.all) {
      const size_t n = pins.count(name);
      for(size_t i = n; i > 0; --i)
        pins.remove(name, i - 1);
      w.StartObject();
      key(w, "count");
      w.Uint64(pins.count(name));
      key(w, "removed");
      w.Uint64(n);
      w.EndObject();
      return success(sb.GetString());
      }
    else {
      index = size_t(act.index);
      if(index >= pins.count(name))
        return fail(what + "index " + std::to_string(act.index) + " out of range, " + std::to_string(pins.count(name)) +
                    " pins in " + std::string(name));
      pin = pins.pins(name)[index];
      pins.remove(name, index);
      }
    w.StartObject();
    key(w, "count");
    w.Uint64(pins.count(name));
    key(w, "pin");
    mapPin(w, index, pin);
    w.EndObject();
    return success(sb.GetString());
    }

  if(id == "map_waypoint") {
    auto game = g.gameSession();
    if(world == nullptr || game == nullptr)
      return fail(what + "no game is running");
    auto& wp = game->mapWaypoint();
    if(act.text == "set") {
      float x = act.x, z = act.z;
      if(!act.hasPos) {
        auto pl = world->player();
        if(pl == nullptr)
          return fail(what + "there is no hero to take the position from; give x and z");
        x = pl->position().x;
        z = pl->position().z;
        }
      if(!wp.set(world->name(), x, z))
        return fail(what + "the waypoint was refused");
      }
    else {
      wp.clear();
      }
    // the playthrough file follows at the next world tick (GameSession::flushMapShared compares revisions)
    w.StartObject();
    key(w, "waypoint");
    mapWaypoint(w, game, world);
    w.EndObject();
    return success(sb.GetString());
    }

  if(id == "map_click") {
    if(!ui.document.hasPins())
      return fail(what + "no map with pins is open; use open_map or open_document with a map of the current world");
    const auto button = act.button == 0   ? Tempest::Event::ButtonNone
                        : act.button == 2 ? Tempest::Event::ButtonRight
                                          : Tempest::Event::ButtonLeft;
    float      u = act.u, v = act.v;
    if(!act.text.empty()) {
      // a cell of the topmost popup: the confirmation, then the context menu, then the icon picker
      const auto cur   = ui.document.pinUiState();
      const std::vector<std::pair<std::string, Tempest::PointF>>* lists[] = {&cur.confirmCells, &cur.menuCells, &cur.cells};
      bool       found = false;
      for(auto* l : lists) {
        if(found || (l == &cur.menuCells && cur.confirm) || (l == &cur.cells && (cur.confirm || cur.menu)))
          continue;
        for(auto& [cid, uv] : *l)
          if(cid == act.text) {
            u     = uv.x;
            v     = uv.y;
            found = true;
            }
        }
      if(!found)
        return fail(what + "no cell \"" + act.text +
                         "\" is open; right click on the map first (see the cells of the last result)");
      }
    ui.document.pointerAt(u, v, button);
    const auto st   = ui.document.pinUiState();
    auto       game = g.gameSession();
    w.StartObject();
    key(w, "count");
    w.Uint64(game != nullptr && world != nullptr ? game->mapPins().count(world->name()) : 0);
    key(w, "open");
    w.Bool(ui.document.isActive());
    key(w, "hover");
    w.Int(st.hover);
    key(w, "selected");
    w.Int(st.selected);
    key(w, "picker");
    w.Bool(st.picker);
    key(w, "editing");
    w.Bool(st.editing);
    key(w, "zone");
    if(const auto zone = ui.document.hoveredZoneId(); !zone.empty())
      str(w, zone);
    else
      w.Null();
    key(w, "cells");
    cellList(w, st.cells);
    key(w, "menu");
    w.StartObject();
    key(w, "open");
    w.Bool(st.menu);
    key(w, "kind");
    if(st.menu)
      str(w, st.menuKind);
    else
      w.Null();
    key(w, "cells");
    cellList(w, st.menuCells);
    w.EndObject();
    key(w, "confirm");
    w.StartObject();
    key(w, "open");
    w.Bool(st.confirm);
    key(w, "cells");
    cellList(w, st.confirmCells);
    w.EndObject();
    key(w, "zoom");
    if(ui.document.isMap())
      mapZoomState(w, ui.document);
    else
      w.Null();
    w.EndObject();
    return success(sb.GetString());
    }

  if(id == "map_focus") {
    const auto target = !act.text.empty() ? DocumentMenu::FocusTarget::ofZone(act.text)
                                          : DocumentMenu::FocusTarget::ofRect(act.x, act.z, act.w, act.h);
    if(!ui.document.isMap())
      return fail(what + "no map is open; use open_map or open_document with a map item");
    if(!ui.document.focusOn(target, act.highlight))
      return fail(what + "the zone is unknown in this world or the area lies outside the map page");
    mapZoomState(w, ui.document);
    return success(sb.GetString());
    }

  if(id == "map_back") {
    if(!ui.document.isMap())
      return fail(what + "no map is open; use open_map or open_document with a map item");
    pressKey(ui.document, act.text == "home" ? Tempest::Event::K_Home : Tempest::Event::K_ESCAPE);
    w.StartObject();
    key(w, "open");
    w.Bool(ui.document.isActive());
    key(w, "zoom");
    if(ui.document.isMap())
      mapZoomState(w, ui.document);
    else
      w.Null();
    w.EndObject();
    return success(sb.GetString());
    }

  if(id == "map_opened_item") {
    auto game = g.gameSession();
    if(world == nullptr || game == nullptr)
      return fail(what + "no game is running");
    if(act.text == "add")
      game->mapOpenedItems().add(act.label);
    else
      game->mapOpenedItems().clear();
    w.StartObject();
    key(w, "items");
    w.StartArray();
    for(auto& i : game->mapOpenedItems().items())
      str(w, i);
    w.EndArray();
    w.EndObject();
    return success(sb.GetString());
    }

  if(id == "map_zoom") {
    if(!ui.document.setMapZoom(act.level, act.u, act.v))
      return fail(what + "no map is open; use open_map or open_document with a map item");
    const auto& view = ui.document.zoomState();
    w.StartObject();
    key(w, "zoom");
    w.Double(double(view.zoom));
    key(w, "centerU");
    w.Double(double(view.cu));
    key(w, "centerV");
    w.Double(double(view.cv));
    w.EndObject();
    return success(sb.GetString());
    }

  // everything below needs the hero
  if(pl == nullptr)
    return fail(what + "no game is running");

  if(id == "dialog_skip" || id == "dialog_choose") {
    if(!ui.dialogs.isActive())
      return fail(what + "no dialog is running");
    if(id == "dialog_skip") {
      if(ui.dialogs.isChoiceMenuShown())
        return fail(what + "the choices are shown; use dialog_choose");
      pressKey(ui.dialogs, Tempest::Event::K_ESCAPE);
      return success("{}");
      }
    const size_t n = ui.dialogs.choiceCount();
    if(!ui.dialogs.isChoiceMenuShown())
      return fail(what + "no choices are shown yet; use dialog_skip or wait");
    if(size_t(act.index) >= n)
      return fail(what + "index " + std::to_string(act.index) + " out of range, " + std::to_string(n) + " choices");
    // the player's keys: move the selection down to the choice, then confirm
    const size_t steps = (size_t(act.index) + n - ui.dialogs.selectedChoice()) % n;
    for(size_t i = 0; i < steps; ++i)
      pressKey(ui.dialogs, Tempest::Event::K_Down);
    if(ui.dialogs.selectedChoice() != size_t(act.index))
      return fail(what + "could not select choice " + std::to_string(act.index));
    const std::string title(ui.dialogs.choiceTitle(size_t(act.index)));
    pressKey(ui.dialogs, Tempest::Event::K_Return);
    w.StartObject();
    key(w, "index");
    w.Int(act.index);
    key(w, "title");
    str(w, title);
    w.EndObject();
    return success(sb.GetString());
    }

  if(id == "teleport_waypoint") {
    auto wp = world->findPoint(act.text, false);
    if(wp == nullptr) {
      std::string upper = act.text;
      for(auto& ch : upper)
        ch = char(std::toupper(static_cast<unsigned char>(ch)));
      wp = world->findPoint(upper, false);
      }
    if(wp == nullptr)
      return fail(what + "waypoint \"" + DebugProtocol::validUtf8(act.text) + "\" not found in " +
                  std::string(world->name()));
    if(ui.dialogs.isActive())
      return fail(what + "a dialog is running");
    const std::string name = wp->name;
    runMarvin("goto waypoint " + name, error);
    if(!error.empty())
      return fail(what + "the hero is busy and cannot be moved");
    const auto pos = pl->position();
    w.StartObject();
    key(w, "waypoint");
    str(w, name);
    key(w, "position");
    w.StartObject();
    key(w, "x");
    w.Int(int(std::lround(pos.x)));
    key(w, "y");
    w.Int(int(std::lround(pos.y)));
    key(w, "z");
    w.Int(int(std::lround(pos.z)));
    w.EndObject();
    w.EndObject();
    return success(sb.GetString());
    }

  if(id == "give_item") {
    auto&        sc  = world->script();
    const size_t cls = sc.findSymbolIndex(act.text);
    if(!isItemInstance(sc, cls))
      return fail(what + "\"" + DebugProtocol::validUtf8(act.text) + "\" is not an item instance");
    pl->addItem(cls, size_t(act.count));
    w.StartObject();
    key(w, "item");
    str(w, symbolName(*world, cls));
    key(w, "count");
    w.Uint64(pl->itemCount(cls));
    w.EndObject();
    return success(sb.GetString());
    }

  if(id == "heal") {
    if(pl->isDead())
      return fail(what + "the hero is dead");
    const int hp   = pl->attribute(ATR_HITPOINTSMAX) - pl->attribute(ATR_HITPOINTS);
    const int mana = pl->attribute(ATR_MANAMAX) - pl->attribute(ATR_MANA);
    if(hp > 0)
      pl->changeAttribute(ATR_HITPOINTS, hp);
    if(mana > 0)
      pl->changeAttribute(ATR_MANA, mana);
    w.StartObject();
    key(w, "hp");
    w.Int(pl->attribute(ATR_HITPOINTS));
    key(w, "mana");
    w.Int(pl->attribute(ATR_MANA));
    w.EndObject();
    return success(sb.GetString());
    }

  if(id == "quick_save") {
    if(pl->isDead())
      return fail(what + "the hero is dead");
    if(ui.dialogs.isActive())
      return fail(what + "a dialog is running");
    if(world->currentCs() != nullptr)
      return fail(what + "a cutscene is running");
    if(g.isPause())
      return fail(what + "the game is paused");
    if(inStableDataDir())
      return fail(what + "refusing to save: the working directory is the stable install's data dir");
    g.quickSave();
    if(g.checkLoading() == Gothic::LoadState::Idle)
      return fail(what + "the game refused to save");
    startPending(c, Wait::Saved, true, CommandTimeout,
                 R"({"slot":"q","save":")" + DebugProtocol::saveFile(0) + R"("})");
    return DebugProtocol::Reply{};
    }

  if(id == "open_inventory") {
    if(ui.dialogs.isActive())
      return fail(what + "a dialog is running");
    if(ui.inventory.isActive())
      return fail(what + "the inventory is already open");
    ui.inventory.open(*pl);
    if(!ui.inventory.isActive())
      return fail(what + "the inventory did not open");
    return success("{}");
    }

  if(id == "open_map" || id == "open_document") {
    if(ui.dialogs.isActive())
      return fail(what + "a dialog is running");
    if(ui.document.isActive())
      return fail(what + "a document is already open");
    size_t item = size_t(-1);
    if(id == "open_map") {
      // as the map key: the hero's map item if the script picks one, else the map view without an item
      const int map = world->script().playerHotKeyScreenMap(*pl);
      if(map > 0 && pl->itemCount(size_t(map)) > 0)
        item = size_t(map);
      else if(!world->script().playerWorldMap(*pl))
        return fail(what + "there is no map of " + std::string(world->name()));
      }
    else {
      item          = world->script().findSymbolIndex(act.text);
      bool readable = false;
      for(auto it = pl->inventory().iterator(Inventory::T_Inventory); it.isValid(); ++it)
        if(it->clsId() == item)
          readable = (it->mainFlag() & ITM_CAT_DOCS) != 0;
      if(item == size_t(-1) || pl->itemCount(item) == 0)
        return fail(what + "the hero does not carry \"" + DebugProtocol::validUtf8(act.text) + "\"");
      if(!readable)
        return fail(what + "\"" + DebugProtocol::validUtf8(act.text) + "\" is not a document");
      pl->useItem(item);
      }
    w.StartObject();
    key(w, "item");
    if(item == size_t(-1))
      w.Null();
    else
      str(w, symbolName(*world, item));
    w.EndObject();
    startPending(c, Wait::Document, false, DocumentTimeout, sb.GetString());
    return DebugProtocol::Reply{};
    }

  return fail("Unknown action \"" + id + "\"");
  }

auto DebugInterface::setData(const DebugProtocol::Command& c) -> DebugProtocol::Reply {
  DebugProtocol::DataPatch patch;
  std::string              error;
  if(!DebugProtocol::parseDataPatch(c.params, patch, error))
    return fail(error);

  auto&      g          = Gothic::inst();
  World*     world      = g.checkLoading() == Gothic::LoadState::Idle ? g.world() : nullptr;
  Npc*       pl         = world != nullptr ? g.player() : nullptr;
  const bool needPlayer = patch.hp >= 0 || patch.mana >= 0 || patch.gold >= 0;

  if(world == nullptr || g.gameSession() == nullptr)
    return fail("setData: no world is loaded");
  if(needPlayer && pl == nullptr)
    return fail("setData: no hero");
  if(needPlayer && pl->isDead())
    return fail("setData: the hero is dead");
  if(patch.hp == 0)
    return fail("setData: player.hp must be at least 1 (use the game to kill the hero)");
  if(patch.hp >= 0 && patch.hp > pl->attribute(ATR_HITPOINTSMAX))
    return fail("setData: player.hp must not exceed maxHp (" + std::to_string(pl->attribute(ATR_HITPOINTSMAX)) + ")");
  if(patch.mana >= 0 && patch.mana > pl->attribute(ATR_MANAMAX))
    return fail("setData: player.mana must not exceed maxMana (" + std::to_string(pl->attribute(ATR_MANAMAX)) + ")");
  auto goldSym = world->script().goldId();
  if(patch.gold >= 0 && goldSym == nullptr)
    return fail("setData: the scripts define no gold item");

  std::vector<std::string> applied;
  if(patch.hour >= 0 || patch.minute >= 0) {
    const auto t = world->time();
    g.gameSession()->setTime(gtime(t.day(), patch.hour >= 0 ? int64_t(patch.hour) : t.hour(),
                                   patch.minute >= 0 ? int64_t(patch.minute) : t.minute()));
    if(patch.hour >= 0)
      applied.emplace_back("time.hour");
    if(patch.minute >= 0)
      applied.emplace_back("time.minute");
    }
  if(patch.hp >= 0) {
    if(const int d = patch.hp - pl->attribute(ATR_HITPOINTS); d != 0)
      pl->changeAttribute(ATR_HITPOINTS, d);
    if(pl->attribute(ATR_HITPOINTS) != patch.hp)
      return fail("setData: the game refused to change player.hp (god mode or cutscene)");
    applied.emplace_back("player.hp");
    }
  if(patch.mana >= 0) {
    if(const int d = patch.mana - pl->attribute(ATR_MANA); d != 0)
      pl->changeAttribute(ATR_MANA, d);
    applied.emplace_back("player.mana");
    }
  if(patch.gold >= 0) {
    const size_t gold = goldSym->index();
    const size_t have = pl->itemCount(gold);
    if(size_t(patch.gold) > have)
      pl->addItem(gold, size_t(patch.gold) - have);
    else if(size_t(patch.gold) < have)
      pl->delItem(gold, uint32_t(have - size_t(patch.gold)));
    applied.emplace_back("player.gold");
    }

  rapidjson::StringBuffer sb;
  Writer                  w(sb);
  w.StartObject();
  key(w, "applied");
  w.StartArray();
  for(auto& i : applied)
    str(w, i);
  w.EndArray();
  w.EndObject();
  return success(sb.GetString());
  }

void DebugInterface::drivePending() {
  auto& g = Gothic::inst();
  for(auto& p : pending)
    if(p.wait == Wait::InWorld)
      skipUntil = Application::tickCount() + SkipIntroMs;
  if(skipUntil == 0 || g.checkLoading() != Gothic::LoadState::Idle || !g.isInGame())
    return;
  if(Application::tickCount() > skipUntil || last.state == "in_world" || ui.dialogs.isActive()) {
    skipUntil = 0;
    return;
    }
  // navigating into the world skips what a player would skip with Esc: the intro video and chapter screens
  if(ui.video.isActive())
    pressEscape(ui.video);
  else if(ui.chapter.isActive())
    pressEscape(ui.chapter);
  }

void DebugInterface::finishPending(std::string_view state, Replies& out) {
  auto&      g    = Gothic::inst();
  const auto ls   = g.checkLoading();
  const bool idle = ls == Gothic::LoadState::Idle;
  const auto now  = Application::tickCount();
  // new_game without the intro answers once the intro video is skipped
  const bool skipping = skipUntil != 0 && ui.video.isActive();

  for(size_t i = 0; i < pending.size();) {
    auto& p = pending[i];
    if(p.wait == Wait::Shot) {
      ++i;
      continue;
      }
    p.failed |= ls == Gothic::LoadState::FailedLoad || ls == Gothic::LoadState::FailedSave;

    DebugProtocol::Reply r;
    bool                 done = false;
    switch(p.wait) {
      case Wait::InWorld:
      case Wait::Loaded:
        if(idle && (p.failed || !g.isInGame())) {
          r    = fail(p.cmd.kind + ": loading failed");
          done = true;
          }
        else if(p.wait == Wait::Loaded ? idle && !skipping : state == "in_world") {
          r    = success(p.result);
          done = true;
          }
        break;
      case Wait::Saved:
        if(idle) {
          r    = p.failed ? fail("quick_save: unable to write the save game") : success(p.result);
          done = true;
          }
        break;
      case Wait::MainMenu:
        done = state == "main_menu";
        r    = success(p.result);
        break;
      case Wait::Document:
        done = state == "document";
        r    = success(p.result);
        break;
      case Wait::Shot:
        break;
      }
    if(!done && now >= p.deadline) {
      const std::string what = p.cmd.kind == "action" ? p.cmd.target : p.cmd.kind + " " + p.cmd.target;
      if(!idle)
        r = fail(what + ": timeout, still loading; use a wait with untilState to wait for the end");
      else if(p.wait == Wait::Document)
        r = fail(what + ": the document did not open; the hero may still be busy with the last item, retry soon");
      else
        r = fail(what + ": timeout, the game is in \"" + std::string(state) + "\"");
      done = true;
      }
    if(done) {
      lastChangeAt = now;
      out.emplace_back(p.cmd, std::move(r));
      pending.erase(pending.begin() + ptrdiff_t(i));
      }
    else {
      ++i;
      }
    }
  }

void DebugInterface::sendShot(const Pending& p) {
  auto pm = std::make_shared<Pixmap>(ui.window.debugCapture());
  if(pm->isEmpty()) {
    connection->send(
      DebugProtocol::result(p.cmd, fail("screenshot: nothing has been rendered yet"), last, disabledActions));
    return;
    }
  // scaling and encoding run on the network thread
  connection->send([pm, cmd = p.cmd, snap = last, disabled = disabledActions]() -> std::string {
    try {
      Pixmap src = pm->format() == TextureFormat::RGBA8 ? std::move(*pm) : Pixmap(*pm, TextureFormat::RGBA8);
      std::vector<uint8_t> rgb;
      uint32_t             w = 0, h = 0;
      DebugProtocol::scaleRgb(reinterpret_cast<const uint8_t*>(src.data()), src.w(), src.h(), cmd.maxWidth, rgb, w,
                              h);
      Pixmap out(w, h, TextureFormat::RGB8);
      std::memcpy(out.data(), rgb.data(), rgb.size());

      const bool           jpeg = cmd.format == "jpeg";
      std::vector<uint8_t> bytes;
      MemWriter            writer(bytes);
      out.save(writer, jpeg ? "jpg" : "png");
      if(bytes.empty())
        throw std::runtime_error("encoder produced no data");
      const auto image = DebugProtocol::image(jpeg ? "image/jpeg" : "image/png",
                                              WsCodec::base64(bytes.data(), bytes.size()), w, h);
      return DebugProtocol::result(cmd, success(image), snap, disabled);
      }
    catch(const std::exception& e) {
      return DebugProtocol::result(cmd, fail(std::string("screenshot: encoding failed: ") + e.what()), snap, disabled);
      }
    });
  }

void DebugInterface::deriveState(DebugProtocol::Snapshot& s) {
  auto&                   g  = Gothic::inst();
  const auto              ls = g.checkLoading();
  rapidjson::StringBuffer sb;
  Writer                  w(sb);

  if(ls != Gothic::LoadState::Idle) {
    s.state = "loading";
    w.StartObject();
    key(w, "op");
    str(w, (ls == Gothic::LoadState::Saving || ls == Gothic::LoadState::FailedSave) ? "save" : "load");
    if(!loadingWorld.empty()) {
      key(w, "world");
      str(w, loadingWorld);
      }
    if(!loadingSave.empty()) {
      key(w, "save");
      str(w, loadingSave);
      }
    w.EndObject();
    s.params = sb.GetString();
    return;
    }
  loadingWorld.clear();
  loadingSave.clear();

  if(ui.video.isActive()) {
    s.state = "video";
    }
  else if(ui.chapter.isActive()) {
    s.state = "chapter";
    }
  else if(ui.console.isActive()) {
    s.state = "console";
    }
  else if(ui.menu.isActive()) {
    const char* menu = "main";
    if(ui.menu.widgetsCount() > 0) {
      if(auto gm = dynamic_cast<const GameMenu*>(&ui.menu.widget(0))) {
        if(gm->keyClose() == KeyCodec::Status)
          menu = "status";
        else if(gm->keyClose() == KeyCodec::Log)
          menu = "log";
        }
      }
    s.state = "main_menu";
    w.StartObject();
    key(w, "menu");
    str(w, menu);
    key(w, "inGame");
    w.Bool(g.isInGame());
    w.EndObject();
    s.params = sb.GetString();
    }
  else if(ui.document.isActive()) {
    s.state = "document";
    w.StartObject();
    key(w, "kind");
    str(w, documentIsMap ? "map" : "document");
    if(documentIsMap) {
      key(w, "fog");
      w.Bool(documentFog);
      }
    if(ui.dialogs.hintPhase() == DialogMenu::HintPhase::Map) {
      // the map a new dialog hint opened (L15-H2); the world is paused until it closes
      auto game = g.gameSession();
      auto p    = game != nullptr ? game->hintRuntime().pending() : nullptr;
      key(w, "hint");
      str(w, p != nullptr ? p->id : std::string());
      }
    w.EndObject();
    s.params = sb.GetString();
    }
  else if(ui.inventory.isActive()) {
    const char* mode   = "player";
    const char* source = nullptr;
    switch(ui.inventory.isOpen()) {
      case InventoryMenu::State::Closed:
      case InventoryMenu::State::Equip:
        break;
      case InventoryMenu::State::Trade:
        mode = "trade";
        break;
      case InventoryMenu::State::Chest:
        mode   = "loot";
        source = "chest";
        break;
      case InventoryMenu::State::Ransack:
        mode   = "loot";
        source = "body";
        break;
      case InventoryMenu::State::LockPicking:
        mode = "lockpick";
        break;
      }
    s.state = "inventory";
    w.StartObject();
    key(w, "mode");
    str(w, mode);
    if(source != nullptr) {
      key(w, "source");
      str(w, source);
      }
    w.EndObject();
    s.params = sb.GetString();
    }
  else if(ui.dialogs.isActive()) {
    s.state = "dialog";
    }
  else if(g.isInGame()) {
    s.state = g.isPause() ? "paused" : "in_world";
    }
  else {
    s.state = "boot";
    }
  }

auto DebugInterface::nearestWaypoint(const World& world, const Vec3& pos) -> const std::string& {
  if(nearestWorld == &world && (pos - nearestPos).quadLength() < 100.f * 100.f)
    return nearestName;
  auto wp      = world.findWayPoint(pos);
  nearestWorld = &world;
  nearestPos   = pos;
  nearestName  = wp == nullptr ? std::string() : wp->name;
  return nearestName;
  }

auto DebugInterface::buildData() -> std::string {
  auto&                   g = Gothic::inst();
  rapidjson::StringBuffer sb;
  Writer                  w(sb);

  // while loading the session is detached from Gothic and owned by the loader thread
  World* world  = g.checkLoading() == Gothic::LoadState::Idle ? g.world() : nullptr;
  Npc*   player = world != nullptr ? g.player() : nullptr;

  w.StartObject();
  key(w, "build");
  w.StartObject();
  key(w, "version");
  str(w, product.version);
  key(w, "git");
  str(w, product.build);
  key(w, "platform");
  str(w, product.platform);
  key(w, "headless");
  w.Bool(CommandLine::inst().isHeadlessTick());
  w.EndObject();

  key(w, "world");
  if(world != nullptr)
    str(w, world->name());
  else
    w.Null();

  key(w, "chapter");
  auto chapter = world != nullptr ? world->script().findSymbol("KAPITEL") : nullptr;
  if(chapter != nullptr && chapter->type() == zenkit::DaedalusDataType::INT)
    w.Int(chapter->get_int());
  else
    w.Null();

  key(w, "time");
  if(world != nullptr) {
    const auto t = world->time();
    w.StartObject();
    key(w, "day");
    w.Int64(t.day());
    key(w, "hour");
    w.Int64(t.hour());
    key(w, "minute");
    w.Int64(t.minute());
    w.EndObject();
    }
  else {
    w.Null();
    }

  key(w, "player");
  if(player != nullptr) {
    const auto pos = player->position();
    const auto wp  = player->currentWayPoint();
    w.StartObject();
    key(w, "hp");
    w.Int(player->attribute(ATR_HITPOINTS));
    key(w, "maxHp");
    w.Int(player->attribute(ATR_HITPOINTSMAX));
    key(w, "mana");
    w.Int(player->attribute(ATR_MANA));
    key(w, "maxMana");
    w.Int(player->attribute(ATR_MANAMAX));
    key(w, "level");
    w.Int(player->level());
    key(w, "xp");
    w.Int(player->experience());
    key(w, "learningPoints");
    w.Int(player->learningPoints());
    key(w, "gold");
    w.Uint64(player->inventory().goldCount());
    key(w, "guild");
    w.Uint(player->guild());
    key(w, "position");
    w.StartObject();
    key(w, "x");
    w.Int(int(std::lround(pos.x)));
    key(w, "y");
    w.Int(int(std::lround(pos.y)));
    key(w, "z");
    w.Int(int(std::lround(pos.z)));
    w.EndObject();
    key(w, "waypoint");
    if(wp != nullptr)
      str(w, wp->name);
    else
      w.Null();
    key(w, "nearestWaypoint");
    const auto& nearest = nearestWaypoint(*world, pos);
    if(!nearest.empty())
      str(w, nearest);
    else
      w.Null();
    w.EndObject();
    }
  else {
    w.Null();
    }

  key(w, "inventory");
  if(player != nullptr) {
    size_t count = 0;
    w.StartObject();
    key(w, "equipped");
    w.StartArray();
    for(auto it = player->inventory().iterator(Inventory::T_Inventory); it.isValid(); ++it) {
      ++count;
      if(it.isEquipped())
        str(w, symbolName(*world, it->clsId()));
      }
    w.EndArray();
    key(w, "top");
    w.StartArray();
    size_t n = 0;
    for(auto it = player->inventory().iterator(Inventory::T_Inventory); it.isValid() && n < TopItems; ++it, ++n) {
      w.StartObject();
      key(w, "id");
      str(w, symbolName(*world, it->clsId()));
      key(w, "name");
      str(w, it->displayName());
      key(w, "count");
      w.Uint64(it.count());
      w.EndObject();
      }
    w.EndArray();
    key(w, "count");
    w.Uint64(count);
    w.EndObject();
    }
  else {
    w.Null();
    }

  key(w, "fog");
  if(world != nullptr && g.gameSession() != nullptr) {
    w.StartObject();
    key(w, "cells");
    w.Uint64(g.gameSession()->mapFog().count(world->name()));
    key(w, "wholeMap");
    w.Bool(player != nullptr && world->script().ownsWholeMap(*player, nullptr));
    w.EndObject();
    }
  else {
    w.Null();
    }

  key(w, "mapPins");
  if(world != nullptr && g.gameSession() != nullptr) {
    auto& list = g.gameSession()->mapPins().pins(world->name());
    w.StartObject();
    key(w, "count");
    w.Uint64(list.size());
    key(w, "pins");
    w.StartArray();
    for(size_t i = 0; i < list.size(); ++i)
      mapPin(w, i, list[i]);
    w.EndArray();
    w.EndObject();
    }
  else {
    w.Null();
    }

  key(w, "mapWaypoint");
  mapWaypoint(w, g.gameSession(), world);

  key(w, "mapZoom");
  if(ui.document.isMap())
    mapZoomState(w, ui.document);
  else
    w.Null();

  key(w, "mapZones");
  if(world != nullptr && g.gameSession() != nullptr) {
    auto&      list  = g.gameSession()->mapZones().discovered(world->name());
    const auto wkey  = MapZones::key(world->name());
    size_t     total = 0;
    for(auto& z : MapZones::all())
      if(z.world == wkey)
        ++total;
    w.StartObject();
    key(w, "count");
    w.Uint64(list.size());
    key(w, "total");
    w.Uint64(total);
    key(w, "discovered");
    w.StartArray();
    for(auto& id : list)
      str(w, id);
    w.EndArray();
    w.EndObject();
    }
  else {
    w.Null();
    }

  key(w, "mapNpcs");
  if(world != nullptr && g.gameSession() != nullptr) {
    const auto markers = g.gameSession()->mapNpcMarkers();
    size_t     shown = 0, quest = 0;
    for(auto& m : markers) {
      shown += m.shown ? 1 : 0;
      quest += m.quest ? 1 : 0;
      }
    const auto unveiled      = g.gameSession()->mapUnveiledNpcs(markers);
    size_t     unveiledQuest = 0;
    for(auto& m : unveiled)
      unveiledQuest += m.quest ? 1 : 0;
    w.StartObject();
    key(w, "count");
    w.Uint64(markers.size());
    key(w, "shown");
    w.Uint64(shown);
    key(w, "quest");
    w.Uint64(quest);
    key(w, "tagged");
    w.Uint64(shown);
    key(w, "unveiled");
    w.Uint64(unveiled.size());
    key(w, "unveiledQuest");
    w.Uint64(unveiledQuest);
    key(w, "unveiledNpcs");
    w.StartArray();
    for(auto& m : unveiled) {
      const auto pos = m.npc->position();
      w.StartObject();
      key(w, "instance");
      if(auto sym = world->script().findSymbol(m.npc->instanceSymbol()))
        str(w, sym->name());
      else
        w.Null();
      key(w, "name");
      str(w, m.npc->displayName());
      key(w, "x");
      w.Int(int(std::lround(pos.x)));
      key(w, "z");
      w.Int(int(std::lround(pos.z)));
      key(w, "quest");
      w.Bool(m.quest);
      key(w, "questTopic");
      if(m.quest)
        str(w, m.questTopic);
      else
        w.Null();
      key(w, "unveiled");
      w.Bool(true);
      w.EndObject();
      }
    w.EndArray();
    key(w, "tags");
    w.StartArray();
    for(auto& m : markers) {
      w.StartObject();
      key(w, "instance");
      str(w, m.tag->instance);
      key(w, "kind");
      str(w, MapNpcs::kindId(m.tag->kind));
      key(w, "world");
      str(w, MapNpcs::key(world->name()));
      key(w, "name");
      if(m.npc != nullptr)
        str(w, m.npc->displayName());
      else
        w.Null();
      key(w, "x");
      if(m.npc != nullptr)
        w.Int(int(std::lround(m.npc->position().x)));
      else
        w.Null();
      key(w, "z");
      if(m.npc != nullptr)
        w.Int(int(std::lround(m.npc->position().z)));
      else
        w.Null();
      key(w, "shown");
      w.Bool(m.shown);
      key(w, "quest");
      w.Bool(m.quest);
      key(w, "questTopic");
      if(m.quest)
        str(w, m.questTopic);
      else
        w.Null();
      w.EndObject();
      }
    w.EndArray();
    w.EndObject();
    }
  else {
    w.Null();
    }

  key(w, "mapChests");
  if(world != nullptr && g.gameSession() != nullptr) {
    const auto list  = Interactive::mapChests(*world);
    size_t     shown = 0;
    for(auto& c : list)
      if(c.live && MapChests::isVisible(c.locked, c.items))
        ++shown;
    w.StartObject();
    key(w, "count");
    w.Uint64(shown);
    key(w, "total");
    w.Uint64(list.size());
    key(w, "chests");
    w.StartArray();
    for(auto& c : list) {
      w.StartObject();
      key(w, "id");
      str(w, c.id);
      key(w, "x");
      w.Int(int(std::lround(c.x)));
      key(w, "z");
      w.Int(int(std::lround(c.z)));
      key(w, "locked");
      if(c.live)
        w.Bool(c.locked);
      else
        w.Null();
      key(w, "items");
      if(c.live)
        w.Uint64(c.items);
      else
        w.Null();
      w.EndObject();
      }
    w.EndArray();
    w.EndObject();
    }
  else {
    w.Null();
    }

  key(w, "mapStorage");
  if(g.gameSession() != nullptr) {
    auto& gs = *g.gameSession();
    auto& st = gs.mapStorageStatus();
    w.StartObject();
    key(w, "sidecar");
    str(w, st.sidecar);
    key(w, "playthrough");
    str(w, st.playthrough);
    key(w, "revision");
    w.Uint64(st.revision);
    key(w, "pinSource");
    str(w, st.pinSource);
    key(w, "seedSlot");
    if(st.seedSlot.empty())
      w.Null();
    else
      str(w, st.seedSlot);
    key(w, "pinsTotal");
    w.Uint64(gs.mapPins().total());
    key(w, "mapDataSaved");
    w.Bool(st.mapDataSaved);
    key(w, "lastError");
    if(st.lastError.empty())
      w.Null();
    else
      str(w, st.lastError);
    key(w, "waypoint");
    if(auto& wp = gs.mapWaypoint().get()) {
      w.StartObject();
      key(w, "world");
      str(w, wp->world);
      key(w, "x");
      w.Int(int(std::lround(wp->x)));
      key(w, "z");
      w.Int(int(std::lround(wp->z)));
      key(w, "label");
      str(w, wp->label);
      w.EndObject();
      }
    else {
      w.Null();
      }
    key(w, "openedMapItems");
    w.StartArray();
    for(auto& i : gs.mapOpenedItems().items())
      str(w, i);
    w.EndArray();
    key(w, "hints");
    w.Uint64(gs.mapHints().count());
    w.EndObject();
    }
  else {
    w.Null();
    }

  // quest list of the map (L25-T1)
  key(w, "mapQuests");
  if(world != nullptr && g.gameSession() != nullptr) {
    auto& gs = *g.gameSession();
    w.StartObject();
    key(w, "tracked");
    if(gs.trackedQuest().empty())
      w.Null();
    else
      str(w, gs.trackedQuest());
    key(w, "shown");
    w.Bool(ui.document.hasQuestList());
    key(w, "open");
    w.Bool(ui.document.isQuestListOpen());
    key(w, "quests");
    w.StartArray();
    for(auto& q : gs.mapQuests()) {
      w.StartObject();
      key(w, "name");
      str(w, q.name);
      key(w, "hints");
      w.Uint64(q.hints);
      key(w, "hintsHere");
      w.Uint64(q.hintsHere);
      w.EndObject();
      }
    w.EndArray();
    w.EndObject();
    }
  else {
    w.Null();
    }

  // note topics below the quest list (L32-T1)
  key(w, "mapNotes");
  if(world != nullptr && g.gameSession() != nullptr) {
    auto& gs = *g.gameSession();
    w.StartObject();
    key(w, "tracked");
    if(gs.trackedNote().empty())
      w.Null();
    else
      str(w, gs.trackedNote());
    key(w, "open");
    w.Bool(ui.document.isNoteListOpen());
    key(w, "notes");
    w.StartArray();
    for(auto& n : gs.mapNotes()) {
      w.StartObject();
      key(w, "name");
      str(w, n.name);
      key(w, "entries");
      w.Uint64(n.entries);
      key(w, "entriesHere");
      w.Uint64(n.entriesHere);
      w.EndObject();
      }
    w.EndArray();
    w.EndObject();
    }
  else {
    w.Null();
    }

  // hint markers the map shows in the current world (L15-H3), also the ones without a position
  key(w, "mapHints");
  if(world != nullptr && g.gameSession() != nullptr) {
    auto& list = g.gameSession()->mapHintMarkers();
    w.StartObject();
    key(w, "count");
    w.Uint64(list.size());
    key(w, "hover");
    if(const auto hover = ui.document.isMap() ? ui.document.hoveredHint() : std::string(); !hover.empty())
      str(w, hover);
    else
      w.Null();
    key(w, "markers");
    w.StartArray();
    for(auto& m : list) {
      w.StartObject();
      key(w, "id");
      str(w, m.id);
      key(w, "kind");
      str(w, MapHintMarkers::kindId(m.kind));
      key(w, "target");
      str(w, m.target);
      key(w, "x");
      if(m.resolved)
        w.Int(int(std::lround(m.x)));
      else
        w.Null();
      key(w, "z");
      if(m.resolved)
        w.Int(int(std::lround(m.z)));
      else
        w.Null();
      key(w, "resolved");
      w.Bool(m.resolved);
      key(w, "pending");
      w.Bool(m.pending);
      key(w, "source");
      str(w, m.table ? "table" : "store");
      w.EndObject();
      }
    w.EndArray();
    key(w, "areas");
    w.StartArray();
    for(auto& a : g.gameSession()->mapHintAreas()) {
      w.StartObject();
      key(w, "zone");
      str(w, a.area.zone);
      key(w, "hints");
      w.StartArray();
      for(auto& id : a.area.hints)
        str(w, id);
      w.EndArray();
      key(w, "pending");
      w.Bool(a.area.pending);
      w.EndObject();
      }
    w.EndArray();
    w.EndObject();
    }
  else {
    w.Null();
    }

  // dialog hints (L15-H2): the table, what this save unlocked, what the banner or the map shows
  key(w, "hints");
  if(g.gameSession() != nullptr) {
    auto&       gs  = *g.gameSession();
    const auto& st  = HintRuntime::tableStatus();
    const auto& run = gs.hintRuntime();
    w.StartObject();
    key(w, "loaded");
    w.Bool(st.loaded);
    key(w, "reason");
    if(st.loaded)
      w.Null();
    else
      str(w, st.reason);
    key(w, "path");
    str(w, DebugProtocol::validUtf8(st.path));
    key(w, "rows");
    w.Uint64(st.rows);
    key(w, "rejected");
    w.Uint64(st.rejected);
    key(w, "linked");
    w.Uint64(st.linked);
    key(w, "notes");
    w.Uint64(st.notes);
    key(w, "autoJump");
    w.Bool(HintRuntime::autoJump());
    const auto& list = gs.mapHints().hints();
    key(w, "unlockedCount");
    w.Uint64(list.size());
    key(w, "unlocked"); // the last 64, in unlock order
    w.StartArray();
    for(size_t i = list.size() > 64 ? list.size() - 64 : 0; i < list.size(); ++i)
      str(w, list[i].id);
    w.EndArray();
    key(w, "phase");
    switch(ui.dialogs.hintPhase()) {
      case DialogMenu::HintPhase::None:
        str(w, "none");
        break;
      case DialogMenu::HintPhase::WaitLine:
        str(w, "wait_line");
        break;
      case DialogMenu::HintPhase::Banner:
        str(w, "banner");
        break;
      case DialogMenu::HintPhase::Map:
        str(w, "map");
        break;
      }
    key(w, "queued");
    w.Uint64(run.queued());
    key(w, "pending");
    if(auto p = run.pending()) {
      w.StartObject();
      key(w, "id");
      str(w, p->id);
      key(w, "source");
      str(w, p->source == HintRuntime::Source::Log ? "log" : "dialog");
      key(w, "world");
      str(w, p->world);
      key(w, "targets");
      w.StartArray();
      for(auto& t : p->targets)
        str(w, t);
      w.EndArray();
      key(w, "inWorld");
      w.Bool(p->inWorld);
      key(w, "mapOpened");
      w.Bool(p->mapOpened);
      w.EndObject();
      }
    else {
      w.Null();
      }
    w.EndObject();
    }
  else {
    w.Null();
    }

  key(w, "questsActive");
  auto quests = world != nullptr ? g.questLog() : nullptr;
  if(quests != nullptr) {
    int active = 0;
    for(size_t i = 0; i < quests->questCount(); ++i)
      if(quests->quest(i).status == QuestLog::Status::Running)
        ++active;
    w.Int(active);
    }
  else {
    w.Null();
    }

  key(w, "dialog");
  if(player != nullptr && ui.dialogs.isActive()) {
    const bool shown = ui.dialogs.isChoiceMenuShown();
    w.StartObject();
    key(w, "choices");
    w.StartArray();
    for(size_t i = 0; shown && i < ui.dialogs.choiceCount(); ++i)
      str(w, ui.dialogs.choiceTitle(i));
    w.EndArray();
    key(w, "selected");
    if(shown)
      w.Uint64(ui.dialogs.selectedChoice());
    else
      w.Null();
    w.EndObject();
    }
  else {
    w.Null();
    }

  key(w, "paused");
  w.Bool(g.isPause());
  key(w, "ui");
  w.StartObject();
  key(w, "cursor");
  w.Bool(ui.window.uiCursor());
  w.EndObject();
  key(w, "settings");
  w.StartObject();
  key(w, "mouseCursorToggle");
  w.Int(Gothic::settingsGetI("GAME", "mouseCursorToggle"));
  key(w, "mapHintAutoJump");
  w.Int(Gothic::settingsGetI("GAME", "mapHintAutoJump"));
  w.EndObject();
  w.EndObject();
  return sb.GetString();
  }
