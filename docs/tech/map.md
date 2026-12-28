# World map: implementation

Player-facing behaviour: [features/map.md](../features/map.md). Decisions: [D-005](decisions.md#d-005-world-map-with-fog-of-war-pins-and-markers), [D-011](decisions.md#d-011-map-view-without-a-map-item-read-from-the-items-script), [D-014](decisions.md#d-014-fog-of-war-cells-in-an-optional-save-entry), [D-015](decisions.md#d-015-own-map-pins-in-world-coordinates-and-an-optional-save-entry), [D-019](decisions.md#d-019-map-zoom-and-pan-as-a-view-transform-zoom-scaled-pins-fog-masked-by-the-map-texture), [D-020](decisions.md#d-020-map-zones-from-a-generated-table-discovered-on-entry), [D-021](decisions.md#d-021-npc-tags-on-the-map-by-instance-name-from-dialogs-and-focus), [D-022](decisions.md#d-022-map-chests-touched-chests-stored-by-id-lock-and-items-read-live), [D-023](decisions.md#d-023-quest-npcs-on-the-map-tagged-npcs-named-in-running-missions-matched-live), [D-024](decisions.md#d-024-map-sidecar-files-pins-shared-per-playthrough-atomic-saves).

| Part | Status |
| --- | --- |
| T2a: map key opens the current world's map (no item needed) | done (this page) |
| T2b: fog of war, visited areas in the save game | done (this page) |
| T2c: own map pins with icons and labels | done (this page) |
| T14: zoom and pan, zoom-scaled pins, fog masked by the map texture | done ([this page](#zoom-and-pan-t14)) |
| T15: zones (discovered areas, outlines, hover highlight, notable places) | done ([this page](#zones-t15)) |
| T16: NPC tags (talked-to and targeted NPCs, trader and trainer icons), zone-name halo | done ([this page](#npc-tags-t16)) |
| T17: quest NPCs (tagged NPCs named in running missions get a gold ring) | done ([this page](#quest-npcs-t17)) |
| L15-T2: storage: map sidecar per save, pins and waypoint shared per playthrough, atomic saves | done ([this page](#storage-l15-t2)) |
| L25-T1: quest list, one tracked quest whose hints are marked | done ([this page](#quest-list-l25-t1)) |
| L32-T1: note topics of the journal below the quest list | done ([this page](#general-information-l32-t1)) |

## Map key flow

`PlayerControl::onKeyReleased()` handles `KeyCodec::Map` (Gothic.ini `keyShowMap`, default M) on key **release**:

1. `GameScript::playerHotKeyScreenMap()` runs the script hotkey `player_hotkey_screen_map` (Gothic I: `playerHotKeyScreenMap_G1`). If it returns a map item (`> 0`) that the hero carries, the engine uses that item as before: the hero plays the map animation and the item's use function shows the map (**item view**). In a Gothic II world with a map view (table below) the script is only asked when the hero carries a map of the **whole** world (`GameScript::ownsWholeMap()`); otherwise the function returns `-1` without running the script (T2b), so carrying only the city map or maps of other worlds leads to step 2.
2. Otherwise, and only when no dialog is running (`Gothic::isInDialog()`), `GameScript::playerWorldMap()` opens the **map view** of the current world without an item, with fog of war.

The key only reaches `PlayerControl` when no UI consumed it: menus, inventory and the document view take the key first (`MainWindow::keyDownEvent()` / `keyUpEvent()`), so the map cannot open over them. Dialogs ignore M, hence the explicit dialog check.

Opening on release and closing on press keeps one press from doing both: the press that closes the view is routed to `DocumentMenu`, and so is its release (`uiKeyUp == &document`), so the release never reaches `PlayerControl` and never reopens the map.

## Map view without an item

`GameScript::playerWorldMap()`:

1. Picks the map item for `World::name()` from a fixed table (below). Gothic I, and worlds not in the table, get no map view.
2. Initialises a temporary `zenkit::IItem` from that instance (`vm.init_instance`) to read its use function (`on_state[0]`). `init_instance` binds the instance symbol to the temporary item, so the previous binding is restored right after.
3. Runs the use function with `self` = hero inside `Gothic::captureDocument()`. While a capture is active, `Gothic::doc_show()` (the `Doc_Show` external) moves the document into the capture instead of emitting `onShowDocument`. Everything else (`Doc_CreateMap`, `Doc_SetPage`, `Doc_SetLevel`, `Doc_SetLevelCoords`) runs as usual, so texture and world coordinates come from the game's own scripts.
4. Restores the script variable `PlayerMapInstance`: the G2 use functions call `B_SetPlayerMap(<item>)` when `self` is the player, and `player_hotkey_screen_map` prefers that remembered map. Without the restore, opening the map view would change which map item the hotkey picks later, and the value would end up in the save game.
5. Accepts the result only if `Doc_SetLevel` matched the current world (`showPlayer`) and the coordinates are non-empty; then sets `DocumentMenu::Show::mapView`, the fog flag and the revealed regions of partial maps ([fog of war](#fog-of-war-t2b)) and emits `Gothic::onShowDocument`, the same signal script documents use.

No item is created in the world or the inventory, nothing is consumed, no animation starts and no interaction is set. If anything does not match (unknown world, missing instance or use function, mod scripts that do not call `Doc_Show`), the key does nothing.

### Map items per world (Gothic II NotR)

The most complete map of each world, read from `GOTHIC.DAT` (symbol table and use functions). It is the first entry per world in the table `worldMapItems` in `gamescript.cpp`:

| World (`World::name()`) | Map item | Texture | `Doc_SetLevelCoords` (left, top, right, bottom) |
| --- | --- | --- | --- |
| `newworld.zen` (Khorinis) | `ItWr_Map_NewWorld` | `Map_NewWorld.tga` | -28000, 50500, 95500, -42500 |
| `oldworld.zen` (Valley of Mines) | `ItWr_Map_OldWorld` | `Map_OldWorld.tga` | -78500, 47500, 54000, -53000 |
| `addonworld.zen` (Jharkendar) | `ItWr_Map_AddonWorld` | `Map_AddonWorld.tga` | -47783, 36300, 43949, -32300 |
| `dragonisland.zen` (Irdorath) | none | | |

Other map items of the same worlds are not used as background. They are the same per-world lists the scripts' `B_GetBestPlayerMap` and `player_hotkey_screen_map` use; T2b uses them to decide what the hero's maps reveal (see [map items and the fog](#map-items-and-the-fog)).

The texture and coordinates of the map view are read from the scripts at run time, so mods that change a map's use function are followed automatically. The regions of partial maps are a fixed table (below), because running a use function can have side effects (log entries, `_ONETIME` flags).

## Document view (`DocumentMenu`)

| Member | Meaning |
| --- | --- |
| `Show::showPlayer`, `Show::wbounds` | set by `Doc_SetLevel` / `Doc_SetLevelCoords`; the hero arrow is drawn when `showPlayer` is set |
| `Show::mapView` | the document is the map view opened by the map key, not by an item or script |
| `Show::fog`, `Show::fogRegions` | map view only: cover unexplored cells with fog; world rectangles of partial maps shown despite the fog |
| `drawFog()`, `updateFog()`, `loadFogMask()` | draw the fog texture on one page rectangle on the screen; rebuild it when the fog store changed; read the alpha of the page texture once per texture |
| `drawPlayer()` | draws the hero arrow on one page rectangle from position and rotation; overlays such as fog and pins are drawn per page before it. No texture: the facing is the world step `(cos, sin)` of `Npc::rotationRad()` mapped through `wbounds` and the page size like the position (so it follows the map orientation, including G2's negative `wbounds.h`), and `drawHeroArrow()` fills a gold arrowhead (two triangles, winding as `fillCircle()`) with a dark outline of `drawSegment()`s and a translucent halo. Size: 12 px x interface scale x zoom^0.25 (constant on screen at zoom 1, x1.4 at zoom 4) (L15-T1) |
| `pageLayout()` | the page rectangles (and backgrounds) in widget pixels at zoom 1 (the **layout**); used by painting and by the mouse handlers, so both agree ([own pins](#own-map-pins-t2c)); their union is the view of the [zoom](#zoom-and-pan-t14) |
| `isMap()`, `view` | the open document is a map (map view, or world bounds from `Doc_SetLevelCoords`); its zoom and pan (`MapView`) |
| `close()` | for item and script documents ends the hero's map/reading interaction (`setInteraction(nullptr)`); the map view set none and skips it |

Closing: Esc, the Inventory action and the Map action on key press; on non-map documents also the right mouse button (`mouseDownEvent()`); on maps the right button opens the [context menu](#context-menu-and-waypoint-l15-t3) and never closes (Esc, the Map action or Inventory close it). Other clicks are swallowed while the view is open; on maps the mouse wheel zooms, elsewhere it still goes to the camera. This applies to every document, not only the map view. On maps with pins, the pin UI takes some input first: right click on a pin, Esc while the picker or the label editor is open ([own pins](#own-map-pins-t2c)).

`wbounds` keeps the script's orientation: G2 maps pass `top > bottom`, so `wbounds.h` is negative and the arrow math works with it.

## Debug interface

The view is shown through `Gothic::onShowDocument`, so the debug interface reports state `document` with `kind: map` (`DebugProtocol::isMapBounds`: non-zero width and height, which also holds for the negative `wbounds.h` of G2 maps) and `fog` (true for the map view with fog). The `open_map` action follows the map key: the hero's map item if the script picks one, otherwise `GameScript::playerWorldMap()`. `data.fog` reports the explored cells of the current world and whether the hero carries a map of the whole world ([debug-interface.md](debug-interface.md)).

## Fog of war (T2b)

### Store (`MapFog`)

`common/game/mapfog.{h,cpp}`, owned by `GameSession` (`GameSession::mapFog()`):

- The world is split into square cells of `MapFog::CellSize` = 1000 world units (10 m) on the x/z plane; cell `(cx, cz)` = `floor(x / 1000)`, `floor(z / 1000)`.
- Explored cells are kept per world name (lower case, e.g. `newworld.zen`) as a sparse set of packed `(cx, cz)` pairs. Entries of all visited worlds are kept, so each world has its own fog.
- `reveal(world, pos, radius)` adds the cells within a disc of `radius` cells around a position (`dx² + dz² <= r² + r`; for `RevealRadius` = 4 that is 69 cells, about 40 m around the hero). `revision()` changes whenever a cell is added, so the view knows when to rebuild.

### Update rule

`GameSession::tick()` calls `updateMapFog()` with the game-time step. Every `FogUpdatePeriod` = 1000 ms of game time (also right after a new game or a load) it reveals the cells around the hero in the current world. Adding a cell that is already explored is a no-op, so standing still costs a few hash lookups per second. Teleports and level changes are picked up at the next update.

### Save entry `game/mapfog`

Written at the end of `GameSession::save()`, after `game/daedalus`, in host byte order like every other entry (little-endian on all supported platforms), using types `Serialize` already supports:

| Field | Type |
| --- | --- |
| world count | `uint32` |
| per world: name | `std::string` (as `Serialize` writes strings: `uint32` length, bytes) |
| per world: cell count | `uint32` |
| per world, per cell: `cx`, `cz` | `int32`, `int32` |

On load, `GameSession(Serialize&)` reads it only `if(fin.setEntry("game/mapfog"))`; a missing or empty entry (saves of older builds) leaves the fog empty. A truncated entry keeps the cells read so far and logs `mapfog: ...`; it never fails the load. `Serialize::Version` is unchanged: the reader looks entries up by name, so builds without T2b (upstream OpenGothic included) ignore the entry. Verified with a T2b save loaded by the T2a build (fork commit `d1446dd0`), see the T2b PR.

### Map items and the fog

`GameScript::ownsWholeMap(hero, regions)` walks the table `worldMapItems` (`gamescript.cpp`) for the current world:

- A map item that shows the whole world means no fog: the map key opens the item (item view, as in the original game).
- A partial map adds its region to `Show::fogRegions`; cells whose centre lies in one of them are drawn as explored. Regions are not written into the store, so selling the map hides the area again unless it was visited.
- Worlds not in the table (Irdorath, mods) have no map view and no fog; unknown items reveal nothing.

Regions come from each item's use function (`Doc_SetLevelCoords` in `GOTHIC.DAT`). Most mission maps use the full world's coordinates with their own texture (the world map with marks), so they count as maps of the whole world:

| World | Item | Texture | Region (left, top, right, bottom) | Effect |
| --- | --- | --- | --- | --- |
| `newworld.zen` | `ItWr_Map_NewWorld` | `Map_NewWorld.tga` | -28000, 50500, 95500, -42500 | whole world |
| `newworld.zen` | `ItWr_Map_NewWorld_Ornaments_Addon` | `Map_NewWorld_Ornaments.tga` | same | whole world |
| `newworld.zen` | `ItWr_Map_NewWorld_Dexter` | `Map_NewWorld_Dexter.tga` | same | whole world |
| `newworld.zen` | `ItWr_Map_Shrine_MIS` | `Map_NewWorld_Shrine.tga` | same | whole world |
| `newworld.zen` | `ItWr_Map_Caves_MIS` | `Map_NewWorld_Caves.tga` | same | whole world |
| `newworld.zen` | `ItWr_Map_OrcElite_MIS` | `Map_NewWorld_Orcelite.tga` | same | whole world |
| `newworld.zen` | `ItWr_ShatteredGolem_MIS` | `Map_NewWorld_ShatteredGolem.tga` | same | whole world |
| `newworld.zen` | `ItWr_Map_NewWorld_City` | `Map_NewWorld_City.tga` | -6900, 11800, 21600, -9400 | city region only |
| `oldworld.zen` | `ItWr_Map_OldWorld` | `Map_OldWorld.tga` | -78500, 47500, 54000, -53000 | whole world |
| `oldworld.zen` | `ItWr_Map_OldWorld_Oremines_MIS` | `Map_OldWorld_Oremines.tga` | same | whole world |
| `addonworld.zen` | `ItWr_Map_AddonWorld` | `Map_AddonWorld.tga` | -47783, 36300, 43949, -32300 | whole world |
| `addonworld.zen` | `ItWr_Addon_TreasureMap` | `Map_AddonWorld_Treasures.tga` | same | whole world |

### Drawing

`DocumentMenu::paintEvent()` calls `drawFog()` per page, after the page's background and text and before `drawPlayer()`, when `mapView && fog` is set:

- `updateFog()` computes a fog value per cell that intersects `wbounds` (about 124 × 93 cells for Khorinis). Explored cells and cells in a partial map region are 0. Unexplored cells are dark parchment (RGB 41, 31, 20) with alpha up to 0.88; cells next to explored ones get less alpha.
- From these it builds an RGBA texture over the **page**, not over the cell grid (T14): texel (i, j) is the page fraction ((i + 0.5) / w, (j + 0.5) / h), mapped to world x/z with `wbounds` (rows follow `wbounds.h`, negative in G2). Its alpha is the fog interpolated bilinearly between the four nearest cell centres, so the border to explored areas fades over about two cells as before, **times the alpha of the page texture**.
- The page texture's alpha (`loadFogMask()`) is read from its compiled texture (`NAME.TGA` -> `NAME-C.TEX`, decoded with `zenkit::Texture::as_rgba8()`, DXT included), from the first mip level of at most 1024 texels per side, and kept until a document with another texture opens. The texture has the size of the mask; without a compiled texture it has four texels per cell (at most 1024) and no mask.
- Why: `Doc_SetLevelCoords` maps the world rectangle to the whole page, so the fog already matched the world bounds exactly; what spilled out of the map was the page texture's transparent, torn parchment border, which a rectangle of fog covered too. With the mask the fog follows the parchment's edge.
- It only runs when the document was shown again or `MapFog::revision()` changed (0.26 M texels for a 512 × 512 texture, a few milliseconds), so there is no per-pixel work per frame. The texture is drawn as one rectangle over the page on the screen (zoomed, see below), with `ClampToEdge`.

## Own map pins (T2c)

### Store (`MapPins`)

`common/game/mappins.{h,cpp}`, owned by `GameSession` (`GameSession::mapPins()`). No Tempest or game code, so the unit tests in `tests/debuginterface` compile it:

- Pins are kept per world name (lower case, as `MapFog`) as an ordered list of `{x, z, type, label}`: world x/z (the hero's `position().x` / `.z`), a type (`merchant`, `teacher`, `loot`, `quest`, `danger`, `note`) and a UTF-8 label of at most 24 characters. The index in the list is the pin's id; removing a pin moves the later ones down.
- `add()` refuses a world with `MaxPerWorld` = 200 pins and positions that are not finite; `remove()`, `setType()`, `setLabel()` take the index. `revision()` changes with every change, so the view notices changes made elsewhere (debug interface, a load) and drops a stale selection.
- Label helpers: `appendLabelChar()` (a-z, A-Z, 0-9, space, '.', ä ö ü Ä Ö Ü ß; at most 24 characters), `popLabelChar()`, `clampLabel()` (valid UTF-8, no control characters, cut to 24 characters) and `labelToCp1252()` for the Gothic fonts, which have one glyph per Windows-1252 byte (other characters become '?').
- `save()` and `load()` are templates over the stream (`Serialize` in the game, a test stream in the unit tests).

### Save entry `game/mappins`

Written at the end of `GameSession::save()`, right after `game/mapfog`, in host byte order with types `Serialize` supports:

| Field | Type |
| --- | --- |
| world count | `uint32` |
| per world: name | `std::string` (`uint32` length, bytes) |
| per world: pin count | `uint32` |
| per world, per pin: `x`, `z` | `float`, `float` |
| per world, per pin: type | `uint8` (0 merchant, 1 teacher, 2 loot, 3 quest, 4 danger, 5 note) |
| per world, per pin: label | `std::string` (UTF-8) |

On load, `GameSession(Serialize&)` reads it only `if(fin.setEntry("game/mappins"))`; a missing entry (saves of older builds) loads with no pins. Since L15-T2 the pins the session uses come from the playthrough file; the entry is still written, with the shared pins, so older builds keep reading them and it seeds the playthrough file ([Storage](#storage-l15-t2)). A truncated entry keeps the pins read so far and logs `mappins: ...`; it never fails the load. Unknown type values become notes, labels are clamped, pins beyond 200 per world are dropped. There is no id field: the index is the id. `Serialize::Version` is unchanged; builds without T2c ignore the entry (checked with the T2b build, see the T2c PR).

### Page to world mapping

`common/ui/mapprojection.h` (header only, no Tempest or game code, unit-tested): `worldToPage()` and `pageToWorld()` map between a page rectangle in pixels and the world rectangle from `Doc_SetLevelCoords` (`Show::wbounds`, negative height in Gothic II), with the same formula as the hero arrow: `px = page.x + (x - wb.x) / wb.w * page.w`, `py = page.y + (z - wb.y) / wb.h * page.h`. `inPage()` and `inWorld()` (either sign of width and height) are the hit tests for placing.

### View (`DocumentMenu`)

| Member | Meaning |
| --- | --- |
| `pinWorld` | world name (lower case) of the hero when the document opened; empty unless `showPlayer` is set and `wbounds` is non-empty. Only that world's pins are shown and edited. |
| `hasPins()` | the open document shows pins (`pinWorld` set and a game session exists) |
| `hoverPin`, `selectedPin`, `pickerOpen`, `pickerPage`, `pickerHover` | pin under the pointer, pin the picker belongs to, picker shown, page it is anchored to, picker cell under the pointer |
| `editingLabel`, `editText` | label editor active, text being typed (UTF-8) |
| `lastType` | icon picked last; new pins start with it |
| `pinRevision` | store revision the UI state belongs to; `syncPins()` resets the UI when the store changed elsewhere |
| `pinPress()`, `pinHover()` | left / right click and pointer move, shared by `mouseDownEvent()`, `mouseMoveEvent()` and the debug action `map_click` (`pointerAt()`) |
| `resetPinUi()` | clears hover, selection, picker and editor; called from `show()`, `close()` and after every completed edit |

Input order:

- Left click (on maps: on release, unless the press became a [pan](#zoom-and-pan-t14)): a picker cell (6 types, `Aa` = label, `X` = delete) acts on the selected pin; otherwise an open picker closes (a label being typed is kept) and the click selects a pin within the hit radius (pin radius plus 4 px, times the UI scale; the radius is 7 px × `MapView::pinScale(zoom)`, see [zoom](#zoom-and-pan-t14)) or, with no picker open before, places a new pin at the clicked world position if the point is inside a page and the world bounds. A full world (200) places nothing.
- Right click: opens the context menu ([below](#context-menu-and-waypoint-l15-t3)); with the picker open the first right click closes the picker. A pin is deleted only through the confirmation.
- Keys (`keyDownEvent()`): the label editor takes every key (Return commits, Esc cancels, Backspace deletes, whitelisted characters from `KeyEvent::code` are added). With the picker open, Esc closes it, and Return or a label character starts the editor. Delete or Backspace removes the selected pin, else the hovered one. Everything else behaves as before (Esc, Inventory and Map close the document).

### Draw order

Per page in `paintEvent()`: background, text, zone shading (`drawZoneShade()`, [T15](#zones-t15)), fog (`drawFog()`, map view only), zones (`drawZones()`: hovered outline, places, names), pins (`drawPins()`, clipped to the page and the view), hero arrow (`drawPlayer()`); zoomed in, all of it is clipped to the view. After all pages: the quest list (`drawQuests()`, [L25-T1](#quest-list-l25-t1)), the picker (`drawPicker()`: dark panel, one cell per icon plus `Aa` and `X`, a text row with the label being typed or the type and label) and the hover tooltip (`drawTooltip()`). The icons are simple shapes drawn with `Painter::drawTriangle()` in flat colours with a dark outline (gold coin, blue book, brown chest, green diamond, red triangle, paper sheet), no textures. Type names in the tooltip and picker are German (Händler, Lehrer, Truhe, Auftrag, Gefahr, Notiz).

## Zoom and pan (T14)

### View transform (`MapView`)

[`common/ui/mapview.h`](../../common/ui/mapview.h), header only, no Tempest or game code, unit-tested in `tests/debuginterface` ([D-019](decisions.md#d-019-map-zoom-and-pan-as-a-view-transform-zoom-scaled-pins-fog-masked-by-the-map-texture)):

- **Layout** pixels are the page rectangles of `pageLayout()` at zoom 1; their union is the **view** (`DocumentMenu::viewRect()`), the screen area the map always occupies.
- State: `zoom` (1 to 4) and the centre `(cu, cv)`, the point of the view (as a fraction from its top-left corner) shown in the middle. `clamp()` keeps `cu`, `cv` in `[0.5 / zoom, 1 - 0.5 / zoom]`, so the zoomed pages always cover the view; non-finite values reset.
- `toScreen()` / `toLayout()`: `sx = view.x + view.w / 2 + (lx - view.x - cu * view.w) * zoom` and its inverse; `toScreen(view, rect)` for a page rectangle. At zoom 1 both are the identity.
- `zoomAt(view, sx, sy, level)` keeps the layout point under the screen pixel in place; `panBy(view, dx, dy)` moves the map with the pointer; `setCenter()` for the debug interface.
- `wheelFactor(delta)` = 1.25^(delta / 120); `pinScale(zoom)` = min(0.6 × √zoom, 1.2).

Layers map world x/z to layout pixels with `MapProjection::worldToPage()` on the layout page, then to the screen with `MapView::toScreen()`; mouse positions go the other way (`toLayout()`, then `pageToWorld()`). Later map layers (zones, markers) should do the same, so drawing and hit tests agree at every zoom.

### Input (`DocumentMenu`)

Only on map documents (`isMap()`: the map view, or a document with world bounds); other documents behave as before.

| Input | Handler | Effect |
| --- | --- | --- |
| Mouse wheel | `mouseWheelEvent()` | over the [quest list](#quest-list-l25-t1) or the [note topics](#general-information-l32-t1): scrolls that list; else `zoomBy(wheelFactor(delta))` around the pointer; accepted, so the camera does not zoom behind the map |
| `+` or `=`, `-` (by `KeyEvent::code`) | `keyDownEvent()` | zoom by 1.25 around the middle of the view; after the label editor and picker keys, so typing a label is not affected |
| Home | `keyDownEvent()` | `resetView()`: whole map, no selection, back from a sub-map ([click to zoom](#click-to-zoom-and-sub-map-l15-t4)) |
| Left press | `mouseDownEvent()` | remembers the position (`leftDown`); nothing happens yet |
| Drag with the left button | `mouseDragEvent()` | past `DragThreshold` = 4 px (and not started on a picker cell) the press becomes a pan: `panBy()` with the pointer movement, no hover meanwhile. Below the threshold the event is ignored, so `mouseMoveEvent()` hovers as before |
| Left release | `mouseUpEvent()` | without a pan: `leftClick()` -> `pinPress()` as the T2c click |
| Double click on empty parchment | `leftClick()` | a second click within `DoubleClickMs` = 400 ms and 8 px of a first click that hit no pin, no picker cell and no discovered zone calls `resetView()` (`LastClick.empty`; a first click on a zone zooms instead, L15-T4) |

Right clicks act on press (open the context menu or close the picker). The picker stays anchored to its pin while zooming and panning. `show()` resets the view, so the zoom is never saved and every document opens with the whole map.

Hit tests use the screen positions: `pinScreenPos()` (layout position on the page, through the zoom, inside the view), `pinAt()` with the scaled radius, `pickerLayout()` next to the pin's screen position; a new pin is placed only inside the view.

### Drawing

`paintEvent()` sets a scissor to the view when zoomed in, draws each page background with `drawRect()` on its screen rectangle (texel coordinates of the whole texture, clipped by the scissor), then fog, pins (scissor: screen page ∩ view) and the hero arrow at their screen positions. The picker and the tooltip are drawn afterwards without the clip and keep their size. Pin icons use `pinRadius()` = 7 px × UI scale × `pinScale(zoom)`: 4.2 px at zoom 1, 8.4 px at zoom 4.

### Debug interface

`map_zoom {level, centerU, centerV}` (`setMapZoom()`) sets the zoom and centre directly, so a screenshot can show a zoomed map; result `{zoom, centerU, centerV}` after clamping. `map_click` keeps taking fractions of the first layout page, which is the visible map area, so zoomed in they address what is on screen ([debug-interface.md](debug-interface.md)).

## Zones (T15)

Named areas of a world (city quarters, farms, forests, camps). A zone is discovered when the hero enters it; the map then shows its name and notable places. Pointing at a discovered zone outlines it and darkens the rest of the map slightly ([D-020](decisions.md#d-020-map-zones-from-a-generated-table-discovered-on-entry)).

### Zone data

[`common/game/mapzonedata.cpp`](../../common/game/mapzonedata.cpp) is a **generated** constexpr table (`MapZones::all()`): per zone the world (lower case, as `MapPins::key()`), a stable id (`[a-z0-9_]`, saved), German and English name (UTF-8), a label point, an outline in world x/z (6 to 30 points, counter-clockwise, simple, on the parchment; neighbours may overlap slightly along shared borders) and optional notable places (name and x/z, inside the outline). 44 zones: 30 in Khorinis (`newworld.zen`), 6 in the Valley of Mines (`oldworld.zen`), 8 in Jharkendar (`addonworld.zen`).

Do not edit the table by hand. Its source is the `ZONES` list in [`tools/dev/gen-map-zones.py`](../../tools/dev/gen-map-zones.py) (Python standard library only): per zone the waypoint name patterns (regular expressions, with excludes), an optional `area` (rectangles that waypoints and music points must lie in; used to split the scattered highlands way net into Magierhöhle, Hochland and Flussufer, and to keep the excavation below a tear in the parchment), music-zone hints (`oCZoneMusic` vobs such as `LOBARTSHOF_LOB`), padding, gap closing, places (by waypoint name prefix or x/z), an optional label point, and for the six city quarters a hand-drawn outline (their waypoints are too dense and mixed to separate automatically). The script:

1. gives every waypoint to the first zone whose patterns (and area) match; music boxes add grid points where they lie near the zone's own waypoints;
2. rasterises discs of the zone's padding on a 200-unit grid, each cell owned by the nearest point's zone (the hand-drawn quarters are reserved first), fills gaps up to `close` with a morphological closing into unowned cells, and drops cells **off the parchment**: the map texture's alpha (dumped with `dump-world --texture`, the same mask the fog uses since T14) must be at least 160, three cells (600 units) away from the torn edge;
3. smooths each zone on the grid (closing, then opening with a radius of 3 cells: fills notches between waypoint gaps, removes spikes and thin bridges; neighbours may overlap by a few cells), traces the outer contour of the largest part (smaller detached parts are dropped with a warning), clips it to the world rectangle, rounds it with two Chaikin corner-cutting passes and simplifies it with Douglas-Peucker to at most 30 points, keeping it simple and refusing shortcuts that leave the parchment; corners sharper than 55° are dropped afterwards;
4. puts the label at the inside point farthest from the edges, checks overlaps and that places lie inside, and writes the C++ file (clang-format clean).

Its input are TSV dumps of the worlds (waypoints and vobs) from [`tools/dev/map-zones/dump-world.cpp`](../../tools/dev/map-zones/dump-world.cpp), a small ZenKit program built against an existing build's `libzenkit.a`; the build and run commands are in the script's header. `--preview DIR` writes `zones-<world>.png`, the outlines over the map texture with numbered labels and place dots, for review. The clipping is done on the data only; drawing does not clip again (the painter has no mask for it), so the outlines must stay on the parchment, which the generator ensures. Zone names follow the game's German texts where the game names the place; a few are descriptive (for example "Turm an der Mine").

### Store (`MapZones`)

[`common/game/mapzones.h`](../../common/game/mapzones.h), owned by `GameSession` (`mapZones()`), no Tempest or game code, unit-tested:

- Geometry: `contains()` (even-odd point in polygon; false for fewer than 3 points or non-finite positions), `area()`, `triangulate()` (ear clipping, `n - 2` triangles as index triples; for the shading).
- Discovered ids per world, in the order of discovery: `discover(world, x, z)` marks every zone of that world containing x/z and returns how many were new; `discover(world, id)` (valid ids only, at most `MaxPerWorld` = 256 per world), `isDiscovered()`, `discovered()`, `count()`, `revision()`, `clear()`.
- `GameSession::updateMapFog()` (every 1000 ms, with the fog) calls `discover()` with the hero's position, so a zone is discovered about a second after entering it.

### Save entry `game/mapzones`

Written at the end of `GameSession::save()`, right after `game/mappins`:

| Field | Type |
| --- | --- |
| world count | `uint32` |
| per world: name | `std::string` |
| per world: id count | `uint32` |
| per world, per id | `std::string` |

Read only `if(fin.setEntry("game/mapzones"))`: older saves load with no zones discovered. A truncated entry keeps the ids read so far and logs `mapzones: ...`. Invalid and duplicate ids are dropped; valid ids that the current table does not know are kept and saved again, so a build with an older or newer table loses no discovered zones. `Serialize::Version` is unchanged; older builds ignore the entry.

### View (`DocumentMenu`)

Zones show on the same documents as pins (`hasZones()`: `pinWorld` set, so the map view and map items of the hero's world), only the discovered zones of `pinWorld`, through `MapProjection` and `MapView` like pins, so they follow zoom and pan.

- **Hover:** `zoneAt()` maps the pointer to world x/z (`pointToWorld()`) and takes the smallest discovered zone containing it (`hoverZone`); `placeAt()` the nearest place dot within its radius plus 4 px (`hoverPlaceZone`, `hoverPlace`), only where no pin is hovered. Not while dragging or over the picker. `map_click` returns the hovered zone id as `zone`.
- **Shading** (`drawZoneShade()`, before the fog): with a zone hovered, the screen page (clipped to the view) is covered with 12 % black, then the hovered zone's part of the page texture is drawn again on top with textured triangles (`triangulate()`, texel coordinates from the layout position on the page). So only the other areas get darker; the fog drawn afterwards is unchanged.
- **Outline:** the hovered zone's outline as a light (warm white) line of 2 px × UI scale, quads per edge plus discs at the corners.
- **Places:** dots of `pinRadius()` / 2 (dark red with a light ring, a wider ring when hovered); the name shows in the tooltip.
- **Names:** at the label point in the dark book font (`FONT_10_BOOK`), scale UI scale × `MapView::labelScale(zoom)` = min(0.8 × √zoom, 1.2) rounded to 0.1 (one cached font per step). Drawn greedily, the hovered zone first, then larger zones first; a name that would overlap one already drawn (2 px gap) is left out, at any zoom, so zooming in shows more names.

### Debug interface

`data.mapZones` = `{count, total, discovered: [id]}` for the current world (null without a world or session); `map_click` results carry `zone` (the hovered zone id or null). See [debug-interface.md](debug-interface.md).

## NPC tags (T16)

NPCs the hero has met are tagged on the map at their live position: friendly NPCs after a dialog, enemies after targeting them; traders and trainers get their own icons. Zone names get a light halo. Decision: [D-021](decisions.md#d-021-npc-tags-on-the-map-by-instance-name-from-dialogs-and-focus).

### Store (`MapNpcs`)

[`common/game/mapnpcs.h`](../../common/game/mapnpcs.h), owned by `GameSession` (`mapNpcs()`), no Tempest or game code, unit-tested:

- Per world (lower case, as `MapPins::key()`) an ordered list of `{instance, kind}`: the NPC's script instance name in upper case (letters, digits, `_`, 1 to 64 characters, e.g. `VLK_407_HAKON`) and a kind `enemy`, `friendly`, `trader`, `trainer` or `trader_trainer`.
- `tag(world, instance, kind)` adds a tag or upgrades one: `merge()` never lowers a kind (enemy < friendly < trader, trainer < trader_trainer), and a trader seen as trainer (or the other way round) becomes `trader_trainer`, drawn with both icons. A talked-to enemy becomes friendly; a friendly NPC that later turns hostile stays friendly. At most `MaxPerWorld` = 1024 names per world; existing tags can still be upgraded in a full world. `revision()` changes with every change.
- `classify(DialogFacts{hostile, trade, teach})`: trade and teach win (both = `trader_trainer`), otherwise hostile NPCs are enemies and the rest friendly. `isTeachInfo()` is the teacher heuristic below.
- The store holds names only. `GameSession::mapNpcMarkers()` resolves the tags of the current world to NPCs: the instance symbol of each tag (`GameScript::findSymbolIndex`) and one pass over the world's NPCs; per tag the first living NPC with that instance (a dead one only if none lives).

### Hooks

| Event | Where | Rule |
| --- | --- | --- |
| Talked | `DialogMenu::onStart()` -> `GameSession::tagTalkedNpc(player, npc, choices)` | every time the choice list of a dialog is built (dialog start, and back at the top after an info), only for the hero with another NPC (no mobsi or self dialogs). Facts from the offered choices: `DlgChoice::isTrade` (`C_Info.trade`), `isTeachInfo()` on each choice's info instance name, `Npc::isEnemy(hero)`. |
| Targeted | `PlayerControl::tickFocus()` -> `GameSession::tagFocusedNpc(npc)` | when the focus moves to another NPC (the name shown over its head): alive, human (`Npc::isHuman()`: guild below the human separator) and hostile (`Npc::isEnemy(hero)`: `GameScript::personAttitude` is `ATT_HOSTILE`, the NPC's own attitude or else the guild attitude). |

Neither hook changes gameplay: they read the choice list and the focus that the game computes anyway. **Enemy** has no extra definition in the focus display (the name is drawn for every focused NPC), so the hooks use the engine's own `isEnemy()`. Monsters and orcs are not tagged as enemies: they share their instance (every wolf is `Wolf`), so a tag by instance name would mark all of them.

**Teacher heuristic** (`MapNpcs::isTeachInfo()`): the engine has no teach flag (only `C_Info.trade`). An offered info counts as teaching when its instance name contains `TEACH`, `LEARN`, `LERN`, `LEHREN`, `BEIBRINGEN` or `TRAIN` (case-insensitive). Checked against Gothic II NotR's `GOTHIC.DAT` (4034 infos, 153 match): it finds the teachers' `DIA_<npc>_TEACH...`, `..._LEARN`, `..._LERNEN`, `..._TRAIN` infos, and also their offer steps (`WANNALEARN`, `CANTEACH`, `PRETEACH...`, `ASKTEACHER`), so a teacher is tagged when the teaching is first offered. Limits: an NPC whose info only talks about learning elsewhere is tagged as trainer (in NotR: `DIA_Kardif_Lernen`, the innkeeper who sells hints about teachers); `..._LEHRLING` (apprentice) infos are not teaching; mods with other naming find fewer teachers. The choice text is not used: it is localised (the dev game data is English) and questions such as "Who can teach me something here?" are asked of NPCs who teach nothing. Infos are checked only while offered (their condition holds), so a teacher who teaches only after a quest is tagged once the teaching info shows up.

### Save entry `game/mapnpcs`

Written at the end of `GameSession::save()`, right after `game/mapzones`:

| Field | Type |
| --- | --- |
| world count | `uint32` |
| per world: name | `std::string` |
| per world: tag count | `uint32` |
| per world, per tag: instance | `std::string` (upper case) |
| per world, per tag: kind | `uint8` (0 enemy, 1 friendly, 2 trader, 3 trainer, 4 trader_trainer) |

Read only `if(fin.setEntry("game/mapnpcs"))`: older saves load with no tags. A truncated entry keeps the tags read so far and logs `mapnpcs: ...`. Unknown kinds load as friendly, invalid names are dropped, duplicates merged, at most 1024 per world. `Serialize::Version` is unchanged (55); older builds ignore the entry.

### View (`DocumentMenu`)

Tags show on the same documents as pins and zones (`hasNpcs()`: `pinWorld` set and equal to the current world, so the map view and map items of the hero's world), through `MapProjection` and `MapView` like pins:

- **Dead or removed NPCs:** a tag is drawn only while its NPC is in the current world and alive (`MapNpcMarker::shown`). Dead NPCs, NPCs removed from the world and NPCs of other worlds are hidden; their tags stay in the store, so a marker comes back if the NPC does (for example an NPC that a script inserts again).
- **Position:** the NPC's live `position()` x/z every frame, so markers follow the NPCs' routines; off the page (for example NPCs parked outside the map) they are not drawn.
- **Fog:** as pins, markers are drawn above the fog and are not hidden by it (the hero has met the NPC).
- **Icons** (`drawNpcIcon()`, radius `npcRadius()` = 6 px × UI scale × `MapView::pinScale(zoom)`, flat shapes with a dark outline, the painter's winding as `fillCircle()`): enemy = red diamond; friendly = small green dot; trader = green disc with a gold coin; trainer = green disc with a blue book; trader and trainer = green disc with coin and book side by side. Drawn after the zones and the chests ([T18](#chests-t18)) and before the pins (own pins stay on top), enemies first and traders and trainers last.
- **Hover:** `npcHover()` (from `pinHover()`, where no pin and no picker cell is under the pointer) keeps the instance name of the nearest marker within its radius plus 4 px (`hoverNpc`); the marker gets the light highlight ring and the tooltip shows the NPC's display name, with "(Feind)", "(Händler)", "(Lehrer)" or "(Händler, Lehrer)". Places are not hovered under a marker.
- Separate parts for later layers ([T17 quest highlights](#quest-npcs-t17)): the kind (store), the marker list (`npcMarkers()`) and the drawing (`drawNpcIcon(..., highlight)`) are independent, so another highlighted state can be added without changing the save format.

### Zone-name halo

The zone names (T15) are drawn over a light halo: per name two soft capsules (warm white, 25 % and 45 % alpha, grown by 3.6 and 2 px × UI scale × `labelScale(zoom)`) under the text, all halos before all names. The book font's glyphs are dark in the texture and the painter only multiplies the brush colour, so a light-tinted copy of the text (the usual outline) is not possible; the capsule is the nearest equivalent and costs two convex polygons per name.

### Debug interface

`data.mapNpcs` = `{count, shown, quest, tags: [{instance, kind, world, name, x, z, shown, quest, questTopic}]}` for the current world (`quest`/`questTopic`: [T17](#quest-npcs-t17)) ([debug-interface.md](debug-interface.md)); there is no action to tag NPCs.

## Quest NPCs (T17)

Tagged NPCs whose name appears in a running mission of the quest log get a gold ring on both map views, found automatically. Decision: [D-023](decisions.md#d-023-quest-npcs-on-the-map-tagged-npcs-named-in-running-missions-matched-live).

### Candidates

Only tags ([T16](#npc-tags-t16)) of the current world whose NPC is shown (in the world and alive): option A of D-023. NPCs the hero has not met never appear, the fog is untouched. Open quests are `QuestLog::Quest` with `section == Mission` and `status == Running`; notes and successful, failed or obsolete quests do not count. A quest names the NPC if its title (`name`) or one of its `entry` texts contains the NPC's `displayName()`; the marker's topic is the title of the first such quest in quest-log order.

### Matching (`MapQuestNpcs`)

[`common/game/mapquestnpcs.h`](../../common/game/mapquestnpcs.h), pure functions, no Tempest or game code, unit-tested (`testMapQuestNpcs`):

- `containsName(text, name)`: whole-word, case-insensitive. Text and names are cp1252, as the game data. Letters are ASCII letters and `ä ö ü Ä Ö Ü ß` (bytes `E4 F6 FC C4 D6 DC DF`), folded by hand (no locale `tolower` on bytes above 127); any other byte is a word boundary (spaces, punctuation, digits, apostrophes, line breaks). "Lares" does not match "Laresto"; "Hakon, der Händler" and "Vatras' tablets" match. A multi-word name ("Lord Hagen") must appear as the same word sequence, with any non-letters between the words; its single words alone do not count.
- `isMatchableName(name, count)`: names shorter than `MinName` (4) bytes, names on the stop list (`isGenericName()`), and names `count` > 1 NPCs of the world share are not matched.
- **Stop list** (`genericNames` in the .cpp, folded cp1252, compared case-insensitively with the whole name): German Arbeiter, Bandit, Bauer, Bäuerin, Bettler, Buddler, Bürger(in), Dieb, Diener, Drachenjäger, Feuermagier, Fischer, Frau, Fremder, Gardist, Gast, Handwerker, Händler, Jäger, Junge, Kind, Knecht, Koch, Lehrling, Leibwächter, Magd, Magier, Mann, Matrose, Miliz, Milizsoldat, Novize, Paladin, Pirat, Ritter, Schatten, Schmied, Schmuggler, Schürfer, Schwarzmagier, Seemann, Sklave, Soldat, Söldner, Stadtwache, Templer, Torwache, Wache, Waldläufer, Wassermagier, Wächter, Wirt; English Apprentice, Beggar, Blacksmith, Bodyguard, Child, Citizen, City Guard, Cook, Craftsman, Digger, Dragon Hunter, Farmer, Farmhand, Fire Mage, Fisherman, Gate Guard, Girl, Guard, Guest, Hunter, Innkeeper, Knight, Laborer, Landlord, Mage, Magician, Mercenary, Merchant, Militia, Militiaman, Novice, Peasant, Pirate, Ranger, Sailor, Servant, Shadow, Slave, Smith, Smuggler, Soldier, Stranger, Templar, Thief, Trader, Warrior, Watchman, Water Mage, Woman, Worker. Ork, Orc and other names under 4 characters fail the length rule.
- `matches(text, name, count)` = `isMatchableName && containsName`.

### Cache (`GameSession`)

`GameSession::mapNpcMarkers()` resolves the tags as before and then calls `updateQuestNpcs()`, which refills `QuestNpcCache` (one topic string per tag index, empty = none) only when its key changes: the world (pointer and name), `World::npcCount()` (NPCs inserted by scripts), `QuestLog::revision()` and `MapNpcs::revision()`. A refill does one pass over the world's NPCs (display name -> count, player excluded) for the uniqueness rule and then, per resolved tag with a matchable name, scans the open quests until one matches. Every other frame only copies the cached flag and topic onto the shown markers (`MapNpcMarker::quest`, `questTopic`); positions stay live. `QuestLog::revision()` is a counter bumped in `add`, `setStatus`, `addEntry` and `load`; it is not saved (no save-format change, `Serialize::Version` unchanged, nothing new in the save: the quest log is already saved).

### View (`DocumentMenu`)

`NpcMarker` carries `quest` and `questTopic` from `npcMarkers()`. Quest markers sort after all other NPC markers, so they are drawn on top. `drawNpcs()` draws, behind the icon, `drawQuestGlow()`: a soft gold disc (radius `r + o × 3.5`, `Color(1, 0.78, 0.15, 0.55)`) and a thin solid gold ring (outer radius `r + o × 2.2`, width `o`, `strokeCircle()`: quads with the winding of `fillCircle()`), with `o` the icon's outline width. The pale hover ring is drawn on top of it as before, so hover and quest stay distinguishable. The icons and kinds are unchanged. **Tooltip:** `Name (kind) - <quest topic>`.

### Debug interface

Each `data.mapNpcs.tags[]` entry has `quest` (bool) and `questTopic` (title of the first running mission naming the NPC, `null` if none); `data.mapNpcs.quest` counts them ([debug-interface.md](debug-interface.md)).

### Limits

- Quests that name the NPC only by a title, a nickname ("the innkeeper"), a German genitive ("Hakons Laden") or another spelling find nobody; an English possessive ("Hakon's", "Vatras'") does match.
- Matching uses the language of the game data: quest texts and display names are both localised, so they agree, but the stop list only knows German and English.
- A name several NPCs of the world share is never matched, also when the quest means one of them. A display name changed by a script after the last refill is matched on the next refill (quest log or tag change).

## Chests (T18)

Containers (`oCMobContainer`) the hero has used are marked while they are still locked or still hold items ([D-022](decisions.md#d-022-map-chests-touched-chests-stored-by-id-lock-and-items-read-live)).

### Store (`MapChests`)

[`common/game/mapchests.h`](../../common/game/mapchests.h), owned by `GameSession` (`mapChests()`), no Tempest or game code, unit-tested: per world (lower-case key) the touched chests `{id, x, z}` in touch order; `touch(world, id, x, z)` (true if new; idempotent; valid ids of 1 to 64 printable ASCII characters, finite positions, at most `MaxPerWorld` = 512 per world), `isTouched()`, `chests()`, `count()`, `revision()`, `clear()`; static `isVisible(locked, items)` (`locked || items > 0`) and `makeId()`.

**Id:** `name:<lower-case vob name>` when the name is non-empty and unique among the world's containers, else `pos:x:y:z` (rounded). See D-022 for the reasoning and limits.

### Save entry `game/mapchests`

Written at the end of `GameSession::save()`, right after `game/mapzones`:

| Field | Type |
| --- | --- |
| world count | `uint32` |
| per world: name | `std::string` |
| per world: chest count | `uint32` |
| per chest: id | `std::string` |
| per chest: x, z | `float`, `float` |

Read only `if(fin.setEntry("game/mapchests"))`: older saves load with no chests. A truncated entry keeps the chests read so far and logs `mapchests: ...`; invalid, duplicate and non-finite entries are dropped. `Serialize::Version` is unchanged; older builds ignore the entry. Lock and items are **not** in this entry: the world save holds them (`Interactive::save/load`).

### Hook and live state

- **Touch:** at the end of `Interactive::attach(Npc&, Pos&)`, where the attach succeeded (`to.attachMode = true`): `npc.isPlayer() && isContainer()` calls `mapChests().touch(world.name(), mapChestId(), x, z)`. A locked chest is touched as well: `onKeyInput` only checks `needToLockpick()` after the hero is attached.
- **Live state:** `Interactive::isLockedNow()` (`!(pickLockStr.empty() || isLockCracked)`, ignores keys in the hero's inventory), `Interactive::itemCount()`, and `Interactive::mapChests(World&)`, which does one pass over the world's containers (`mobsiById`), computes their ids and returns each touched chest with `live`, `locked`, `items` and the live x/z. The map and the debug interface both use it.

### View (`DocumentMenu`)

`hasChests()` is the zone/pin condition (`pinWorld` set: the map view and map items of the hero's world), so both views show chests, only those of the current world. `syncChests()` builds `chestCache` (visible chests, x/z) when the document opens (`chestValid` is reset in `open`) or the store `revision()` changes; nothing searches the world per frame. `drawChests()` runs per page before `drawPins()`: `MapProjection::worldToPage` + `inPage`, `MapView::toScreen`, scissor to the page (`pageClip`). The icon is painter boxes (light outline, brown body, darker lid with a line, gold lock) sized from `pinRadius()` × 0.85, so it follows `MapView::pinScale(zoom)`. No tooltip or label.

### Debug interface

`data.mapChests` = `{count, total, chests: [{id, x, z, locked, items}]}` for the current world: `count` chests shown on the map, `total` touched; `locked` and `items` are `null` when the container was not found. `null` without a world or session. See [debug-interface.md](debug-interface.md).

## Storage (L15-T2)

Decision: [D-024](decisions.md#d-024-map-sidecar-files-pins-shared-per-playthrough-atomic-saves). Player view: [features/map.md](../features/map.md#saves-and-pins).

### Files

Next to the save games (the working dir: the dev run dir, or `~/Library/Application Support/OpenGothic` for the stable app):

| File | Holds | Written |
| --- | --- | --- |
| `save_slot_<n>.sav` | the save game; still has its `game/map*` entries (fog, pins, zones, NPC tags, chests) as before | on save, as a temp file `save_slot_<n>.sav.tmp` renamed over the old one |
| `save_slot_<n>.ogmap` | per-save sidecar: `bind` (which save it belongs to), copies of fog, zones, NPC tags and chests, and the new per-save data: opened map items (`mapitems`), unlocked hints (`hints`), the tracked quest (`tracked`) | on save, after the `.sav` (temp file + rename) |
| `playthrough_<id>.ogmap` | data shared by every save of a playthrough: `pt` (id, writer, time, revision), own `pins`, the one `waypoint` | when the pins or the waypoint change (checked every tick by revision, `GameSession::flushMapShared`, at most every 2 s; the last change is written within 2 s and when the session ends), and on save |
| `playthrough_<id>.ogmap.1` … `.3` | generations: the file as it was before the first write of a session, and again at most every 10 minutes (`.1` newest) | copied before a write; the oldest is dropped only after the copy is complete |
| `playthrough_<id>.ogmap.bak` | the file before the first write after its pins were merged with a save's (adopt, older file) or replaced by a rollback (`install-release.sh`) | copied once, never deleted |
| `save_slot_<n>.ogmap.stale`, `*.ogmap.damaged` | an older sidecar of another save in the slot (or one that could not be read); a file with a damaged or unreadable part | renamed (or copied) before the next save / write, never deleted |

`.stale`, `.damaged` and `.bak` keep 3 generations each (`.stale` newest, then `.stale.2`, `.stale.3`). A new generation is copied (or renamed) to `<name>.tmp` first; only when that worked do the older ones move up and the oldest go, so a full disk or a failed copy costs no old copy (only the temp file is removed, and a failed rotation is retried on the next write). Files are written through a temp file (`<name>.tmp`) that is synced (`F_FULLFSYNC` on macOS, `fsync` elsewhere) and renamed into place; the directory is synced after the rename. A symlinked save or `.ogmap` is replaced by a regular file on the next write, and extended attributes (Finder tags, quarantine) of the old file are not carried over.

**Getting pins back** (deleted by mistake, a bad merge): close the game, then copy `playthrough_<id>.ogmap.1` (or `.2`, `.3`, `.bak`) over `playthrough_<id>.ogmap`. The next load uses it; if it is older than a save that was bound to a later revision, its pins are merged with that save's pins (**older file merged**).

`<id>` is 16 random hex characters, made at New Game; 16 hex characters of the save's fingerprint for a save whose sidecar cannot be used (foreign, unreadable), so loading that save again finds the same file instead of starting another; or `legacy` for saves without a sidecar (OpenGothic before 1.0.6 and other builds): Gothic saves carry no hero identity, so all of them count as one playthrough.

Code: `common/game/mapsidecar.{h,cpp}` (container, `MapBytes` stream), `common/game/mapstorage.{h,cpp}` (paths, save reading with miniz, binding, load rules, playthrough file, commit), `common/game/mapwaypoint.*`, `common/game/mapopeneditems.*`, `common/game/maphints.*` (stores). No Tempest or game code; all of it is compiled into `tests/debuginterface`. `GameSession` owns the stores and calls `MapStorage::planLoad` / `planNewGame` in its constructors and `GameSession::saveSlot` (from `MainWindow`'s save) to save. `MapFog::save()` / `load()` became stream templates so the fog can be written into the sidecar.

### Container

Little-endian, strings as `uint32` length + bytes (the `Serialize` layout), so the stores' `save()` / `load()` templates write the same payload into a section as into the zip entry:

| Part | Layout |
| --- | --- |
| header | `"OGMAP\0\0\0"` · `u16 major` (1) · `u16 minor` (0) · `u32 flags` · `u32 sectionCount` · `u32 crc32` of the 20 bytes before it |
| section | `str id` (1-16 ASCII) · `u16 version` · `u16 flags` (bit 0 `KeepIfUnknown`) · `u32 length` · `u32 crc32` of id..length and the payload · payload |

A damaged header or another major: the file is not used (`Unreadable`; a newer major is `NewerMajor` and never overwritten). A file that exists but cannot be read (permissions, I/O error) is `Unreadable` too, never treated as missing. A section with a bad CRC is dropped, the others are used; the file is then copied to `.damaged` before it is overwritten. Sections are keyed by id and version, and a file never gets two sections with one id: this build uses the first section of a known id with version 1; a known id with a newer version is kept as `<id>~v<version>` (for example `pins~v2`) next to the version 1 this build writes, and written back unchanged. An unknown section with `KeepIfUnknown` is kept and written back unchanged on the next save; without the flag it is dropped. A playthrough file whose `pins` exist only in a newer version is not damaged. All sections are version 1:

| Section | File | Payload |
| --- | --- | --- |
| `bind` | sidecar | `u64 fingerprint` (FNV-1a-64 of the save's raw `header` entry) · `u64 playTime` · `str name` · `str world` · `u32 n` + n × `str` visited worlds · `str writer` (build) · `u64 unixTime` · `str slot` · `str playthroughId` · `u32 playthroughRevision` · `u64 pinsDigest` (of the save's `game/mappins`, independent of the world order) |
| `fog`, `zones`, `npcs`, `chests` | sidecar | as the `game/map*` entries |
| `mapitems` | sidecar | `u32 n` + n × `str` upper-case item instance (`MapOpenedItems`, at most 256) |
| `hints` | sidecar | `u32 n` + n × (`str id` upper case · `str target` · `str world` · `i64 unlocked` world time in ms · `u8 flags`, bit 0 seen) (`MapHints`, at most 4096). Targets: `zone:<id>`, `npc:<INSTANCE>`, `monster:<INSTANCE>@<WAYPOINT>`, `item:<INSTANCE>`, `wp:<WAYPOINT>`; unknown kinds of newer builds are kept on load |
| `tracked` | sidecar | `str name` of the tracked quest or note topic, raw cp1252, empty = none (`MapTrackedQuest`, at most 1024 bytes), then `u8 1` only for a note topic (L32-T1): a quest is stored as before, and a build before L32-T1 reads the name alone and drops it unless a quest of that name runs; written with `KeepIfUnknown`, so older builds with sidecars carry it along |
| `pt` | playthrough | `str id` · `str writer` · `u64 unixTime` · `u32 revision` (+1 per write) |
| `pins` | playthrough | as `game/mappins` |
| `waypoint` | playthrough | `u8 present`, then `str world` · `f32 x` · `f32 z` · `str label` (`MapWaypoint`) |
| `legacypins` | sidecar | as `game/mappins`, no limit per world: the pins the slot's `.sav` had when this build first saved over a slot without a sidecar (a save from before 1.0.6), or over a slot whose sidecar belongs to another save and whose pins differ from the ones that sidecar recorded (an older build saved there since); also the pins a union left out over the limit. Carried along on every later save of the slot. A `legacypins` of a newer version is kept as `legacypins~v<n>` and never read as version 1 |

### Load rules

`MapStorage::planLoad` decides from the save, its sidecar and the playthrough file. It **never writes a file**: a session that only loads leaves the saves dir byte-identical (unit-tested with sha256 of every file).

| Sidecar state | When | Per-save data | Playthrough |
| --- | --- | --- | --- |
| `bound` | `bind.fingerprint` = fingerprint of the save | sidecar sections on top of the `.sav` entries | `bind.playthroughId` |
| `stale-adoptable` | another writer saved later in the same game: save playtime ≥ `bind.playTime`, `bind`'s worlds are a prefix of the save's, and the save's own time (`pcTime`, local) is not more than a day before `bind.unixTime` (1.0.5 saved over the slot, or a crash between the two renames; an old `.sav` put back by hand is not adopted) | sidecar sections, but the `.sav` entry wins where it exists | `bind.playthroughId` |
| `stale-foreign` | another game in the slot; also a `stale-adoptable` save whose pins share none with the playthrough file's (both non-empty): another game after all | `.sav` only | the save's own id (from its fingerprint) |
| `none` | no sidecar (old save) | `.sav` only | `legacy` |
| `unreadable` | damaged, newer major, no `bind`, cannot be read | `.sav` only | the save's own id (from its fingerprint) |

A save in a foreign or unreadable state gets its own playthrough id with the save's own pins the first time (later loads of it use that file): it never touches the shared pins of `legacy` or of another playthrough.

Pins, the rule is **when in doubt, keep pins** (a pin kept by mistake costs a click, a lost one cannot be undone). First match:

| Source | When | Pins |
| --- | --- | --- |
| **zip seed** | foreign / unreadable (the save's own id) without a file yet, or a bound save whose playthrough file is missing | the loaded save's pins |
| **adopted stale** | `stale-adoptable` and the save's pins digest differs from `bind.pinsDigest` (the older build changed them), with at least one pin in common with the file (none: `stale-foreign`, see above) | the union of the playthrough file's pins and the save's; the file is copied to `.bak` before the next write |
| **older file merged** | the playthrough file's revision is lower than `bind.playthroughRevision` (a backup or a rollback put an older file back) | the union of the file's pins and the save's; `.bak` as above; the next write continues after the save's revision |
| **playthrough file** | a valid playthrough file | its pins |
| **legacy union** | `legacy`, and `playthrough_legacy.ogmap` exists but is damaged or unreadable, or saves bound to `legacy` exist without the file | the union of all sidecar-less saves, saves bound to `legacy`, the `legacypins` of every sidecar (whichever playthrough it belongs to), and the loaded save; the rebuilt file continues after the highest revision those saves name, so they read it without another merge |
| **legacy seed** | `legacy` without a playthrough file and without saves bound to it (the first start of 1.0.6) | the pins of the sidecar-less `save_slot_<n>.sav` (or the loaded save) with a `game/mappins` entry and the highest playtime, ties by the newer save time, then the file name |
| **empty** | none of the above has pins | none |

A union (`MapStorage::mergePins`) keeps every pin of the first set, then adds the pins of the second that are not already in it (same world, case-insensitive, same position bit for bit, same type and label, read as `MapPins::load` reads them: an unknown type is a note, labels clamped, pins off the map dropped). It stops at 200 per world (`MapPins::MaxPerWorld`) with the playthrough file's pins first (they stay in the `.bak` as well); the save's pins left out go into the `legacypins` of the next save's sidecar and are logged (`; N merged pin(s) over 200 per world left out`). A legacy union leaves them in their saves. The waypoint comes only from the playthrough file. A damaged playthrough file is renamed to `.damaged` before the next write; one of a newer major is read-only for this session.

One log line per load, for tracing a "my pins are gone" report: `mapstorage: load save_slot_4.sav: sidecar=none playthrough=legacy pins=legacy seed from save_slot_2.sav (12 pins)`. New Game logs `mapstorage: new game: playthrough=<id> pins=empty (0 pins)`. The legacy seed stays in memory until the first pin change or save, which writes `playthrough_legacy.ogmap`. Merges add `; the playthrough file is kept as .bak on the next write`, a union adds `of N saves`, a new id adds `(new playthrough)` (or `(playthrough of this save)` when its file exists), a stale slot with no pin in common adds `; no pin in common with playthrough <id>: another game, that file is left alone`.

**Known limit: deleted pins come back from a stale slot.** A union cannot tell a pin deleted on this build from one added by an older build, and deletions are not recorded (no tombstones: they would have to outlive every save and generation, and an older build that never sees them would still write the pin back). So a pin deleted here returns when a slot that an older build saved over after the deletion is loaded (**adopted stale**). It ends with the next save into that slot: the sidecar is then bound to the new `.sav` with its pins digest, the slot loads as `bound`, and the playthrough file wins. Loading a stale slot and leaving without saving into it repeats the union on the next load.

### Save (`GameSession::saveSlot`)

1. `GameSession::save()` writes the complete save game to `save_slot_<n>.sav.tmp` (an exception removes it; the old slot is untouched).
2. `MapStorage::commitSave` syncs the temp file and reads it back: the header is parsed and the whole zip is checked (`mz_zip_validate_archive`, every entry's CRC). A save that fails is removed and the save fails, old slot unchanged. Then it writes the playthrough file (revision + 1) and builds the sidecar: `bind` from the temp file's header, the seven per-save sections, the kept sections, `legacypins` (from the old sidecar, or the slot's `.sav` pins when the slot had no sidecar; with an old sidecar of another save, also the slot's `.sav` pins unless their digest is the one that sidecar recorded).
3. The sidecar goes to `save_slot_<n>.ogmap.tmp` (synced), the `.sav.tmp` is renamed over the `.sav`, an old sidecar that was not bound to the replaced save is renamed to `.ogmap.stale`, one with a damaged section is copied to `.damaged`, the sidecar temp file is renamed into place and the directory is synced.

If the sidecar or the playthrough file cannot be written, the `.sav` is still saved, the old sidecar is neither overwritten nor moved to `.stale`, and the error is logged (`mapstorage: … map data not saved: …`), shown in game as "Map data not saved" and reported in `data.mapStorage.mapDataSaved` / `lastError`. A failed write of the shared pins between saves does the same, once until a write succeeds again.

A crash between the two renames leaves the new `.sav` with the previous sidecar, which then loads as `stale-adoptable`. A leftover `.tmp` is ignored by loads and overwritten by the next save. Save failures are thrown into the loading thread and logged there (as before).

### Compatibility

`Serialize::Version` stays 55 and the `.sav` keeps all `game/map*` entries, so 1.0.5 and older read every save of this build, including the current pins. They ignore the `.ogmap` files and never write them; a slot they save over loads here as `stale-adoptable` (same game) or `stale-foreign`. What 1.0.5 cannot see: the waypoint, opened map items, hints and the tracked quest. `install-release.sh` backs up and restores the `.ogmap` files and their kept copies with the saves; a rollback keeps the current playthrough file as `.bak` ([release.md](release.md#install-and-roll-back-user-only-install-releasesh)).

### Debug interface

`data.mapStorage` = `{sidecar, playthrough, revision, pinSource, seedSlot, pinsTotal, mapDataSaved, lastError, waypoint, openedMapItems, hints}` ([debug-interface.md](debug-interface.md)); the tracked quest is in `data.mapQuests`, the tracked note topic in `data.mapNotes`. `remove_map_pin {all: true}` removes every pin of the current world; the `release-review` flow uses it before and after its pin scenarios, because pins now outlive a reload of the dev save.

## Hint markers (L15-H3)

What is marked and where: [hints.md](hints.md#map-markers); only hints of the [tracked quest](#quest-list-l25-t1) or the people and places of the [tracked note topic](#general-information-l32-t1), and the pending hint. `GameSession::mapHintMarkers()` caches the list by world, hint store revision, NPC count, pending id (and whether the map is open for it), tracked quest or topic and quest log revision and rebuilds it after at most 1 s; NPC positions are read live on every call through the NPC id (checked against the instance). Finding an NPC is one pass over `npcCount()` per NPC target on rebuild, not per frame.

`DocumentMenu`: `drawHintMarkers()` runs per page after `drawNpcs()` and before `drawPins()`, so it is above the fog and zone shading, clipped like pins, and pins and the waypoint stay on top and keep the pointer. A zone marker is drawn 2.4 marker radii above the zone's label point so the name stays readable. It draws a magenta ring (pulsing, with repaints, only for the pending hint while its map is open) around the icon of the kind; it never reads or writes fog or zone discovery. `hoveredHint()` gives the `Hint: <name>` tooltip unless a pin, the waypoint, the picker, the quest list or a popup is under the pointer. `focusPendingHint()` is called at the end of `show()` and uses [`focusOn()`](#click-to-zoom-and-sub-map-l15-t4); `hintView` remembers the view it set, so Esc closes the map while the view is still that one.

Zone areas (L15-T7b, [hints.md](hints.md#areas)): `drawHintAreas()` runs per page after the fog and before `drawZones()`, so zone names, chests, NPCs, markers and pins lie on top. It fills the cached triangles of each outline (winding fixed per triangle, as `drawZoneShade()`) and strokes the edges; it uses no selection, so the click-to-zoom selection and hover work as before.

## Quest list (L25-T1)

[D-035](decisions.md#d-035-the-map-shows-the-hints-of-one-tracked-quest). A panel on the left of the map lists the running quests; the one that is tracked decides which [hint markers](hints.md#map-markers) show.

**State** (`GameSession`): `mapQuests()` = the quest log entries of section Mission with status Running, newest first, each with its number of unlocked hints (`hints`) and how many of them have a target in the current world (`hintsHere`); cached by world, hint store and quest log revision. `trackQuest(name)` sets the one tracked quest (only a running one; empty = none), `trackedQuest()` returns it and first drops it when the quest log changed and the quest no longer runs (checked every tick, so also with the map closed). The name is the only id a quest has. It is stored in the sidecar section `tracked` ([storage](#storage-l15-t2)): per save, `Serialize::Version` unchanged, no write between saves.

**Panel** (`DocumentMenu`, hand-drawn like the picker, no child widgets):

| Function | Does |
| --- | --- |
| `hasQuestList()` | only on maps of a world of the hero (map view or map item); never on letters |
| `listLayout()` | panel, row height and the lines of both sections (`MapListPanel::layout()`). In the free space left of the map, 170 to 260 px x interface scale wide; without enough room it lies over the map's left edge. Zooming and panning do not move it off the left side |
| `listAt()` | what is under a point (`MapListPanel::Hit`): the section and a row, its header (`Header`), the rest of the panel (`Panel`) or nothing (`None`) |
| `listPress()` | header: fold or unfold that section; a row: track it, or stop if it is the tracked one. Closes an open icon picker and keeps a typed label, as any click outside the picker |
| `drawLists()`, `drawList()` | panel, then per section its header and rows with the name (cut with `...`, full name as tooltip) and a badge: the number of hints here, `elsewhere` (hints only in other worlds) or a dimmed `no hints`; the tracked row is gold; a scroll bar when not all rows fit. Folded, the header names the tracked entry |

**Input.** The panel comes after the delete dialog, the context menu and the whole icon picker, and before pins and the map: a press on it never starts a drag, places nothing and opens no menu; a map press released over it does nothing; the wheel over a section scrolls that one (three rows per notch, nothing while folded) instead of zooming; hovering it hovers nothing below. It is not in the Esc order (Esc never folds it). Whether a section is folded lasts until the game is closed and is not saved; the scroll positions reset when a map opens.

## General information (L32-T1)

[D-036](decisions.md#d-036-journal-topics-show-their-people-on-the-map). The second section of the same panel lists the note topics of the quest log whose entries are about people or places. Which targets an entry has comes from the [`#note` lines](hints.md#link-notes) of the hint table.

**State** (`GameSession`): `mapNotes()` = the topics of section Note with at least one learned entry that has targets, newest first, each with the number of such entries (`entries`) and how many have a target in the current world (`entriesHere`); cached by world and quest log revision. `trackNote(name)` and `trackedNote()` work as `trackQuest()` and `trackedQuest()`. Both share one `MapTrackedQuest`, which also holds the kind, so only one is tracked and a quest and a topic of the same name are never mixed up. A tracked topic is dropped when the quest log does not have it (another save); without the hint table it stays but marks nothing. Rules: [`common/game/mapnotetopics.h`](../../common/game/mapnotetopics.h).

**Markers.** `mapHintMarkers()` adds the targets of every learned entry of the tracked topic, never more than the player has read. Positions, areas, merging and drawing are those of [hint markers](#hint-markers-l15-h3); a dead or absent NPC has no position and draws nothing. The panel badge counts entries, not markers.

**Panel.** [`common/ui/maplistpanel.h`](../../common/ui/maplistpanel.h) holds the rules for both sections: lines, hit test, scrolling. Each section has its own fold state and scroll position. When not all rows fit, each gets half of the lines, and one that needs less leaves the rest to the other. An open section always keeps one row, so both headers can be reached in a low window. An empty section says so in one dimmed line.

## Context menu and waypoint (L15-T3)

D-026. A left click on an empty spot places nothing; a right click opens a small hand-drawn menu (state, layout, cell hit test and draw like the picker; no Tempest child widgets) at the click:

| Target | Items |
| --- | --- |
| empty parchment | `Pin` (places a pin and opens the picker), `Waypoint` (sets the waypoint) |
| pin | `Remove pin` (asks first) |
| waypoint flag | `Remove waypoint` |

Every pin delete path (picker `X`, Delete/Backspace, menu) goes through `requestRemovePin()`, which opens a modal dialog `Delete pin?` with `Delete` and `Cancel`. Esc closes dialog, menu, picker, map in that order. Dragging, zooming and the wheel close the menu. The 200-pin cap stays.

The waypoint is the `MapWaypoint` of [storage](#storage-l15-t2), drawn after the pins (teal flag on a pole over a small diamond, 1.6x pin size, tooltip `Waypoint`). `GameSession::updateMapFog()` (1 s tick, map open or not) calls `MapWaypoint::isReached(world, x, z)`: same world and x/z distance at most `ReachedRadius` = 1500 units (15 m) clears it; `flushMapShared()` writes the change within 2 s.

## Click to zoom and sub-map (L15-T4)

D-028. A left click on the map (`leftClickMap()`, reached only for a click on the map that no pin, picker, menu or dialog took) zooms to the clicked area and highlights it. Nothing new is persisted: the selection and the sub-map are view state (the one saved effect is the opened-items writer, below).

### Pure parts (unit-tested in `tests/debuginterface`)

- `MapView::fitRect(view, target, margin)` ([`mapview.h`](../../common/ui/mapview.h)): `zoom = min(view.w / target.w, view.h / target.h) / (1 + margin)` clamped to 1..4 (`MaxZoom` stays 4: a small zone stops at 4x), centre = the target centre as a fraction of the view, then `clamp()`, so a zone at the map edge still fills the view. An empty view or target and non-finite values change nothing and return false. The click uses margin 0.2.
- [`common/game/mapitemrects.h`](../../common/game/mapitemrects.h): `worldMapItems[]` (moved here from `gamescript.cpp`, same content), `zoneBounds()` (world bounding box of an outline), `covers(item, zone)` and `forZone(zone)`: a zone belongs to a map item when the item is partial (`whole == false`) and the zone's bounding box lies inside the item rectangle. Only `ItWr_Map_NewWorld_City` qualifies, with the six `city_*` quarters; `city_woods`, the lighthouse and all farms lie outside. Whole-world items never count.

### `DocumentMenu`

State: `selection` (the selected area as a world polygon: a zone outline or a rectangle), `selectedZone` (index into `MapZones::all()`, -1 for a rectangle), `parent` (the world map's `Show`, view and selection while a sub-map is shown) and `subMap` (upper-case item instance).

| Function | What it does |
| --- | --- |
| `leftClickMap(pos)` | `zoneAt(pos)` (discovered zones only, the smallest wins); none: nothing. The selected zone while zoomed: nothing. Else `showSubMap(zone)` and `focusOn(zone, true)` |
| `showSubMap(zone)` | `MapItemRects::forZone`, and `GameSession::mapOpenedItems().contains(ITEM)`, and the current document is not that item's rectangle already; then `GameScript::captureMapItem()` (the use function of the item in `Gothic::captureDocument()`, the hero need not own it; `mapView = true`, `fog` and `fogRegions` as `playerWorldMap()`; `playerWorldMap()` calls it too). The script's bounds must equal the table's rectangle. Then the world map document, view and selection go to `parent`, `document` is replaced, `fogValid = false`, view reset, popups closed. The pins, `pinWorld` and the hero arrow stay. Any failure: plain zoom |
| `focusOn(target, highlight)` | **public, for map hints (H3)**: `FocusTarget::ofZone(id)` (a zone of the displayed world, discovery not checked) or `ofRect(x, z, w, h)` (world rectangle, either sign). Bounding box through `worldToPage()` on the first page, clipped to the page, then `fitRect()`; with `highlight` the area becomes the selection, without it a selection is cleared. Never switches to a sub-map, never reads discovery or opened-item state, closes the popups. False when no map is open, the zone is unknown or the box lies outside the page. The jump is immediate (no easing) |
| `backStep()` | Esc without popup: in a sub-map `popSubMap()` (document, view and selection of the parent, `fogValid = false`); else zoom or selection: clear and `view.reset()`; else false and Esc closes the map. Popups are closed first by the existing Esc code |
| `resetView()` | Home and the double click: `popSubMap()`, clear the selection, `view.reset()`; never closes |

Drawing: `highlightPoly()` is the selection, else the hovered zone; `drawZoneShade()` and `drawZones()` use it. A selection darkens the page outside it by 0.38 (hover: 0.12) and draws a dark 5 px outline under the bright 2 px edge; its label is placed first. Panning, wheel and +/- keep the selection. A double click only counts on parchment outside every discovered zone, so the click that zoomed to a zone is never undone by its own second click; a click while a menu or the confirmation is open only closes it (`popupPress()`).

### Opened items

`Inventory::use()` calls `GameScript::mapItemName(cls)` after running a map item's use function for the hero and adds the name to `GameSession::mapOpenedItems()` (`MapOpenedItems`, [storage](#storage-l15-t2); saved with the sidecar section `mapitems`). The M key view, `open_document` and `captureMapItem()` do not add anything.

### Debug interface

`data.mapZoom` and `map_click`'s `zoom` are `{level, centerU, centerV, selectedZone, selected, subMap, parent}`; actions `map_focus` (`focusOn`), `map_back` (the Esc or Home key press) and `map_opened_item` (`add` / `clear` on the same store). See [debug-interface.md](debug-interface.md).

## Unveiled NPCs (L15-T5)

Opened map items mark the friendly NPCs of their area on both map views, met or not. Decision: [D-029](decisions.md#d-029-opened-map-items-unveil-friendly-npcs-derived-never-stored). **Nothing is persisted**: no zip entry, no sidecar section, `Serialize::Version` stays 55, a load never writes; the result is computed from `MapOpenedItems` (sidecar section `mapitems`, [D-024](decisions.md)) and the NPCs of the current world.

### Rules (`MapUnveil`, unit-tested in `testMapUnveil`)

[`common/game/mapunveil.h`](../../common/game/mapunveil.h), pure, no Tempest or game code:

- `itemsFor(world, opened)`: the entries of `MapItemRects::worldMapItems` of that world (case-insensitive) whose upper-case name is in the opened set.
- `covers(item, x, z)`: whole-world items cover everything; partial ones their rectangle (corners normalised with min/max, edges inclusive, x and z only). `coveredByAny` is the union of several items. The only partial item in Gothic II is `ItWr_Map_NewWorld_City` (-6900, 11800, 21600, -9400).
- `eligible(facts)`: not the hero, `Npc::isHuman()`, not `Npc::isMonster()`, not dead, not hostile (`Npc::isEnemy(hero)`, the live attitude; neutral NPCs count; down and unconscious NPCs stay shown).

### `GameSession::mapUnveiledNpcs(tagged)`

One pass over `World::npcById(0..npcCount())` of the **current world only** (other worlds are not loaded, so nothing is known about their NPCs; there is no cross-world list). The result list is cached (`UnveiledCache`) and refilled when its key changes: world (pointer, name), `World::npcCount()`, `MapOpenedItems::revision()`, `QuestLog::revision()`, or after one second (hostility and positions drift). Every call re-checks the dead flag of the cached NPCs and returns live `Npc*`, so positions are live. NPCs that are the shown NPC of a tag marker (`mapNpcMarkers()`) are left out: a tagged NPC keeps its tag kind, enemy tags stay tags, and no NPC gets two markers. Several NPCs sharing one instance are separate unveiled markers (the tag path keeps its first-NPC-per-instance rule).

### Quest ring

The unique-name rule is the one of [T17](#quest-npcs-t17): `GameSession::questTopicOf()` (extracted from `updateQuestNpcs()`, same Mission/Running rule) is applied to each cached unveiled NPC with the name counts of the world (`npcNameCounts()`), when the cache refills. The "only NPCs the hero has met" limit of T17 is relaxed for unveiled NPCs.

### View and debug interface

`DocumentMenu::npcMarkers()` appends one `NpcMarker` (`unveiled = true`, kind friendly, `instance` = `@<address>` as hover key) per unveiled NPC; the icon, ring and sort order are the existing ones, the tooltip is the name. `data.mapNpcs` gains `tagged`, `unveiled`, `unveiledQuest` and `unveiledNpcs[]` (`{instance, name, x, z, quest, questTopic, unveiled}`); `tags[]` and the other fields are unchanged ([debug-interface.md](debug-interface.md)).

### Measured counts

Dev save 20 (hero in Xardas' tower, Gothic II NotR): `ItWr_Map_NewWorld` opened -> 297 unveiled markers in the whole world; `ItWr_Map_NewWorld_City` only -> 158; no item -> 0. By city zone polygon (whole-world item): harbour 45, upper quarter 37, lower town 23, market 17, barracks 16, temple 7, so no quarter passes the 60-marker mark and generic names are **not** de-duplicated (Gate Guard, Knight, Citizen share names but every NPC keeps its own marker).
