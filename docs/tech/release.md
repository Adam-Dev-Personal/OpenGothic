# Releases (macOS)

How the fork builds, tests, publishes and installs a release of `OpenGothic.app`. Decisions: [D-016](decisions.md#d-016-release-process-for-macos), refined by [D-017](decisions.md#d-017-hub-reviewed-release-candidates-final-without-debug-features) (hub-reviewed RCs, final without debug features).

> **Never open a release candidate by double click.** A release build has no dev launcher inside: started from Finder, Dock or `open`, it finds `~/Library/Application Support/OpenGothic` on its own and plays with the **stable saves and settings**. Test release candidates only through the dev launcher (see [Test a release candidate](#test-a-release-candidate)). RCs also contain the debug interface: they are for the review, never for players.

## Overview

```
make-release.sh -v 1.0.0-rc.N   ->  RC with debug interface in ~/Dev/OpenGothic-dev/releases/1.0.0-rc.N/  (agent or user)
run-dev.sh with OG_BIN=<RC>     ->  release-review flow, approval in the hub's Review tab,
                                    short manual list                                         (agent runs, user approves)
make-release.sh -v 1.0.0        ->  final without debug interface from the RC's commit,
                                    review summary from the hub, smoke start                  (user, or agent on the user's go)
gh release create fork-v1.0.0   ->  published GitHub release on the fork                     (user only)
install-release.sh fork-v1.0.0  ->  backup, then replace /Applications/OpenGothic.app          (user only)

not published (D-032): install-release.sh --local <zip of the final> instead of the last two steps   (user only)
```

The RC and the final are built from the same commit with the same build type (`Release`); they differ only by the debug interface (`common/debuginterface/` and the hooks that compile away without it). The final is started once automatically, because the reviewed binary is not the shipped one.

Agents build and test release candidates. They never tag, never create or edit GitHub releases, and never run `install-release.sh` against the real paths ([CLAUDE.md](../../CLAUDE.md), hard rule 2).

## Versions and tags

| | |
| --- | --- |
| Version | SemVer, starting at `1.0.0`. Release candidates are `1.0.0-rc.1`, `1.0.0-rc.2`, ... |
| Tag | `fork-v<major>.<minor>.<patch>`, for example `fork-v1.0.0`. The prefix keeps fork tags apart from upstream's `v0.98`, `v0.99`. RCs are never tagged. |
| `CFBundleShortVersionString` | `<major>.<minor>.<patch>` (also for RCs) |
| `CFBundleVersion` | build number: commit count of the built commit (`git rev-list --count`) |
| `OpenGothicForkVersion`, `OpenGothicForkCommit` | full version (with `-rc.N`) and full commit hash, extra `Info.plist` keys read by `install-release.sh` |
| Game version string | first line of `log.txt` and stdout: `OpenGothic fork <version>+<short commit>` (`appBuild` in `game/build.h`, set with the define `OPENGOTHIC_FORK_VERSION`); builds without it print `OpenGothic v1.0 dev` |

The version string needs the `game/build.h` change from T7; a build of an older commit still prints `OpenGothic v1.0 dev` (the case for `1.0.0-rc.1`, built from `f714b813`).

## The release bundle

| | Release | Dev ([D-012](decisions.md#d-012-dev-builds-as-their-own-app-bundle-opengothic-dev)) | Stable today |
| --- | --- | --- | --- |
| Bundle | `OpenGothic.app` | `OpenGothic Dev.app` | `/Applications/OpenGothic.app` |
| Bundle id | `io.github.adam-dev-personal.opengothic` | `io.github.adam-dev-personal.opengothic.dev` | `com.macsourceports.OpenGothic` (Mac Source Ports 0.99) |
| Executable | `Gothic2Notr` itself | launcher running `run-dev.sh` | `Gothic2Notr` |
| Data and saves when opened | auto-detected `~/Library/Application Support/OpenGothic` | always the dev dir | auto-detected `~/Library/Application Support/OpenGothic` |
| Icon | colour, from `icon.ico` | grayscale | colour |
| Debug interface | RCs: yes (for the hub review); finals: never | yes | no |

Inside: `Contents/MacOS/Gothic2Notr`, `Contents/Info.plist`, `Contents/PkgInfo`, `Contents/Resources/opengothic.icns`, and `Contents/Resources/hints.tsv` when a hint table exists. `Gothic2Notr` links only system libraries, so nothing else is needed. The bundle is signed ad hoc (`codesign -s -`) and **not notarized**; notarization needs a paid Apple developer account (the owner's decision, open). The architecture is arm64 (Apple Silicon) only.

**Hint table:** `make-release.sh` copies the locally generated `$OG_DEV_DIR/generated/hints.tsv` (default `~/Dev/OpenGothic-dev/generated/hints.tsv`) into `Contents/Resources/hints.tsv`. The table is built from the game data on the owner's machine with [`tools/dev/gen-hints.py`](../../tools/dev/gen-hints.py) and is never in the repo ([hints.md](hints.md), [D-025](decisions.md#d-025-dialog-hint-table-generated-locally-ids-only-bound-to-gothicdat)). Missing: the plan prints a warning and the release has no dialog hints. A table without `#quest` lines ([`link-quests`](hints.md#link-quests)) also gets a warning: the map then never keeps a hint; the same goes for one without `#note` lines ([`link-notes`](hints.md#link-notes)), whose "General information" on the map stays empty. The plan and the last lines show both numbers. The script refuses a file whose line 1 is not `# opengothic-hints v<n> gothic_dat_sha256=<64 hex>`, whose line 2 is not the column line, or that has no rows. It also compares the checksum in line 1 with the SHA-256 of the dev `GOTHIC.DAT` (`$OG_DEV_DIR/gamedata`, found the way `gen-hints.py dat-sha` finds it) and refuses on a mismatch or when that file cannot be read, since the game would turn hints off; `--hints-any-dat` bundles the table anyway. Regenerate the table before a release when `GOTHIC.DAT` changed.

## Build a release: `make-release.sh`

```sh
tools/release/make-release.sh -v 1.0.0-rc.1                 # RC of origin/master (fetched first), debug interface ON
tools/release/make-release.sh -v 1.0.0 -n                   # dry run of the final: picks the newest RC's commit, review summary
tools/release/make-release.sh -v 1.0.0                      # final from the newest RC's commit, debug interface OFF, smoke start
```

| Option | Meaning |
| --- | --- |
| `-v <version>` | required; `X.Y.Z` or `X.Y.Z-rc.N` |
| `-c <commit>` | commit or ref to build. RCs: default `origin/master`. Finals: default the commit of the newest RC of `X.Y.Z`; another commit needs `--no-rc` |
| `-o <dir>` | releases root, default `$OG_DEV_DIR/releases` (`~/Dev/OpenGothic-dev/releases`); finals look for their RC here |
| `-k` | keep the scratch dir (clone, build dir, `configure.log`, `build.log`, smoke log) |
| `--no-fetch` | skip `git fetch origin` |
| `--no-rc` | finals only: build without a matching RC, from `-c` or `origin/master` (no review summary) |
| `--ignore-review` | finals only: build even if the hub reports open or rejected items of the RC |
| `--no-smoke` | finals only: skip the smoke start |
| `--hints-any-dat` | bundle `generated/hints.tsv` even if its checksum is not the dev `GOTHIC.DAT`'s ([the release bundle](#the-release-bundle)) |
| `-n` | dry run: checks, review summary and plan, nothing written |

| Environment | |
| --- | --- |
| `WARFISH_DEV_PORT` | debug hub for the review summary of finals, default 7430 |

What it does:

1. Refuses when the output is inside `/Applications` or the stable data dir, or `<releases>/<version>` already exists (releases are never overwritten; use the next `-rc.N`).
2. Finals: finds the newest `<releases>/X.Y.Z-rc.N/app.noindex/OpenGothic.app` and builds its `OpenGothicForkCommit`. No RC, or a `-c` that is not the RC's commit: refused unless `--no-rc`.
3. Finals with an RC: review summary. It calls `POST http://127.0.0.1:$WARFISH_DEV_PORT/api/tool/list_review_items {productId: "opengothic", status: "all"}` and counts the items whose latest capture comes from the RC's build (`product.version` ends with `<rc version>+<short commit>`): approved, open (new or changed), rejected, and lists the ones not approved. If any are open or rejected, or none was captured with the RC, it asks `y/N` in a terminal and refuses without one unless `--ignore-review`. No hub, or a hub before 2.1 without the review tools: a note, and it goes on. The dry run prints the summary but never asks.
4. Clones the commit into a scratch dir `<releases>/.work/<version>.XXXXXX/src` (`git clone --shared`, detached checkout), never builds in a working tree. Submodules come from the local checkout's module repos (`.git/modules`, offline) and fall back to their remotes.
5. Checks that the clone is clean (`git status --porcelain --ignore-submodules=none` empty, submodules at their pinned commits) before and after the build.
6. Configures and builds `Gothic2Notr` with `CMAKE_BUILD_TYPE=Release`, `OPENGOTHIC_DEBUG_INTERFACE=ON` for RCs and `OFF` for finals (a final with ON is refused) and `-DOPENGOTHIC_FORK_VERSION="<version>+<short commit>"` (via `CMAKE_CXX_FLAGS`), checks `CMakeCache.txt`. For RCs CMake warns that the debug interface is ON in a Release build; that is expected and the script says so.
7. Verifies the binary: `nm -C | grep -i debuginterface` finds symbols for RCs and none for finals; it links only `/System` and `/usr/lib` libraries.
8. Writes the bundle (with `hints.tsv` if present, see [the release bundle](#the-release-bundle)), signs it, checks `codesign --verify --deep --strict`. RCs get "release candidate with debug interface, not for players" in `CFBundleGetInfoString`.
9. Finals: smoke start. `tools/dev/run-dev.sh -window` with `OG_DEV_DIR=<scratch>/smoke` (a symlink to `$OG_DEV_DIR/gamedata` and an empty `run/`: no saves, no `Gothic.ini`) and `OG_BIN` = the bundle's binary. It waits up to 30 s for stdout to show `DmPerformance: Playing segment`: the main menu's music, started once the menu scripts (MENU.DAT) are loaded and the main menu exists (about 1 s on an M4 Max). Then it checks that the first line is `OpenGothic fork <version>+<short commit>` and that no `debug-interface` line appears, and stops the game by its pid. On failure it removes `<releases>/<version>` and keeps the scratch dir with `smoke/stdout.log`. The window shows for about a second.
10. Zips it with `ditto -c -k --keepParent`, writes the `.sha256`, unzips the zip again and checks the copy's signature and contents.
11. Writes `RELEASE_NOTES.md` from [`tools/release/RELEASE_NOTES.template.md`](../../tools/release/RELEASE_NOTES.template.md): the feature list (linking `docs/features/` at the built commit), install hint, `git log` since the last `fork-v*` tag before the commit (or since the fork base `3b571ef8`), and the checksum. RC notes start with "Release candidate with debug interface - not for players".
12. Removes the scratch dir (unless `-k`, or a step failed).

Output in `~/Dev/OpenGothic-dev/releases/<version>/`:

```
app.noindex/OpenGothic.app                       unzipped bundle (do not double-click; .noindex hides it from Spotlight)
OpenGothic-<version>-macos-arm64.zip             release asset
OpenGothic-<version>-macos-arm64.zip.sha256      release asset (shasum -a 256 format)
RELEASE_NOTES.md                                 notes for gh release create
```

A clean build takes about a minute on an M4 Max (45 s measured for an RC).

## Test a release candidate

Only through the dev launcher, so it uses the dev game data and the dev saves. RCs have the debug interface, so they connect to the debug hub like dev builds:

```sh
OG_BIN=~/Dev/OpenGothic-dev/releases/1.0.0-rc.3/app.noindex/OpenGothic.app/Contents/MacOS/Gothic2Notr \
  tools/dev/run-dev.sh -window -headless-tick -save 20
```

Then follow the [release checklist](release-checklist.md): the `release-review` flow fills the hub's Review tab, the user approves each item there, and a short manual list covers the rest. Agents that run an RC next to other games use `OG_INSTANCE=<id>` and their own `OG_DEV_DIR` (a scratch dir with a `gamedata` symlink and a `run/` with `save_slot_20.sav` and `Gothic.ini` copied in), so they do not touch the shared run dir. Finals have no debug interface: agents check them through `log.txt`, the process working dir (`lsof -a -p <pid> -d cwd`) and window captures ([`tools/dev/capture-dev-window.sh`](../../tools/dev/capture-dev-window.sh) `-p <pid>`).

To test with a real save, copy it from the stable data dir into the dev run dir under a free slot (reading the stable dir is fine, never write there):

```sh
cp ~/Library/Application\ Support/OpenGothic/save_slot_3.sav ~/Dev/OpenGothic-dev/run/save_slot_19.sav
OG_BIN=<RC>/app.noindex/OpenGothic.app/Contents/MacOS/Gothic2Notr tools/dev/run-dev.sh -window -nomenu -save 19
```

A failed check means a fix PR and a new RC (`-rc.N+1`); RCs are never patched in place.

## Publish (user only)

When every item of the RC is approved in the Review tab and the manual list passes:

1. Build the final version. Without `-c` it takes the commit of the newest RC of the version (the `OpenGothicForkCommit` key in the RC's `Info.plist`), prints the review summary and starts the result once:

   ```sh
   tools/release/make-release.sh -v 1.0.0 -n     # check: RC, commit, review summary
   tools/release/make-release.sh -v 1.0.0
   ```

2. Publish it on the fork (this also creates the tag `fork-v1.0.0` on that commit):

   ```sh
   cd ~/Dev/OpenGothic-dev/releases/1.0.0
   gh release create fork-v1.0.0 --repo Adam-Dev-Personal/OpenGothic --target <full rc commit> \
     --title "OpenGothic fork 1.0.0" --notes-file RELEASE_NOTES.md \
     OpenGothic-1.0.0-macos-arm64.zip OpenGothic-1.0.0-macos-arm64.zip.sha256
   ```

   Not `--draft`, not `--prerelease`: the install script takes only published, non-prerelease releases.

Agents never run step 2.

## Install and roll back (user only): `install-release.sh`

```sh
tools/release/install-release.sh -n fork-v1.0.0          # dry run: download, check, print the plan
tools/release/install-release.sh fork-v1.0.0             # install (asks y/N)
tools/release/install-release.sh --local <zip>           # install a final that is not published, see below
tools/release/install-release.sh list                    # backups
tools/release/install-release.sh rollback ~/Dev/OpenGothic-backups/<timestamp>                # app only
tools/release/install-release.sh rollback ~/Dev/OpenGothic-backups/<timestamp> --with-saves   # app and saves
```

Quit the game first; the script refuses while `/Applications/OpenGothic.app` is running. It checks before the question, after the answer and again right before the swap.

These safety checks hold for `<tag>`, `--local` and `rollback`:

- An install, or a rollback with `--with-saves`, stops when the data dir is missing or unreadable (also with `-n`), instead of backing up "0 entries". An empty data dir is fine.
- `HUP`, `INT` (Ctrl-C) and `TERM` are ignored during the swap, so they cannot leave the Mac without `OpenGothic.app`. `kill -9` and a power loss cannot be caught: then restore with `rollback` from the newest backup.
- If the app fails the signature check after the swap (for example after a rollback from a damaged backup), the error names the backup with the app from before and the command that puts it back. Such a rollback does not restore the saves.

**Install** of `<tag>`:

1. Accepts only `fork-vX.Y.Z` tags of a published release of `Adam-Dev-Personal/OpenGothic` (`gh release view`: not draft, not prerelease) and downloads the zip and `.sha256` with `gh release download`.
2. Checks the sha256, that the zip holds only `OpenGothic.app`, the bundle id `io.github.adam-dev-personal.opengothic`, `OpenGothicForkVersion` = the tag's version, the executable and `codesign --verify --deep --strict`. Removes a quarantine flag from the checked copy (ad-hoc signed apps with one are blocked by Gatekeeper).
3. Prints the plan and asks `y/N`. `-n` stops before this point.
4. Backs up into `~/Dev/OpenGothic-backups/<yyyymmdd-hhmmss>/`: `OpenGothic.app` (a `ditto` copy of the current app) and `data/` with copies of `save_slot_*.sav`, the map files (`save_slot_*.ogmap`, `playthrough_*.ogmap` and their kept copies: generations `.1`-`.3`, `.bak`, `.stale`, `.damaged`, each up to `.3`; never `*.tmp`, [D-024](decisions.md#d-024-map-sidecar-files-pins-shared-per-playthrough-atomic-saves)), `Saves/` and `Gothic.ini` from `~/Library/Application Support/OpenGothic`, plus `BACKUP_INFO.txt`. Each copy is compared with its original; the data dir itself is never changed.
5. Copies the new app next to the old one, swaps them with two `mv`s (on failure the old app stays), deletes the old copy (already backed up) and registers the new app with LaunchServices.

### Install a local, unpublished release: `--local`

A release whose bundle holds the locally generated hint table is not published ([D-032](decisions.md#d-032-local-install-of-unpublished-releases)). Build the final with `make-release.sh` as usual, skip [Publish](#publish-user-only) and install the zip from the releases dir:

```sh
tools/release/install-release.sh -n --local ~/Dev/OpenGothic-dev/releases/1.0.6/OpenGothic-1.0.6-macos-arm64.zip   # dry run
tools/release/install-release.sh --local ~/Dev/OpenGothic-dev/releases/1.0.6/OpenGothic-1.0.6-macos-arm64.zip      # install (asks y/N)
```

Only the source differs: the zip and the `<zip>.sha256` next to it are copied from the disk instead of downloaded, and GitHub is not asked. Steps 2 to 5 above run unchanged (all checks, plan, `y/N`, backup of app and saves, swap), and so does the refusal while the game runs. Because no published release vouches for the zip, `--local` also refuses:

- a file name other than `OpenGothic-X.Y.Z-macos-<arch>.zip`, so every `-rc.N`; the bundle's `OpenGothicForkVersion` must equal the `X.Y.Z` of the name, so a renamed RC fails too,
- a binary with the debug interface (`nm` symbols, or its log texts if the symbols were stripped), or one whose symbols cannot be read,
- a bundle that calls itself a release candidate in `CFBundleGetInfoString`,
- a `<tag>`, `rollback`, `list` or `--from-file` in the same call.

The plan also says whether the bundle has a hint table. The `.sha256` comes from the same dir as the zip: it finds a damaged or mixed-up file, it does not prove who built it.

### Roll back

**Rollback** from a backup dir: backs up the current app (and, with `--with-saves`, the current saves) into a new backup dir first, then puts the backup's `OpenGothic.app` back (bundle id `io.github.adam-dev-personal.opengothic` or `com.macsourceports.OpenGothic`). Saves are restored only with `--with-saves`, the `.ogmap` map files with them: entries of the same name are overwritten, other saves are kept. A current `playthrough_*.ogmap` that differs from the backup's is kept as `playthrough_*.ogmap.bak` first (an older `.bak` becomes `.bak.2`, then `.bak.3`), and kept copies (`.1`-`.3`, `.bak*`, `.stale*`, `.damaged*`) are restored only where the data dir has none of that name. The output lists both. If the restored playthrough file is older than a save that stays in the data dir, the game merges the pins of both on load ([map.md](map.md#load-rules)); to go back to the pins from before the rollback, close the game and copy the `.bak` over the playthrough file.

The first install replaces the Mac Source Ports app (`com.macsourceports.OpenGothic`) with the fork's own bundle id. macOS treats it as a new app, so permissions granted to the old app (for example input monitoring or controllers, if any) may have to be granted again. Saves and `Gothic.ini` stay where they are and are used by the new app as before.

### Testing the install script (agents)

Only with scratch dirs, never with the real paths:

| Variable | Default | For tests |
| --- | --- | --- |
| `OG_INSTALL_APP_DIR` | `/Applications` | scratch dir with a fake `OpenGothic.app` |
| `OG_INSTALL_DATA_DIR` | `~/Library/Application Support/OpenGothic` | scratch dir with fake saves |
| `OG_BACKUP_DIR` | `~/Dev/OpenGothic-backups` | scratch dir |

`--from-file <zip>` (with `<zip>.sha256` next to it) installs a local zip, for example an RC, instead of a GitHub release. It is refused unless both `OG_INSTALL_APP_DIR` and `OG_INSTALL_DATA_DIR` point away from the real paths. Answers are read from stdin (`print y | ...`). LaunchServices registration is skipped outside `/Applications`.

`--local` is not a test option: it works on the real paths, so agents run it only with all three variables set to scratch dirs, also for `-n`.

## Release candidates so far

| RC | Commit | SHA-256 of the zip | Result |
| --- | --- | --- | --- |
| `1.0.0-rc.1` | `f714b813` | `24d10f2ec510b4a8b5eb774c479e7b50852d195cb0ed3ee88b6586e80c71401b` | built and smoke-started by T7; checklist pending |
