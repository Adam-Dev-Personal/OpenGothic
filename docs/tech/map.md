# World map: implementation

Player-facing behaviour: [features/map.md](../features/map.md). Decisions: [D-005](decisions.md#d-005-world-map-with-fog-of-war-pins-and-markers), [D-011](decisions.md#d-011-map-view-without-a-map-item-read-from-the-items-script), [D-014](decisions.md#d-014-fog-of-war-cells-in-an-optional-save-entry), [D-015](decisions.md#d-015-own-map-pins-in-world-coordinates-and-an-optional-save-entry).

| Part | Status |
| --- | --- |
| T2a: map key opens the current world's map (no item needed) | done (this page) |
| T2b: fog of war, visited areas in the save game | done (this page) |
| T2c: own map pins with icons and labels | done (this page) |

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
| `drawFog()`, `updateFog()` | draw the fog texture on one page rectangle; rebuild it when the fog store changed |
| `drawPlayer()` | draws the hero arrow on one page rectangle from position and rotation; overlays such as fog and pins are drawn per page before it |
| `pageLayout()` | the page rectangles (and backgrounds) in widget pixels; used by painting and by the mouse handlers, so both agree ([own pins](#own-map-pins-t2c)) |
| `close()` | for item and script documents ends the hero's map/reading interaction (`setInteraction(nullptr)`); the map view set none and skips it |

Closing: Esc, the Inventory action and the Map action on key press; right mouse button (`mouseDownEvent()`). Other clicks are swallowed while the view is open. This applies to every document, not only the map view. On maps with pins, the pin UI takes some input first: right click on a pin, Esc while the picker or the label editor is open ([own pins](#own-map-pins-t2c)).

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

- `updateFog()` builds a small RGBA texture with one texel per cell that intersects `wbounds` (about 124 × 93 for Khorinis), oriented like the page (rows follow `wbounds.h`, which is negative in G2). It only runs when the document was shown again or `MapFog::revision()` changed, so there is no per-pixel work per frame.
- Explored cells and cells in a partial map region are transparent. Unexplored cells are dark parchment (RGB 41, 31, 20) with alpha up to 0.88; cells next to explored ones get less alpha, and bilinear sampling of the stretched texture blurs the cell edges, so the border fades over about two cells.
- The texture is drawn as one rectangle over the page with texel coordinates computed from `wbounds`, so the grid is clipped exactly to the page.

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

On load, `GameSession(Serialize&)` reads it only `if(fin.setEntry("game/mappins"))`; a missing entry (saves of older builds) loads with no pins. A truncated entry keeps the pins read so far and logs `mappins: ...`; it never fails the load. Unknown type values become notes, labels are clamped, pins beyond 200 per world are dropped. There is no id field: the index is the id. `Serialize::Version` is unchanged; builds without T2c ignore the entry (checked with the T2b build, see the T2c PR).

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

- Left click: a picker cell (6 types, `Aa` = label, `X` = delete) acts on the selected pin; otherwise an open picker closes (a label being typed is kept) and the click selects a pin within the hit radius (pin radius 7 px plus 4 px, times the UI scale) or, with no picker open before, places a new pin at the clicked world position if the point is inside a page and the world bounds. A full world (200) places nothing.
- Right click: on a pin deletes it; with the picker open closes the picker; otherwise closes the document as before (T2a).
- Keys (`keyDownEvent()`): the label editor takes every key (Return commits, Esc cancels, Backspace deletes, whitelisted characters from `KeyEvent::code` are added). With the picker open, Esc closes it, and Return or a label character starts the editor. Delete or Backspace removes the selected pin, else the hovered one. Everything else behaves as before (Esc, Inventory and Map close the document).

### Draw order

Per page in `paintEvent()`: background, text, fog (`drawFog()`, map view only), pins (`drawPins()`, clipped to the page), hero arrow (`drawPlayer()`). After all pages: the picker (`drawPicker()`: dark panel, one cell per icon plus `Aa` and `X`, a text row with the label being typed or the type and label) and the hover tooltip (`drawTooltip()`). The icons are simple shapes drawn with `Painter::drawTriangle()` in flat colours with a dark outline (gold coin, blue book, brown chest, green diamond, red triangle, paper sheet), no textures. Type names in the tooltip and picker are German (Händler, Lehrer, Truhe, Auftrag, Gefahr, Notiz).
