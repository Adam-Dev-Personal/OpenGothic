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

## Inventory, dialog choices, quest log

Each UI has one layout helper that both painting and hit-testing use, so the clickable areas always match what is drawn. Hover selects like the keyboard; there is no browse sound, as the keyboard plays none there. A widget ignores mouse moves while it is inactive, so they still reach `MainWindow`.

| UI | Layout helper | Hit-test | Events |
| --- | --- | --- | --- |
| `InventoryMenu` | `layout()`: header position and the two item grids (`grid[0]` chest/trader/ransack page, `grid[1]` player page; empty when not shown); `drawAll()` draws from it | `slotAt()` maps a point to grid and item index (honours `PageLocal::scroll`, empty slots miss); `selectAt()` sets `page` and `PageLocal::sel`, then `adjustScroll()` | move: `selectAt()`; left press: `selectAt()` + `onItemAction(NSLOT)` on a hit only; right press: `close()`; wheel unchanged |
| `DialogMenu` | `layoutChoices()`: background box (returned) and one text rect per choice (`choiceRows`); `paintChoice()` draws from it | `choiceAt()`: only while `isChoiceMenuActive()` and the open animation is done | move: set `dlgSel`; left press: set `dlgSel` + `onSelect()` on a hit only; right press: `skipPhrase()`; wheel unchanged |
| `GameMenu` quest list | `questListRect()` (list item rect minus frame) and `layoutQuestList()`: visible rows (`questRows`) and the end of the visible range; `drawQuestList()` draws from it | `questAt()`: quest index under a point in `GameMenu` coordinates | `ListViewDialog` (modal overlay) maps its points with `mapToRoot()`; move: set `list.value`; left press: set `list.value` + `showQuest()` on a hit only; right press: close; wheel unchanged |

`InventoryMenu::mouseDragEvent()` accepts the drag while the inventory is open. Tempest then skips the move event, so holding the button on an item (the take timer started by `onItemAction()`) keeps taking that item even if the pointer moves.

`ListContentDialog` (quest text) keeps wheel scrolling and right click to close. `DocumentMenu` has no pages or scrolling. Its `mouseDownEvent()` closes the view on a right click and swallows other clicks while it is open (T2a, [map.md](map.md#document-view-documentmenu)); while it is closed it ignores them, so they still reach `MainWindow`.

## Window size in fullscreen (T11)

`MainWindow::syncClientSize()` (macOS only, `#if defined(__OSX__)`) runs at the start of every `render()`. It compares `SystemApi::windowClientRect()` with the widget size `w()`/`h()` and, if they differ, calls `resize()`, which runs `resizeEvent()` (swapchain reset, camera viewport, recentering as before). It logs

```
window: client size <old w>x<old h> -> <new w>x<new h> without resize event
```

Why: Tempest updates the window size only from `windowDidResize`. The game opens a *maximized* window (frame = the screen's `visibleFrame`) and then switches to fullscreen. On a notched MacBook with the Dock hidden, the fullscreen frame (below the notch) is exactly the maximized frame (1728x1084 pt on a 16" MacBook Pro), so macOS sends no resize: only the title bar goes away and the content grows from 1052 to 1084 pt. Without the check, the widget size, swapchain and Metal drawable stayed at 3456x2104 px while the view was 3456x2168 px. The frame was stretched by 3 %, but mouse events (correct view pixels) were hit-tested against the unstretched layout, so the hit point was below the cursor tip by about 3 % of its height on screen (0 at the top, about 64 px at the bottom). Leaving fullscreen had the mirror-image error. Windowed mode and the mouse conversion in Tempest are correct.

The proper fix belongs in Tempest (`lib/Tempest/Engine/system/api/macosapi.mm`: also dispatch a resize from `windowDidEnterFullScreen:` / `windowDidExitFullScreen:`). The submodule points to upstream Try/Tempest, which this fork does not change, so the fork follows the client rect itself. If upstream fixes it, `syncClientSize()` becomes a no-op and can be removed.

Manual check: start in fullscreen on a notched Mac with the Dock hidden, hover menu entries and map pin picker cells near the bottom edge; `log.txt` shows the line above once after entering fullscreen.
