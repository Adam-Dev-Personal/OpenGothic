# Dev environment: stable vs dev

> **Rule:** development never touches the stable install. Dev, staging and test builds run only through [`tools/dev/run-dev.sh`](../../tools/dev/run-dev.sh), with their own copy of the game data and their own saves.

## Stable and dev

| | Stable (the playable install) | Dev |
| --- | --- | --- |
| Binary | `/Applications/OpenGothic.app` (currently the Mac Source Ports build 0.99) | `build/opengothic/Gothic2Notr` of a checkout or worktree |
| Game data | `~/Library/Application Support/OpenGothic` | `~/Dev/OpenGothic-dev/gamedata/` (APFS clone of the stable data) |
| Saves, `Gothic.ini`, `log.txt` | `~/Library/Application Support/OpenGothic` | `~/Dev/OpenGothic-dev/run/` |
| Started by | the user, from the app | [`tools/dev/run-dev.sh`](../../tools/dev/run-dev.sh) |
| Replaced | only by a published release of the fork ([release policy](workflow.md#release-policy)) | at any time |

Never write to `/Applications/OpenGothic.app` or `~/Library/Application Support/OpenGothic` during development: no builds, no copied files, no test saves.

## Layout of the dev dir

```
~/Dev/OpenGothic-dev/
  gamedata/   game data (Data/, _work/, system/, ...) without save games and Gothic.ini
  run/        working dir: dev save games, Gothic.ini, log.txt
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

The log of the last dev run is `~/Dev/OpenGothic-dev/run/log.txt`.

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
