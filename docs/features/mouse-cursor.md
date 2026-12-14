# Mouse cursor

## Status

**In progress.**

| Part | Status | Covers |
| --- | --- | --- |
| T1a | in progress | cursor core, Alt/Option modifier, game menus |
| T1b | planned | inventory, dialog choices, quest log, document view (letters, books, maps) |
| Custom cursor | planned (later) | Gothic-style cursor graphic |

Until a part is done, the screens it covers work with the keyboard only, as in the original game.

## What it does

- **In menus and other UIs** the system arrow cursor is visible. Point at entries and click them instead of using the arrow keys and Enter.
- **In normal play** the cursor is hidden and the mouse turns the camera, as before.
- **Holding Alt/Option in normal play** shows the cursor and freezes the camera, so you can point at things on screen without turning around. Release Alt to go back to mouse look.

## Controls

| Input | Where | Effect |
| --- | --- | --- |
| Mouse move | UIs | moves the cursor |
| Left click | UIs | selects or activates the entry under the cursor |
| Mouse move | normal play | turns the camera (unchanged) |
| Alt/Option (hold) | normal play | shows the cursor and freezes the camera while held |
| Alt/Option (press) | normal play, toggle mode | shows or hides the cursor |

Alt/Option is reserved for the cursor. Game actions bound to Alt, such as **Jump** or the **map**, no longer fire via Alt. Rebind them in *Settings -> Controls* if you used Alt for them.

## Settings

There is no in-game menu entry: Gothic's menus come from the game's `MENU.DAT` scripts, which the fork does not change. Set the option in `Gothic.ini` (in the game's working directory, next to the save games):

```ini
[GAME]
mouseCursorToggle=0
```

| Key | Values | Default |
| --- | --- | --- |
| `[GAME] mouseCursorToggle` | `0` = hold Alt to show the cursor, `1` = press Alt to toggle it | `0` |

## Known limitations

- Screens not covered yet (see status) still need the keyboard.
- The cursor is the system arrow until the custom cursor is done.

## Later

A Gothic-style cursor graphic will replace the system arrow.

Decision: [D-004](../tech/decisions.md#d-004-mouse-cursor-in-uis-alt-to-show-it-in-play).
