#pragma once

#include <Tempest/Sound>
#include <Tempest/SoundDevice>
#include <atomic>
#include <chrono>
#include <memory>
#include <string_view>
#include <unordered_map>

#include "game/gamescript.h"
#include "camera.h"
#include "gametime.h"
#include "mapfog.h"
#include "mapnpcs.h"
#include "mappins.h"
#include "mapzones.h"
#include "mapchests.h"
#include "maphints.h"
#include "maphintmarkers.h"
#include "hintruntime.h"
#include "mapopeneditems.h"
#include "mapstorage.h"
#include "maptrackedquest.h"
#include "mapwaypoint.h"

class World;
class WorldView;
class Npc;
class Serialize;
class GSoundEffect;
class ParticleFx;
class VisualFx;
class WorldStateStorage;
class VersionInfo;
class GthFont;

class GameSession final {
  public:
    GameSession()=delete;
    GameSession(const GameSession&)=delete;
    GameSession(std::string file);
    // slot: the save file being loaded, for its map sidecar and playthrough file (D-024); empty: none
    GameSession(Serialize&  fin, std::string_view slot = {});
    ~GameSession();

    void         save(Serialize& fout, std::string_view name, const Tempest::Pixmap &screen);
    // Atomic save into a slot (D-024): the save game goes to <slot>.tmp, the map sidecar and the playthrough file
    // are written, then the temp file replaces the slot. If anything fails before that, the old slot stays.
    void         saveSlot(std::string_view slot, std::string_view name, const Tempest::Pixmap& screen);
    void         setupSettings();

    void         setWorld(std::unique_ptr<World> &&w);
    auto         clearWorld() -> std::unique_ptr<World>;

    void         changeWorld(std::string_view world, std::string_view wayPoint);
    void         exitSession();

    auto         version() const -> const VersionInfo&;

    const World* world() const { return wrld.get(); }
    World*       world()       { return wrld.get(); }

    WorldView*   view()   const;
    GameScript*  script() const { return vm.get(); }

    Camera&      camera()       { return     *cam; }

    auto         loadSound(const Tempest::Sound& raw) -> Tempest::SoundEffect;

    Npc*         player();
    void         updateListenerPos(const Camera::ListenerPos& lpos);

    gtime        time() const { return  wrldTime; }
    void         setTime(gtime t);
    void         tick(uint64_t dt);
    uint64_t     tickCount() const { return ticks; }

    void         setTimeMultiplyer(float t);

    void         updateAnimation(uint64_t dt);

    auto         updateDialog(const GameScript::DlgChoice &dlg, Npc &player, Npc &npc) -> std::vector<GameScript::DlgChoice>;
    void         dialogExec(const GameScript::DlgChoice &dlg, Npc &player, Npc &npc);

    std::string_view         messageFromSvm(std::string_view id, int voice) const;
    std::string_view         messageByName (std::string_view id) const;
    uint32_t                 messageTime   (std::string_view id) const;
    auto                     messageSound  (std::string_view id, bool sync = false) const -> std::shared_ptr<const Tempest::Sound>;

    AiOuputPipe* openDlgOuput(Npc &player, Npc &npc);
    bool         isNpcInDialog(const Npc& npc) const;
    bool         isInDialog() const;

    const MapFog&  mapFog() const { return fog; }
    MapPins&       mapPins() { return pins; }
    const MapPins& mapPins() const { return pins; }

    MapZones&       mapZones() { return zones; }
    const MapZones& mapZones() const { return zones; }

    // map NPC tags (T16, D-021): the hooks record NPCs the hero talked to or targeted
    struct MapNpcMarker {
      const MapNpcs::Tag* tag   = nullptr;
      Npc*                npc   = nullptr; // first NPC of the current world with that instance, null if none
      bool                shown = false;   // npc is set and alive
      bool                quest = false;   // shown, and its name is in an open quest (T17, D-023)
      std::string         questTopic;      // the first such quest, cp1252
      };
    MapNpcs&       mapNpcs() { return npcs; }
    const MapNpcs& mapNpcs() const { return npcs; }

    void tagTalkedNpc(Npc& player, Npc& npc, const std::vector<GameScript::DlgChoice>& choices);
    void tagFocusedNpc(Npc& npc);
    auto mapNpcMarkers() -> std::vector<MapNpcMarker>;

