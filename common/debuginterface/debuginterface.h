#pragma once

#include <Tempest/Vec>

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "ui/documentmenu.h"
#include "debugprotocol.h"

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

// Connects dev builds to the Warfish debug-hub and reports state and data. See docs/tech/debug-interface.md.
class DebugInterface final {
  public:
    struct Ui {
      const MainWindow&    window;
      const MenuRoot&      menu;
      const VideoWidget&   video;
      const InventoryMenu& inventory;
      const DialogMenu&    dialogs;
      const DocumentMenu&  document;
      const ChapterScreen& chapter;
      const ConsoleWidget& console;
      };

    explicit DebugInterface(const Ui& ui);
    ~DebugInterface();

    // Game thread, once per frame. Never blocks and never throws.
    void tick();

  private:
    void implTick();
    void deriveState(DebugProtocol::Snapshot& s);
    auto buildData() -> std::string;
    auto nearestWaypoint(const World& world, const Tempest::Vec3& pos) -> const std::string&;

    void onStartGame(std::string_view world);
    void onLoadGame(std::string_view save);
    void onSaveGame(std::string_view slot, std::string_view name);
    void onShowDocument(const DocumentMenu::Show& doc);

    const Ui                         ui;
    std::unique_ptr<DebugConnection> connection;
    DebugProtocol::Product           product;
    std::vector<std::string>         disabledActions;

    bool                             connected   = false;
    bool                             needHello   = false;
    bool                             errorLogged = false;
    uint64_t                         lastDataAt  = 0;
    DebugProtocol::Snapshot          last;

    std::string                      loadingWorld, loadingSave;
    bool                             documentIsMap = false;

    std::string                      nearestName;
    Tempest::Vec3                    nearestPos;
    const World*                     nearestWorld = nullptr;
  };
