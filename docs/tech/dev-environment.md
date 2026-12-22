# Dev environment: stable vs dev

> **Rule:** development never touches the stable install. Dev, staging and test builds run only through [`tools/dev/run-dev.sh`](../../tools/dev/run-dev.sh), with their own copy of the game data and their own saves.

## Stable and dev

| | Stable (the playable install) | Dev |
| --- | --- | --- |
| Binary | `/Applications/OpenGothic.app` (currently the Mac Source Ports build 0.99) | `build/opengothic/Gothic2Notr` of a checkout or worktree, optionally wrapped as `~/Dev/OpenGothic-dev/OpenGothic Dev.app` ([dev app bundle](#dev-app-bundle-opengothic-devapp)) |
| Game data | `~/Library/Application Support/OpenGothic` | `~/Dev/OpenGothic-dev/gamedata/` (APFS clone of the stable data) |
| Saves, `Gothic.ini`, `log.txt` | `~/Library/Application Support/OpenGothic` | `~/Dev/OpenGothic-dev/run/` |
| Started by | the user, from the app | [`tools/dev/run-dev.sh`](../../tools/dev/run-dev.sh), or `open` on the dev app bundle (which runs a copy of it) |
| Replaced | only by a published release of the fork or a local final release (`--local`), installed by the user with `tools/release/install-release.sh` ([release policy](workflow.md#release-policy), [release.md](release.md)) | at any time |

Never write to `/Applications/OpenGothic.app` or `~/Library/Application Support/OpenGothic` during development: no builds, no copied files, no test saves.

## Layout of the dev dir

```
~/Dev/OpenGothic-dev/
  gamedata/            game data (Data/, _work/, system/, ...) without save games and Gothic.ini
  run/                 working dir: dev save games, Gothic.ini, log.txt
  OpenGothic Dev.app   optional: dev build as app bundle (tools/dev/make-dev-app.sh)
  generated/           optional: files generated from the game data, never committed (hint table: hints.md)
```

`gamedata/` is an APFS clone (`cp -c`): it shares disk blocks with the stable data until one side changes, so it costs almost no space. Changes in one copy never affect the other.

## Why the launcher matters

OpenGothic decides where its data and saves are from the command line and the working directory:

- Without `-g`, OpenGothic auto-detects the game data. On macOS it finds `~/Library/Application Support/OpenGothic` and then **changes its working directory there** (`CommandLine::CommandLine` in `common/commandline.cpp`, the `#if defined(__APPLE__)` block after the argument loop).
- Save games (`save_slot_<n>.sav`), `Gothic.ini` and `log.txt` are read and written **relative to the working directory** (`-save` handling in `common/commandline.cpp`, `iniFile` in `Gothic::Gothic` in `common/gothic.cpp`).

So starting a dev build without `-g` would read and overwrite the stable saves and settings. The launcher prevents that:

1. it passes `-g <dev>/gamedata`, so auto-detection and its directory change never happen,
2. it changes into `<dev>/run`, so saves, `Gothic.ini` and `log.txt` go there,
3. it refuses to run if the dev dir is inside the stable data dir or app bundle, and refuses an extra `-g` argument.

## Running a dev build

```sh
tools/dev/run-dev.sh                    # main menu
tools/dev/run-dev.sh -nomenu            # straight into a new game
tools/dev/run-dev.sh -nomenu -save 1    # load dev save slot 1
tools/dev/run-dev.sh -window            # windowed (debugging)
```

All arguments except `-g` are passed through; see upstream's [command-line arguments](../../README.md#command-line-arguments).

| Variable | Default | Meaning |
| --- | --- | --- |
| `OG_DEV_DIR` | `~/Dev/OpenGothic-dev` | dev dir root (`gamedata/`, `run/`) |
| `OG_BIN` | `~/Dev/OpenGothic/build/opengothic/Gothic2Notr` | binary to start; set it to run a worktree's build |
| `OG_STABLE_DIR` | `~/Library/Application Support/OpenGothic` | stable data dir the launcher refuses to use |
| `OG_HINTS` | `<OG_DEV_DIR>/generated/hints.tsv` | dialog hint table the game reads ([hints.md](hints.md#runtime)); the launcher sets it only when it is unset, so a test table can be passed in. Without the file the hints are off (one `hints: off, no table (<path>)` line in `log.txt`) |

The log of the last dev run is `~/Dev/OpenGothic-dev/run/log.txt`.

### Unattended runs (agents)

By default a dev build stops ticking while its window is hidden, minimised or covered, or the display sleeps, so the debug hub sees it hang. For agents that drive a build through the hub without anyone watching, start it with `-headless-tick` (debug-interface builds only) and give it an instance name:

```sh
OG_INSTANCE=<id> OG_BIN="$PWD/build/opengothic/Gothic2Notr" tools/dev/run-dev.sh -window -headless-tick
```

The game then keeps ticking at 30 Hz while no frames are drawn, answers hub commands, and `capture_screen` still returns current images (rendered offscreen). Hiding the window (Cmd+H, or `osascript -e 'tell application "System Events" to set visible of (first process whose unix id is <pid>) to false'`) keeps it off the user's screen. Window captures (`capture-dev-window.sh`, computer use) see no new frames while it is hidden. Details and limits: [debug-interface.md](debug-interface.md#headless-tick). `OG_INSTANCE` is read by the game's debug interface, not by the launcher.

## Dev app bundle (`OpenGothic Dev.app`)

A bare binary is not a macOS app: it has no bundle id, so agent tools that work per app (computer use) cannot be granted access to it. [`tools/dev/make-dev-app.sh`](../../tools/dev/make-dev-app.sh) wraps a dev build into its own app bundle, clearly apart from the stable install:

| | Stable app | Dev app |
| --- | --- | --- |
| Bundle | `/Applications/OpenGothic.app` | `~/Dev/OpenGothic-dev/OpenGothic Dev.app` |
| Bundle id | `com.macsourceports.OpenGothic` | `io.github.adam-dev-personal.opengothic.dev` |
| Name in Dock, app lists, permission dialogs | OpenGothic | OpenGothic Dev |
| Icon | colour | grayscale |

```sh
tools/dev/make-dev-app.sh                              # bundle build/opengothic/Gothic2Notr of this checkout
                                                       # (configured with -DOPENGOTHIC_DEBUG_INTERFACE=ON; warns otherwise)
tools/dev/make-dev-app.sh -b <path>/Gothic2Notr        # bundle another build (e.g. a worktree's)
tools/dev/make-dev-app.sh -n                           # dry run: checks and plan only
open -n ~/Dev/OpenGothic-dev/"OpenGothic Dev.app" --args -window
```

Inside the bundle:

- `Contents/MacOS/Gothic2Notr` - a copy of the given binary. The bundle does not follow rebuilds: run the script again after building. It updates the bundle in place (same path, same bundle id), so granted permissions stay valid.
- `Contents/MacOS/opengothic-dev` - the bundle's executable, a small launcher. It runs the bundled copy of `run-dev.sh` with `OG_BIN` set to the bundled binary, so a start through `open`, Finder or the Dock keeps the dev guarantees: `-g <dev>/gamedata` is always passed, the working dir (saves, `Gothic.ini`, `log.txt`) is always `<dev>/run`, an extra `-g` and stable paths are refused. Each step `exec`s, so the game process keeps the launcher's process id and is the app's process.
- `Contents/Resources/run-dev.sh` - copy of [`tools/dev/run-dev.sh`](../../tools/dev/run-dev.sh); `Contents/Resources/dev-env` - the `OG_DEV_DIR` and `OG_STABLE_DIR` baked in at bundle time (environment variables still override them).
- `Info.plist` with the dev bundle id and name, version `0.0.<commit count>`, the git revision in `CFBundleGetInfoString`; a grayscale icon made from the repo's `icon.ico`, so the Dock tile is easy to tell from the stable app's.
- An ad-hoc signature (`codesign -s -`), so macOS accepts the bundle and its identity stays stable. It is not notarized: `spctl` rejects it, which does not matter for a locally built bundle that never carries a quarantine flag.

The script refuses to write into `/Applications/OpenGothic.app`, into the stable data dir, to a bundle named `OpenGothic.app`, or over an existing bundle with another bundle id; it refuses to bundle the stable app's binary.

Both ways of starting the bundled build register with macOS as *OpenGothic Dev* (`lsappinfo` shows the dev bundle id for the game process):

```sh
open -n ~/Dev/OpenGothic-dev/"OpenGothic Dev.app" --args -window                               # preferred
OG_BIN=~/Dev/OpenGothic-dev/"OpenGothic Dev.app"/Contents/MacOS/Gothic2Notr tools/dev/run-dev.sh -window
```

`open` detaches the game from the shell; find its process id with `pgrep -f "OpenGothic Dev.app/Contents/MacOS/Gothic2Notr"` and stop it with `kill <pid>`.

### Screenshots and input for agents

- **Screenshots without computer use:** [`tools/dev/capture-dev-window.sh`](../../tools/dev/capture-dev-window.sh) `[-p <pid>] [-w <max px>] out.png` finds the running dev build's window (via CoreGraphics) and captures it with `screencapture -x -o -l <window id>`, even when it is covered, at full Retina resolution (`-w 1600` scales it down for PRs). It needs only the Screen Recording permission of the calling app, no computer-use grant, and never matches the stable app. Window captures do not include the mouse cursor.
- **Computer use:** request access to `io.github.adam-dev-personal.opengothic.dev` ("OpenGothic Dev"); the user approves it once per session. Then the `app_*` tools capture and drive the game window by that bundle id.
- **Limitation, a hands-off window is needed:** background computer-use input (`app_click`, `app_key`, `app_batch`) is aborted with "user interrupt" while the user is active on the Mac (keyboard or trackpad events, also in other apps); `app_screenshot` still works. Automated UI checks therefore need a window in which the user leaves the Mac alone. Otherwise the user runs the checks by hand.
- **Dock:** the dev app appears as its own grayscale tile in the Dock, next to a pinned stable *OpenGothic* tile. The new tile shifts the Dock, so watch for a mis-click on the stable tile, which starts the stable app with the stable saves.

## Creating the dev dir

[`tools/dev/setup-dev-env.sh`](../../tools/dev/setup-dev-env.sh) creates a dev dir from an existing data dir (by default the stable one, which it only reads):

```sh
tools/dev/setup-dev-env.sh -n                        # dry run: checks and plan only
tools/dev/setup-dev-env.sh                           # stable data -> ~/Dev/OpenGothic-dev
tools/dev/setup-dev-env.sh -s <source> -t <target>   # explicit paths
```

What it does:

- clones every top-level entry of the source into `<target>/gamedata/`, **except** `save_slot_*.sav`, `Gothic.ini`, `Saves/` and `.DS_Store` (`system/Gothic.ini` is game data and is kept),
- copies the source's `Gothic.ini` into `<target>/run/`, so the dev build starts with the same settings,
- `--no-clone` uses a regular copy, for volumes that are not APFS.

It refuses, before writing anything, when the target is inside the stable data dir or `/Applications/OpenGothic.app`, when target and source are the same or nested in each other, when the source does not look like Gothic data (`Data/` and `_work/`), or when `<target>/gamedata` or `<target>/run` already exist. It never deletes or overwrites anything. Paths are compared after resolving symlinks and `..`, and case-insensitively.

To use a second dev dir (for example a clean one for a test), create it with `-t` and start the game with `OG_DEV_DIR=<target> tools/dev/run-dev.sh`.

## Resetting dev state

- Dev saves: delete `save_slot_*.sav` in `~/Dev/OpenGothic-dev/run/`.
- Dev settings: delete `run/Gothic.ini` (the game writes defaults on next start) or copy the stable one again.
- Game data: create a fresh dev dir with the setup script (it does not overwrite an existing one).
