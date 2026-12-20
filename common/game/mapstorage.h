#pragma once

#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "mapsidecar.h"

// Files of the player's map data (L15-T2, D-024), next to the save games:
//   save_slot_<n>.ogmap       per-save sidecar, bound to its save by a fingerprint of the save's header entry:
//                             fog, zones, NPC tags, chests (copies of the .sav entries), opened map items, hints
//   playthrough_<id>.ogmap    data shared by all saves of a playthrough: own pins and the one waypoint
// The .sav keeps its game/map* entries (written as before), so older builds keep working.
// A load never writes a file. No Tempest or game code: unit-tested in tests/debuginterface.
namespace MapStorage {
  inline constexpr std::string_view LegacyId = "legacy";

  // section ids
  inline constexpr std::string_view SecBind     = "bind";
  inline constexpr std::string_view SecFog      = "fog";
  inline constexpr std::string_view SecZones    = "zones";
  inline constexpr std::string_view SecNpcs     = "npcs";
  inline constexpr std::string_view SecChests   = "chests";
  inline constexpr std::string_view SecMapItems = "mapitems";
  inline constexpr std::string_view SecHints    = "hints";
  inline constexpr std::string_view SecPt       = "pt";
  inline constexpr std::string_view SecPins     = "pins";
  inline constexpr std::string_view SecWaypoint = "waypoint";

  // the .sav entry each copied sidecar section mirrors
  const char* zipEntryOf(std::string_view section);

  // --- paths and files ---
  std::string dirOf(std::string_view savPath); // "" (working dir) or "dir/"
  std::string fileNameOf(std::string_view path);
  std::string sidecarPath(std::string_view savPath); // save_slot_3.sav -> save_slot_3.ogmap
  std::string playthroughPath(std::string_view dir, std::string_view id);
  bool        isValidPlaythroughId(std::string_view id); // [0-9a-z], 1..32 characters
  std::string newPlaythroughId();                        // 16 hex characters, random

  bool exists(const std::string& path);
  bool readFile(const std::string& path, std::string& out);
  // temp file in the same dir, then rename over path: path is either the old or the complete new file
  bool writeFileAtomic(const std::string& path, std::string_view data, std::string& error);
  bool renameFile(const std::string& from, const std::string& to, std::string& error);
  void removeFile(const std::string& path);

  // --- save games (read-only) ---
  struct SaveInfo {
    bool                     readable  = false; // zip and header entry read
    bool                     parsed    = false; // header fields parsed (versions after 38)
    uint64_t                 fingerprint = 0;   // FNV-1a-64 of the raw "header" entry
    uint16_t                 version   = 0;
    std::string              name, world;
    int32_t                  pcTime[9] = {};    // tm sec, min, hour, mday, mon, year, wday, yday, isdst
    uint64_t                 playTime  = 0;
    std::vector<std::string> worlds;            // visited worlds
    std::set<std::string>    present;           // game/map* entries in the zip
    bool                     hasPins = false;
    std::string              pins;              // raw game/mappins entry
    };
  SaveInfo readSave(const std::string& savPath);
  bool     parseHeader(std::string_view header, SaveInfo& out);

  // Digest of a game/mappins (or "pins" section) payload that does not depend on the order of the worlds
  // (older builds write them from a hash map). Pins of one world keep their order.
  uint64_t pinsDigest(std::string_view pins);

  // --- sidecar binding ---
  struct Bind {
    uint64_t                 fingerprint = 0;
    uint64_t                 playTime    = 0;
    std::string              name, world;
    std::vector<std::string> worlds;
    std::string              writer;
    uint64_t                 unixTime = 0;
    std::string              slot;
    std::string              playthroughId;
    uint32_t                 playthroughRevision = 0;
    uint64_t                 pinsDigest          = 0;
    };
  std::string encodeBind(const Bind& b);
  bool        decodeBind(std::string_view payload, Bind& out);

  enum class SidecarState : uint8_t {
    Bound,          // fingerprint matches the save
    None,           // no sidecar (old save)
    StaleAdoptable, // another writer saved over it later in the same game (older build, crash between renames)
    StaleForeign,   // another game in the slot
    Unreadable,     // damaged, unknown major, no bind section
    };
  const char*  stateId(SidecarState s);
  SidecarState decideState(const SaveInfo& sav, const MapSidecar::File& sidecar, const Bind* bind);

  // --- playthrough file ---
  struct Playthrough {
    std::string                      dir;
    std::string                      id;
    uint32_t                         revision = 0;
    std::vector<MapSidecar::Section> keep;             // sections of newer builds, written back unchanged
    bool                             damaged  = false; // renamed to .damaged before the next write
    bool                             readOnly = false; // newer major: never written
    };
  // writes playthrough_<id>.ogmap (revision + 1) with the pins (game/mappins layout) and waypoint payloads
  bool writePlaythrough(Playthrough& pt, std::string_view pins, std::string_view waypoint, std::string_view writer,
                        std::string& error);

  // --- load ---
  enum class PinSource : uint8_t {
    PlaythroughFile, // playthrough_<id>.ogmap
    ZipSeed,         // the loaded save's game/mappins (playthrough file missing or damaged)
    LegacySeed,      // game/mappins of the old save with the highest playtime
    AdoptedStale,    // an older build changed the pins after the last save of this build
    Empty,
    };
  const char* pinSourceId(PinSource s);

  // which sidecar section to load on top of the .sav entries, per the load rules (D-024)
  struct LoadPlan {
    SidecarState                       state = SidecarState::None;
    std::map<std::string, std::string> apply; // section id -> payload (fog, zones, npcs, chests, mapitems, hints)
    std::vector<MapSidecar::Section>   keep;  // unknown sidecar sections for the next save
    Playthrough                        playthrough;
    PinSource                          pinSource = PinSource::Empty;
    std::string                        seedSlot; // LegacySeed: file name of the save the pins came from
    bool                               hasPins = false;
    std::string                        pins;
    bool                               hasWaypoint = false;
    std::string                        waypoint;
    std::string                        log; // one line, logged by the caller
    };
  LoadPlan planLoad(const std::string& savPath);
  // the plan of a New Game: new playthrough id, empty pins
  LoadPlan planNewGame(std::string_view dir);

  // --- save ---
  struct SaveRequest {
    std::string                      savPath;  // final path, e.g. save_slot_3.sav
    std::string                      tmpPath;  // the complete new save game, written next to it
    std::string                      writer;   // build string
    std::vector<MapSidecar::Section> sections; // fog, zones, npcs, chests, mapitems, hints
    std::vector<MapSidecar::Section> keep;     // unknown sections of the loaded sidecar
    std::string                      pins;     // shared pins (game/mappins layout)
    std::string                      waypoint; // MapWaypoint payload
    };
  // Writes the playthrough file and the sidecar, then renames tmpPath over savPath and the sidecar into place.
  // A sidecar of another save in the slot goes to .ogmap.stale first. False (and the old slot unchanged) if the
  // new save game cannot be read back or renamed.
  bool commitSave(const SaveRequest& req, Playthrough& pt, std::string& log);
  }
