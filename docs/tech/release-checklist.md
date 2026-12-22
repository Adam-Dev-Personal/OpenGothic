# Release checklist

How a release goes from a release candidate (RC) to the installed app. The RC carries the debug interface and is reviewed in the Warfish debug hub; the final is built from the same commit without it ([D-017](decisions.md#d-017-hub-reviewed-release-candidates-final-without-debug-features)). The process and the scripts are in [release.md](release.md).

> **Run the RC only through the dev launcher.** Never double-click the RC's `OpenGothic.app` and never point it at the stable data dir: it would play with the stable saves and settings. RCs are not for players.

Copy this list into the release's tracking issue or PR comment and tick it off. Write down the RC version, its commit and any deviation.

## Step 1: build the RC (agent or user)

```sh
tools/release/make-release.sh -v 1.0.0-rc.N        # from origin/master, debug interface ON
```

- [ ] The script ends with `done`; `binary ok` says `debug interface present`.
- [ ] `shasum -a 256 -c OpenGothic-<version>-macos-arm64.zip.sha256` in the RC dir says `OK`.
- [ ] `RELEASE_NOTES.md` starts with "Release candidate with debug interface - not for players".

## Step 2: hub review (agent runs, user approves)

Start the RC through the dev launcher with the debug hub running (the hub with the Review tab, 2.1 or later):

```sh
RC=~/Dev/OpenGothic-dev/releases/1.0.0-rc.N
OG_BIN="$RC/app.noindex/OpenGothic.app/Contents/MacOS/Gothic2Notr" tools/dev/run-dev.sh -window -headless-tick -save 20
```

`-headless-tick` lets the window be hidden or covered while the flow runs. The dev save in slot 20 must exist in the run dir ([debug-interface.md](debug-interface.md#dev-save-one-time-setup)). Agents use their own `OG_DEV_DIR` and `OG_INSTANCE` ([release.md](release.md#test-a-release-candidate)).

- [ ] Once the game shows the world, run the `release-review` flow: `run_flow {flowId: "release-review"}` (MCP tool, for example by asking an agent; *Recapture* on an item in the Review tab re-runs its flow later). It takes about 20 s and passes all 65 steps.
- [ ] The Review tab (`open_debug_hub {tab: "review"}`, or `http://127.0.0.1:7430/?tab=review`) lists 12 scenarios captured with `OpenGothic fork <version>+<commit>`: `menu/main`, `menu/status`, `world/start-xardas`, `world/khorinis-market` (clip), `inventory/player`, `map/fog-start`, `map/fog-explored`, `map/pins`, `map/pin-picker`, `map/real-map-pins`, `document/letter`, `dialog/xardas-choices`.
- [ ] The user goes through each item's "What to check" list and approves it, or rejects it with a comment. A rejected item means a fix PR and a new RC.

What each scenario shows: [debug-interface.md](debug-interface.md#release-review).

## Step 3: manual checks the hub cannot drive (user)

In the same RC, through the dev launcher (window in front, no `-headless-tick` needed):

- [ ] Typing a pin label with umlauts (ä ö ü ß) in the icon bar; Return keeps it, Esc discards the change.
- [ ] In the icon bar: Delete or Backspace removes the selected pin, Esc closes the bar; a right click on a pin deletes it.
- [ ] The map closes with M, Esc, Tab and a right click.
- [ ] Holding Option shows the cursor and freezes the camera; releasing it goes back to mouse look without a jump.
- [ ] Menus: pointing selects entries, a click activates, a right click goes back; it feels right (no lag, no wrong entry). *Options* opens and its sub-menus work.
- [ ] A copy of a real save loads and looks right (never run against the stable data dir):

  ```sh
  cp ~/Library/Application\ Support/OpenGothic/save_slot_<n>.sav ~/Dev/OpenGothic-dev/run/save_slot_19.sav
  OG_BIN=... tools/dev/run-dev.sh -nomenu -save 19
  ```

- [ ] Walking and running through Khorinis (harbour, market, upper quarter) feels as smooth as the stable app.

Afterwards restore `~/Dev/OpenGothic-dev/run/Gothic.ini` if you changed it and delete test saves you no longer need (slot 19).

## Step 4: build the final from the RC's commit (user, or agent on the user's go)

```sh
tools/release/make-release.sh -v 1.0.0 -n      # check: picks the newest RC's commit, review summary from the hub
tools/release/make-release.sh -v 1.0.0         # debug interface OFF, smoke start
```

- [ ] The dry run names the RC and its commit and reports all items of that RC approved (`12 approved, 0 open, 0 rejected`).
- [ ] The build ends with `smoke ok: "OpenGothic fork <version>+<commit>"` and `done`; `binary ok` says `no debug-interface symbols`.

The final differs from the reviewed RC only by the debug-interface code; the smoke start checks that it reaches the main menu.

## Step 5: publish (user only)

`gh release create fork-v<version> ...` as in [release.md](release.md#publish-user-only). Skip this step for a release that is not published.

## Step 6: install (user only)

`tools/release/install-release.sh fork-v<version>` as in [release.md](release.md#install-and-roll-back-user-only-install-releasesh); not published: `tools/release/install-release.sh --local <zip>` ([release.md](release.md#install-a-local-unpublished-release---local)). Note the result in [release.md](release.md#release-candidates-so-far).