    // NPCs unveiled by opened map items (L15-T5, D-029): living, human, non-hostile NPCs of the current world inside
    // the area of an item the hero has used, other than `tagged` ones (they keep their tag marker). Derived, not stored.
    struct MapUnveiledNpc {
      Npc*        npc = nullptr;
      bool        quest = false; // its name is in an open quest (gold ring, as for tags)
      std::string questTopic;    // the first such quest, cp1252
      };
    auto mapUnveiledNpcs(const std::vector<MapNpcMarker>& tagged) -> std::vector<MapUnveiledNpc>;

    // quests on the map (L25-T1): the running missions of the quest log, newest first, with their unlocked hints.
    // At most one is tracked: the map shows its hints only. It is dropped when it no longer runs.
    struct MapQuest {
      std::string name;          // cp1252
      size_t      hints     = 0; // unlocked hints that belong to it
      size_t      hintsHere = 0; // of those, with a target in the current world
      };
    auto mapQuests() -> const std::vector<MapQuest>&;
    auto trackedQuest() -> const std::string&; // empty = none
    bool trackQuest(std::string_view name);    // empty = stop tracking; false if no such quest is running

    // note topics on the map (L32-T1): those of the quest log with a learned entry that has targets, newest first. One
    // topic is tracked across quests and notes: tracking one of them ends the other.
    struct MapNote {
      std::string name;            // cp1252
      size_t      entries     = 0; // learned entries with targets
      size_t      entriesHere = 0; // of those, with a target in the current world
      };
    auto mapNotes() -> const std::vector<MapNote>&;
    auto trackedNote() -> const std::string&; // empty = none
    bool trackNote(std::string_view name);    // empty = stop tracking; false if no such topic is listed

    // markers of the unlocked hints of the current world (L15-H3), of the tracked quest only (L25-T1), or of
    // the learned entries of the tracked note topic (L32-T1; id: that of the entry): derived from mapHints(), the quest
    // log and the hint table, nothing is stored. Cached; NPC positions are live.
    struct MapHintMarker {
      std::string          id;     // hint id
      std::string          target; // target key
      MapHintMarkers::Kind kind = MapHintMarkers::Kind::Zone;
      float                x    = 0;
      float                z    = 0;
      std::string          zone;             // zone id of a zone or place target
      std::string          name;             // cp1252, may be empty
      bool                 resolved = false; // x/z are set
      bool                 pending  = false; // of the hint whose banner or map shows now
      bool                 table    = false; // from the hint table row, else the stored target only
      bool                 approx   = false; // place target without that place: x/z are the zone's label point
      uint32_t             npc      = uint32_t(-1);
      size_t               symbol   = size_t(-1);
      };
    auto mapHintMarkers() -> const std::vector<MapHintMarker>&;

    // zones highlighted for those markers (L15-T7b), rebuilt with them; outline and triangles in world x/z
    struct MapHintArea {
      MapHintMarkers::Area             area;
      std::span<const MapZones::Point> outline;
      std::vector<uint16_t>            triangles; // index triples into outline
      };
    auto mapHintAreas() -> const std::vector<MapHintArea>&;

    MapChests&       mapChests() { return chests; }
    const MapChests& mapChests() const { return chests; }

    // L15 stores (D-024): the waypoint is shared by the saves of a playthrough, the others are per save
    MapWaypoint&          mapWaypoint() { return waypoint; }
    const MapWaypoint&    mapWaypoint() const { return waypoint; }
    MapOpenedItems&       mapOpenedItems() { return openedItems; }
    const MapOpenedItems& mapOpenedItems() const { return openedItems; }
    MapHints&             mapHints() { return hints; }
    const MapHints&       mapHints() const { return hints; }
    // dialog hints waiting for their banner and map (L15-H2)
    HintRuntime&          hintRuntime() { return hintRun; }
    const HintRuntime&    hintRuntime() const { return hintRun; }

    // where the map data of this session came from (debug interface, D-024)
    struct MapStorageStatus {
      std::string sidecar;     // MapStorage::stateId, or "new" for a new game
      std::string playthrough; // playthrough id
      std::string pinSource;   // MapStorage::pinSourceId
      std::string seedSlot;    // legacy seed: the save the pins came from
      uint32_t    revision = 0;
      bool        mapDataSaved = true; // the last write of map data (save, pin change) went through
      std::string lastError;           // why it did not, else empty
      };
    const MapStorageStatus& mapStorageStatus() const { return mapStatus; }

  private:
    struct ChWorld {
      std::string zen, wp;
      };

    // quest NPCs (T17, D-023): the quest topic per tag of the current world, valid while the key matches
    struct QuestNpcCache {
      const World*             world = nullptr;
      std::string              worldName;
      uint32_t                 npcCount = 0;
      uint64_t                 questRev = 0, tagRev = 0;
      bool                     valid = false;
      std::vector<std::string> topic; // per tag index, empty = no open quest names the NPC
      };

