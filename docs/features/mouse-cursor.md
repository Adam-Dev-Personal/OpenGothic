# Mouse cursor

## Status

**In progress.**

| Part | Status | Covers |
| --- | --- | --- |
| T1a | done | cursor core, Alt/Option modifier, game menus |
| T1b | done | inventory (own, trade, loot, chest), dialog choices, quest log list; document view unchanged |
| Custom cursor | planned (later) | Gothic-style cursor graphic |
| T11 | done | fix: in fullscreen the click and hover point is exactly at the cursor tip |

The document view (letters, books, maps) has no pages or scrolling; a right click closes it, like Escape (since [T2a](map.md)).

## What it does

- **In menus and other UIs** the system arrow cursor is visible: main menu, settings, save/load, status and log screens, inventory and trading, dialog choices, document view and the Marvin console. While a UI is open the mouse does not turn the camera.
- **In the game menus** (main menu, settings, save/load, status, log) pointing at an entry selects it like the arrow keys do; a click activates it. Sliders follow the mouse while you drag them. The menu sound plays only when the selection actually changes.
- **In the inventory** (own inventory, trading, looting a body, chests) pointing at an item selects it, on either side, like the arrow keys do. A left click uses or equips the item in your own inventory, and moves it to the other side when trading or looting; holding the button keeps moving items, as holding the action key does. While the button is held, moving the mouse does not change the selection. Clicks on empty slots or next to the grids do nothing.
- **In dialogs** pointing at a choice highlights it; a left click picks it. Clicks next to the choices do nothing. Pointing only works while the choices are shown, not while someone speaks.
- **In the quest log** pointing at a quest in the list highlights it; a left click opens it. In the opened quest text the wheel scrolls and a right click goes back.
- Inventory, dialogs and the quest log play no sound when the selection changes, as with the keyboard.
- **In normal play** the cursor is hidden and the mouse turns the camera, as before. In windowed mode the cursor stays visible and you turn the camera by dragging with the left button, as before.
- **Holding Alt/Option in normal play** shows the cursor and freezes the camera, so you can point at things on screen without turning around. Clicks while the cursor is shown do not reach your character (no attack, no action). Release Alt to go back to mouse look; the camera does not jump.
- **Toggle mode** (`mouseCursorToggle=1`): pressing Alt shows the cursor, pressing it again hides it. The toggle switches off by itself when a menu or other UI opens, and when you leave the game.
- During videos and chapter screens the cursor stays hidden.
- **Fullscreen** (T11): what you point at is exactly what gets hovered and clicked, also in fullscreen on MacBooks with a notch. Before T11, on those Macs (with the Dock hidden) fullscreen showed the picture slightly stretched, and the hover and click point sat below the cursor tip: nothing at the top edge, about half a menu line in the middle, more towards the bottom. This was most noticeable with the small icons of the map pin picker. Leaving fullscreen had the opposite effect (point above the tip). Windowed mode was not affected.

## Controls

| Input | Where | Effect |
| --- | --- | --- |
| Mouse move | UIs | moves the cursor |
| Left click | game menus | activates the entry under the cursor; clicks next to entries do nothing |
| Left drag | game menus, on a slider | moves the slider |
| Right click | game menus | goes back one menu (as Escape) |
| Mouse wheel | game menus | moves the selection up or down (unchanged) |
| Mouse move | inventory, dialog choices, quest-log list | selects the item, choice or quest under the cursor |
| Left click | inventory | uses or equips the item under the cursor; when trading or looting moves it to the other side (hold to keep moving) |
| Left click | dialog choices | picks the choice under the cursor |
| Left click | quest-log list | opens the quest under the cursor |
| Right click | inventory, quest-log list | closes it (unchanged) |
| Right click | dialog | skips the current spoken line (unchanged) |
| Mouse wheel | inventory, dialog choices, quest log, quest text | moves the selection or scrolls (unchanged) |
| Right click | document view (letters, books, maps) | closes it, like Escape (T2a) |
| Left click, wheel | document view | nothing |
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

- The document view has no mouse actions except right click to close.
- A selection made with the keyboard changes as soon as the mouse moves over another entry.
- Mouse-wheel camera zoom still works while Alt is held.
- The cursor is the system arrow until the custom cursor is done.

## Later

A Gothic-style cursor graphic will replace the system arrow.

Decision: [D-004](../tech/decisions.md#d-004-mouse-cursor-in-uis-alt-to-show-it-in-play).
