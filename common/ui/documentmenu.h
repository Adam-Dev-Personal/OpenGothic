#pragma once

#include <Tempest/Widget>
#include <Tempest/Texture2d>
#include <Tempest/Timer>

#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "game/mapnpcs.h"
#include "game/mappins.h"
#include "game/mapchests.h"
#include "game/mapzones.h"
#include "ui/maplistpanel.h"
#include "ui/mapview.h"

class KeyCodec;

class DocumentMenu : public Tempest::Widget {
  public:
    DocumentMenu(const KeyCodec& key);

    enum Flags : uint8_t {
      F_None,
      F_Margin=1,
      F_Backgr=2,
      F_Font  =4
      };

    struct Page {
      std::string     img;
      std::string     text;
      std::string     font;
      Tempest::Margin margins;
      Flags           flg=F_None;
      };

    // TODO: set default values for these
    struct Show {
      std::vector<Page> pages;
      std::string       font;
      Tempest::Margin   margins;
      std::string       img;
      // map
      bool              showPlayer=false;
      Tempest::Rect     wbounds;
      bool              mapView   =false;
      bool              fog       =false;
      std::vector<Tempest::Rect> fogRegions; // world x/z rectangles shown despite the fog (partial map items)
      };

    void show(const Show& doc);
    bool isActive() const { return active; }
    void close();
    void tick(uint64_t dt);

    void keyDownEvent(Tempest::KeyEvent &e);
    void keyUpEvent  (Tempest::KeyEvent &e);

    // own map pins (T2c): shown on map documents of the hero's world (showPlayer and world bounds)
    bool hasPins() const;

    struct PinUiState {
      int  hover    = -1;
      int  selected = -1;
      bool picker   = false;
      bool editing  = false;
      // picker cells as fractions of the first page (u, v), for map_click
      std::vector<std::pair<std::string, Tempest::PointF>> cells;
      // context menu (L15-T3): kind is empty, pin or waypoint; cells as above (ids pin, waypoint, remove)
      bool                                                 menu = false;
      std::string                                          menuKind;
      std::vector<std::pair<std::string, Tempest::PointF>> menuCells;
      // delete confirmation: cells delete and cancel
      bool                                                 confirm = false;
      std::vector<std::pair<std::string, Tempest::PointF>> confirmCells;
      };
    // Debug interface (map_click): a pointer event at a fraction of the first page, through the same
    // code as the mouse. button: ButtonLeft / ButtonRight, ButtonNone = move only (hover).
    bool       pointerAt(float u, float v, Tempest::Event::MouseButton button);
    PinUiState pinUiState() const;

    // map zones (T15): discovered zones of the pin world, with the same condition as pins
    bool hasZones() const;
    // id of the zone under the pointer, empty if none
    std::string_view hoveredZoneId() const;

    // Click to zoom (L15-T4, D-028). An area to bring into view: a zone of the displayed world by id, or a world
    // x/z rectangle (origin = min corner, extents may be given with either sign).
    struct FocusTarget {
      std::string_view zone;         // zone id; empty = use the rectangle
      float            x = 0, z = 0; // rectangle origin
      float            w = 0, h = 0; // rectangle extents
      static FocusTarget ofZone(std::string_view id) { FocusTarget t; t.zone = id; return t; }
      static FocusTarget ofRect(float x, float z, float w, float h) { FocusTarget t; t.x = x; t.z = z; t.w = w; t.h = h; return t; }
      };
    // Fits the view to the target and, with `highlight`, marks it as the selected area (shaded surroundings, dark
    // outline with a bright inner edge); without it a previous selection is cleared. The public entry for hints
    // (H3): never switches to a sub-map and never looks at discovery state. False if no map is open, the zone is
    // unknown or the target lies outside the page.
    bool focusOn(const FocusTarget& target, bool highlight);
    // text of the hint marker under the pointer (L15-H3), empty if none
    std::string hoveredHint() const;
    // selected area: zone id (empty for a rectangle or none), true while any area is selected
    std::string_view selectedZoneId() const;
    bool             hasSelection() const { return !selection.empty(); }
    // sub-map shown instead of the world map (instance name, empty = none) and whether a parent map is kept
    std::string_view subMapItem() const { return subMap; }
    // Esc without a popup: sub-map -> parent, else zoom/selection -> whole map; false if nothing was left to undo
    bool backStep();
    // Home / double click on empty parchment: whole map, no selection, no sub-map
    void resetView();

