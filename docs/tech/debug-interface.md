# Debug interface

**Status: T4a done (read-only core); T4b (commands, screenshots, flows) planned.**

Dev builds connect to the Warfish debug-hub, so tools, CI and coding agents can see what the running game is doing without a human at the keyboard. T4a reports the current screen (state) and game data; T4b adds commands that change the game.

Decisions: [D-006](decisions.md#d-006-debug-interface-for-tools-and-agents), [D-008](decisions.md#d-008-debug-interface-split-and-design), [D-009](decisions.md#d-009-debug-interface-state-derivation-and-snapshot-rules).

| | |
| --- | --- |
| Hub endpoint | `ws://127.0.0.1:7430` (local only; port from `WARFISH_DEV_PORT`) |
| Protocol | debug-interface v2: `docs/DEBUG-INTERFACE.md` and `docs/statemap-protocol-v1.md` in the `warfish-studio-dev-mcp` repository |
| Product | id `opengothic`, name "OpenGothic (fork)", engine `opengothic`, platform `macos` / `linux` / `windows` / `android` |
| Version | `version` = `appBuild` from `game/build.h`; `build` = `git describe --always --dirty` at configure time |
| Capabilities | `[]` in T4a (the hub sends only `ping`) |

## Build and runtime switches

| Switch | Effect |
| --- | --- |
| CMake `OPENGOTHIC_DEBUG_INTERFACE` | Default **ON** for `Debug` and `RelWithDebInfo`, **OFF** for `Release`, `MinSizeRel` and an empty build type (multi-config generators). When OFF, `common/debuginterface/` is not compiled, the define is absent and every hook compiles away. |
| CMake `OPENGOTHIC_DEBUG_INTERFACE_TESTS` | Default OFF. Builds the `DebugInterfaceTests` executable and registers it with CTest. |
| `-no-debug-interface` | Command-line flag (only in builds with the option ON): no network thread, no connection attempts. |
| `WARFISH_DEV_PORT` | Hub port (default 7430). The host is always `127.0.0.1`. |

The option is a CMake cache variable: its default is taken from `CMAKE_BUILD_TYPE` on the first configure of a build directory. Use a separate build directory per build type, or pass `-DOPENGOTHIC_DEBUG_INTERFACE=OFF` explicitly. Configure prints `OpenGothic debug interface: ON|OFF` and warns when the option is ON for a non-dev build type.

> **Note:** upstream's CI workflow and `linux/debian/rules` build `RelWithDebInfo`, so their artifacts would contain the interface. Published fork releases must be built as `Release` or with `-DOPENGOTHIC_DEBUG_INTERFACE=OFF`.

To check a build: `nm -C build/opengothic/Gothic2Notr | grep DebugInterface` lists symbols only when the interface is compiled in.

## How to run with the hub

1. Start the debug-hub (it is part of `warfish-studio-dev-mcp`; a Claude session with the Warfish MCP server usually runs it).
2. Build with the option ON (any `RelWithDebInfo` build) and start the game through the dev launcher:

   ```sh
   OG_BIN="$PWD/build/opengothic/Gothic2Notr" tools/dev/run-dev.sh -window            # main menu
   OG_BIN="$PWD/build/opengothic/Gothic2Notr" tools/dev/run-dev.sh -window -nomenu    # straight into a new game
   ```

3. `log.txt` gets one line when the connection comes up (`debug-interface: connected to debug-hub on port 7430`) and one when it drops. Without a hub the game logs nothing and runs as usual; it retries in the background.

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

- `MainWindow`: one member `debugInterface` (declared last, so the UI widgets it references exist) and one `debugInterface.tick()` at the top of `render()`.
- `CommandLine`: the `-no-debug-interface` flag and `isDebugInterfaceEnabled()`.

### Threading

- The network thread owns the socket. It connects, sends what the game thread queued, waits up to 20 ms for incoming data and pushes received text messages and `Connected` / `Disconnected` events into the inbox. WebSocket-level ping/pong and close are handled on this thread.
- Reconnect: exponential backoff 0.5 s → 1 s → … → 5 s; after a drop it waits 0.5 s. Connect timeout 1 s, send timeout 2 s.
- Queues are bounded (256 entries; the oldest entry is dropped). Messages queued while offline are discarded, since every message carries a full snapshot.
- The game thread calls `tick()` once per frame. It never blocks on the network, catches every exception (logged once) and does nothing while offline except draining the inbox.
- State and data are built only on the game thread. While a world loads or a save is written, the game session belongs to the loader thread, so the snapshot does not touch the world or the player then (`world`, `player` and friends are `null`).

### What is sent when

- On connect: `hello` with product, `interface: "2"`, `capabilities: []`, manifest, current state, params and data, and `disabledActions`.
- A state or params change is sent immediately, with data.
- Data is rebuilt at most every 100 ms and sent only if it changed (about 10 messages per second at most while the hero moves; none while nothing changes).
- `disabledActions` lists all actions on every message (T4a implements none).
- Commands: `ping` → `ok: true, result: {"pong": true}`. `navigate`, `action`, `setData`, `screenshot` → `ok: false`, error `"<kind>: not implemented yet (T4b)"`. Unknown kinds → `ok: false`. Every result carries the current state and data. The hub does not send these kinds anyway because the product lists no capabilities.

## States

Derived each frame from the UI widgets and `Gothic`, in this order of precedence (the first match wins):

| State | Condition | Params | Invariants |
| --- | --- | --- | --- |
| `loading` | `Gothic::checkLoading() != Idle` | `op`: `load`/`save`; `world` (new game, incl. `-nomenu`) or `save` (save file) when known | `data.player` notExists |
| `video` | video widget active | | |
| `chapter` | chapter screen active | | `data.paused` eq true |
| `console` | Marvin console open | | |
| `main_menu` | script menu active | `menu`: `main` / `status` / `log` (from the menu's close key); `inGame` | `data.ui.cursor` eq true; `params.menu` in list |
| `document` | document view active | `kind`: `map` (document has world coordinates) / `document` | `params.kind` in list |
| `inventory` | inventory screen active | `mode`: `player` / `trade` / `loot` / `lockpick`; `source`: `chest` / `body` for loot | `data.player` exists |
| `dialog` | dialog choices or subtitle on screen | | `data.player` exists |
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

By the player or by a (T4b) action: `main_menu → loading` (`new_game`, `load_save`), `main_menu ↔ in_world` (Esc / B / L), `in_world ↔ inventory` (`open_inventory` / `close_inventory`), `in_world → dialog`, `dialog ↔ inventory` (trade), `in_world → document` (`open_map`, `open_document`), `inventory → document`, `document → in_world`, `in_world ↔ console`, `in_world → loading` (`quick_save`, level change), `chapter → in_world`.

## Data reference

All fields are read-only (`dataSchema` marks them `readOnly`). Fields that need a game session are `null` outside one and while loading.

| Path | Type | Source |
| --- | --- | --- |
| `build.version` | string | `appBuild` (`game/build.h`) |
| `build.git` | string | `git describe --always --dirty` at configure time |
| `build.platform` | string | compile-time platform |
| `world` | string / null | `World::name()`, e.g. `newworld.zen` |
| `chapter` | int / null | script variable `KAPITEL` |
| `time.day`, `time.hour`, `time.minute` | int | `World::time()` |
| `player.hp`, `maxHp`, `mana`, `maxMana` | int | `Npc::attribute(ATR_*)` |
| `player.level`, `xp`, `learningPoints` | int | `Npc::level()`, `experience()`, `learningPoints()` |
| `player.gold` | int | `Inventory::goldCount()` |
| `player.guild` | int | `Npc::guild()` (GIL_* id) |
| `player.position.{x,y,z}` | int (cm, rounded) | `Npc::position()` |
| `player.waypoint` | string / null | waypoint the hero last stood on |
| `player.nearestWaypoint` | string / null | nearest waypoint; recomputed only after the hero moved 1 m |
| `inventory.count` | int | item stacks |
| `inventory.equipped[]` | string | script instances of equipped items |
| `inventory.top[]` | `{id, name, count}` | first 20 stacks in inventory order (`id` = script instance, `name` = display name) |
| `questsActive` | int / null | running quests in the quest log |
| `paused` | bool | `Gothic::isPause()` |
| `ui.cursor` | bool | `MainWindow::uiCursor()` ([mouse-cursor.md](mouse-cursor.md)) |
| `settings.mouseCursorToggle` | int | `Gothic.ini [GAME] mouseCursorToggle` |

Strings are sent as valid UTF-8 (invalid bytes become `?`), since the hub drops connections that send invalid UTF-8.

## Actions (declared, implemented in T4b)

All are listed in `disabledActions`, so the hub refuses to run them.

| Action | Params | Available in |
| --- | --- | --- |
| `marvin` | `command` | `in_world`, `console` |
| `teleport_waypoint` | `waypoint` | `in_world` |
| `give_item` | `item`, `count` | `in_world`, `inventory` |
| `set_time` | `hour`, `minute` | `in_world` |
| `heal` | | `in_world`, `inventory`, `dialog` |
| `new_game` | | `main_menu` |
| `load_save` | `slot` (1–20 or `q`) | `main_menu`, `in_world` |
| `quick_save` | | `in_world` |
| `open_inventory`, `close_inventory` | | `in_world` / `inventory` |
| `open_map` | | `in_world` |
| `open_document` | `item` | `in_world` |

## What T4b adds

- `navigate` (jumps to `main_menu` / `in_world`), the actions above, `setData` where it makes sense, `screenshot`; with them the matching `capabilities` and an empty `disabledActions`.
- Menu names for sub-menus, shipped flows, live verification of transitions.

## How agents use it

Through the Warfish MCP tools of `warfish-studio-dev-mcp`:

1. `list_products`: `opengothic` appears with `connected: true` and its current state.
2. `get_state_map` (`productId: "opengothic"`): states with docs, transitions (automatic ones marked), actions and their availability.
3. `get_product`: live state, params, data, disabled actions, invariant results and recent events.
4. `get_events`: state changes as they happen; undeclared transitions are flagged as "undocumented".

Example: start the game with `-nomenu`, then `get_product` shows `currentState: "loading"` with `params.world`, then `video` (intro), then `in_world` with `data.player.position` and `data.time` updating.

## Tests

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DOPENGOTHIC_DEBUG_INTERFACE_TESTS=ON
cmake --build build --target DebugInterfaceTests
ctest --test-dir build --output-on-failure
```

`tests/debuginterface/main.cpp` uses plain checks (no framework) and covers SHA-1 / base64 test vectors, the RFC 6455 accept-key example, frame encoding (RFC 6455 examples, masking, 7/16/64-bit lengths), decoding (byte-by-byte, fragmentation with interleaved ping, pong, close, protocol errors), `hello` / `state` / `result` JSON, the manifest's consistency and UTF-8 sanitising. CI does not run it yet (needs owner approval).
