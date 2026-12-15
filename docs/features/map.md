# World map

## Status

**In progress** (task T2, after the [mouse cursor](mouse-cursor.md)). Built in three phases; phase 1 (T2a and T2b) is done:

| Phase | Part | Status | Adds |
| --- | --- | --- | --- |
| 1 | T2a | done | M opens the map of the current world with your position, even without a map item |
| 1 | T2b | done | fog of war over unexplored areas |
| 2 | | planned | own pins |
| 3 | | planned | automatic trader, teacher and point-of-interest markers |

Details on this page may change while the feature is built; the page is updated with each phase.

## What it does

### Phase 1: map and fog of war

- Press **M** to open the map of the world you are in: Khorinis, the Valley of Mines or Jharkendar. *(T2a, done)*
- Your position and facing are shown on the map as an arrow. *(T2a, done)*
- You do not need a map item. Without a map of the world you are in, M shows that world's map straight away, without the unfolding animation, and covers the areas you have not explored yet with fog of war. *(T2a, T2b)*
- Exploring reveals the map: everything within about 30 m of your hero is uncovered as you walk around (checked about once per second). *(T2b)*
- Buying or finding the map of the world reveals everything: with a map of the whole world (for example the Khorinis map from the cartographer, or a mission map of Khorinis), M uses that item as in the original game, so the hero unfolds it and the full map is shown without fog. *(T2b)*
- Partial maps reveal only their region: with the Khorinis city map (and no map of the whole island), the fog view shows the city uncovered in addition to the areas you explored. The city map itself can still be read from the inventory. *(T2b)*
- Maps of other worlds do not help: in the Valley of Mines with only the Khorinis map, M shows the valley with fog. *(T2b)*
- The explored areas are saved with your game, separately for each world. Each save has its own fog; saves made before this feature start with an empty fog (only the area around your hero is revealed again). *(T2b)*
- Opening the map changes nothing in your inventory. *(T2a)*

### Phase 2: own pins

- Click on the map to set your own pin; use pins to mark places you want to come back to.
- Pins are stored in the save game, so each save has its own pins.

### Phase 3: automatic markers

- Traders, teachers and other points of interest are marked automatically.
- Markers appear only when your hero owns the map item for that world.

## Controls

| Input | Effect | Phase |
| --- | --- | --- |
| M | open the map of the current world; press again to close it | 1 |
| Esc, Tab (inventory key) | close the map | 1 |
| Right click | close the map | 1 |
| Mouse click on the map | set a pin | 2 |

M is the default of *Map* in *Settings -> Controls* (`keyShowMap`); a different binding works the same way. The map opens when you release the key. It does not open during a dialog or while a menu or the inventory is open. Alt/Option cannot be used for the map ([mouse cursor](mouse-cursor.md#controls)).

Further controls (removing pins, zoom, scrolling) are defined when the phases are built.

## Settings

None yet.

## Known limitations

- The Irdorath island (chapter 6) has no map in the game, so M does nothing there. The same applies to worlds of mods that are not Khorinis, the Valley of Mines or Jharkendar.
- If your hero carries a map of the whole world, M shows the map the game's script picks (usually the last map you used), which may be a mission map. This is the original behaviour.
- Selling or losing the city map hides the city again unless you explored it yourself.
- Saves with fog can still be loaded by OpenGothic builds without this feature; those builds ignore the fog, and saving there drops it.
- With a map item, M may do nothing in situations where the hero cannot use items (for example while swimming), as in the original game.
- Gothic I: unchanged; M only opens the world map item, as before.

Decisions: [D-005](../tech/decisions.md#d-005-world-map-with-fog-of-war-pins-and-markers), [D-011](../tech/decisions.md#d-011-map-view-without-a-map-item-read-from-the-items-script), [D-014](../tech/decisions.md#d-014-fog-of-war-cells-in-an-optional-save-entry).
