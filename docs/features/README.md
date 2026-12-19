# Features

What this fork adds to OpenGothic for players. Each page describes behaviour, controls and settings. Technical details are in [`docs/tech/`](../tech/), decisions in the [decision log](../tech/decisions.md).

Status: **planned** - decided, not started · **in progress** - being built · **done** - merged to `master`.

| Feature | Status | Summary |
| --- | --- | --- |
| [Mouse cursor](mouse-cursor.md) | in progress (T1a, T1b and the T11 fullscreen fix done, custom cursor planned) | Usable mouse cursor in menus and UIs; hold Alt/Option to use it during play |
| [World map](map.md) | in progress (phases 1 and 2 done: map view, fog of war, own pins, zoom and drag) | Key M opens a map with your position, fog of war, own pins and markers; zoom with the mouse wheel |
| [Console commands (Marvin)](console-commands.md) | in progress (T12) | F2 console commands to set the hero's attributes, fight talents and learning points, and print them |
| Custom Gothic-style cursor | planned (later) | Replaces the system arrow cursor; see [mouse-cursor.md](mouse-cursor.md#later) |

Developer-only features (not part of player builds), such as the [debug interface](../tech/debug-interface.md), are documented in `docs/tech/`.

## Adding a feature page

Create `<feature>.md` with these sections and add a row above:

1. **Status** - planned / in progress / done, with what is already available
2. **What it does** - behaviour from the player's view
3. **Controls** - keys and mouse
4. **Settings** - `Gothic.ini` keys or menu entries, with defaults
5. **Known limitations**
