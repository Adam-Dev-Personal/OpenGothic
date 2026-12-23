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
//                             fog, zones, NPC tags, chests (copies of the .sav entries), opened map items, hints,
//                             the tracked quest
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
  inline constexpr std::string_view SecTracked  = "tracked";
  inline constexpr std::string_view SecPt       = "pt";
  inline constexpr std::string_view SecPins     = "pins";
  inline constexpr std::string_view SecWaypoint = "waypoint";
  // the pins of a save's game/mappins entry as they were before the slot got its first sidecar (kept for recovery)
  inline constexpr std::string_view SecLegacyPins = "legacypins";

  // a section of a known id at a newer version is kept under "<id>~v<version>", so a file never holds two
  // sections with the same id; a newer build reads "<id>~v<n>" as section <id> version n
  std::string versionedId(std::string_view id, uint16_t version);

  // the .sav entry each copied sidecar section mirrors
  const char* zipEntryOf(std::string_view section);

  // --- paths and files ---
  std::string dirOf(std::string_view savPath); // "" (working dir) or "dir/"
  std::string fileNameOf(std::string_view path);
  std::string sidecarPath(std::string_view savPath); // save_slot_3.sav -> save_slot_3.ogmap
  std::string playthroughPath(std::string_view dir, std::string_view id);
  bool        isValidPlaythroughId(std::string_view id); // [0-9a-z], 1..32 characters
  std::string newPlaythroughId();                        // 16 hex characters, random
  // the id of a playthrough started from a save whose sidecar cannot be used: 16 hex characters of its
  // fingerprint, so loading it again uses the same file (random if the fingerprint is unknown)
  std::string playthroughIdOf(uint64_t fingerprint);

  bool exists(const std::string& path);
  enum class ReadResult : uint8_t {
    Ok,
    Missing, // no such file
    Error,   // exists but cannot be read (permissions, I/O): never treated as missing
    };
  ReadResult readFileEx(const std::string& path, std::string& out);
  bool       readFile(const std::string& path, std::string& out); // readFileEx == Ok
  // temp file in the same dir (flushed to the disk: F_FULLFSYNC on macOS), then rename over path and sync the
  // dir: path is either the old or the complete new file
  bool writeFileAtomic(const std::string& path, std::string_view data, std::string& error);
  bool renameFile(const std::string& from, const std::string& to, std::string& error);
  void removeFile(const std::string& path);
  bool copyFile(const std::string& from, const std::string& to, std::string& error); // atomic, synced
  bool syncFile(const std::string& path);                                            // fsync / F_FULLFSYNC
  bool syncDir(const std::string& dir);                                              // "" = working dir
  // path -> path<suffix>, older copies shift to <suffix>.2 and <suffix>.3 (the oldest is dropped): up to 3
  // generations of .stale, .damaged and .bak. copy=false renames (works without read permission).
  bool keepAside(const std::string& path, std::string_view suffix, bool copy, std::string& error);
  // the rotated generations of a playthrough file: path.1 (newest) .. path.3
  bool rotateGenerations(const std::string& path, std::string& error);
  inline constexpr int Generations = 3;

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
  bool     validateSave(const std::string& savPath); // every entry's CRC (mz_zip_validate_archive)
  bool     parseHeader(std::string_view header, SaveInfo& out);

  // Digest of a game/mappins (or "pins" section) payload that does not depend on the order of the worlds
  // (older builds write them from a hash map). Pins of one world keep their order.
  uint64_t pinsDigest(std::string_view pins);
  // Union of two pin payloads (game/mappins layout): all pins of a, then the pins of b that a does not hold
  // (same world, x, z, type and label). Pins are read as MapPins::load reads them (unknown type: note, label
  // clamped, off-map pins dropped); worlds by lower-case name. Damaged input: the pins read so far. At most
  // MapPins::MaxPerWorld pins per world, a's first; dropped counts the pins left out, overflow gets them (a pins
  // payload, empty if none). Both optional.
  std::string mergePins(std::string_view a, std::string_view b, size_t* dropped = nullptr,
                        std::string* overflow = nullptr);
  // mergePins without the limit: for the legacypins store, which is never loaded as it is
  std::string unionPins(std::string_view a, std::string_view b);
  // pins of a, pins of b, and the pins of b that a holds too (compared as mergePins does)
  struct PinOverlap {
    size_t a = 0, b = 0, shared = 0;
    };
  PinOverlap pinOverlap(std::string_view a, std::string_view b);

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
    StaleAdoptable, // another writer saved over it later in the same game (older build, crash between renames):
                    // higher or equal playtime, same visited-worlds prefix, saved after the sidecar (pcTime)
    StaleForeign,   // another game in the slot, or an older .sav put back; planLoad also: adoptable by the
                    // header but its pins share none with the playthrough file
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
    bool                             backup   = false; // copied to .bak before the next write (merged pins)
    uint64_t                         rotated  = 0;     // unix time of the last rotation in this session, 0: none
    std::string                      warning;          // the last rotation or backup problem (the write went on)
    };
  // writes playthrough_<id>.ogmap (revision + 1) with the pins (game/mappins layout) and waypoint payloads.
  // Before that: .damaged / .bak as flagged, and the rotation of .1 .. .3 on the first write of the session
  // and then at most every RotateSeconds.
  inline constexpr uint64_t RotateSeconds = 600;
  bool writePlaythrough(Playthrough& pt, std::string_view pins, std::string_view waypoint, std::string_view writer,
                        std::string& error);

  // --- load ---
  enum class PinSource : uint8_t {
    PlaythroughFile, // playthrough_<id>.ogmap
    ZipSeed,         // the loaded save's game/mappins (playthrough file missing or damaged)
    LegacySeed,      // game/mappins of the old save with the highest playtime
    LegacyUnion,     // playthrough_legacy damaged or lost: union of all old and legacy-bound saves
    AdoptedStale,    // an older build changed the pins after the last save of this build: union with the file
    OlderFile,       // the file is older than the save (restored backup): union with the save's pins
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
    size_t                             seedCount = 0; // LegacyUnion: saves that gave pins
    size_t                             pinsDropped = 0; // merged pins over MapPins::MaxPerWorld, left out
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
  // Syncs and validates tmpPath (every entry's CRC), writes the playthrough file and the sidecar, then renames
  // tmpPath over savPath and the sidecar into place and syncs the dir. A sidecar of another save in the slot goes
  // to .ogmap.stale first, one with damaged sections is copied to .ogmap.damaged. False (and the old slot
  // unchanged) if the new save game cannot be synced, read back or renamed. True with *warning set if the save
  // is in place but map data was not written (the old sidecar then stays where it is).
  bool commitSave(const SaveRequest& req, Playthrough& pt, std::string& log, std::string* warning = nullptr);
  }
