#pragma once

#include <Tempest/Vec>

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "ui/documentmenu.h"
#include "debugprotocol.h"
#include "marvin.h"

class MainWindow;
class MenuRoot;
class VideoWidget;
class InventoryMenu;
class DialogMenu;
class ChapterScreen;
class ConsoleWidget;
class DebugConnection;
class World;
class Npc;

// Connects dev builds to the Warfish debug-hub, reports state and data and runs the hub's commands.
// See docs/tech/debug-interface.md.
class DebugInterface final {
  public:
    struct Ui {
      MainWindow&    window;
      MenuRoot&      menu;
      VideoWidget&   video;
      InventoryMenu& inventory;
      DialogMenu&    dialogs;
      DocumentMenu&  document;
      ChapterScreen& chapter;
      ConsoleWidget& console;
      };

    explicit DebugInterface(const Ui& ui);
    ~DebugInterface();

    // Game thread, once per frame. Never blocks and never throws.
    void tick();

  private:
    // What a command that answers later waits for.
    enum class Wait : uint8_t {
      InWorld,  // navigate in_world: loading done, videos and chapter screens skipped, state in_world
      MainMenu, // navigate main_menu
      Loaded,   // new_game, load_save: loading done
      Saved,    // quick_save: saving done
      Document, // open_map, open_document: document view shown
      Shot,     // screenshot: a few frames rendered since the last command
      };

    struct Pending {
      DebugProtocol::Command cmd;
      Wait                   wait     = Wait::Shot;
      uint64_t               deadline = 0;
      uint64_t               frame    = 0;     // Shot: capture from this frame on
      bool                   busy     = false; // loading or saving was started
      bool                   failed   = false; // FailedLoad / FailedSave seen
      std::string            result   = "null";
      };

    using Reply   = std::pair<DebugProtocol::Command, DebugProtocol::Reply>;
    using Replies = std::vector<Reply>;

    void implTick();
    void deriveState(DebugProtocol::Snapshot& s);
    auto buildData() -> std::string;
    auto nearestWaypoint(const World& world, const Tempest::Vec3& pos) -> const std::string&;
    auto disabledFor(std::string_view state) const -> std::vector<std::string>;

    void handle(const DebugProtocol::Command& c, Replies& out);
    auto navigate(const DebugProtocol::Command& c) -> DebugProtocol::Reply;
    auto action(const DebugProtocol::Command& c) -> DebugProtocol::Reply;
    auto setData(const DebugProtocol::Command& c) -> DebugProtocol::Reply;
    auto runMarvin(std::string_view command, std::string& error) -> std::string;
    void startPending(const DebugProtocol::Command& c, Wait wait, bool busy, uint64_t timeoutMs, std::string result);
    void drivePending();
    void finishPending(std::string_view state, Replies& out);
    void sendShot(const Pending& p);
    bool isShotDue(const Pending& p) const;
    bool hasLongPending() const;
    void closeOverlays();

    void onMarvinPrint(std::string_view text);

    void onStartGame(std::string_view world);
    void onLoadGame(std::string_view save);
    void onSaveGame(std::string_view slot, std::string_view name);
    void onShowDocument(const DocumentMenu::Show& doc);

    const Ui                         ui;
    std::unique_ptr<DebugConnection> connection;
    DebugProtocol::Product           product;
    std::vector<std::string>         disabledActions;
    std::vector<std::pair<std::string, std::vector<std::string>>> actionStates;

    bool                             connected   = false;
    bool                             needHello   = false;
    bool                             needClips   = false; // the hub knows "clip" flow steps: send the full manifest
    bool                             errorLogged = false;
    uint64_t                         lastDataAt  = 0;
    DebugProtocol::Snapshot          last;

    std::string                      loadingWorld, loadingSave;
    bool                             documentIsMap = false;
    bool                             documentFog   = false;

    std::string                      nearestName;
    Tempest::Vec3                    nearestPos;
    const World*                     nearestWorld = nullptr;

    std::vector<Pending>             pending;
    uint64_t                         frame     = 0;
    uint64_t                         lastChangeAt = 0; // last command that may change the screen, or its completion
    uint64_t                         skipUntil = 0; // navigate in_world, new_game: skip intro / chapter screen until
    Marvin                           marvin;
    std::vector<std::string>         marvinOutput;
  };
