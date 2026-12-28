#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// JSON messages of the Warfish debug-interface protocol v2 (product side). No sockets, no game code.
class DebugProtocol final {
  public:
    static constexpr std::string_view Interface = "2";

    struct Product {
      std::string id;
      std::string name;
      std::string version;
      std::string build;
      std::string platform;
      std::string engine;
      std::string instance; // optional; tells parallel copies of the product apart at the hub
      };

    // params and data are raw JSON values
    struct Snapshot {
      std::string state;
      std::string params = "null";
      std::string data   = "null";
      };

    struct Command {
      std::string id = "null"; // raw JSON value, echoed back as is
      std::string kind;
      std::string target;            // navigate: stateId, action: actionId
      std::string params   = "null"; // raw JSON: navigate/action params, setData patch
      uint32_t    maxWidth = 1280;   // screenshot
      std::string format   = "png";
      };

    struct Reply {
      bool        ok = false;
      std::string result = "null"; // raw JSON value
      std::string error;
      };

    static std::string hello(const Product& p, const std::vector<std::string>& capabilities, std::string_view manifest,
                             const Snapshot& s, const std::vector<std::string>& disabledActions);
    static std::string state(const Snapshot& s, const std::vector<std::string>& disabledActions);
    // {"t":"manifest"}: replaces the manifest sent in the hello (used to send the clip flows to hubs that know them).
    static std::string manifest(std::string_view manifest);
    static std::string result(const Command& c, const Reply& r, const Snapshot& s,
                              const std::vector<std::string>& disabledActions);

    // Validated arguments of a navigate command.
    struct Navigate {
      std::string state;
      std::string menu;         // main_menu: main / status / log, empty = main
      int         slot    = -1; // in_world: save slot to load (0 = quick save), -1 = none
      bool        newGame = false;
      };

    // Validated arguments of an action command. Fields used depend on the action, see parseAction().
    struct Action {
      std::string id;
      std::string text;       // marvin: command, teleport_waypoint: waypoint, give_item / open_document: item,
                              // map_click: cell id, map_waypoint: set / clear,
                              // map_focus: zone id, map_back: back / home, map_opened_item: add / clear (label = item)
                              // trigger_hint: hint id, track_quest: quest or note topic, empty = none
      int         count  = 1; // give_item
      int         hour   = 0; // set_time
      int         minute = 0;
      int         day    = -1; // set_time, -1 = keep (next occurrence of hour:minute)
      int         slot   = -1; // load_save (0 = quick save)
      int         index  = -1; // dialog_choose, remove_map_pin
      float       x      = 0; // add_map_pin: world x / z
      float       z      = 0;
      int         type   = 0; // add_map_pin: MapPins::Type
      std::string label;      // add_map_pin: valid UTF-8, at most MapPins::MaxLabel characters
      float       u      = 0; // map_click: fraction of the first page from the left / top; map_zoom: centre
      float       v      = 0;
      int         button = 1; // map_click: 0 none (move only), 1 left, 2 right
      float       level  = 1; // map_zoom: zoom level, 1 = whole map
      bool        intro  = false; // new_game: play the intro video instead of skipping it
      bool        hasPos = false; // map_waypoint set: x / z given (else the hero's position); text = set / clear
      float       w         = 0;     // map_focus: world rectangle extents (x, z, w, h)
      float       h         = 0;
      bool        highlight = true;  // map_focus: mark the area as selected
      bool        all    = false; // remove_map_pin: every pin of the current world instead of `index`
      bool        log    = false; // trigger_hint: the hint is a quest log entry (kind "log"), else a dialog line
      bool        note   = false; // track_quest: text is a note topic (parameter "note"), else a quest
      };

    // Writable subset of the data, -1 = not in the patch.
    struct DataPatch {
      int hour   = -1;
      int minute = -1;
      int hp     = -1;
      int mana   = -1;
      int gold   = -1;
      };

    static bool  parseCommand(std::string_view text, Command& out);
    // The hub's answer to the hello: {"t":"welcome","hub":{"version":"2.1.0",...}}. hubVersion is empty if missing.
    static bool  parseWelcome(std::string_view text, std::string& hubVersion);
    // Answers ping and unknown kinds; navigate, action, setData and screenshot are handled by the game.
    static Reply execute(const Command& c);

    static bool parseNavigate(const Command& c, Navigate& out, std::string& error);
    static bool parseAction(const Command& c, Action& out, std::string& error);
    static bool parseDataPatch(std::string_view patch, DataPatch& out, std::string& error);
    static bool parseScreenshot(const Command& c, std::string& error);
    // "q" / "quick" / 0 = quick save, 1-20 = slot; as JSON string or integer. -1 if invalid.
    static int  parseSlot(std::string_view json);
    static auto saveFile(int slot) -> std::string;
    // A document is a map when Doc_SetLevelCoords gave it a world rectangle. Gothic II scripts pass
    // top > bottom, so the height is negative: only a zero-sized side means "no coordinates".
    static bool isMapBounds(int32_t w, int32_t h);

    static auto  actionIds(std::string_view manifest) -> std::vector<std::string>;
    // action id -> states listed in its availableIn
    static auto actionStates(std::string_view manifest)
        -> std::vector<std::pair<std::string, std::vector<std::string>>>;

    // Area-averaged downscale of RGBA8 pixels to RGB8 at most maxWidth wide (never upscales).
    static void scaleRgb(const uint8_t* rgba, uint32_t w, uint32_t h, uint32_t maxWidth, std::vector<uint8_t>& out,
                         uint32_t& outW, uint32_t& outH);
    static auto image(std::string_view mime, std::string_view base64, uint32_t w, uint32_t h) -> std::string;
    // The hub drops connections that send invalid UTF-8; game texts may use a legacy code page.
    static std::string validUtf8(std::string_view s);
  };
