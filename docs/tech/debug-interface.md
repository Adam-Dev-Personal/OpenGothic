# Debug interface

**Status: T4a (read-only core), T4b (commands, screenshots, flows), T6 (headless tick), T8 (videos while headless, `new_game` skips the intro) and T9 (`release-review` flow for the hub's Review tab) done.**

Dev builds connect to the Warfish debug-hub, so tools, CI and coding agents can see what the running game is doing without a human at the keyboard. It reports the current screen (state) and game data (T4a), and takes commands that change the game, screenshots and shipped flows (T4b).

Decisions: [D-006](decisions.md#d-006-debug-interface-for-tools-and-agents), [D-008](decisions.md#d-008-debug-interface-split-and-design), [D-009](decisions.md#d-009-debug-interface-state-derivation-and-snapshot-rules), [D-010](decisions.md#d-010-debug-interface-commands-and-screenshots), [D-013](decisions.md#d-013-headless-tick-for-the-debug-interface), [D-017](decisions.md#d-017-hub-reviewed-release-candidates-final-without-debug-features), [D-018](decisions.md#d-018-debug-interface-build-id-at-build-time).

| | |
| --- | --- |
| Hub endpoint | `ws://127.0.0.1:7430` (local only; port from `WARFISH_DEV_PORT`) |
| Protocol | debug-interface v2: `docs/DEBUG-INTERFACE.md` and `docs/statemap-protocol-v1.md` in the `warfish-studio-dev-mcp` repository |
| Product | id `opengothic`, name "OpenGothic (fork)", engine `opengothic`, platform `macos` / `linux` / `windows` / `android`; `instance` = `$OG_INSTANCE` or `pid<n>`, so several games show up as `opengothic@<instance>` |
| Version | `version` = `appBuild` from `game/build.h`; `build` = `git describe --always --dirty` at build time: every build runs `cmake/og-git-version.cmake`, which rewrites `og_git_version.h` in the build dir only when the id changed (`unknown` without git) |
| Capabilities | `navigate`, `action`, `setData`, `screenshot` |

## Build and runtime switches

| Switch | Effect |
| --- | --- |
| CMake `OPENGOTHIC_DEBUG_INTERFACE` | Default **OFF** for every build type; dev builds opt in with `-DOPENGOTHIC_DEBUG_INTERFACE=ON`. When OFF, `common/debuginterface/` is not compiled, the define is absent and every hook compiles away. |
| CMake `OPENGOTHIC_DEBUG_INTERFACE_TESTS` | Default OFF. Builds the `DebugInterfaceTests` executable and registers it with CTest. |
| `-no-debug-interface` | Command-line flag (only in builds with the option ON): no network thread, no connection attempts. |
| `-headless-tick` | Command-line flag (only in builds with the option ON, ignored with `-no-debug-interface`): the game keeps ticking at 30 Hz while no frames are presented (window hidden, minimised or covered, display asleep). See [Headless tick](#headless-tick). |
| `WARFISH_DEV_PORT` | Hub port (default 7430). The host is always `127.0.0.1`. |
| `OG_INSTANCE` | Instance name sent to the hub (default `pid<process id>`). Set it when several agents run games against one hub. |

Release candidates are the one exception to "never in a Release build": `make-release.sh` builds them with the option ON so they can be reviewed in the hub; finals are built OFF ([release.md](release.md), D-017). The CMake warning is expected there.

The default is OFF everywhere because upstream's CI workflow and `linux/debian/rules` build `RelWithDebInfo`: a build-type based default would put the interface into their artifacts. The option is a CMake cache variable, so it stays ON in a build directory once set; pass `-DOPENGOTHIC_DEBUG_INTERFACE=OFF` (or use a fresh directory) to remove it. Configure prints `OpenGothic debug interface: ON|OFF` and warns when the option is ON for a `Release` or `MinSizeRel` build.

To check a build: `nm -C build/opengothic/Gothic2Notr | grep DebugInterface` lists symbols only when the interface is compiled in.

## How to run with the hub

1. Start the debug-hub (it is part of `warfish-studio-dev-mcp`; a Claude session with the Warfish MCP server usually runs it).
2. Build with the option ON (`cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DOPENGOTHIC_DEBUG_INTERFACE=ON`, see [building.md](building.md)) and start the game through the dev launcher:

   ```sh
   OG_BIN="$PWD/build/opengothic/Gothic2Notr" tools/dev/run-dev.sh -window            # main menu
   OG_BIN="$PWD/build/opengothic/Gothic2Notr" tools/dev/run-dev.sh -window -nomenu    # straight into a new game
   ```

3. `log.txt` gets one line when the connection comes up (`debug-interface: connected to debug-hub on port 7430 as opengothic@<instance>`) and one when it drops. Without a hub the game logs nothing and runs as usual; it retries in the background.

**By default the game only runs while its window is drawn.** On macOS the frame loop is driven by the display link, which stops while the window is hidden, minimised or fully covered, and with the display asleep or the screen locked: no state updates, no command results (the hub times out after 10 s). This looks like a hang but is not one; the debug interface never blocks the game thread. For unattended runs start the game with `-headless-tick` ([Headless tick](#headless-tick)).

## Headless tick

`-headless-tick` lets agents drive a dev build through the hub while nobody looks at it: the window may be hidden (Cmd+H), minimised or covered, the display asleep or the screen locked.

```sh
OG_INSTANCE=<id> OG_BIN="$PWD/build/opengothic/Gothic2Notr" tools/dev/run-dev.sh -window -headless-tick
```

How it works:

- `MainWindow` owns a `Tempest::Timer` (33 ms, about 30 Hz). Tempest timers run in the event loop and do not depend on the display link.
- `render()` records when it last ran. The timer does nothing while `render()` ran within the last 3 intervals (100 ms), so a visible window behaves as before and nothing ticks twice. Once `render()` stops, the timer runs `debugInterface.tick()` and the game update that `render()` shares (`MainWindow::tickGame()`: game logic, global sounds, animation, camera); it never acquires or presents a swapchain image. As soon as the display link resumes, `render()` takes over again.
- Game speed stays right: the game update measures real time since its last tick (and caps a step at 50 ms), whichever path calls it.
- While headless, resources the game update recycles are freed once no frame is in flight, as `render()` does per frame.
- Videos advance while headless: after the game update the headless tick decodes the next video frame (`VideoWidget::paint`, the step `render()` does before it paints), which waits for the frame's due time as in `render()`. So the video keeps its speed, its sound keeps playing and it ends (and the game goes on) as with a visible window. Videos with more than 30 fps (the tick rate) would play slower; the Gothic II videos have 25 fps.
- `screenshot` (`capture_screen`) works: while headless, `debugCapture()` first paints the UI again (menus, inventory, dialogs; `render()` is not doing it), then renders world and UI offscreen as usual. During a video it paints the frame the headless tick decoded last, so the screenshot shows the current video frame. If the window was never shown and the swapchain has no size, it uses the window size times the UI scale. The two frames a screenshot waits for are headless ticks.
- macOS: the game takes a process activity assertion at start (`NSActivityUserInitiatedAllowingIdleSystemSleep | NSActivityLatencyCritical`, `common/debuginterface/headlessactivity.mm`), so App Nap and timer coalescing do not throttle the timer while the window is hidden. It does not keep the system awake.
- `data.build.headless` is `true` when the game was started with the flag (and the interface is enabled).
- `log.txt` shows the handovers: `debug-interface: headless tick enabled` at start, then `no frames presented, headless tick drives the game` and `frames presented again, headless tick idle` whenever the window is hidden or shown again.

Limits:

- Nothing is presented while headless; the window shows its last frame when it comes back.
- Window capture tools (`tools/dev/capture-dev-window.sh`, computer use) see no new frames while the window is hidden; use the debug `screenshot` command (`capture_screen`).
- The game keeps using CPU while hidden (world, scripts and animation at 30 Hz; about 60-80 % of one core on an M4 Max in the tower start area).
- Verified with a hidden window (T6; videos in T8: the intro played at its own speed, 113 s for 2845 frames at 25 fps, and ended into Xardas' dialog). Display sleep and screen lock take the same path (the display link stops) but were not tested live.
- The flag does not exist in builds with the option OFF: the game logs `unrecognized commandline option: "-headless-tick"` and runs as without it.

## Architecture

```
MainWindow::render() ──tick()──► DebugInterface ──► DebugConnection (own thread) ──► WsClient ──TCP──► debug-hub
       (game thread)              derive state,       inbox/outbox (mutex),            RFC 6455 client,
                                  build data,         reconnect + backoff              POSIX / Winsock
                                  answer commands
```

| File (`common/debuginterface/`) | Role | Game headers |
| --- | --- | --- |
| `wscodec.{h,cpp}` | SHA-1, base64, `Sec-WebSocket-Accept`, frame encode (client masking, 7/16/64-bit lengths), decode with reassembly of fragmented messages, control frames | no |
| `wsclient.{h,cpp}` | TCP connect with timeout, HTTP upgrade handshake, send text, poll; answers WebSocket ping with pong and close with close | no |
| `debugprotocol.{h,cpp}` | JSON for `hello`, `state`, `result`; command parsing; T4a command policy; UTF-8 sanitising | no |
| `debugmanifest.{h,cpp}` | The manifest (states, transitions, actions, data schema) as one JSON literal | no |
| `jsondom.h` | Includes the vendored rapidjson DOM with its compiler warnings silenced | no |
| `debugconnection.{h,cpp}` | Network thread, queues, reconnect | no (only `utils/workers.h` for the thread name) |
| `debuginterface.{h,cpp}` | Game side: state derivation, data snapshot, signal hooks, `tick()` | yes |

Hooks outside the folder, all under `#ifdef OPENGOTHIC_DEBUG_INTERFACE`:

- `MainWindow`: one member `debugInterface` (declared last, so the UI widgets it references exist) and one `debugInterface.tick()` at the top of `render()` (and of the headless tick).
- `MainWindow`: the headless timer, `onHeadlessTick()` (incl. the video frame decode) and the UI repaint in `debugCapture()` ([Headless tick](#headless-tick)).
- `CommandLine`: the `-no-debug-interface` and `-headless-tick` flags, `isDebugInterfaceEnabled()` and `isHeadlessTick()`.

### Threading

- The network thread owns the socket. It connects, sends what the game thread queued, waits up to 20 ms for incoming data and pushes received text messages and `Connected` / `Disconnected` events into the inbox. WebSocket-level ping/pong and close are handled on this thread.
- Reconnect: exponential backoff 0.5 s → 1 s → … → 5 s; after a drop it waits 0.5 s. Connect timeout 1 s, send timeout 2 s.
- Queues are bounded (256 entries; the oldest entry is dropped). Messages queued while offline are discarded, since every message carries a full snapshot.
- The game thread calls `tick()` once per frame (with `-headless-tick`, once per headless tick while no frames are rendered). It never blocks on the network, catches every exception (logged once) and does nothing while offline except draining the inbox.
- Commands are parsed and validated on the game thread inside `tick()`; every game change runs there too. Commands that take longer (loading, saving, screenshots) stay pending and are answered from a later `tick()`.
- Screenshot pixels are read back on the game thread; scaling, PNG/JPEG encoding and base64 run on the network thread when the message is sent.
- State and data are built only on the game thread. While a world loads or a save is written, the game session belongs to the loader thread, so the snapshot does not touch the world or the player then (`world`, `player` and friends are `null`).

### What is sent when

- On connect: `hello` with product (incl. `instance`), `interface: "2"`, the four capabilities, manifest (incl. flows), current state, params and data, and `disabledActions`. The manifest in the hello is the compatible one: flow steps of kind `clip` are sent as `screenshot` steps (see [Hub versions](#hub-versions-and-clip-steps)).
- On the hub's `welcome` with `hub.version` 2.1 or later: a `manifest` message with the full manifest, incl. the `clip` steps.
- A state or params change is sent immediately, with data.
- Data is rebuilt at most every 100 ms and sent only if it changed (about 10 messages per second at most while the hero moves; none while nothing changes).
- `disabledActions` lists the actions that would be refused right now (see the table below); a change is sent at once.
- Every command result carries the current state, data and `disabledActions`. Results are sent within 9 s, below the hub's 10 s limit.

## States

Derived each frame from the UI widgets and `Gothic`, in this order of precedence (the first match wins):

| State | Condition | Params | Invariants |
| --- | --- | --- | --- |
| `loading` | `Gothic::checkLoading() != Idle` | `op`: `load`/`save`; `world` (new game, incl. `-nomenu`) or `save` (save file) when known | `data.player` notExists |
| `video` | video widget active | | |
| `chapter` | chapter screen active | | `data.paused` eq true |
| `console` | Marvin console open | | |
| `main_menu` | script menu active | `menu`: `main` / `status` / `log` (from the menu's close key); `inGame` | `data.ui.cursor` eq true; `params.menu` in list |
| `document` | document view active | `kind`: `map` (document has world coordinates from `Doc_SetLevelCoords`; width and height non-zero, the height is negative in Gothic II) / `document`; for maps also `fog`: true when the [map view](map.md#fog-of-war-t2b) covers unexplored areas; `hint`: the hint id while the map was opened by a [dialog hint](hints.md#runtime) | `params.kind` in list |
| `inventory` | inventory screen active | `mode`: `player` / `trade` / `loot` / `lockpick`; `source`: `chest` / `body` for loot | `data.player` exists |
| `dialog` | dialog choices or subtitle on screen (also while "Hint unlocked" holds the dialog, `data.hints.phase` = `banner`) | | `data.player` exists |
| `paused` | in game, `Gothic::isPause()` | | `data.paused` eq true |
| `in_world` | in game | | `data.player.hp` gte 0; `data.world` exists; `data.paused` eq false |
| `boot` | none of the above (initial state) | | `data.world` notExists |

Notes:

- `main_menu` covers the title menu, the in-game menu with its sub-menus (settings, save, load), the status screen (B) and the quest log (L). Sub-menus keep their parent's close key, so they are reported as `main`; telling them apart needs a small accessor in `MenuRoot` (T4b).
- There is no `steal` inventory mode: pickpocketing in Gothic II is a dialog option. `Ransack` (looting a downed NPC) is reported as `loot` with `source: body`.
- `jumpable`: `main_menu`, `in_world` (declared; the jumps come with T4b).

Every state and transition carries `docs` (summary, details, impactedBy / impacts) in the manifest; `get_state_map` shows them.

### Transitions

Automatic (`auto: true`): `boot → main_menu`, `boot → video`, `boot → loading` (`-nomenu` / `-save`), `video → main_menu`, `video → in_world`, `loading → in_world`, `loading → video` (new game intro), `loading → main_menu` (failed load), `dialog → in_world`, `in_world → chapter`, `in_world → video`, `in_world ↔ paused`.

By the player or by a (T4b) action: `main_menu → loading` (`new_game`, `load_save`), `main_menu ↔ in_world` (Esc / B / L), `in_world ↔ inventory` (`open_inventory` / `close_inventory`), `in_world → dialog`, `dialog ↔ inventory` (trade), `in_world → document` (`open_map`, `open_document`, a [dialog hint](hints.md#runtime) from a log entry), `dialog → document` (automatic: a dialog hint opens the map and pauses the world), `document → dialog` (closing that map resumes the dialog), `inventory → document`, `document → in_world`, `in_world ↔ console`, `in_world → loading` (`quick_save`, level change), `chapter → in_world`.

## Data reference

Fields that need a game session are `null` outside one and while loading. Only the fields marked *writable* can be changed with `setData`; `dataSchema` marks every other field `readOnly`.

| Path | Type | Source |
| --- | --- | --- |
| `build.version` | string | `appBuild` (`game/build.h`) |
| `build.git` | string | `git describe --always --dirty` at build time (refreshed by every `cmake --build`, no reconfigure needed) |
| `build.platform` | string | compile-time platform |
| `build.headless` | bool | started with `-headless-tick` ([Headless tick](#headless-tick)) |
| `world` | string / null | `World::name()`, e.g. `newworld.zen` |
| `chapter` | int / null | script variable `KAPITEL` |
| `time.day`, `time.hour`, `time.minute` | int | `World::time()`; hour and minute *writable* |
| `player.hp`, `maxHp`, `mana`, `maxMana` | int | `Npc::attribute(ATR_*)`; hp and mana *writable* |
| `player.level`, `xp`, `learningPoints` | int | `Npc::level()`, `experience()`, `learningPoints()` |
| `player.gold` | int | `Inventory::goldCount()`; *writable* |
| `player.guild` | int | `Npc::guild()` (GIL_* id) |
| `player.position.{x,y,z}` | int (cm, rounded) | `Npc::position()` |
| `player.waypoint` | string / null | waypoint the hero last stood on |
| `player.nearestWaypoint` | string / null | nearest waypoint; recomputed only after the hero moved 1 m |
| `inventory.count` | int | item stacks |
| `inventory.equipped[]` | string | script instances of equipped items |
| `inventory.top[]` | `{id, name, count}` | first 20 stacks in inventory order (`id` = script instance, `name` = display name) |
| `fog` | object / null | fog of war of the current world ([map.md](map.md#fog-of-war-t2b)); `null` while no world is loaded |
| `fog.cells` | int | explored 1000 × 1000 cells of the current world (`MapFog::count`) |
| `fog.wholeMap` | bool | the hero carries a map of the whole current world, so the map shows no fog (`GameScript::ownsWholeMap`) |
| `mapPins` | object / null | own map pins of the current world ([map.md](map.md#own-map-pins-t2c)); `null` while no world is loaded |
| `mapPins.count` | int | pins in the current world (at most 200) |
| `mapPins.pins[]` | `{index, type, label, x, z}` | in list order; `index` is what `remove_map_pin` takes, `type` one of `merchant`, `teacher`, `loot`, `quest`, `danger`, `note`, `x` / `z` world units rounded to int |
| `mapZoom` | object / null | zoom and click-to-zoom state of the open map: `{level, centerU, centerV, selectedZone, selected, subMap, parent}` (`selectedZone` zone id or null, `subMap` the upper-case item instance of the sub-map shown instead of the world map or null, `parent` true while Esc returns to a world map); `null` when no map is open (L15-T4) |
| `mapWaypoint` | object / null | the waypoint of the current world: `{world, x, z, label, distance}` (`distance` in world units from the hero); `null` when there is none (L15-T3) |
| `mapZones` | object / null | discovered map zones of the current world ([map.md](map.md#zones-t15)); `null` while no world is loaded |
| `mapZones.count`, `mapZones.total` | int | discovered zones, zones of the current world in the zone table |
| `mapZones.discovered[]` | string | zone ids in the order they were discovered (e.g. `city_harbour`) |
| `mapNpcs` | object / null | NPC tags of the current world: NPCs the hero talked to or targeted ([map.md](map.md#npc-tags-t16)); `null` while no world is loaded |
| `mapNpcs.count`, `mapNpcs.shown`, `mapNpcs.quest` | int | tags of the current world (at most 1024); tags with a marker on the map (NPC in the world and alive); shown tags whose name appears in an open quest-log entry ([T17](map.md#quest-npcs-t17)) |
| `mapNpcs.tags[]` | `{instance, kind, world, name, x, z, shown, quest, questTopic}` | in the order the hero met them; `instance` the script instance (e.g. `VLK_407_HAKON`), `kind` one of `enemy`, `friendly`, `trader`, `trainer`, `trader_trainer`, `name` the display name, `x` / `z` the live position rounded to int (all three `null` if the NPC is not in the world), `shown` whether the map draws it, `quest` whether it is shown with the gold quest ring (name appears in an open quest-log entry, T17), `questTopic` the title of the first running mission naming it (`null` if `quest` is false) |
| `mapNpcs.tagged`, `mapNpcs.unveiled`, `mapNpcs.unveiledQuest` | int | tag markers (same as `shown`); markers of NPCs unveiled by opened map items ([map.md](map.md#unveiled-npcs-l15-t5)): living, human, non-hostile NPCs of the current world inside an opened item's area that carry no tag marker; of those, the ones with the gold quest ring |
| `mapNpcs.unveiledNpcs[]` | `{instance, name, x, z, quest, questTopic, unveiled}` | one entry per unveiled marker, live position rounded to int, `unveiled` always `true`; empty until a map item is in `mapOpenedMapItems` (use `give_item` then use it, or `map_opened_item add`) |
| `mapChests` | object / null | chests the hero touched in the current world ([map.md](map.md#chests-t18)); `null` while no world is loaded |
| `mapChests.count`, `mapChests.total` | int | chests shown on the map (still locked or holding items), touched chests |
| `mapChests.chests[]` | `{id, x, z, locked, items}` | in touch order; `id` is `name:<vob name>` or `pos:x:y:z`, `x` / `z` rounded; `locked` (bool) and `items` (int) are read live, `null` if the container was not found |
| `mapStorage` | object / null | where the map data of the session lives ([map.md](map.md#storage-l15-t2)); `null` without a session |
| `mapStorage.sidecar` | string | sidecar state at load: `bound`, `none`, `stale-adoptable`, `stale-foreign`, `unreadable` (the last two get a new playthrough id); `new` for a new game; `bound` after a save |
| `mapStorage.playthrough`, `mapStorage.revision` | string, int | playthrough id (16 hex characters, or `legacy`) and the revision of `playthrough_<id>.ogmap` (+1 per write, 0 = not written yet) |
| `mapStorage.pinSource`, `mapStorage.seedSlot` | string, string / null | where the pins came from at load: `playthrough file`, `zip seed`, `legacy seed` (then `seedSlot` names the save), `legacy union`, `adopted stale`, `older file merged`, `empty` ([map.md](map.md#load-rules)) |
| `mapStorage.pinsTotal`, `mapStorage.hints` | int | own pins of all worlds, unlocked hints |
| `mapStorage.mapDataSaved`, `mapStorage.lastError` | bool, string / null | `false` with the message after a sidecar or playthrough file could not be written (the game shows "Map data not saved"); back to `true` / `null` after the next successful write or load |
| `mapStorage.waypoint` | object / null | `{world, x, z, label}` of the one waypoint, `x` / `z` rounded |
| `mapStorage.openedMapItems[]` | string | upper-case map item instances opened at least once |
| `mapQuests` | object / null | quest list of the map (L25-T1, [map.md](map.md#quest-list-l25-t1)); `null` while no world is loaded: `{tracked, shown, open, quests: [{name, hints, hintsHere}]}`. `tracked` is the tracked quest or `null`; `shown`: the open document has the list; `open`: it is unfolded; `quests`: running quests, newest first, with their unlocked hints and how many of these have a target in this world. Names are quest log names; bytes that are not valid UTF-8 are `?` |
| `mapNotes` | object / null | note topics below the quest list, "General information" (L32-T1, [map.md](map.md#general-information-l32-t1)); `null` while no world is loaded: `{tracked, open, notes: [{name, entries, entriesHere}]}`. `tracked` is the tracked topic or `null`, never set together with `mapQuests.tracked`; `notes`: topics with a learned entry that has targets, newest first, with the number of these entries and how many have a target in this world. Names as in `mapQuests` |
| `mapHints` | object / null | hint markers the map shows in the current world: of the tracked quest or note topic (then `id` is the log entry's `LOG_` id) and of the pending hint the map was opened for (L15-H3, [hints.md](hints.md#map-markers)); `null` while no world is loaded: `{count, hover, markers: [{id, kind, target, x, z, resolved, pending, source}], areas: [{zone, hints, pending}]}`. `areas` are the zones tinted on the map ([hints.md](hints.md#areas), L15-T7b). `kind` is `zone`, `place`, `npc`, `monster`, `item` or `wp`; `x` / `z` are `null` while `resolved` is false (nothing drawn); `pending` marks the hint whose banner or map shows; `source` is `table` or `store`; `hover` is the tooltip of the marker under the pointer (`map_click` with `button: "none"`) |
| `hints` | object / null | dialog hints of L15-H2 ([hints.md](hints.md#runtime)); `null` without a session |
| `hints.loaded`, `hints.reason`, `hints.path`, `hints.rows`, `hints.rejected` | bool, string / null, string, int, int | the table state: `loaded: false` with the reason of the `hints: off` log line (`no table`, `too large`, `bad header`, `GOTHIC.DAT checksum differs from hints.tsv`, ...); path as UTF-8; rows read; well-formed rows skipped because the hint store cannot hold them |
| `hints.linked` | int | hints of the table that belong to a quest; the others never stay on the map |
| `hints.notes` | int | journal entries of note topics the table has targets for (L32-T1) |
| `hints.autoJump` | bool | `[GAME] mapHintAutoJump` |
| `hints.unlockedCount`, `hints.unlocked[]` | int, string | hint ids in the save's store (the last 64) |
| `hints.phase` | string | `none`, `wait_line` (the line still plays), `banner` ("Hint unlocked" shown, dialog held), `map` (map open, world paused) |
| `hints.queued` | int | notifications waiting, including the one shown |
| `hints.pending` | object / null | `{id, source, world, targets[], inWorld, mapOpened}` of the notification shown or next (`HintRuntime::pending()`, the H3 hook) |
| `questsActive` | int / null | running quests in the quest log |
| `dialog` | object / null | only while a dialog runs |
| `dialog.choices[]` | string | choice titles while the choice menu is shown, else empty (`DialogMenu::choiceTitle`) |
| `dialog.selected` | int / null | highlighted choice; `null` while no choices are shown |
| `paused` | bool | `Gothic::isPause()` |
| `ui.cursor` | bool | `MainWindow::uiCursor()` ([mouse-cursor.md](mouse-cursor.md)) |
| `settings.mouseCursorToggle` | int | `Gothic.ini [GAME] mouseCursorToggle` |
| `settings.mapHintAutoJump` | int | `Gothic.ini [GAME] mapHintAutoJump` (default 1) |

Strings are sent as valid UTF-8 (invalid bytes become `?`), since the hub drops connections that send invalid UTF-8.

## Commands

| Kind | Params | Behaviour |
| --- | --- | --- |
| `ping` | | `{"pong": true}` |
| `navigate` | `stateId`, `params` | Jumps to `main_menu` or `in_world` (the only states marked `jumpable`), see below. |
| `action` | `actionId`, `params` | Runs one of the actions below. |
| `setData` | `patch` | Changes writable data fields. |
| `screenshot` | `maxWidth` (16–4096, default 1280), `format` (`png` default, `jpeg`) | Full frame incl. UI as `{mime, base64, width, height}`. |

Errors are `ok: false` with a message that says what to do instead. Unknown parameters are rejected.

### navigate

| Target | Params | Effect |
| --- | --- | --- |
| `main_menu` | `menu`: `main` (default), `status`, `log` | Out of game: skips the boot videos and shows the main menu. In game: closes inventory, document, console and opens the menu. Refused while loading, during a cutscene or a cutscene video. |
| `in_world` | none | Resumes a running game (closes menus and overlays); without a game it starts a new one. |
| `in_world` | `save`: slot 1–20 or `q` | Loads `save_slot_<n>.sav` (quick save: `save_slot_0.sav`) from the working directory. Fails if the file does not exist. |
| `in_world` | `newGame: true` | Starts a new game (`save` and `newGame` exclude each other). |

Loads answer when loading is done and the game reached `in_world`; intro videos and chapter screens on the way are skipped with Esc, like a player would. If that takes longer than 9 s the result is the error `timeout, still loading` (use a flow `wait` with `untilState` afterwards). A running dialog refuses `main_menu` and the plain resume; `save` or `newGame` leave it by loading. A new game starts in Xardas' dialog, so `navigate in_world {newGame: true}` ends in `dialog`; flows start from the dev save instead.

### Actions

| Action | Params | Available in | Result / notes |
| --- | --- | --- | --- |
| `marvin` | `command` | `in_world`, `console` | `{output}` with the console output; unknown commands fail. The respec commands (`set attribute`, `set talent`, `set lp`, `show abilities`, see [console commands](../features/console-commands.md)) also need Marvin mode: start the game with `-devmode` |
| `teleport_waypoint` | `waypoint` | `in_world` | the waypoint must exist in the current world (also tried in upper case); uses Marvin's `goto waypoint` |
| `give_item` | `item` (alias `instance`), `count` (alias `amount`, 1–10000) | `in_world`, `inventory` | the item must be a C_ITEM instance |
| `set_time` | `hour` (0–23), `minute` (0–59, default 0), `day` (optional) | `in_world` | without `day`, moves forward to the next hour:minute (Marvin's `set time`) |
| `heal` | | `in_world`, `inventory`, `dialog` | `{hp, mana}` at maximum |
| `new_game` | `intro` (bool, default `false`) | `main_menu` | `{world, intro}`; skips the intro video with Esc as `navigate in_world {newGame: true}` does and answers once it is skipped (`video` shows up for one tick), then Xardas' dialog starts; with `intro: true` it answers when loading is done and the intro plays (state `video`, about 2 minutes; `dialog_skip` skips it) |
| `load_save` | `slot` (1–20 or `q`) | `main_menu`, `in_world` | answers when loading is done; fails if the file does not exist |
| `quick_save` | | `in_world` | writes `save_slot_0.sav` into the working directory; refused in dialogs, cutscenes, while paused or dead, and when the working directory is the installed game's data directory |
| `open_inventory`, `close_inventory` | | `in_world` / `inventory` | |
| `open_map` | | `in_world` | opens the map of the current world as the map key does: the hero's map item if the script's map hotkey picks one (result `item` = its instance; in Gothic II worlds with a map view only when the hero carries a map of the whole world, `data.fog.wholeMap`), otherwise the [map view without an item](map.md#map-view-without-an-item) with fog of war (result `item: null`, state param `fog: true`); fails only in worlds without a map (Irdorath, mods). Right after an item document was closed the hero may still be busy with the item; the action then fails after 3 s with a hint to retry |
| `open_document` | `item` | `in_world` | uses a readable item (map, letter, book); answers when the document is shown |
| `dialog_skip` | | `dialog`, `video` | skips the spoken line (Esc); in `video` skips the video, e.g. the cutscene Xardas' dialog starts (`{skipped: "video"}`); disabled while the choices are shown |
| `dialog_choose` | `index` | `dialog` | moves the selection with the Down key and confirms with Return, like the player; `{index, title}`; only while `data.dialog.choices` is not empty |
| `add_map_pin` | `x`, `z` (numbers, world units as `data.player.position`), `type` (`merchant`, `teacher`, `loot`, `quest`, `danger`, `note`), `label` (optional, valid UTF-8, cut to 24 characters) | `in_world`, `document` | adds an own pin to the current world (T2c); `{count, pin: {index, type, label, x, z}}`; refused when the world has 200 pins |
| `remove_map_pin` | `index` or `all: true` | `in_world`, `document` | removes the pin at `data.mapPins.pins[index]`; later pins move down; `{count, pin}` with the removed pin. `all: true` removes every pin of the current world: `{count, removed}`. Pins are shared by the saves of a playthrough and written to `playthrough_<id>.ogmap` at once ([map.md](map.md#storage-l15-t2)) |
| `map_click` | `u`, `v` (fractions of the first page, 0..1 on the page, -1..2 accepted) or `cell` (a cell id from the last result; not with `u`/`v`, left button only), `button` (`left` default, `right`, `none` = move only) | `document` | a pointer event on the open map through the same code as the mouse (`DocumentMenu::pointerAt()`): left selects a pin or picks a picker, menu or dialog cell; left on a discovered zone zooms to it, highlights it and, for a city quarter with the city map opened, shows the city map (L15-T4); left on parchment outside every zone does nothing; right opens the context menu (`Pin` / `Waypoint` on an empty spot, `Remove pin`, `Remove waypoint`) or closes the picker, and never closes the map; none hovers (tooltip). `cell` resolves in priority: delete dialog, menu, picker. Only on maps with pins (`showPlayer` and world bounds). `{count, open, hover, selected, picker, editing, zone, cells: [{id, u, v}], menu: {open, kind, cells}, confirm: {open, cells}, zoom}`; `zoom` is `data.mapZoom` after the click; `kind` is `empty`, `pin` or `waypoint`; menu cells `pin`, `waypoint`, `remove`; dialog cells `delete`, `cancel`; `zone` is the id of the discovered zone under the pointer (T15) or null; picker `cells` are the six types, `label`, `delete`. Zoomed in (T14), `u` and `v` are fractions of the visible map area. Typing a label needs the keyboard and is not covered |
| `trigger_hint` | `id` (hint id, upper-cased), `kind` (`dialog` or `log`; default `log` for ids starting with `LOG_`, else `dialog`) | `in_world`, `dialog` | unlocks a hint of the loaded table through the same code as a dialog line or log entry (`HintRuntime::trigger`): stores it in the save's hint store and queues "Hint unlocked" (then the map, see [hints.md](hints.md#runtime)). `{id, unlocked, alreadyUnlocked, banner}`: `unlocked: false, alreadyUnlocked: true` for an id the save has; `banner: false` when every target was known. Fails when the hints are off (with the reason), for ids not in the table and for the wrong `kind`. The banner shows in `in_world` too; outside a dialog nothing holds |
| `track_quest` | `quest` (name as in `data.mapQuests.quests`, empty = none) or instead `note` (name as in `data.mapNotes.notes`, empty = none) | `in_world`, `dialog`, `document` | sets the one tracked quest or note topic as a click in the lists does (`GameSession::trackQuest`, L25-T1; `trackNote`, L32-T1): `{tracked, markers}`, `markers` = hint markers the map shows now. Fails for a name that is not a running quest or a listed topic, and for both parameters at once. `map_click` works in fractions of the page, so it reaches the list only where the list lies over the map (then the click goes to the list) |
| `map_zoom` | `level` (1-4), `centerU`, `centerV` (0..1, default 0.5: the map point shown in the middle) | `document` | zooms the open map document (map view or map item) as the mouse wheel does (T14, [map.md](map.md#zoom-and-pan-t14)); the centre is clamped so the map fills the view; `{zoom, centerU, centerV}` after clamping. The zoom resets when a document opens |
| `map_waypoint` | `op` (`set`, `clear`), `x`, `z` (world units, both or neither; `set` without them uses the hero position; not with `clear`) | `in_world`, `document` | sets or clears the one map waypoint (L15-T3); `{waypoint: {world, x, z, label, distance}}` or `{waypoint: null}`. The waypoint is removed by itself within 15 m of the hero ([map.md](map.md#context-menu-and-waypoint-l15-t3)) |
| `map_focus` | `zone` (zone id of the displayed world) or `x`, `z`, `w`, `h` (world rectangle), `highlight` (default true) | `document` | `DocumentMenu::focusOn()`, the function the left click and map hints use ([map.md](map.md#click-to-zoom-and-sub-map-l15-t4)): fits the view and optionally selects the area; never switches to a sub-map, ignores discovery; `data.mapZoom` as result; fails for an unknown zone or an area outside the page (L15-T4) |
| `map_back` | `op` (`back` default = the Esc key, `home` = the Home key) | `document` | presses Esc or Home on the open map: Esc closes a popup, else returns from a sub-map, else clears zoom and selection, else closes the map; Home shows the whole world map; `{open, zoom}` (L15-T4) |
| `map_opened_item` | `op` (`add`, `clear`), `item` (instance name, with `add`) | `in_world`, `document` | adds a map item to the set of items the hero has opened (what using it from the inventory does) or clears the set; `{items}` upper-case. The city map shows on a click in the city only for `ItWr_Map_NewWorld_City` (L15-T4) |

`disabledActions` follows the same checks: an action is listed when the current state is not in its `availableIn`, while loading, or when its own precondition fails (no hero, dead hero for `quick_save`, choices shown or not for the dialog actions, no game session for the pin actions, no map with pins open for `map_click`, no map open for `map_zoom`, `map_focus` and `map_back`, no game session for `map_opened_item` and `track_quest`, hints off or no session for `trigger_hint`).

### setData

Writable: `time.hour`, `time.minute`, `player.hp` (1–maxHp), `player.mana` (0–maxMana), `player.gold` (≥ 0). Any other field is refused with `"<path>" is read-only` and the list of writable fields; nothing is applied unless the whole patch is valid. Time keeps the current day. Gold is changed by adding or removing gold items.

### screenshot

`MainWindow::debugCapture()` waits for the GPU to be idle, renders the current frame (world and UI) once more into an offscreen RGBA8 image and reads it back. This costs one extra frame plus a GPU stall, so it is meant for tests, not for video. The image is downscaled (area average, never upscaled) to `maxWidth` and encoded with Tempest's stb encoders (PNG, or JPEG at quality 90). The capture waits two rendered frames and at least 150 ms after the last command (or the completion of a pending one) so the UI has caught up; script menus (status screen, quest log, in-game menu) get their size from a 100 ms timer after they open.

## Flows

The manifest ships five flows (product `opengothic`); run them with `run_flow`, results with `get_flow_runs`:

| Flow | Steps |
| --- | --- |
| `smoke` | dev save → screenshot → `open_inventory` (state `inventory`, mode `player`) → screenshot → `close_inventory` |
| `teleport-screenshot` | dev save → `teleport_waypoint NW_XARDAS_TOWER_IN1_26` (nearest waypoint matches) → screenshot |
| `save-load-roundtrip` | dev save → gold 1234 → `quick_save` → gold 0 → `load_save q` → gold is 1234 again |
| `release-review` | dev save → one review scenario per player-visible feature (below) → new game; about 25 s |
| `hint-status` | dev save → no hint pending (`data.hints.phase` none, `queued` 0) → table loaded (soft check: fails without a matching `hints.tsv`, the run goes on) |

`save-load-roundtrip` overwrites the quick save (`save_slot_0.sav`) in the dev run directory and, since L15-T2, writes its map files there (`save_slot_0.ogmap`, `playthrough_<id>.ogmap`). Pins set by a flow are kept in the playthrough file of the dev run directory: `release-review` clears the pins of the current world (`remove_map_pin {all: true}`) before and after its pin scenarios, and the waypoint of the playthrough (`map_waypoint {op: "clear"}`) at its start.

### `release-review`

Captures the scenarios a release candidate is reviewed with in the hub's Review tab ([release-checklist.md](release-checklist.md), D-017). Each `screenshot` / `clip` step has a `scenario` id, a `label` (the title in the Review tab), a `description` and 3-5 `checks` (the "What to check" list). Screenshots are 1280 px JPEGs; the clip is 640 px.

| Scenario | Kind | What it shows |
| --- | --- | --- |
| `menu/main` | screenshot | in-game main menu (`navigate main_menu {menu: main}`), incl. the version line |
| `world/start-xardas` | screenshot | the hero in Xardas' tower (dev save) |
| `menu/status` | screenshot | character sheet |
| `inventory/player` | screenshot | own inventory with gold, apples, health potions (`give_item`) |
| `map/fog-start` | screenshot | map view without a map item, fog of war at the start |
| `world/khorinis-market` | clip, 5 s at 6 fps | market stall (`NW_CITY_MERCHANT_PATH_36`) at noon; about 5.9 fps reached (145 ms per frame) |
| `map/fog-explored` | screenshot | fog after 1 s stops at Lobart's farm, the tavern, the lake by Onar's farm and the market |
| `map/pins` | screenshot | four pins with umlaut labels (`add_map_pin`), tooltip of the market pin (`map_click` hover) |
| `map/context-menu` | screenshot | right click on an empty spot: the `Pin` / `Waypoint` menu |
| `map/pin-picker` | screenshot | menu item `Pin` (`map_click {cell: "pin"}`): new pin and icon picker |
| `map/delete-confirm` | screenshot | picker `delete`: the `Delete pin?` dialog |
| `map/waypoint` | screenshot | menu item `Waypoint`: the waypoint flag |
| `map/zone-highlight` | screenshot | left click on a discovered zone (`map_click`): zoom and highlight (L15-T4) |
| `map/city-map` | screenshot | the city map shown after a click on a city quarter with `map_opened_item` set (L15-T4) |
| `map/zoomed` | screenshot | the map view at 3x around the market and Lobart's farm (`map_zoom`), with the five pins (T14) |
| `document/letter` | screenshot | the pass `ItWr_Passierschein` (`open_document`) |
| `map/real-map-pins` | screenshot | `ItWr_Map_NewWorld` (whole map, no fog) with the five pins, tooltip of the quest pin |
| `dialog/xardas-choices` | screenshot | new game (`navigate in_world {newGame: true}`), 6× `dialog_skip`, Xardas' first choices |

Not covered (the hub cannot reach it): the options menu (`navigate main_menu` opens only the main menu, status and log). Start the flow once the game shows a world or a menu; while the game still loads `-save 20` from the command line the first step fails with "already loading". The flow ends in a new game; it never saves.

### Hub versions and `clip` steps

Hubs before 2.1 (the review catalog) strip unknown step fields (`scenario`, `description`, `checks`) but reject flows with an unknown step kind such as `clip`. So the game sends the `hello` with `DebugManifest::compatJson()`: the manifest with every `clip` step turned into a `screenshot` step (`durationMs` and `fps` removed). When the hub's `welcome` reports `hub.version` 2.1 or later, the game sends `{"t":"manifest"}` with the full manifest (`DebugManifest::json()`). On a 2.0 hub `release-review` therefore runs with plain screenshots and no review catalog; on 2.1 it fills the Review tab.

### Dev save (one-time setup)

All flows start with `navigate in_world {save: 20}`, so they do not depend on the intro dialog. Create slot 20 once per dev run directory (`OpenGothic-dev/run`, the working directory of `tools/dev/run-dev.sh`):

1. Start the game through the dev launcher, start a new game and play through Xardas' first dialog. Through the hub: `navigate in_world {newGame: true}`, then repeat `dialog_skip` while `data.dialog.choices` is empty and `dialog_choose` (the last choice ends each branch) while it is not; `dialog_skip` also skips the cutscene in the middle. The dialog ends in the chapter screen; `navigate in_world` closes it. About 25 steps.
2. Save into slot 20 from the game's save menu (Esc → Save Game → last slot), or `quick_save` and copy `save_slot_0.sav` to `save_slot_20.sav` if slot 20 does not exist yet.

If the file is missing, the flows fail on their first step with `save save_slot_20.sav does not exist in the working directory (dev run dir)`.

## How agents use it

Through the Warfish MCP tools of `warfish-studio-dev-mcp`:

1. `list_products`: `opengothic` appears with `connected: true` and its current state.
2. `get_state_map` (`productId: "opengothic"`): states with docs, transitions (automatic ones marked), actions and their availability.
3. `get_product`: live state, params, data, disabled actions, invariant results and recent events.
4. `get_events`: state changes as they happen; undeclared transitions are flagged as "undocumented".
5. `navigate_to_state`, `trigger_action`, `set_product_data`, `capture_screen`: the commands above.
6. `run_flow` / `get_flow_runs`: the shipped flows.
7. Hub 2.1 and later: `list_review_items`, `get_review_item`, `set_review_status` (the user approves in the Review tab: `open_debug_hub {tab: "review"}`), `capture_scenario`.

Examples (product id `opengothic`, or `opengothic@<instance>` when several games run):

- `navigate_to_state {stateId: "in_world", params: {save: 20}}` → loads the dev save; the result arrives when the hero is in the world.
- `trigger_action {actionId: "teleport_waypoint", params: {waypoint: "NW_XARDAS_TOWER_IN1_26"}}`, then `capture_screen {maxWidth: 640, format: "jpeg"}`.
- `set_product_data {patch: {player: {gold: 500}, time: {hour: 22}}}`.
- `trigger_action {actionId: "marvin", params: {command: "cheat god"}}` → `{output: ...}`.

## Tests

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DOPENGOTHIC_DEBUG_INTERFACE=ON -DOPENGOTHIC_DEBUG_INTERFACE_TESTS=ON
cmake --build build --target DebugInterfaceTests
ctest --test-dir build --output-on-failure
```

`tests/debuginterface/main.cpp` uses plain checks (no framework) and covers SHA-1 / base64 test vectors, the RFC 6455 accept-key example, frame encoding (RFC 6455 examples, masking, 7/16/64-bit lengths), decoding (byte-by-byte, fragmentation with interleaved ping, pong, close, protocol errors), `hello` / `state` / `result` JSON (incl. instance and capabilities), the manifest's consistency (actions, availability, flows referring to declared states and actions, the `fog`, `mapPins`, `mapZones`, `mapChests`, `mapNpcs` (incl. `quest` / `questTopic`), `hints`, `mapQuests`, `mapNotes` and `mapHints` data and the document params `fog` and `hint`), the `release-review` flow (scenario ids, titles, descriptions, 2-5 checks each, clip limits), the compatible manifest for hubs before 2.1, the hub version check, `welcome` parsing and the `manifest` message, command parsing and validation for `navigate`, every action (incl. `add_map_pin`, `remove_map_pin`, `map_click`, `map_zoom`, `map_focus`, `map_back`, `map_opened_item`, `trigger_hint`, `track_quest`), `setData` and `screenshot`, save slot parsing, image scaling and UTF-8 sanitising. The target also compiles `common/game/mapnpcs.cpp`, `common/game/mapquestnpcs.cpp`, `common/game/mappins.cpp`, `common/game/mapchests.cpp`, `common/game/mapzones.cpp` and the generated `common/game/mapzonedata.cpp` and includes `common/ui/mapprojection.h` and `common/ui/mapview.h`, all free of game and Tempest code: it tests the page to world mapping (Gothic II's negative world height, corners, round trips), the map zoom and pan of `common/ui/mapview.h` (`fitRect` for click-to-zoom, `common/game/mapitemrects.h`: zone bounds and which map item covers a zone; identity at zoom 1, zoom around the pointer, clamping so the map fills the view, limits, wheel factor, pin scale, label scale), the pin store (limit of 200 per world, save and load through a test stream, truncated entries, label editing and clamping) and the map zones (point in polygon, triangulation, sanity of the generated table: 6-30 points, unique valid ids, labels and places inside; discovery by position, limits, save and load round trip, truncated entries, invalid and duplicate ids) and the chest store (touch, id choice, visibility, save and load round trip, truncated and invalid entries, limit) and the map storage of L15-T2 (`tests/debuginterface/mapstoragetests.cpp`, also compiles `common/game/mapsidecar.cpp`, `mapstorage.cpp`, `mapwaypoint.cpp`, `mapopeneditems.cpp`, `maphints.cpp` and links miniz: sidecar container round trip, every damaged byte and every truncation, newer major and minor, header parsing, fingerprint and bind, pins digest, the load-state table, load rules on synthetic zip saves in a temp dir (legacy seed by highest playtime, never a union, tie by save time; playthrough file, zip seed, damaged and newer playthrough files, stale-adoptable with and without changed pins, stale-foreign and `.stale`, damaged sidecar, unknown sections kept or dropped), a load-only session leaving the dir byte-identical (sha256 of every file), the migration source unchanged, atomic save (unreadable temp save, leftover `.tmp`, crash between the renames, orphan sidecar), New Game playthroughs, the waypoint, opened-items, hint and tracked-quest stores (quest or note topic); with `OG_TEST_SAVE_DIR=<scratch copy>` it also plans the load of every save there and checks the dir is unchanged) and the unveil rules of `common/game/mapunveil.h` (items per world, whole and partial areas, edges, corner order, union, eligibility) and the NPC tags (kind ids, upgrade without downgrade, trader + trainer, classification of a dialog start, teaching-info names, per-world store, name validation, limit of 1024 per world, save and load round trip, truncated and empty entries, unknown kinds, duplicates) and the dialog hint table of L15-H2 (`tests/debuginterface/hinttests.cpp`, also compiles `common/game/hinttable.cpp`, made-up table only: strict header and row rejects, rows the store cannot hold (counted, table stays on), the 32 MB cap, checksum mismatch, missing file, unknown sources, `LOG_` and SHA-256 vectors (incl. the NIST 448-bit message), once per hint and per target, ids already in a loaded save, multi-world and `*` rows (current world first, `*` as a wildcard when checking coverage), the seen flag and the unseen records a loaded save queues again, the quest links and which hints show for a tracked quest, the note topics, and the two-section list panel of `common/ui/maplistpanel.h`) and the quest-NPC matching (whole-word and case-insensitive hits, cp1252 umlaut and sharp-s names, prefix and suffix non-hits, punctuation boundaries, multi-word names, minimum length, German and English stop list, names several NPCs share, empty strings). The game-side behaviour is verified live against the hub (see the T4b PR). CI does not run it yet (needs owner approval).
