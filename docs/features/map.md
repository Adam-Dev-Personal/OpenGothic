# World map

## Status

**In progress** (task T2, after the [mouse cursor](mouse-cursor.md)). Built in three phases; phase 1 is split into T2a and T2b:

| Phase | Part | Status | Adds |
| --- | --- | --- | --- |
| 1 | T2a | done | M opens the map of the current world with your position, even without a map item |
| 1 | T2b | planned | fog of war over unvisited areas |
| 2 | | planned | own pins |
| 3 | | planned | automatic trader, teacher and point-of-interest markers |

Details on this page may change while the feature is built; the page is updated with each phase.

## What it does

### Phase 1: map and fog of war

- Press **M** to open the map of the world you are in: Khorinis, the Valley of Mines or Jharkendar. *(T2a, done)*
- Your position and facing are shown on the map as an arrow. *(T2a, done)*
- You do not need a map item. If your hero carries a map item, M uses it as in the original game: the hero unfolds the map and the game's own choice of map is shown (usually the last map you used, or the best one for this world). *(T2a, done)*
- Without a map item, M shows the full map of the current world straight away, without the unfolding animation. Opening it changes nothing in your inventory or save game. *(T2a, done)*
- Areas you have not visited yet are covered by fog of war. Visiting an area reveals it. *(T2b, planned; until then the whole map is visible)*
- If your hero owns the map item for that world, the whole map is revealed. *(T2b, planned)*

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

- No fog of war yet (T2b): the whole map is visible from the start.
- The Irdorath island (chapter 6) has no map in the game, so M does nothing there. The same applies to worlds of mods that are not Khorinis, the Valley of Mines or Jharkendar.
- If your hero carries a map item, M shows the map the game's script picks. When you carry only maps of other worlds (for example only the Khorinis map in the Valley of Mines), the script may still pick that map, which then shows no arrow. This is the original behaviour.
- With a map item, M may do nothing in situations where the hero cannot use items (for example while swimming), as in the original game.
- Gothic I: unchanged; M only opens the world map item, as before.

Decisions: [D-005](../tech/decisions.md#d-005-world-map-with-fog-of-war-pins-and-markers), [D-011](../tech/decisions.md#d-011-map-view-without-a-map-item-read-from-the-items-script).
