# World map

## Status

**Planned** (task T2, after the [mouse cursor](mouse-cursor.md)). Built in three phases:

| Phase | Status | Adds |
| --- | --- | --- |
| 1 | planned | map of the current world, player position, fog of war |
| 2 | planned | own pins |
| 3 | planned | automatic trader, teacher and point-of-interest markers |

Details on this page may change while the feature is built; the page is updated with each phase.

## What it does

### Phase 1: map and fog of war

- Press **M** to open the map of the world you are in (for example Khorinis, the Valley of Mines, Jharkendar).
- Your position is shown on the map.
- Areas you have not visited yet are covered by fog of war. Visiting an area reveals it.
- If your hero owns the map item for that world, the whole map is revealed.

### Phase 2: own pins

- Click on the map to set your own pin; use pins to mark places you want to come back to.
- Pins are stored in the save game, so each save has its own pins.

### Phase 3: automatic markers

- Traders, teachers and other points of interest are marked automatically.
- Markers appear only when your hero owns the map item for that world.

## Controls

| Input | Effect | Phase |
| --- | --- | --- |
| M | open or close the map of the current world | 1 |
| Mouse click on the map | set a pin | 2 |

Further controls (removing pins, zoom, scrolling) are defined when the phases are built.

## Settings

None yet.

## Known limitations

- Planned feature; nothing is available yet.

Decision: [D-005](../tech/decisions.md#d-005-world-map-with-fog-of-war-pins-and-markers).
