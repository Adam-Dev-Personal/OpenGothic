# Mouse cursor

## Status

**In progress.**

| Part | Status | Covers |
| --- | --- | --- |
| T1a | done | cursor core, Alt/Option modifier, game menus |
| T1b | planned | inventory, dialog choices, quest log, document view (letters, books, maps) |
| Custom cursor | planned (later) | Gothic-style cursor graphic |

Until a part is done, the screens it covers keep their old mouse handling: the cursor is visible there, but clicks and the wheel act on the current keyboard selection, not on the entry under the cursor.

## What it does

- **In menus and other UIs** the system arrow cursor is visible: main menu, settings, save/load, status and log screens, inventory and trading, dialog choices, document view and the Marvin console. While a UI is open the mouse does not turn the camera.
- **In the game menus** (main menu, settings, save/load, status, log) pointing at an entry selects it like the arrow keys do; a click activates it. Sliders follow the mouse while you drag them. The menu sound plays only when the selection actually changes.
- **In normal play** the cursor is hidden and the mouse turns the camera, as before. In windowed mode the cursor stays visible and you turn the camera by dragging with the left button, as before.
- **Holding Alt/Option in normal play** shows the cursor and freezes the camera, so you can point at things on screen without turning around. Clicks while the cursor is shown do not reach your character (no attack, no action). Release Alt to go back to mouse look; the camera does not jump.
- **Toggle mode** (`mouseCursorToggle=1`): pressing Alt shows the cursor, pressing it again hides it. The toggle switches off by itself when a menu or other UI opens, and when you leave the game.
- During videos and chapter screens the cursor stays hidden.

## Controls

| Input | Where | Effect |
| --- | --- | --- |
| Mouse move | UIs | moves the cursor |
| Left click | game menus | activates the entry under the cursor; clicks next to entries do nothing |
| Left drag | game menus, on a slider | moves the slider |
| Right click | game menus | goes back one menu (as Escape) |
| Mouse wheel | game menus | moves the selection up or down (unchanged) |
| Clicks, wheel | inventory, dialog choices, document, quest log | unchanged: act on the current selection (pointing comes with T1b) |
| Mouse move | normal play | turns the camera (unchanged) |
| Alt/Option (hold) | normal play | shows the cursor and freezes the camera while held |
| Alt/Option (press) | normal play, toggle mode | shows or hides the cursor |

Alt/Option (left and right) is reserved for the cursor and cannot be rebound. Game actions bound to Alt, such as **Jump** or the **map**, no longer fire via Alt; their other bound key still works. The stock Gothic II presets keep Jump on Right Control; the built-in Gothic I presets put Jump only on Alt, so Gothic I players need to rebind Jump in *Settings -> Controls*. Existing bindings in `Gothic.ini` are not changed. The Marvin debug shortcut Alt+P still works.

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

- Inventory, dialog choices, document view and the quest-log list do not react to pointing yet (T1b).
- Mouse-wheel camera zoom still works while Alt is held.
- The cursor is the system arrow until the custom cursor is done.

## Later

A Gothic-style cursor graphic will replace the system arrow.

Decision: [D-004](../tech/decisions.md#d-004-mouse-cursor-in-uis-alt-to-show-it-in-play).