    // quest list (L25-T1): a panel on the left of maps of the hero's world, below it the note topics of the journal
    // ("General information", L32-T1). A click on an entry tracks it, so the map shows its hints or people; a click on
    // the tracked one stops that. Each header folds its section, which lasts for the session.
    bool hasQuestList() const;
    bool isQuestListOpen() const { return listState[MapListPanel::Quests].open; }
    bool isNoteListOpen() const { return listState[MapListPanel::Notes].open; }

    // zoom and pan (T14): map documents only (map view and map items), reset when a document opens
    bool           isMap() const;
    const MapView& zoomState() const { return view; }
    // Debug interface (map_zoom): zoom level and centre as fractions of the visible map area
    bool           setMapZoom(float level, float u, float v);

  protected:
    void paintEvent     (Tempest::PaintEvent& e);
    void mouseDownEvent (Tempest::MouseEvent& e);
    void mouseUpEvent   (Tempest::MouseEvent& e);
    void mouseDragEvent (Tempest::MouseEvent& e);
    void mouseMoveEvent (Tempest::MouseEvent& e);
    void mouseWheelEvent(Tempest::MouseEvent& e);

  private:
    struct PageRect {
      const Page*               page = nullptr;
      const Tempest::Texture2d* back = nullptr;
      Tempest::Rect             rect;
      };

    // picker cells: one per pin type, then label and delete
    static constexpr int PickerLabel  = int(MapPins::Type::Count);
    static constexpr int PickerDelete = PickerLabel + 1;
    static constexpr int PickerCells  = PickerDelete + 1;

    // pointer drag threshold (pixels) between a click and a pan; double click time for the zoom reset
    static constexpr int      DragThreshold = 4;
    static constexpr uint64_t DoubleClickMs = 400;

    auto pageLayout() const -> std::vector<PageRect>;

    // zoom and pan: the layout rectangle of all pages is the view, see MapView
    static auto viewRect(const std::vector<PageRect>& pgs) -> MapView::RectF;
    void        zoomBy(float factor, const Tempest::Point& at);
    void        leftClick(const Tempest::Point& pos);
    // Left click on the map, not on a pin, picker or popup (L15-T4): zooms to the discovered zone under the pointer,
    // shows its own map when the hero opened that map item; nothing on parchment outside any zone.
    void leftClickMap(const Tempest::Point& pos);
    bool showSubMap(const MapZones::Zone& zone);
    void popSubMap();
    auto highlightPoly() const -> std::span<const MapZones::Point>;
    int  highlightIndex() const;
    void clearSelection();

    void drawPlayer(Tempest::Painter& p, const MapView::RectF& viewR, const Tempest::Rect& page);
    void drawFog   (Tempest::Painter& p, const MapView::RectF& page);
    void updateFog ();
    void loadFogMask();

    MapPins* pinStore() const;
    bool     pinPos(const Tempest::Rect& page, const MapPins::Pin& pin, Tempest::PointF& out) const;
    bool     pinScreenPos(const MapView::RectF& viewR, const Tempest::Rect& page, const MapPins::Pin& pin,
                          Tempest::PointF& out) const;
    int      pinAt(const Tempest::Point& pos, int* page = nullptr) const;
    bool     pickerLayout(Tempest::Rect& panel, int& cell) const;
    int      pickerCellAt(const Tempest::Point& pos) const;
    float    pinRadius() const;
    void     syncPins();
    void     resetPinUi();
    void     markPinsChanged();
    bool     pinPress(const Tempest::Point& pos, Tempest::Event::MouseButton button);
    void     pinHover(const Tempest::Point& pos);
    void     pickCell(int cell);
    void     removePin(int index);