    // unveiled NPCs (L15-T5, D-029): the candidates of the last scan, refreshed when the key changes or after a second
    struct UnveiledCache {
      const World*             world = nullptr;
      std::string              worldName;
      uint32_t                 npcCount = 0;
      uint64_t                 openedRev = 0, questRev = 0;
      bool                     valid = false;
      std::chrono::steady_clock::time_point at;
      std::vector<Npc*>        npcs;
      std::vector<std::string> topic; // per npc, empty = no open quest names it
      };

    struct HeroStorage {
      void                 save(Npc& npc);
      void                 putToWorld(World &owner, std::string_view wayPoint) const;

      std::vector<uint8_t> storage;
      };

    bool         isWorldKnown(std::string_view name) const;
    void         initPerceptions();
    void         updateMapFog(uint64_t dt);
    void         initScripts(bool firstTime);
    auto         implChangeWorld(std::unique_ptr<GameSession> &&game, std::string_view world, std::string_view wayPoint) -> std::unique_ptr<GameSession>;
    auto         findStorage(std::string_view name) -> const WorldStateStorage&;
    void         updateQuestNpcs(const std::vector<MapNpcMarker>& markers);
    auto         npcNameCounts() const -> std::unordered_map<std::string_view, size_t>;
    static std::string questTopicOf(const QuestLog& log, std::string_view name,
                                    const std::unordered_map<std::string_view, size_t>& names);
    void         applyMapPlan(MapStorage::LoadPlan& plan, bool fromSave);
    void         flushMapShared(bool force);

    Tempest::SoundDevice           sound;

    std::unique_ptr<Camera>        cam;
    std::unique_ptr<GameScript>    vm;
    std::unique_ptr<World>         wrld;

    uint64_t                       ticks = 0, wrldTimePart = 0;
    uint64_t                       timeMul = 1000, timeMulFract = 0;
    gtime                          wrldTime;

    std::vector<WorldStateStorage> visitedWorlds;
    MapFog                         fog;
    MapPins                        pins;
    MapZones                       zones;
    MapNpcs                        npcs;
    MapChests                      chests;
    MapWaypoint                      waypoint;
    MapOpenedItems                   openedItems;
    MapHints                         hints;
    HintRuntime                      hintRun;
    struct HintMarkerCache {
      std::vector<MapHintMarker> markers;
      std::vector<MapHintArea>   areas;
      const World*               world = nullptr;
      std::string                pending;
      uint64_t                   hintRev  = 0;
      uint32_t                   npcCount = 0;
      uint64_t                   time     = 0;
      uint64_t                   trackedRev = 0;
      uint64_t                   questRev   = 0;
      bool                       openedFor  = false;
      bool                       valid    = false;
      };
    struct MapQuestCache {
      std::vector<MapQuest> quests;
      const World*          world = nullptr;
      std::string           worldName;
      uint64_t              hintRev  = 0;
      uint64_t              questRev = 0;
      };
    struct MapNoteCache {
      std::vector<MapNote> notes;
      const World*         world = nullptr;
      std::string          worldName;
      uint64_t             questRev = 0;
      };
    bool isQuestRunning(std::string_view name) const;
    auto findNote(std::string_view name) const -> const QuestLog::Quest*;
    void checkTracked();
    void resolveHintMarker(MapHintMarker& m) const;

    HintMarkerCache                       hintMarkers;
    MapTrackedQuest                       tracked;
    uint64_t                         trackedLogRev = uint64_t(-1); // quest log revision `tracked` was checked against
    MapQuestCache                    questCache;
    MapNoteCache                          noteCache;
    QuestNpcCache                  questNpcs;
    UnveiledCache                  unveiled;
    MapStorage::Playthrough          mapPlaythrough;
    std::vector<MapSidecar::Section> mapSidecarKeep;
    uint64_t                         mapPinsRev = 0, mapWaypointRev = 0;
    MapStorageStatus                 mapStatus;
    std::chrono::steady_clock::time_point mapFlushAt;            // last write attempt of the playthrough file
    bool                             mapFlushFailed = false;     // in a streak of failed writes: warned once
    std::atomic<bool>                mapWarnPending{false};      // "map data not saved" to show on the next tick
    uint64_t                       fogTimer = FogUpdatePeriod;

    ChWorld                        chWorld;
    bool                           exitSessionFlg=false;

    static const uint64_t          multTime;
    static const uint64_t          divTime;
    static const uint64_t          FogUpdatePeriod = 1000;
  };
