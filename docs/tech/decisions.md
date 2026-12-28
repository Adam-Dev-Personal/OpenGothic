# Decision log

Decisions that shape the fork, newest last. Each entry is short and ADR-like: context, decision, consequences. Decisions are made by the project owner unless noted. To change a decision, add a new entry that supersedes the old one and set the old one's status to *superseded by D-xxx*.

Template:

```
## D-xxx Title
- Date: yyyy-mm-dd
- Status: accepted | superseded by D-xxx
- Decided by: project owner | dev lead (noted)

**Context** - why a decision was needed.
**Decision** - what was decided.
**Consequences** - what follows from it.
```

---

## D-001 Build on an OpenGothic fork

- Date: 2026-12-15
- Status: accepted
- Decided by: project owner

**Context** - Gothic 2 can be extended as a Daedalus script mod, as a Union plugin for the original Windows engine, or in an engine reimplementation. Planned features (mouse UI, map with markers, performance, tool-driven development) need engine-level changes, and development happens on macOS.

**Decision** - Build on a fork of [Try/OpenGothic](https://github.com/Try/OpenGothic): not a Daedalus script mod, not a Windows Union plugin.

**Consequences** - Features are C++ changes to the engine, following upstream's rules. The fork keeps upstream syncs cheap ([overview.md](overview.md#relation-to-upstream)). Players need the original Gothic 2 data, as with upstream.

## D-002 Separate stable and dev installs; release policy

- Date: 2026-12-15
- Status: accepted
- Decided by: project owner

**Context** - The project owner plays on the same machine that development happens on. Without `-g`, OpenGothic on macOS uses `~/Library/Application Support/OpenGothic` and writes saves and `Gothic.ini` there.

**Decision** - The stable install is `/Applications/OpenGothic.app` with data, `Gothic.ini` and saves in `~/Library/Application Support/OpenGothic`. It is replaced only when the project owner publishes a real release of the fork, never by dev, staging or test builds. Development uses `~/Dev/OpenGothic-dev` (`gamedata/` as APFS clone without saves and `Gothic.ini`, `run/` as working dir) and starts the game only through the dev launcher.

**Consequences** - [dev-environment.md](dev-environment.md), [`tools/dev/run-dev.sh`](../../tools/dev/run-dev.sh), [`tools/dev/setup-dev-env.sh`](../../tools/dev/setup-dev-env.sh), [release policy](workflow.md#release-policy). Agents never touch the stable install.

## D-003 Documentation in English: technical and feature docs

- Date: 2026-12-15
- Status: accepted
- Decided by: project owner

**Context** - Every feature needs a place to describe how it works for players and how it is built. Upstream has no `docs/` folder.

**Decision** - Keep fork documentation in English under `docs/`: technical docs in `docs/tech/`, feature/product docs in `docs/features/`. Upstream's `README.md`, `AGENTS.md` and `CONTRIBUTING.md` stay unchanged and are referenced.

**Consequences** - Every feature PR updates the docs ([docs-update rule](workflow.md#docs-update-rule)). Agent rules for the fork live in `CLAUDE.md`.

## D-004 Mouse cursor in UIs, Alt to show it in play

- Date: 2026-12-15
- Status: accepted
- Decided by: project owner; the split into T1a/T1b by the dev lead

**Context** - Gothic 2's UIs are keyboard-driven; the mouse only turns the camera.

**Decision** - The system arrow cursor is visible and usable in all UIs and hidden in normal play (mouse = look). Holding Alt/Option shows the cursor in normal play and freezes the camera. Alt is reserved for this, so game actions bound to Alt (Jump, map) no longer fire via Alt. Hold vs toggle is set with `Gothic.ini` `[GAME] mouseCursorToggle` (0 = hold, default; 1 = toggle). There is no in-game menu entry, because menu items come from the game's `MENU.DAT` scripts. A custom Gothic-style cursor comes later.

Work is split into T1a (cursor core, modifier, game menus; merged, manual runtime check pending) and T1b (inventory, dialog choices, quest log, document view; planned).

**Consequences** - [features/mouse-cursor.md](../features/mouse-cursor.md). Players who use Alt for Jump or the map must rebind those actions.

## D-005 World map with fog of war, pins and markers

- Date: 2026-12-15
- Status: accepted (planned, after T1)
- Decided by: project owner

**Context** - Finding places, traders and teachers in Gothic 2 depends on memory or the in-game map items.

**Decision** - T2, in three phases:
1. Key M opens the current world's map with the player position and fog of war over unvisited areas; fully revealed when the hero owns that world's map item.
2. Own pins, set by mouse click, stored in the save game.
3. Automatic trader, teacher and point-of-interest markers, only with the map item.

**Consequences** - [features/map.md](../features/map.md). Needs the mouse cursor (D-004) for pins, and save-game extensions for pins and visited areas.

## D-006 Debug interface for tools and agents

- Date: 2026-12-15
- Status: accepted (planned, right after T1a)
- Decided by: project owner

**Context** - Agents and CI need to check game behaviour without a human at the keyboard.

**Decision** - T4: dev builds connect to the Warfish debug-hub (`ws://127.0.0.1:7430`, protocol `debug-interface v2`), so tools, CI and agents can read state and data, navigate screens, trigger actions (for example teleport, items, time) and take screenshots. Not shipped in release builds.

**Consequences** - [debug-interface.md](debug-interface.md). Needs a build switch that keeps the interface out of release builds.

## D-007 Dev-lead decides and merges

- Date: 2026-12-15
- Status: accepted
- Decided by: project owner

**Context** - The project owner wants fast iteration and acts as the source of ideas and tasks, not as reviewer of every detail.

**Decision** - The dev-lead (main Claude session) makes product, UX and technical decisions on its own and records them here. It reviews each task PR against the task's done criteria and merges it into the fork's `master` itself. Workers never merge. Still decided by the project owner: replacing the stable install (D-002), new third-party dependencies, paid services, CI/infrastructure changes and anything destructive. When no task is open, the dev-lead proposes next steps.

**Consequences** - Tasks that build on each other can run back to back without waiting for a manual merge.

## D-008 Debug interface split and design

- Date: 2026-12-15
- Status: accepted
- Decided by: dev-lead

**Context** - The debug interface (D-006) is too large for one PR and must not add dependencies or reach release builds.

**Decision** - T4a: CMake option `OPENGOTHIC_DEBUG_INTERFACE` (on for Debug/RelWithDebInfo, off for Release), a small in-repo WebSocket client (no new dependency), hello/manifest, state derivation, read-only data, reconnect with backoff, opt-in unit-test target. T4b: commands (navigate, actions, setData), screenshots, shipped flows, live verification. In builds with the option on, the interface is enabled by default and silent when no hub runs; `-no-debug-interface` disables it. A CI step for the unit tests needs the project owner's approval.

**Consequences** - [debug-interface.md](debug-interface.md). The cursor action and setting are added after T1a is merged.

*Amended 2026-12-15 (dev-lead):* the option defaults to OFF for every build type; dev builds opt in with `-DOPENGOTHIC_DEBUG_INTERFACE=ON`. Reason: CI and `linux/debian/rules` build `RelWithDebInfo`, and CI changes need owner approval. See [D-009](#d-009-debug-interface-state-derivation-and-snapshot-rules).

## D-009 Debug interface state derivation and snapshot rules

- Date: 2026-12-15
- Status: accepted
- Decided by: dev-lead (worker proposal in T4a)

**Context** - T4a (D-008) needs a stable mapping from OpenGothic's overlapping UI widgets to one debug-hub state, and a snapshot policy that stays cheap and never touches a session owned by the loader thread.

**Decision** - One state per frame by fixed precedence: `loading` > `video` > `chapter` > `console` > `main_menu` > `document` > `inventory` > `dialog` > `paused` > `in_world` > `boot`. The menu family (`main`/`status`/`log`) comes from the open menu's close key, without new accessors in `common/ui`. State changes are sent at once; data at most every 100 ms and only when changed. While loading or saving, the snapshot leaves world and player out. The product sends an explicit empty `capabilities` list until T4b. Strings are sanitised to valid UTF-8.

**Consequences** - [debug-interface.md](debug-interface.md). Script sub-menus (settings, save, load) are reported as `main` until T4b adds a `MenuRoot` accessor. Because CI and `linux/debian/rules` build `RelWithDebInfo`, the build option defaults to OFF everywhere and dev builds opt in with `-DOPENGOTHIC_DEBUG_INTERFACE=ON` (dev-lead, 2026-12-15), so CI and package artifacts never contain the interface.

## D-010 Debug interface commands and screenshots

- Date: 2026-12-15
- Status: accepted
- Decided by: dev-lead (worker proposal in T4b)

**Context** - T4b (D-008) adds commands that change the game. They must not destabilise the game loop, must answer within the hub's 10 s limit and must behave like a player would, so tests exercise real game paths.

**Decision** - Capabilities `navigate`, `action`, `setData`, `screenshot`. All parsing and every game change run on the game thread inside `tick()`; long operations (loading, saving, screenshots) stay pending and are answered from a later frame, with a timeout error after 9 s. Only `main_menu` and `in_world` are jumpable; unsafe jumps (cutscenes, loading, a dialog without loading a save) are refused. UI actions use the widgets' own key handlers (Esc, arrows, Return) instead of new game APIs; `DialogMenu` gets a read-only choice accessor only. `setData` writes only time, hp, mana and gold. Screenshots re-render the last frame with UI into an offscreen image after `waitIdle` (no change to `lib/Tempest`); scaling and encoding (Tempest's stb, PNG or JPEG) run on the network thread. Flows start from a dedicated dev save in slot 20 instead of a new game, because a new game starts in Xardas' dialog. Each game reports an instance id (`$OG_INSTANCE` or the pid) so parallel agents do not collide on the hub.

**Consequences** - [debug-interface.md](debug-interface.md). On macOS nothing ticks while the display sleeps or the screen is locked; unattended runs keep the display awake, and a headless frame is a follow-up. Quick saves go only into the working directory and are refused in the installed game's data directory. Script sub-menu names (settings, save, load) are still reported as `main`.

## D-011 Map view without a map item, read from the item's script

- Date: 2026-12-15
- Status: accepted; the map key rule is refined by D-014
- Decided by: dev-lead (implemented in T2a)

**Context** - D-005 phase 1 needs the map of the current world on M even when the hero owns no map item. Map texture and world coordinates exist only in the game's Daedalus scripts (each map item's use function).

**Decision** - The map key (and the debug `open_map` action) keeps the script hotkey `player_hotkey_screen_map` when it picks a map item the hero carries (item view, unchanged). Otherwise the engine runs the use function of the world's most complete map item (`ItWr_Map_NewWorld`, `ItWr_Map_OldWorld`, `ItWr_Map_AddonWorld`) with `self` = hero while `Doc_Show` is captured, restores `PlayerMapInstance` and shows the captured document as the map view. No item, animation or interaction is involved. Worlds without a map item (Irdorath, mods) and Gothic I get no map view. M, Esc, the inventory key and a right click close any document view.

**Consequences** - [map.md](map.md), [features/map.md](../features/map.md). Mods that change a map item's use function are followed automatically; mods with other world names need an entry in the per-world table. T2b adds fog of war on top of the view.

## D-012 Dev builds as their own app bundle, "OpenGothic Dev"

- Date: 2026-12-15
- Status: accepted
- Decided by: dev-lead

**Context** - Agents must see and operate dev builds for PR verification. A bare `Gothic2Notr` binary has no bundle id, so computer-use access cannot be granted to it, and macOS could confuse a dev build with the stable app if both used the same identity.

**Decision** - [`tools/dev/make-dev-app.sh`](../../tools/dev/make-dev-app.sh) wraps a dev build into `~/Dev/OpenGothic-dev/OpenGothic Dev.app`, bundle id `io.github.adam-dev-personal.opengothic.dev`, signed ad hoc. Its executable is a launcher that runs a bundled copy of `run-dev.sh`, so a start through `open` keeps the dev guarantees (`-g` to the dev game data, working dir `run/`). The binary is copied, not linked, and the bundle is updated in place on every run, so its path and identity stay stable for granted permissions. Window screenshots use `screencapture -l` ([`tools/dev/capture-dev-window.sh`](../../tools/dev/capture-dev-window.sh)), which needs no computer-use grant.

**Consequences** - [dev-environment.md](dev-environment.md#dev-app-bundle-opengothic-devapp), [`.claude/hand-off.md`](../../.claude/hand-off.md). After every rebuild the bundle has to be refreshed. The stable app's bundle id and name are never reused.

## D-013 Headless tick for the debug interface

- Date: 2026-12-15
- Status: accepted
- Decided by: dev-lead

**Context** - On macOS the game loop (`MainWindow::render()`) is driven only by the display link, which stops while the window is hidden, minimised or covered and while the display sleeps. Agents driving a dev build through the debug hub (D-006, D-010) then see a hang: no data, no command results, no screenshots. Unattended runs must not need the window on screen.

**Decision** - A dev-only command-line flag `-headless-tick`, parsed only in builds with `OPENGOTHIC_DEBUG_INTERFACE` and active only while the interface is enabled. A game-side `Tempest::Timer` (33 ms, 30 Hz) ticks the debug interface and the game update shared with `render()` (`MainWindow::tickGame()`) whenever `render()` has not run for 100 ms; it never acquires or presents a swapchain image. Screenshots repaint the UI before the offscreen render while headless. No change to `lib/Tempest`: Tempest timers already run without the display link. On macOS a process activity assertion keeps App Nap and timer coalescing from throttling the timer. The mode is reported as the read-only data field `build.headless`, not as a capability, because the hub validates capabilities against its protocol.

**Consequences** - [debug-interface.md](debug-interface.md#headless-tick), [dev-environment.md](dev-environment.md#unattended-runs-agents). Without the flag, and in builds without the interface, nothing changes. While headless nothing is presented, video frames are not decoded into screenshots, and window capture tools see no new frames; only the debug `screenshot` command does. This supersedes the "headless frame is a follow-up" note in D-010.

## D-014 Fog of war cells in an optional save entry

- Date: 2026-12-15
- Status: accepted
- Decided by: dev-lead (implemented in T2b)

**Context** - D-005 phase 1 covers unvisited areas of the map view with fog of war. Explored areas must survive save and load, saves must stay loadable by upstream OpenGothic, and owning a map should still matter. Most Gothic II "partial" map items are the whole world map with marks; only the Khorinis city map covers a smaller region.

**Decision** - Mixed model. Explored areas are sparse cells of 1000 × 1000 world units per world name (`MapFog`, owned by `GameSession`); every second of game time the cells within 4 cells of the hero are revealed. They are saved as the extra entry `game/mapfog` (world count, then per world name, cell count and `int32` cell pairs); `Serialize::Version` is not bumped, a missing entry loads as empty fog and a damaged one keeps what was read. A map item that covers the whole world (table in [map.md](map.md#map-items-and-the-fog), from each item's `Doc_SetLevelCoords`) means no fog; the map key then uses the item as in the original game. Without one, the map key opens the map view with fog even if the hero carries partial maps or maps of other worlds (refines D-011); partial maps reveal their region in the view without writing it into the store. The fog is a dark parchment overlay drawn from a one-texel-per-cell texture that is rebuilt only when the fog changes, softened by lighter border cells and bilinear filtering. Item regions are a fixed table, because running use functions has side effects.

**Consequences** - [map.md](map.md#fog-of-war-t2b), [features/map.md](../features/map.md), [debug-interface.md](debug-interface.md) (`data.fog`, document param `fog`). Builds without T2b load such saves and ignore the entry (checked with the T2a build); saving there drops the fog. Mods with other world names or map items get no fog and no regions until the table is extended. Pins (phase 2) can use the same optional-entry approach.

## D-015 Own map pins in world coordinates and an optional save entry

- Date: 2026-12-15
- Status: accepted
- Decided by: dev-lead (implemented in T2c)

**Context** - D-005 phase 2 lets the player set own pins on the map. Pins must appear at the same place in the map view and in real map items, survive save and load, and keep saves loadable by builds without the feature. Agents must be able to verify pins without a mouse.

**Decision** - A pin is stored in world x/z with a type (merchant, teacher, loot, quest, danger, note) and an optional label, per world name (`MapPins`, owned by `GameSession`), not in page pixels, so every map of that world places it from its own `Doc_SetLevelCoords`. Pins are shown on documents with `showPlayer` and non-empty world bounds (map view and map items of the hero's world), drawn above the fog and below the hero arrow. At most 200 pins per world; the list index is the id (no id field). They are saved as the extra entry `game/mappins` after `game/mapfog` (world count, per world name and pin count, per pin `float x`, `float z`, `uint8 type`, `string label`); `Serialize::Version` is not bumped, a missing entry loads with no pins and a damaged one keeps what was read. The label editor is kept, minimal: up to 24 characters of a-z, A-Z, 0-9, space, '.' and ä ö ü Ä Ö Ü ß, Return commits, Esc cancels; labels are UTF-8 in the store and converted to Windows-1252 for the Gothic fonts. Verification: the page to world mapping is a pure function (`mapprojection.h`) that painting and the mouse share, unit-tested together with the store; the debug interface adds `data.mapPins`, `add_map_pin`, `remove_map_pin` and `map_click` (a pointer event through the same handler as the mouse).

**Consequences** - [map.md](map.md#own-map-pins-t2c), [features/map.md](../features/map.md), [debug-interface.md](debug-interface.md). Builds without T2c load such saves and ignore the entry (checked with the T2b build); saving there drops the pins. Gothic I and worlds without a map view or map item get no pins. Labels are limited to the characters above; typing a label is not covered by the debug interface. Pin type names in the UI are German. Phase 3 markers can reuse the icons and the mapping.

## D-016 Release process for macOS

- Date: 2026-12-15
- Status: accepted; RC review and the final build are refined by D-017
- Decided by: dev-lead (implemented in T7)

**Context** - The stable install (`/Applications/OpenGothic.app`, Mac Source Ports 0.99) may change only through a published release of the fork (release policy in [workflow.md](workflow.md#release-policy)). The fork needs a repeatable way to build such a release, test it without touching the stable saves, publish it and install it with a way back.

**Decision** - Fork releases use SemVer from `1.0.0`, tags `fork-v<version>` (apart from upstream's `v0.xx`); release candidates are `X.Y.Z-rc.N` and are never tagged or published by agents. [`tools/release/make-release.sh`](../../tools/release/make-release.sh) builds a clean Release build (`OPENGOTHIC_DEBUG_INTERFACE=OFF`) of one commit (default `origin/master`) in a scratch clone, checks that the clone stays clean and that the binary has no debug-interface symbols, and writes `OpenGothic.app` (bundle id `io.github.adam-dev-personal.opengothic`, colour icon, `CFBundleShortVersionString` = `X.Y.Z`, `CFBundleVersion` = commit count, ad-hoc signed, not notarized), an arm64 zip, its `.sha256` and `RELEASE_NOTES.md` into `~/Dev/OpenGothic-dev/releases/<version>/`. The game's version string becomes `OpenGothic fork <version>+<short commit>` through the define `OPENGOTHIC_FORK_VERSION`. RCs run only through the dev launcher and are checked with the manual [release checklist](release-checklist.md). Only the user publishes (`gh release create`) and installs: [`tools/release/install-release.sh`](../../tools/release/install-release.sh) takes the asset only from a published, non-prerelease GitHub release of the fork, checks sha256, bundle id, version and signature, asks for confirmation, backs up the current app and copies of the saves to `~/Dev/OpenGothic-backups/<timestamp>/`, then replaces the app; `rollback` restores an app from a backup, saves only on request.

**Consequences** - [release.md](release.md), [release-checklist.md](release-checklist.md). Releases never contain the debug interface. Releases are never overwritten; a failed RC gets a new `-rc.N`. The first install changes the stable app's bundle id from `com.macsourceports.OpenGothic` to the fork's, so macOS treats it as a new app. Not notarized and arm64 only; notarization needs a paid Apple developer account and is the owner's decision. Agents test `install-release.sh` only against scratch dirs (`OG_INSTALL_APP_DIR`, `OG_INSTALL_DATA_DIR`, `OG_BACKUP_DIR`, `--from-file`).

## D-017 Hub-reviewed release candidates, final without debug features

- Date: 2026-12-15
- Status: accepted; refines D-016
- Decided by: dev-lead on the owner's request (implemented in T9)

**Context** - The owner wants to test releases with the debug hub first and then ship a build without debug features. Under D-016 a release candidate had no debug interface, so it could be checked only by hand (the long manual checklist), and the final was a separate build whose start was not checked.

**Decision** - A release candidate `X.Y.Z-rc.N` is built by `make-release.sh` with `OPENGOTHIC_DEBUG_INTERFACE=ON` and still `CMAKE_BUILD_TYPE=Release` (same optimisation as the final; the CMake warning for Release + ON is expected); the script checks that the debug-interface symbols are present, and the notes and `CFBundleGetInfoString` say "release candidate with debug interface - not for players". The RC is run through the dev launcher (`-headless-tick` allowed) against the debug hub, the manifest's `release-review` flow captures one scenario per player-visible feature with a description and a "What to check" list, and the owner approves or rejects each in the hub's Review tab (hub 2.1, review catalog). A short manual list covers what the hub cannot drive. The final `X.Y.Z` is built with the option OFF from the **commit of the newest RC of X.Y.Z** (`OpenGothicForkCommit` in its `Info.plist`); without such an RC, or with another `-c`, the script refuses unless `--no-rc`. Before building a final it asks the hub (`WARFISH_DEV_PORT`, default 7430) for `list_review_items` and prints how many items of the RC's build (`product.version` ending in `<rc version>+<short commit>`) are approved, open or rejected; with open or rejected items, or none at all, it asks, and refuses in a non-interactive run unless `--ignore-review`; without a hub or review tools it prints a note and goes on. After building a final it starts it once through `run-dev.sh` with a scratch `OG_DEV_DIR` until the main menu's music starts (needs the menu scripts), checks the version line and stops it by pid (`--no-smoke` skips it). For hubs before 2.1, which reject unknown flow step kinds, the game sends the hello with `clip` steps turned into screenshots and sends the full manifest only after a `welcome` with `hub.version` 2.1 or later.

**Consequences** - [release.md](release.md), [release-checklist.md](release-checklist.md), [debug-interface.md](debug-interface.md#release-review). The reviewed RC binary and the shipped binary differ only by the excluded `common/debuginterface/` code (and the hooks that compile away with it); that is why finals get the smoke start. RCs must never be given to players or installed (`install-release.sh` accepts only `fork-vX.Y.Z` releases). An RC needs the dev save (slot 20) in the run dir it is started with. New player-visible features should add a scenario to `release-review`.

## D-018 Debug-interface build id at build time

- Date: 2026-12-15
- Status: accepted
- Decided by: dev-lead (implemented in T10)

**Context** - The debug interface reports `product.build` / `build.git` from `git describe --always --dirty --abbrev=10`. It ran once at CMake configure time, so an existing build dir kept reporting an old commit after new commits; the hub's Review catalog compares version and build to spot changed captures and missed those changes.

**Decision** - With `OPENGOTHIC_DEBUG_INTERFACE=ON`, a custom target `og_git_version` runs [`cmake/og-git-version.cmake`](../../cmake/og-git-version.cmake) on every build. It writes `generated/og_git_version.h` in the build dir, only when the id changed, so only `debuginterface.cpp` recompiles after a commit or a change of the dirty state and nothing rebuilds otherwise. Pure CMake script (any generator and OS); `unknown` without git or outside a git checkout. Nothing is written into the source tree. With the option OFF the target does not exist.

**Consequences** - [debug-interface.md](debug-interface.md). A plain `cmake --build` reports the current commit; no reconfigure needed. Each build runs `git describe` once (a few milliseconds).

## D-019 Map zoom and pan as a view transform, zoom-scaled pins, fog masked by the map texture

- Date: 2026-12-19
- Status: accepted; extends D-014 and D-015
- Decided by: dev-lead on the owner's request (implemented in T14)

**Context** - The owner wants a zoomable, draggable world map with smaller pins that grow when zooming in, and fog that covers only the map: the fog was one rectangle over the whole page texture, so it also darkened the transparent, torn border of the parchment and spilled out of the map. Four more map layers (zones, NPC tags, quest highlights, chests: T15-T18) will be drawn on the same view.

**Decision** - Zoom and pan are a pure view transform, `MapView` in [`common/ui/mapview.h`](../../common/ui/mapview.h) (unit-tested): the unzoomed page layout is the view; zoom 1 to 4, scaled around a centre point that is clamped so the map always fills the view. World x/z still maps to the page with `MapProjection`, then through `MapView::toScreen()`; every map layer draws and hit-tests that way. Mouse wheel zooms around the pointer (x1.25 per notch, proportional for trackpad deltas), +/- around the middle, Home and a double click on an empty spot reset; dragging with the left button pans, with a 4 px threshold between a click and a drag, so on maps the left button acts on release. The zoom is not saved and resets whenever a document opens. Pins are 60 % of the T2c size at zoom 1 and grow with the square root of the zoom up to 120 % (reached at 4x); hit tests use the same radius. The fog texture is built over the page (the world rectangle of `Doc_SetLevelCoords` maps to the whole page) and its alpha is multiplied with the alpha of the page texture (read once per texture from its compiled `-C.TEX`, at most 1024 texels per side), so it covers only the opaque parchment. The debug interface gets `map_zoom {level, centerU, centerV}`.

**Consequences** - [map.md](map.md#zoom-and-pan-t14), [features/map.md](../features/map.md). No save format change. A double click on an empty spot first places a pin (first click) and then removes it again with the reset, so no pin is left behind. Pages with a plain `.TGA` texture (mods without a compiled texture) get fog over the whole page as before. While zoomed in, `map_click` takes fractions of the visible map area. Pin labels are not drawn on the map (only in the tooltip and picker), so there is nothing to scale or hide there yet.

## D-020 Map zones from a generated table, discovered on entry

- Date: 2026-12-19
- Status: accepted; extends D-005, builds on D-019
- Decided by: owner (outlines for the main areas, discovery on entry, both map views: D91) and dev-lead (implemented in T15)

**Context** - The owner wants the map to show discovered zones, areas and notable locations; pointing at a zone should highlight its border and darken the other zones slightly. The game has no area polygons: only the way net (waypoint names such as `NW_CITY_HABOUR_...`, `NW_FARM1_...`) and music-zone boxes.

**Decision** - Zones are a constexpr C++ table (`common/game/mapzonedata.cpp`) generated by [`tools/dev/gen-map-zones.py`](../../tools/dev/gen-map-zones.py) from waypoint dumps of the worlds: waypoints grouped by name patterns, music zones as hints, padded, rasterised with nearest-zone ownership, kept on the parchment (the map texture's alpha, the fog's mask), smoothed (closing and opening on the grid, Chaikin corner cutting; small overlaps between neighbours are accepted), traced and simplified to 6-30 points; the six Khorinis city quarters are drawn by hand in the script. The script's zone list (ids, German and English names, patterns, places) is the reviewable source; the table is never edited by hand. 44 zones: 30 in Khorinis, 6 in the Valley of Mines, 8 in Jharkendar. A zone is discovered when the hero is inside its outline at the fog update (about once per second); discovered ids are stored per world (`MapZones`, owned by `GameSession`) in a new optional save entry `game/mapzones` after `game/mappins` (world count, per world name, id count and ids as strings); `Serialize::Version` is not bumped, a missing entry means none discovered, unknown valid ids are kept. The map shows only discovered zones of the hero's world, on the map view and map items (the pin condition): names at a label point in the book font, scaled like pins (min(0.8 × √zoom, 1.2) in 0.1 steps) and left out where they would overlap; notable places as small dots with the name in the tooltip. Hovering a zone (the smallest one under the pointer) draws its outline 2 px in a light colour and darkens the rest of the page by 12 % (the zone's part of the page texture is drawn again over the shade); the fog stays as it is. Everything goes through `MapProjection` and `MapView`.

**Consequences** - [map.md](map.md#zones-t15), [features/map.md](../features/map.md), [debug-interface.md](debug-interface.md). Outlines follow the paths, not the painted map, and leave some areas uncovered; changing them means editing the script and regenerating. Ids must stay stable once released, since saves store them. Names are German only in the UI (the English names are in the table for later). Builds without T15 ignore the entry; saving there drops it. The debug interface reports `data.mapZones` and the hovered zone in `map_click`; there is no action to discover zones yet.

## D-021 NPC tags on the map by instance name, from dialogs and focus

- Date: 2026-12-20
- Status: accepted; extends D-005, builds on D-019 and D-020
- Decided by: owner (NPC tags, trader and trainer icons, zone-name halo: D91) and dev-lead (live position, current world only, save entry, dead-NPC rule; implemented in T16)

**Context** - The owner wants the map to show the NPCs the hero has met: friendly NPCs after talking to them, enemies after targeting them, traders and trainers with their own icons. The dark book font of the zone names (T15) is hard to read on the fog. A later task (T17) will highlight NPCs named in open quest-log entries on the same layer.

**Decision** - Tags are kept per world by the NPC's script instance name, with a kind `enemy`, `friendly`, `trader`, `trainer` or `trader_trainer` (`MapNpcs`, owned by `GameSession`, unit-tested); a kind is only ever upgraded (enemy < friendly < trader, trainer < both; trader + trainer = both), at most 1024 names per world. A tag is recorded whenever the choice list of a dialog of the hero with another NPC is built (`DialogMenu::onStart()`): trader if one of the offered infos has `C_Info.trade`, trainer if one of their instance names contains `TEACH`, `LEARN`, `LERN`, `LEHREN`, `BEIBRINGEN` or `TRAIN` (the engine has no teach flag and the choice texts are localised), enemy if the NPC is hostile and offers neither, friendly otherwise; and when the focus moves to a living, human, hostile NPC (`Npc::isEnemy`, the engine's attitude check; monsters and orcs share instances and are not tagged). The map view and map items of the hero's world draw, through `MapProjection` and `MapView` and scaled with `pinScale()`, a marker at the **live** position of the first living NPC with that instance in the current world: red diamond, green dot, green disc with gold coin, blue book or both; above the fog like pins, below the pins; hover shows the display name. Dead NPCs and NPCs not in the current world are hidden, their tags kept. The tags are saved in a new optional entry `game/mapnpcs` after `game/mapzones` (world count, per world name, tag count, per tag instance name and kind as `uint8`); `Serialize::Version` stays 55, a missing entry means no tags. Zone names get a light halo: two soft light capsules under each name (the dark glyphs cannot be tinted light by the painter). The debug interface reports `data.mapNpcs`.

**Consequences** - [map.md](map.md#npc-tags-t16), [features/map.md](../features/map.md), [debug-interface.md](debug-interface.md). The teacher heuristic depends on Gothic II's naming: in NotR it also tags NPCs at the teaching offer (`WANNALEARN`, `CANTEACH`) and one non-teacher (Kardif, `DIA_Kardif_Lernen`); mods with other naming find fewer teachers. An NPC that turns hostile after being tagged friendly keeps its friendly tag. NPCs that share an instance with others are drawn once (the first living one). Builds without T16 ignore the entry; saving there drops it. T17 can add a highlighted state in the drawing without changing the store or the save format.

## D-022 Map chests: touched chests stored by id, lock and items read live

- Date: 2026-12-20
- Status: accepted; builds on D-015 and D-020
- Decided by: owner (chests the hero has interacted with, shown while locked or holding items, both map views: D91) and dev-lead (implemented in T18)

**Context** - The owner wants chests marked on the map once the hero has used them, as long as there is something to gain: a lock still to crack or items left inside. The world save already holds the lock state (`isLockCracked`) and the inventory of every container, so the map only needs to know which chests were touched.

**Decision** - A touch is the hero attaching to a container: `Interactive::attach(Npc&, Pos&)` records it at its end (`npc.isPlayer() && isContainer()`). A locked chest counts too: the attach succeeds before `onKeyInput` finds `needToLockpick()`, so a failed attempt is a touch; walking past or focusing is not. The store `MapChests` (`common/game/mapchests.*`, owned by `GameSession`, no Tempest or game code) keeps per world (lower-case name) the touched chests as id plus world x/z, in a new optional save entry `game/mapchests` after `game/mapzones`. **Lock and items are not stored**: the map reads them live. The chest shows iff `locked || itemCount > 0` (`MapChests::isVisible`), with `locked = !(pickLockStr.empty() || isLockCracked)` (`Interactive::isLockedNow()`), deliberately ignoring a key in the hero's inventory (`needToLockpick()` lets a key through) so the marker does not depend on what he carries, and `itemCount` the stack sizes in the container's inventory. A chest the container search cannot find is not drawn (and reports `null` in the debug interface). The live position of the container wins over the stored one; the stored x/z is only a fallback for reports. Rendering: current world only, both map views (`pinWorld` condition), through `MapProjection` and `MapView`, clipped to the page, drawn before the pins; the icon is painter boxes sized from `pinRadius()`.

**Chest id** - Stable across saves and builds, so not the mobsi index. The id is `name:<lower-case vob name>` if the container has a non-empty vob name that no other container of the world shares (compared case-insensitively), else `pos:x:y:z` with the position rounded to int; a name that does not fit `MaxIdLength` (64) falls back to the position, too. Reasoning and limits: the name comes from the ZEN (`VMovableObject::vob_name`, `Interactive::vobName`); how many containers have empty or duplicate names was not checked (no game run), so both cases are handled and uniqueness is evaluated against the containers of the loaded world each time (a name that becomes shared after a mod or level change falls back to the position, and the touched entry no longer matches until then). Container vobs do not move, so the position is stable; two containers at the exact same rounded position would share an id (not expected). A changed ZEN (new or removed containers, moved vobs) can orphan an entry; orphans are kept in the save (cap 512 per world) and simply not drawn.

**Consequences** - [map.md](map.md#chests-t18), [features/map.md](../features/map.md), [debug-interface.md](debug-interface.md) (`data.mapChests`). `Serialize::Version` stays 55: old saves load with no chests, older builds ignore the entry and drop it when saving. The map resolves the chests when it opens or the store changes (one pass over the world's containers, never per frame). Containers the hero opened with a script or the console, and containers of NPCs (ransacking), are not touched.

## D-023 Quest NPCs on the map: tagged NPCs named in running missions, matched live

- Date: 2026-12-20
- Status: accepted; builds on D-021
- Decided by: owner (quest NPCs highlighted, found automatically: D91, Q3; only NPCs already tagged: D104, option A) and dev-lead (matching rules, cache; implemented in T17)

**Context** - The owner wants the NPCs a running quest talks about to stand out on the map, without the player marking them. The quest log holds the topics and their entries as plain text (`QuestLog`, saved with the game); it does not link a topic to an NPC.

**Decision** - Candidates are only the NPCs already tagged on the map (D-021) and shown there (in the current world, alive): option A. The fog and the "met NPCs only" rule stay intact; nobody the hero has not met appears. A shown tag is a **quest NPC** if its display name (`Npc::displayName()`) appears in an open quest: section `Mission` and status `Running` (notes and successful, failed or obsolete quests do not count), in its title or one of its entries. Matching (`MapQuestNpcs`, `common/game/mapquestnpcs.*`, no Tempest or game code, unit-tested) is whole-word and case-insensitive on cp1252 text: letters are ASCII letters and the German umlauts and sharp s (folded by hand, no locale), every other byte is a word boundary; a multi-word name must appear as the same word sequence. Names are not matched if shorter than 4 characters, on a stop list of generic German and English names (Bauer, Söldner, Wache, Guard, Mercenary, Novice, Fire Mage, ...), or shared by more than one NPC of the current world. The first matching quest is the marker's topic. Nothing new is saved: the flag is derived from the quest log and the tags, cached in `GameSession` by quest-log revision (`QuestLog::revision()`, a counter that is not saved), tag-store revision, world and the world's NPC count; the map positions stay live. The marker gets a gold glow and ring behind its icon and is drawn after the other NPC markers; the tooltip adds the topic. The debug interface reports `quest` and `questTopic` per tag.

**Consequences** - [map.md](map.md#quest-npcs-t17), [features/map.md](../features/map.md), [debug-interface.md](debug-interface.md). `Serialize::Version` and the save stay unchanged. Quests that name an NPC only by a title, a nickname, a German genitive ("Hakons") or another spelling find nobody, and matching uses the language of the game data. NPCs a quest names but the hero has not met are not highlighted; **option B** (all NPCs named in a running quest, met or not) is a possible later setting. A name that a second NPC of the world shares is never matched, also when only one of them is meant.

## D-024 Map sidecar files, pins shared per playthrough, atomic saves

- Date: 2026-12-20
- Status: accepted; builds on D-014, D-015, D-020, D-021, D-022
- Decided by: owner (pins shared by the saves of a playthrough, per-save fog and markers, safer saves: D111) and dev-lead L15 (storage design option (a), log line per load, load-only byte-identical test; implemented in L15-T2)

**Context** - The owner wants own pins and the waypoint to belong to the playthrough: loading an older save must not take pins away, and a pin set before quitting without saving must stay. Fog, zones, NPC tags, chests and the new per-save data (opened map items, hints) stay per save. Saves must not get lost when the game crashes while saving. 1.0.5 must keep reading saves of the new build, so the `.sav` layout cannot change.

**Decision** - Map data moves into binary sidecar files next to the saves, the `.sav` stays as it is (all `game/map*` entries are still written, `Serialize::Version` 55). `save_slot_<n>.ogmap` holds a `bind` section (FNV-1a-64 fingerprint of the save's `header` entry, playtime, worlds, writer, playthrough id, pins digest) plus fog, zones, NPC tags, chests, opened map items and hints. `playthrough_<id>.ogmap` holds the pins and the one optional waypoint `{world, x, z, label}`; it is written at once on every change and on save. Container: magic, major/minor, header CRC, sections with id, version, flags (`KeepIfUnknown`) and a CRC over head and payload; unknown sections are round-tripped, a newer major is never overwritten. The playthrough id is random per New Game; saves without a sidecar form the playthrough `legacy`, seeded on the first start from the pins of the sidecar-less save with the highest playtime, because Gothic saves carry no hero identity. Load rules decide by fingerprint: bound, stale-adoptable (1.0.5 or a crash wrote a later save of the same game, not older than the sidecar), stale-foreign, none, unreadable ([map.md](map.md#load-rules)). The rule for pins is "when in doubt, keep pins" (review of PR #25): a save whose pins differ from the shared set (adopt), or a playthrough file older than the save's revision, gives the union of both sets, and the file is copied to `.bak` before the next write; a damaged or lost `playthrough_legacy.ogmap` is rebuilt as the union of all old saves and the `legacypins` sections of every sidecar (the slot's own pins, kept when 1.0.6 first saves over it, or when it saves over a slot an older build wrote since its sidecar), starting after the highest revision the legacy saves name; foreign and unreadable sidecars get their own playthrough id (16 hex characters of the save's fingerprint, so a reload uses the same file), never `legacy`. A stale-adoptable save whose pins share none with the playthrough file (both non-empty) counts as foreign: its pins never join that file (review round 2). A union stops at 200 pins per world with the file's pins first; the save's pins left out go to `legacypins`, which has no limit. Pins are compared as `MapPins::load` reads them. The playthrough file keeps 3 generations (`.1`-`.3`, the first write of a session and then every 10 minutes); `.stale`, `.damaged` and `.bak` keep 3 each. A new generation is complete in a temp file before the older ones move and the oldest goes, so a failing copy (full disk) never costs one. Sections are keyed by id and version, never two with one id; a newer version of a known id is kept as `<id>~v<n>`. A load never writes a file; each load logs one line with the state, the playthrough and the pin source. Saves are atomic and durable: the `.sav` goes to a temp file, is synced (`F_FULLFSYNC` on macOS), read back and fully checked (`mz_zip_validate_archive`), and renamed over the old one; the sidecar follows with its own temp file; the directory is synced. A sidecar of another save is kept as `.stale`, a damaged file as `.damaged`. A sidecar or playthrough file that cannot be written never replaces or moves the old one; the player sees "Map data not saved" and the debug interface reports it. Writes of the shared pins between saves are debounced to at most every 2 s. `install-release.sh` backs up and restores the `.ogmap` files and their kept copies with the saves; a rollback keeps the current playthrough file as `.bak` and never overwrites kept copies.

**Consequences** - [map.md](map.md#storage-l15-t2), [features/map.md](../features/map.md#saves-and-pins), [release.md](release.md), [debug-interface.md](debug-interface.md) (`data.mapStorage`, `remove_map_pin {all: true}`). 1.0.5 reads every new save including the current pins, ignores the `.ogmap` files and loses sight of the waypoint, opened map items and hints until the player is back on 1.0.6. All pre-1.0.6 saves share one set of pins, also if they come from different games; a 1.0.5 save in an empty slot joins that set. Legacy seeding uses only saves with a `game/mappins` entry (a save from before pins does not seed an empty set). Flows that set pins in the dev run dir now keep them there; `release-review` clears them around its pin scenarios. Copying a save by hand needs its `.ogmap` (a `.sav` alone loads as an old save). A union can bring back pins that were deleted in another branch of the playthrough, or deleted here before an older build saved over a slot; deletions are not recorded (tombstones would have to outlive every save, and an older build would write the pin back anyway). That is accepted (one click to delete again); it ends when the stale slot is saved by this build, which binds it again ([map.md](map.md#load-rules)). A copied foreign slot that by chance shares one pin with the playthrough is still adopted. Up to 3 × 4 kept copies per playthrough file use some disk space (pins files are small).

## D-025 Dialog hint table: generated locally, ids only, bound to GOTHIC.DAT

- Date: 2026-12-20
- Status: accepted
- Decided by: owner (hints from dialog lines and quest log entries, table generated locally and kept out of the repo, bundled at release build: D111 #10) and dev-lead (formats and checksum binding; implemented in L15-H1)

**Context** - Dialog lines that tell the hero where something is should unlock a map hint. Finding those lines needs the game's scripts and texts, which belong to the publisher and must not be published by the fork: no dialog text, extracted game data or generated table in the repo, PRs or screenshots. The engine still needs a table at runtime, in dev builds and in releases.

**Decision** - [`tools/dev/gen-hints.py`](../../tools/dev/gen-hints.py) (Python standard library) builds the table offline on the owner's machine from the local `GOTHIC.DAT`, `Ou.lsc`, world dumps and `mapzonedata.cpp`: rule-based candidates, an AI classification pass run by the dev-lead on batch files (ids and target keys only in the answers), a self-contained local review page for the owner, then `hints.tsv`. Everything but `hints.tsv` contains game text and stays in `~/Dev/OpenGothic-dev/generated/`. `hints.tsv` holds **ids only**: hint id = the dialog line's output-unit name in upper case, or `LOG_` + FNV-1a 32 (cp1252 bytes) of a log entry's text, which has no symbol; targets `zone:`, `place:<zone>/<slug>`, `npc:`, `monster:<INST>@<WP>`, `item:`, `wp:`, always with a world (`*` for targets without a fixed world). One row per hint and world. The header carries the schema (`v1`) and the **SHA-256 of `GOTHIC.DAT`**; the engine turns the feature off with one log line when the table is missing or the checksum differs (other game version, mod, language). Dev path: env var `OG_HINTS` (set by `run-dev.sh`); release path: `Contents/Resources/hints.tsv`, copied by `make-release.sh` from the generated dir (warning if missing). Spec: [hints.md](hints.md).

**Consequences** - The repo stays free of game text; only code, docs and synthetic test fixtures are committed. Every release build needs a current local `hints.tsv` (otherwise it ships without hints); a new `GOTHIC.DAT` means regenerating and re-reviewing. Releases contain ids derived from the game data, not text. The log id depends on the exact entry text, so a patched script changes it (the checksum already catches that). The number D-025 was assigned by the lead while T2 holds D-024; it may need a bump at merge.

## D-026 Map context menu, one waypoint, delete confirmation

- Date: 2026-12-21
- Status: accepted; builds on D-015, D-024
- Decided by: owner (map controls, one temporary waypoint, closing only with Esc/M/Inventory, delete confirmation: D111 #1, #7, #8) and dev-lead L15 (15 m radius, English texts: D113)

**Context** - A left click placed a pin and a right click closed the map or deleted a pin, so pins were set and lost by accident, and left click is reserved for click-to-zoom (T4).

**Decision** - A left click on an empty spot does nothing (a marked no-op hook `leftClickMap()` for T4). A right click opens a hand-drawn context menu: `Pin` / `Waypoint` on an empty spot, `Remove pin` on a pin, `Remove waypoint` on the waypoint. There is one waypoint; setting a new one replaces it, and it clears itself within 1500 units (15 m, x/z only) of the hero, checked on the 1 s map tick, with the map open or closed. Every pin delete path asks `Delete pin?` (`Delete` / `Cancel`). The map closes only with Esc, M or Inventory; Esc closes the dialog, menu and picker first. The debug interface gets `map_click {cell}` and `map_waypoint`.

**Consequences** - [map.md](map.md#context-menu-and-waypoint-l15-t3), [features/map.md](../features/map.md), [debug-interface.md](debug-interface.md). The old double-click-removes-pin quirk is gone. Storage is unchanged (D-024); the waypoint change is written by `flushMapShared()`.

## D-027 Dialog hints at runtime: lazy table, one record per hint, banner then paused map

- Date: 2026-12-21
- Status: accepted; builds on D-024, D-025
- Decided by: owner (banner, pause and map on a new hint; once per hint and target: D111 #10) and dev-lead L15 (one store record per hint id, silent store when all targets are known, `mapHintAutoJump`; implemented in L15-H2)

**Context** - H1 defined `hints.tsv` and the runtime contract (path, checksum, once per target key). T2's per-save hint store (`MapHints`, in the `.ogmap` sidecar) keeps one target per hint id. The engine needs to find the table, decide what a new hint shows, and stop the dialog and the world while the map is open without changing upstream's dialog flow more than needed.

**Decision** - The table is read once per process, lazily on the first dialog tick with a session, from `OG_HINTS` or `../Resources/hints.tsv` next to the executable; the engine hashes the `GOTHIC.DAT` it loaded with its own SHA-256 (no new dependency). The reader is as strict as `gen-hints.py build-table`; any error, an other schema or a checksum mismatch turns the feature off with one `hints: off, <reason> (<path>)` log line. Triggers: `DialogMenu::aiOutput` when a line actually starts (output-unit name) and `Log_AddEntry` (`LOG_` + FNV-1a 32 of the raw cp1252 text, undefined bytes as `?`). An id already in the save's store does nothing. A new id stores **one** record: the first target of the row for the current world (or `*`), else of the first row, `place:` stored as its zone; the full list stays in the table. If every target is already covered by earlier unlocked hints, the record is stored silently. Otherwise `HintRuntime` (owned by `GameSession`) queues a notification; `DialogMenu` lets the line finish, holds the next line, shows "Hint unlocked" for 1.5 s, and, with a target in the current world and `[GAME] mapHintAutoJump` on (default 1), pushes a pause and opens the map view (`playerWorldMap`); it polls the map document and pops the pause when it closes, on world change and on destruction. `HintRuntime::pending()` and `mapOpened` are the hook for the H3 marker. Review of PR #28: a record gets `MapHints::FlagSeen` when its banner is done (or at once when stored silently); a new session queues the unseen records of its save once, so a save made while a hint waited does not lose it, and a world change keeps the queue; whether the map opens is decided again when the banner ends; the pause is pushed only once the map is open; the row of the current world wins over `*`, and `*` matches any world when checking coverage; rows the store cannot hold are skipped and counted instead of failing later; tables over 32 MB and paths that do not convert are off (`too large`, `unreadable`). The debug interface exposes `data.hints` and `trigger_hint`, which runs the same unlock path.

**Consequences** - [hints.md](hints.md#runtime), [features/map.md](../features/map.md#dialog-hints), [debug-interface.md](debug-interface.md). The dialog waits about 1.5 s per notifying hint plus the time the map is open. Hints never fire without a matching table (dev runs without `generated/hints.tsv`, mods, other languages). The map opened for a hint shows no marker until H3. Hints in other worlds only show the banner. The map is found as a sibling widget of the dialog menu and polled every 50 ms, because the dialog menu holds no reference to it and `DocumentMenu` belongs to another task; a close signal can replace the poll later.

## D-028 Map click zooms to an area, highlights it and shows its own map

- Date: 2026-12-21
- Status: accepted; builds on D-019, D-020, D-024, D-026
- Decided by: owner (left click zooms and highlights, the city map is shown for a click in the city: D111 #4, #5, #6) and dev-lead L15 (only discovered zones react, MaxZoom stays 4, the opened-items writer belongs to this task, English texts: D113)

**Context** - After D-026 a left click on the map did nothing. Gothic II has one partial map, the Khorinis city map; the map should show it when the player clicks the city and has used that item.

**Decision** - A left click on a discovered zone zooms to it (`MapView::fitRect`, 20 % margin, at most 4x) and highlights it (darker surroundings, dark outline with a bright inner edge) until the map closes, the zoom resets or another zone is clicked. Parchment outside every discovered zone does nothing; undiscovered zones do not react (D-020). A zone that lies inside a partial map item's rectangle (`MapItemRects::forZone`: the six city quarters and `ItWr_Map_NewWorld_City`) switches to that item's map when `MapOpenedItems` has the item, which `Inventory::use()` fills when the hero really uses a map item; otherwise the click only zooms. Esc steps back (city map -> world map -> whole map -> close), Home and a double click on empty parchment reset everything. `DocumentMenu::focusOn(target, highlight)` is the public entry for map hints (never switches maps, ignores discovery). Debug interface: `data.mapZoom`, `map_focus`, `map_back`, `map_opened_item`.

**Consequences** - [map.md](map.md#click-to-zoom-and-sub-map-l15-t4), [features/map.md](../features/map.md), [debug-interface.md](debug-interface.md). Nothing new is saved except the opened-items set (existing sidecar section `mapitems`). Because a click on a zone zooms, the double click reset does not work inside a zone.

## D-029 Opened map items unveil friendly NPCs, derived, never stored

- Date: 2026-12-21
- Status: accepted; builds on D-021, D-023, D-024, D-028
- Decided by: owner (an opened map item unveils all friendly NPCs of its area, enemies not: D111 #3, #4, #5) and dev-lead L15 (non-hostile = live `!isEnemy(hero)`, down NPCs shown, current world only, existing friendly icon, English texts: D113)

**Context** - NPC markers (D-021) only show NPCs the hero met. A map item should reveal the people of its area.

**Decision** - Unveiling is computed, not stored: `MapUnveil` (pure, unit-tested) takes the opened items of the current world (`MapOpenedItems`, written by `Inventory::use()`, D-028) and the rectangle of each (`MapItemRects`: whole world, or the city rectangle), and `GameSession::mapUnveiledNpcs()` marks every living, human, non-monster, non-hostile NPC of the current world inside it (other than the hero and NPCs that already have a tag marker). Hostility is the live `Npc::isEnemy(hero)`, so an NPC that turns hostile or dies disappears and one that turns friendly appears. The scan is cached by world, NPC count, opened-items revision and quest-log revision, refreshed after one second; positions are live. Unveiled NPCs use the friendly marker and, if a running mission names them under the unique-name rule of D-023, the gold ring (the "only met NPCs" limit of D-023 is relaxed for them). The debug interface reports them in `data.mapNpcs` (`unveiled`, `unveiledNpcs[]`).

**Consequences** - [map.md](map.md#unveiled-npcs-l15-t5), [features/map.md](../features/map.md). **Nothing is persisted**: no new save entry or sidecar section, `Serialize::Version` stays 55, a load never writes, 1.0.5 reads new saves as before. Only the current world is handled (NPCs of other worlds are not loaded). Every NPC is a separate marker, so a crowded area shows many.

## D-030 Hint map markers are derived from the hint store

- Date: 2026-12-21
- Status: accepted; builds on D-024, D-027, D-028; which markers stay is changed by D-035
- Decided by: owner (the map zooms to the hint's target and marks it, the marker stays: D111 #10, #11) and dev-lead L15 (no new persistence, one stored target is enough, marker above the fog, fallbacks; implemented in L15-H3)

**Context** - D-027 opens the map for a new hint but marks nothing. The per-save hint store keeps one target per hint id; the table has the full list.

**Decision** - Markers are computed from the store (and, when loaded, the table) each time the map is open, for the records of the current world; nothing new is saved and the store format does not change. Positions are resolved at run time ([hints.md](hints.md#map-markers)): zone label point, place position, live NPC, monster waypoint, item lying in the world, waypoint; a target without a position draws nothing and the hint's other targets stand in. A pending hint also focuses the view once, on open, through `focusOn()`; Esc closes the map while that view is unchanged. Markers have their own magenta ring (pulsing only for the pending hint), lie above the fog without revealing it and below pins.

**Consequences** - [hints.md](hints.md#map-markers), [map.md](map.md#hint-markers-l15-h3), [features/map.md](../features/map.md#hint-markers), [debug-interface.md](debug-interface.md). Old saves and 1.0.5 are unaffected. Limits: without the table only the stored first target shows; an NPC or item not in the world has no own marker; the marker shows the current state, not the state at unlock time; other worlds show only there. The debug manifest is now two string arrays joined at run time, because MSVC limits one concatenated literal to 64 KiB.

## D-031 The hint review page shows dialog hints and only useful log hints

- Date: 2026-12-22
- Status: accepted; builds on D-025
- Decided by: owner ("dialogs are the priority, log only where useful") and dev-lead L15 (the rule, display only; implemented in L15-T6)

**Context** - The review sheet lists many log entries that point where an accepted dialog line already points.

**Decision** - By default the page shows every dialog row and only the log rows with a proposed target that no dialog row proposed as `accept` covers ([hints.md](hints.md#review-sheet)). The rule changes the display only.

**Consequences** - A log row with a stored decision is always shown, and goes into `hints.tsv` when accepted. A hidden log hint that is never decided is not in the decisions export, so a table built from that export does not contain it, even if it was proposed as `accept`.

## D-032 Local install of unpublished releases

- Date: 2026-12-22
- Status: accepted; extends D-016 (install only from a published GitHub release)
- Decided by: D113 (no public release of a bundle with the locally generated hint table) and dev-lead L15 (explicit local mode, same checks; implemented in L15-T8)

**Context** - From 1.0.6 the release bundle holds `hints.tsv`, generated on the owner's machine from the game data (D-025). That bundle is not published, but `install-release.sh` took releases only from GitHub, and `--from-file` is a test option that is refused on the real paths.

**Decision** - `install-release.sh --local <zip>` installs a final release built by `make-release.sh` from the disk. It is a source of its own next to `<tag>` and shares everything after the download with it: sha256 from `<zip>.sha256`, zip contents, bundle id, version, executable, signature, plan, `y/N`, refusal while the game runs, backup of app and saves, swap. On top it accepts only the name `OpenGothic-X.Y.Z-macos-<arch>.zip` with the same version in the bundle, and refuses release candidates and binaries with the debug interface, since no published release vouches for the zip. `--from-file` stays test-only and refused on the real paths; the checks for `<tag>` are unchanged.

**Consequences** - [release.md](release.md#install-a-local-unpublished-release---local). Only the user runs it; agents test it with scratch dirs. The `.sha256` next to the zip proves integrity, not origin. Releases without the hint table can still be published and installed by tag.

## D-033 Hint targets as precise as the dialog, corrected by local overrides

- Date: 2026-12-22
- Status: accepted; builds on D-025
- Decided by: owner (broad descriptions should name a person or show an area) and dev-lead L15 (rule and mechanism, L15-T7a)

**Context** - Many lines describe a place but had no target, or only a person or a too broad one.

**Decision** - Targets follow the precision of the line: person, exact spot, or one or several zones; online sources only clarify what a line means, never make the target more exact. Corrections live in a local `hints-overrides.json` that `merge --overrides` applies over AI and automatic matches ([hints.md](hints.md#merge-and-hints-reviewjson)). Areas stay whole map zones; no new key kind, schema unchanged.

**Consequences** - The corrections are reproducible after a new AI run but are bound to one `GOTHIC.DAT` and are not in the repository. Stored review decisions are never changed automatically. A few described areas have no matching zone and stay without a hint.

## D-034 Zone targets show as highlighted areas

- Date: 2026-12-22
- Status: accepted; builds on D-030
- Decided by: owner (a broad description shows the general area, a precise one the person or spot) and dev-lead L15 (area = `zone:` targets, no table format change; implemented in L15-T7b)

**Context** - D-030 marks a `zone:` target with a pin at the zone's label, which looks as exact as a person or a spot.

**Decision** - Each `zone:` target tints the whole zone; several per row make a larger area. A more precise target of the same hint inside the zone suppresses the tint. No new key kind, no schema version: older builds read the same table and show pins.

**Consequences** - [hints.md](hints.md#areas), [map.md](map.md#hint-markers-l15-h3), [features/map.md](../features/map.md#hint-markers). Areas are whole map zones; a finer area (circle, sub-zone) would need a new key kind and schema 2, which older builds would reject as a whole table. Without the table only the stored first target shows.

## D-035 The map shows the hints of one tracked quest

- Date: 2026-12-23
- Status: accepted; changes D-030 (hint markers no longer stay on the map for every unlocked hint)
- Decided by: owner (quest list on the left, at most one tracked quest, none tracked = no hints, hints without a quest never shown, a new hint shows once) and dev-lead L25 (only running quests, saved per save slot, tracking ends with the quest; implemented in L25-T1)

**Context** - D-030 keeps a marker for every unlocked hint, so the map fills up with old hints.

**Decision** - The map has a list of the running quests; hint markers and areas show for the tracked one only, plus the new hint while the map is open for it. The quests of a hint are read from the scripts offline (`gen-hints.py link-quests`), by the log calls next to the line; nothing is guessed. They are stored as `#quest` comment lines in `hints.tsv` with a checksum of the quest name, so the schema stays 1 and older builds read the same file. The tracked quest is a new sidecar section `tracked`, kept by older builds that do not know it.

**Consequences** - [map.md](map.md#quest-list-l25-t1), [hints.md](hints.md#link-quests), [features/map.md](../features/map.md#quest-list). About half of the hints have no quest and never show after the first time. `link-quests` has to run after every `build-table`; `make-release.sh` warns about a table without links. A quest is known by its name only, so the links are bound to the language and version of the `GOTHIC.DAT`, like the log hint ids.

## D-036 Journal topics show their people on the map

- Date: 2026-12-28
- Status: accepted; extends D-035
- Decided by: owner (a second collapsible list "General information" with the journal's topics, which marks the people and places of the entries learned so far) and dev-lead L32 (only topics with a mapped entry, one tracked item across both lists, dead or absent people draw nothing; implemented in L32-T1)

**Context** - The journal names traders and teachers, but only as text. These entries are no hints, so D-035 never shows them.

**Decision** - The people an entry is about are worked out offline (`gen-hints.py link-notes`) from the script function that writes the entry, with a local corrections file for the rest. They are stored as `#note` comment lines in `hints.tsv` by the entry's text hash and hold ids only, so the schema stays 1 and older builds read the same file. The map reads the player's own quest log: an entry not learned yet never shows. One item is tracked, a quest or a topic. The `tracked` section gets a trailing kind byte for a topic only.

**Consequences** - [map.md](map.md#general-information-l32-t1), [hints.md](hints.md#link-notes), [features/map.md](../features/map.md#general-information). `link-notes` has to run after every `build-table`; `make-release.sh` warns about a table without note lines. Topics that are general knowledge (languages, recipes, skills) have no targets and are not listed. The links are bound to one `GOTHIC.DAT`. A build before L32-T1 forgets a tracked topic.