    // context menu, waypoint and delete confirmation (L15-T3, D111 #1 #7 #8): hand-drawn like the picker
    enum class MenuKind : uint8_t { Empty, Pin, Waypoint };
    struct MenuItem {
      const char* id;
      const char* text;
      };
    bool     popupPress(const Tempest::Point& pos, Tempest::Event::MouseButton button);
    bool     popupOpen() const { return menuOpen || confirmOpen; }
    void     closePopups();
    void     openContextMenu(const Tempest::Point& pos);
    void     chooseMenuItem(int item);
    auto     menuItems() const -> std::vector<MenuItem>;
    bool     menuLayout(Tempest::Rect& panel, int& row) const;
    int      menuItemAt(const Tempest::Point& pos) const;
    bool     confirmLayout(Tempest::Rect& panel, Tempest::Rect& del, Tempest::Rect& cancel) const;
    int      confirmCellAt(const Tempest::Point& pos) const; // 0 delete, 1 cancel, -1 none
    void     requestRemovePin(int index);
    void     placePin(float wx, float wz, int page);
    bool     waypointScreenPos(const MapView::RectF& viewR, const Tempest::Rect& page, Tempest::PointF& out) const;
    bool     waypointAt(const Tempest::Point& pos) const;
    void     drawWaypoint(Tempest::Painter& p, const MapView::RectF& viewR, const Tempest::Rect& page);
    void     drawPopups(Tempest::Painter& p);
    void     startLabelEdit();
    void     commitLabelEdit();
    bool     labelKey(Tempest::KeyEvent& e);

    // map zones (T15)
    MapZones*             zoneStore() const;
    const MapZones::Zone* hoveredZone() const;
    bool                  isZoneShown(const MapZones::Zone& zone) const;
    bool                  pointToWorld(const Tempest::Point& pos, float& wx, float& wz) const;
    int                   zoneAt(const Tempest::Point& pos) const;
    bool                  placeAt(const Tempest::Point& pos, int& zone, int& place) const;
    float                 placeRadius() const;
    void                  zoneHover(const Tempest::Point& pos, bool zones, bool places);

    bool zoneScreenPos(const MapView::RectF& viewR, const Tempest::Rect& page, const MapZones::Point& pt,
                       Tempest::PointF& out) const;

    void drawZoneShade(Tempest::Painter& p, const MapView::RectF& viewR, const Tempest::Rect& page,
                       const Tempest::Texture2d& back);
    void drawZones    (Tempest::Painter& p, const MapView::RectF& viewR, const Tempest::Rect& page);

    // map NPC tags (T16, D-021): tagged NPCs of the pin world at their live position, with the pin condition
    struct NpcMarker {
      std::string      instance; // MapNpcs::Tag::instance; "@<address>" for an unveiled NPC (L15-T5): the hover key
      std::string_view name;     // Npc::displayName()
      MapNpcs::Kind    kind = MapNpcs::Kind::Friendly;
      float            x = 0, z = 0;
      bool             quest = false; // named in an open quest (T17, D-023): gold ring
      std::string      questTopic;
      bool             unveiled = false; // not met: shown because an opened map item covers its area (L15-T5, D-029)
      };
    bool  hasNpcs() const;
    auto  npcMarkers() const -> std::vector<NpcMarker>;
    bool  npcScreenPos(const MapView::RectF& viewR, const Tempest::Rect& page, const NpcMarker& m,
                       Tempest::PointF& out) const;
    int   npcAt(const Tempest::Point& pos, const std::vector<NpcMarker>& list) const;
    float npcRadius() const;
    void  npcHover(const Tempest::Point& pos, bool enabled);
    void  drawNpcs(Tempest::Painter& p, const MapView::RectF& viewR, const Tempest::Rect& page);
    void  drawNpcIcon(Tempest::Painter& p, float cx, float cy, float r, MapNpcs::Kind kind, bool highlight) const;

    // hint markers (L15-H3): from GameSession::mapHintMarkers(), drawn above the fog. While the map opens for a
    // pending hint the view is fitted to its targets once; until the player changes the view Esc closes the map.
    void  focusPendingHint();
    void  drawHintAreas(Tempest::Painter& p, const MapView::RectF& viewR, const Tempest::Rect& page);
    int   hoveredHintMarker() const; // hintAt() the pointer, unless something above the markers has it
    void  drawHintMarkers(Tempest::Painter& p, const MapView::RectF& viewR, const Tempest::Rect& page);
    float hintRadius() const;
    int   hintAt(const Tempest::Point& pos) const; // index into GameSession::mapHintMarkers(), -1 if none
    bool  isHintView() const;

