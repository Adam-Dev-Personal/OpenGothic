# World map: implementation

Player-facing behaviour: [features/map.md](../features/map.md). Decisions: [D-005](decisions.md#d-005-world-map-with-fog-of-war-pins-and-markers), [D-011](decisions.md#d-011-map-view-without-a-map-item-read-from-the-items-script).

| Part | Status |
| --- | --- |
| T2a: map key opens the current world's map (no item needed) | done (this page) |
| T2b: fog of war, visited areas in the save game | planned |

## Map key flow

`PlayerControl::onKeyReleased()` handles `KeyCodec::Map` (Gothic.ini `keyShowMap`, default M) on key **release**:

1. `GameScript::playerHotKeyScreenMap()` runs the script hotkey `player_hotkey_screen_map` (Gothic I: `playerHotKeyScreenMap_G1`). If it returns a map item (`> 0`) that the hero carries, the engine uses that item as before: the hero plays the map animation and the item's use function shows the map (**item view**). Unchanged.
2. Otherwise, and only when no dialog is running (`Gothic::isInDialog()`), `GameScript::playerWorldMap()` opens the **map view** of the current world without an item.

The key only reaches `PlayerControl` when no UI consumed it: menus, inventory and the document view take the key first (`MainWindow::keyDownEvent()` / `keyUpEvent()`), so the map cannot open over them. Dialogs ignore M, hence the explicit dialog check.

Opening on release and closing on press keeps one press from doing both: the press that closes the view is routed to `DocumentMenu`, and so is its release (`uiKeyUp == &document`), so the release never reaches `PlayerControl` and never reopens the map.

## Map view without an item

`GameScript::playerWorldMap()`:

1. Picks the map item for `World::name()` from a fixed table (below). Gothic I, and worlds not in the table, get no map view.
2. Initialises a temporary `zenkit::IItem` from that instance (`vm.init_instance`) to read its use function (`on_state[0]`). `init_instance` binds the instance symbol to the temporary item, so the previous binding is restored right after.
3. Runs the use function with `self` = hero inside `Gothic::captureDocument()`. While a capture is active, `Gothic::doc_show()` (the `Doc_Show` external) moves the document into the capture instead of emitting `onShowDocument`. Everything else (`Doc_CreateMap`, `Doc_SetPage`, `Doc_SetLevel`, `Doc_SetLevelCoords`) runs as usual, so texture and world coordinates come from the game's own scripts.
4. Restores the script variable `PlayerMapInstance`: the G2 use functions call `B_SetPlayerMap(<item>)` when `self` is the player, and `player_hotkey_screen_map` prefers that remembered map. Without the restore, opening the map view would change which map item the hotkey picks later, and the value would end up in the save game.
5. Accepts the result only if `Doc_SetLevel` matched the current world (`showPlayer`) and the coordinates are non-empty; then sets `DocumentMenu::Show::mapView` and emits `Gothic::onShowDocument`, the same signal script documents use.

No item is created in the world or the inventory, nothing is consumed, no animation starts and no interaction is set. If anything does not match (unknown world, missing instance or use function, mod scripts that do not call `Doc_Show`), the key does nothing.

### Map items per world (Gothic II NotR)

The most complete map of each world, read from `GOTHIC.DAT` (symbol table and use functions):

| World (`World::name()`) | Map item | Texture | `Doc_SetLevelCoords` (left, top, right, bottom) |
| --- | --- | --- | --- |
| `newworld.zen` (Khorinis) | `ItWr_Map_NewWorld` | `Map_NewWorld.tga` | -28000, 50500, 95500, -42500 |
| `oldworld.zen` (Valley of Mines) | `ItWr_Map_OldWorld` | `Map_OldWorld.tga` | -78500, 47500, 54000, -53000 |
| `addonworld.zen` (Jharkendar) | `ItWr_Map_AddonWorld` | `Map_AddonWorld.tga` | -47783, 36300, 43949, -32300 |
| `dragonisland.zen` (Irdorath) | none | | |

Partial maps not used as background: Khorinis `ItWr_Map_NewWorld_City`, `_Ornaments_Addon`, `_Dexter`, `ItWr_Map_Shrine_MIS`, `ItWr_Map_Caves_MIS`, `ItWr_Map_OrcElite_MIS`, `ItWr_ShatteredGolem_MIS`; Valley of Mines `ItWr_Map_OldWorld_Oremines_MIS`; Jharkendar `ItWr_Addon_TreasureMap`. These are the same per-world lists the scripts' `B_GetBestPlayerMap` and `player_hotkey_screen_map` use; T2b can use them to decide whether the hero owns a map of the current world.

The texture and coordinates are listed for reference only; the engine reads them from the scripts at run time, so mods that change a map's use function are followed automatically.

## Document view (`DocumentMenu`)

| Member | Meaning |
| --- | --- |
| `Show::showPlayer`, `Show::wbounds` | set by `Doc_SetLevel` / `Doc_SetLevelCoords`; the hero arrow is drawn when `showPlayer` is set |
| `Show::mapView` | the document is the map view opened by the map key, not by an item or script |
| `drawPlayer()` | draws the hero arrow on one page rectangle from position and rotation; overlays such as fog are drawn per page before it |
| `close()` | for item and script documents ends the hero's map/reading interaction (`setInteraction(nullptr)`); the map view set none and skips it |

Closing: Esc, the Inventory action and the Map action on key press; right mouse button (`mouseDownEvent()`). Other clicks are swallowed while the view is open. This applies to every document, not only the map view.

`wbounds` keeps the script's orientation: G2 maps pass `top > bottom`, so `wbounds.h` is negative and the arrow math works with it.

## Debug interface

The view is shown through `Gothic::onShowDocument`, so the debug interface reports state `document` with `kind: map` (`DebugProtocol::isMapBounds`: non-zero width and height, which also holds for the negative `wbounds.h` of G2 maps). The `open_map` action follows the map key: the hero's map item if the script picks one, otherwise `GameScript::playerWorldMap()` ([debug-interface.md](debug-interface.md)). T2b adds a `fog` param.

## For T2b (fog of war)

- Add a `fog` flag next to `mapView` in `DocumentMenu::Show`; set it in `GameScript::playerWorldMap()` when the hero owns no map of the current world.
- Draw the fog per page in `DocumentMenu::paintEvent()` before `drawPlayer()`, using `wbounds` to map world to page coordinates.
- Visited areas need save-game storage; nothing is stored in T2a.
