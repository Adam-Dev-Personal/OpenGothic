# Mouse cursor: implementation

Player-facing behaviour: [features/mouse-cursor.md](../features/mouse-cursor.md). Decision: [D-004](decisions.md#d-004-mouse-cursor-in-uis-alt-to-show-it-in-play).

## Cursor state in `MainWindow`

All cursor decisions are made in one place, `common/mainwindow.cpp`:

| Member | Meaning |
| --- | --- |
| `isUiActive()` | a UI is open: `rootMenu`, `inventory`, `dialogs`, `document` or the Marvin `console` |
| `cursorModifier()` | the Alt/Option modifier is active (in game only): `altDown` in hold mode, `cursorToggled` in toggle mode |
| `uiCursor()` (public) | `isUiActive() || cursorModifier()`: the cursor is shown and mouse look is suspended |
| `updateCursor()` | called every `tick()` and on Alt, fullscreen and settings changes; applies the state |

`updateCursor()`:

- resets the toggle when a UI is open or no game is running,
- on a change of `uiCursor()` clears the accumulated mouse delta (`dMouse`), so the camera does not jump, and recenters the system cursor when returning to play in fullscreen,
- sets the cursor shape: Arrow while `uiCursor()` (except during videos) or in windowed mode, Hidden otherwise.

The shape is written to the window and to `rootMenu`, `inventory`, `dialogs` and `document`, and only when it changes. Tempest shows the shape of the *hovered* widget (`Widget::setCursorShape`, `EventDispatcher::implExcMouseOver`), and a widget that accepted a mouse press stays hovered while the button is held. So every top-level widget that can become hovered has to follow the window's shape. UI widgets no longer set `CursorShape::Hidden` themselves; only `VideoWidget` still does.

`[GAME] mouseCursorToggle` is read in `MainWindow::onSettings()`; its default (`0`) is in the `defaults` ini in `Gothic::Gothic` (`common/gothic.cpp`).

## Mouse look and player input

- `processMouse()` (mouse move, fullscreen and windowed left-drag) returns early while `uiCursor()`: no recentering, no `dMouse`.
- `tickMouse()` drops `dMouse` while `uiCursor()`.
- `resizeEvent()` and `focusEvent()` recenter only when `uiCursor()` is false.
- `mouseDownEvent()` does not forward presses to `PlayerControl` while `uiCursor()`. `mouseUpEvent()` forwards a release only if the press was forwarded (`mouseP`), so a click made with the cursor never reaches the player, and a press started in play is still released after Alt.

## Alt/Option modifier

- `keyDownEvent()` / `keyUpEvent()` track `altDown` for `K_LAlt` and `K_RAlt` before any UI routing, so a release is never lost; focus loss clears it.
- After UI routing, Alt is consumed before `KeyCodec`, so actions bound to Alt never fire. In toggle mode the press flips `cursorToggled`.
- Shortcuts are handled by Tempest's dispatcher before `keyDownEvent()`, so `Alt+P` (Marvin) is unaffected.

## HUD hook

`MainWindow::onHudCursor(Tempest::Point)` is called from `mouseMoveEvent()` while the modifier cursor is shown and no UI is open. It has no behaviour yet; HUD hover/click and map pins build on it.

## Game menus

`MenuRoot` forwards mouse input to the current `GameMenu`, on desktop and mobile alike:

| Event | Call |
| --- | --- |
| move | `GameMenu::onMouseMove()`: select the entry under the cursor, `MENU_BROWSE` only if the selection changed |
| press (not right) | `GameMenu::onBeginTouch()`: select the hit entry, remember a hit slider |
| drag | `GameMenu::onDragTouch()`: set the slider value |
| release | `GameMenu::onEndTouch()`: activate the entry if the press hit a non-slider entry and the pointer moved less than 20 px (scaled) |
| right press | `MenuRoot::popMenu()` |
| wheel | `KeyCodec::Forward` / `Back` (unchanged) |

Hit-testing is the former touch-only code: `GameMenu::selectAt()` walks the items in reverse draw order with `touchHitTest()` / `itemRect()` and selects the hit item. Selection side effects (`setSelection`, `updateSavThumb`) run only when the selection changes.
