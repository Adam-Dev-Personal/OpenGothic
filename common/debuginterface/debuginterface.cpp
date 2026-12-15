#include "debuginterface.h"

#include <Tempest/Application>
#include <Tempest/Log>

#include <rapidjson/stringbuffer.h>
#include <rapidjson/writer.h>

#include <cmath>
#include <cstdlib>
#include <exception>

#include "game/gamescript.h"
#include "game/questlog.h"
#include "ui/chapterscreen.h"
#include "ui/consolewidget.h"
#include "ui/dialogmenu.h"
#include "ui/gamemenu.h"
#include "ui/inventorymenu.h"
#include "ui/menuroot.h"
#include "ui/videowidget.h"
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

#ifndef OPENGOTHIC_GIT_VERSION
#define OPENGOTHIC_GIT_VERSION "unknown"
#endif

using namespace Tempest;
using Writer = rapidjson::Writer<rapidjson::StringBuffer>;

static constexpr uint64_t DataIntervalMs = 100;
static constexpr size_t   TopItems       = 20;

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

DebugInterface::DebugInterface(const Ui& ui) : ui(ui) {
  if(!CommandLine::inst().isDebugInterfaceEnabled())
    return;

  product.id       = "opengothic";
  product.name     = "OpenGothic (fork)";
  product.version  = appBuild;
  product.build    = OPENGOTHIC_GIT_VERSION;
  product.platform = platformName();
  product.engine   = "opengothic";
  disabledActions  = DebugProtocol::actionIds(DebugManifest::json());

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
  documentIsMap = doc.wbounds.w > 0 && doc.wbounds.h > 0;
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

void DebugInterface::implTick() {
  std::vector<DebugConnection::Event> events;
  connection->poll(events);

  std::vector<DebugProtocol::Command> commands;
  for(auto& e : events) {
    switch(e.type) {
      case DebugConnection::EventType::Connected:
        Log::i("debug-interface: connected to debug-hub on port ", int(hubPort()));
        connected = true;
        needHello = true;
        commands.clear();
        break;
      case DebugConnection::EventType::Disconnected:
        Log::i("debug-interface: disconnected from debug-hub");
        connected = false;
        commands.clear();
        break;
      case DebugConnection::EventType::Text: {
        DebugProtocol::Command cmd;
        if(DebugProtocol::parseCommand(e.text, cmd))
          commands.push_back(std::move(cmd));
        break;
        }
      }
    }
  if(!connected)
    return;

  DebugProtocol::Snapshot s;
  deriveState(s);

  const uint64_t now          = Application::tickCount();
  const bool     stateChanged = s.state != last.state || s.params != last.params;
  if(needHello || stateChanged || now - lastDataAt >= DataIntervalMs || !commands.empty()) {
    s.data     = buildData();
    lastDataAt = now;
    if(needHello)
      connection->send(DebugProtocol::hello(product, {}, DebugManifest::json(), s, disabledActions));
    else if(stateChanged || s.data != last.data)
      connection->send(DebugProtocol::state(s, disabledActions));
    needHello = false;
    last      = s;
    }

  for(auto& c : commands)
    connection->send(DebugProtocol::result(c, DebugProtocol::execute(c), last, disabledActions));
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
  w.EndObject();
  w.EndObject();
  return sb.GetString();
  }