    // quest list and note topics (L25-T1, L32-T1): rows are indices into GameSession::mapQuests() and mapNotes()
    struct ListGeometry {
      Tempest::Rect        panel;
      int                  row   = 1; // height of a line
      int                  space = 0; // lines there is room for
      MapListPanel::Counts count = {};
      MapListPanel::Layout lines;
      };
    bool              listLayout(ListGeometry& g) const;
    MapListPanel::Hit listAt(const Tempest::Point& pos) const;
    void              listPress(const MapListPanel::Hit& hit, Tempest::Event::MouseButton button);
    void              drawLists(Tempest::Painter& p);
    void              drawList(Tempest::Painter& p, const ListGeometry& g, MapListPanel::Section section);

    // chests (T18): touched chests of the pin world that are still locked or hold items, state read live
    bool hasChests() const;
    void syncChests();
    void drawChests(Tempest::Painter& p, const MapView::RectF& viewR, const Tempest::Rect& page);

    void drawPins   (Tempest::Painter& p, const MapView::RectF& viewR, const Tempest::Rect& page);
    void drawPinIcon(Tempest::Painter& p, float cx, float cy, float r, MapPins::Type type, bool highlight) const;
    void drawPicker (Tempest::Painter& p);
    void drawTooltip(Tempest::Painter& p);

    DocumentMenu::Show        document;
    const KeyCodec&           keycodec;
    const Tempest::Texture2d* cursor = nullptr;
    bool                      active = false;

    Tempest::Texture2d        fogTex;            // one texel per mask texel, covering the page
    uint64_t                  fogRevision = 0;
    bool                      fogValid    = false;
    std::string               maskName;          // page texture the mask belongs to
    std::vector<uint8_t>      maskAlpha;         // alpha of the page texture, empty = none (fog on the whole page)
    uint32_t                  maskW = 0, maskH = 0;

    struct LastClick {
      uint64_t       time     = 0;
      Tempest::Point pos;
      bool           empty    = false; // on the map, not on a pin or the picker
      };
    MapView                   view;              // zoom and pan of map documents (T14)
    bool                      leftDown = false;
    bool                      dragging = false;
    Tempest::Point            pressPos, dragPos;
    LastClick                 lastClick;

    std::string               pinWorld;          // world of the hero when the document opened, empty = no pins
    uint64_t                  pinRevision  = 0;  // store revision the pin UI state belongs to
    int                       hoverPin     = -1;
    int                       selectedPin  = -1; // pin the picker belongs to
    int                       pickerPage   = 0;
    int                       pickerHover  = -1;
    bool                      pickerOpen   = false;
    bool                      editingLabel = false;
    std::string               editText;          // UTF-8
    MapPins::Type             lastType     = MapPins::Type::Note;
    Tempest::Point            mousePos;

    bool           menuOpen = false;
    MenuKind       menuKind = MenuKind::Empty;
    Tempest::Point menuAt;                 // where the menu opened (panel corner before clamping)
    float          menuWx = 0, menuWz = 0; // world position under the pointer when it opened
    int            menuPage      = 0;
    int            menuPin       = -1; // MenuKind::Pin: the pin
    int            menuHover     = -1;
    bool           confirmOpen   = false;
    int            confirmPin    = -1;
    int            confirmHover  = -1;
    bool           hoverWaypoint = false;

    struct ChestMark {
      float x = 0, z = 0;
      };
    std::vector<ChestMark> chestCache;        // visible chests of the pin world, rebuilt when the map opens
    uint64_t               chestRevision = 0; // MapChests revision the cache belongs to
    bool                   chestValid    = false;

    // click to zoom (L15-T4): the selected area as a world polygon (a zone outline or a rectangle), empty = none
    std::vector<MapZones::Point> selection;
    int                          selectedZone = -1; // index into MapZones::all() when the selection is a zone
    // sub-map (city map) shown instead of the world map: the world map's document and view are kept
    struct ParentMap {
      Show                         doc;
      MapView                      view;
      std::vector<MapZones::Point> selection;
      int                          selectedZone = -1;
      };
    std::optional<ParentMap> parent;
    std::string              subMap;

    int hoverZone      = -1; // index into MapZones::all(), a discovered zone of pinWorld
    int hoverPlaceZone = -1; // place under the pointer: zone index and place index
    int hoverPlace     = -1;

    std::string hoverNpc; // instance name of the NPC marker under the pointer (T16), empty if none

    std::optional<MapView> hintView; // the view the pending hint's focus set (L15-H3)

    MapListPanel::States listState; // folded, scrolled: quests and note topics (L25-T1, L32-T1)
    MapListPanel::Hit    listHover;
  };

