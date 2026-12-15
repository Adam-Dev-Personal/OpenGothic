# Release checklist

Manual checks on a release candidate before it is published. The user runs them; the process is in [release.md](release.md).

> **Run the RC only through the dev launcher.** Never double-click the RC's `OpenGothic.app` and never point it at the stable data dir: it would play with the stable saves and settings.

Copy this list into the release's tracking issue or PR comment and tick it off. Write down the RC version, its commit and any deviation.

## Setup

```sh
RC=~/Dev/OpenGothic-dev/releases/1.0.0-rc.1      # the RC to test
export OG_BIN="$RC/app.noindex/OpenGothic.app/Contents/MacOS/Gothic2Notr"
cp ~/Dev/OpenGothic-dev/run/Gothic.ini /tmp/Gothic.ini.before-rc   # restore it afterwards
tools/dev/run-dev.sh                                # fullscreen as players use it; add -window for a window
```

- [ ] `shasum -a 256 -c OpenGothic-<version>-macos-arm64.zip.sha256` in the RC dir says `OK`.
- [ ] `codesign --verify --deep --strict "$RC/app.noindex/OpenGothic.app"` prints nothing; `plutil -p "$RC/app.noindex/OpenGothic.app/Contents/Info.plist"` shows `io.github.adam-dev-personal.opengothic` and the expected version.
- [ ] The first line of `~/Dev/OpenGothic-dev/run/log.txt` (after quitting) is `OpenGothic fork <version>+<commit>` (builds from T7 on; older commits print `OpenGothic v1.0 dev`).

## Smoke

- [ ] The game starts and shows the main menu.
- [ ] The main menu works: *Options* opens, sub-menus open and close, *Back* works.
- [ ] *New Game* starts in Xardas' tower.
- [ ] Loading dev save slot 20 works (*Load Game*, or `tools/dev/run-dev.sh -nomenu -save 20`).
- [ ] Quitting from the main menu ends the game cleanly.

## Mouse cursor (T1a, T1b)

[features/mouse-cursor.md](../features/mouse-cursor.md)

- [ ] Menus: pointing selects entries (hover), a left click activates, a right click goes back one menu, a slider in *Options -> Video* or *Audio* follows a drag.
- [ ] Normal play: no cursor; the mouse turns the camera.
- [ ] Holding Option shows the cursor and freezes the camera; releasing it goes back to mouse look without a jump.
- [ ] With the cursor shown, clicks do nothing in the world (no attack, no action).
- [ ] Option does not trigger Jump or the map, even if they are bound to Alt.
- [ ] Toggle mode: quit, set `[GAME] mouseCursorToggle=1` in `~/Dev/OpenGothic-dev/run/Gothic.ini`, start again: Option toggles the cursor; it switches off when a menu opens. Set it back to `0` (or restore the copied `Gothic.ini`).
- [ ] Inventory: hover selects items on both sides, a click uses or equips; trading and looting move the item to the other side; holding the button keeps moving items.
- [ ] Dialog: hover highlights a choice, a click picks it; a right click skips the spoken line.
- [ ] Quest log: hover highlights a quest, a click opens it, the wheel scrolls the text, a right click goes back.

## Map (T2a)

[features/map.md](../features/map.md)

- [ ] Without a map item, M opens the map of the current world with your position.
- [ ] M, Esc, Tab and a right click close the map.
- [ ] Letters and books still open and close as before (Esc, right click).
- [ ] A real map item (for example the cartographer's Khorinis map) still opens with the unfolding animation and works.

## Fog of war (T2b)

- [ ] Walking reveals the map around the hero; unexplored areas stay covered.
- [ ] With a map of the whole world (Khorinis map from the cartographer), M shows the full map without fog.
- [ ] With only the Khorinis city map, the city is uncovered in the fog view.
- [ ] The Valley of Mines and Jharkendar each have their own fog.
- [ ] The fog survives save and load.

## Own pins (T2c)

- [ ] A left click on an empty spot places a pin and opens the icon bar; picking an icon sets it.
- [ ] Typing a label with umlauts (ä ö ü ß) works; Return keeps it, Esc discards the change.
- [ ] Delete or Backspace removes the selected pin or the pin under the pointer; a right click on a pin deletes it.
- [ ] Pins are still there after save and load.
- [ ] Pins show at the same place on a real map item of the same world.

## Saves from the stable install

Never run the RC against the stable data dir. Copy a save instead:

```sh
cp ~/Library/Application\ Support/OpenGothic/save_slot_<n>.sav ~/Dev/OpenGothic-dev/run/save_slot_19.sav
tools/dev/run-dev.sh -nomenu -save 19
```

- [ ] A copy of a real save from the stable data dir (made with the current stable app) loads in the RC in slot 19: hero, inventory, quest log and world look right.
- [ ] Saving it again in the RC (to another dev slot) and loading that works.

## Performance

- [ ] Walking and running through Khorinis (harbour, market, upper quarter) feels as smooth as the stable app; no new stutter or long loading.

## Afterwards

- [ ] Restore `~/Dev/OpenGothic-dev/run/Gothic.ini` from the copy, delete test saves you no longer need (slot 19).
- [ ] Note the result in [release.md](release.md#release-candidates-so-far). If everything passed, continue with [Publish](release.md#publish-user-only).
