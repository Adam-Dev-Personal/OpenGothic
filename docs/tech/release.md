# Releases (macOS)

How the fork builds, tests, publishes and installs a release of `OpenGothic.app`. Decision: [D-016](decisions.md#d-016-release-process-for-macos).

> **Never open a release candidate by double click.** A release build has no dev launcher inside: started from Finder, Dock or `open`, it finds `~/Library/Application Support/OpenGothic` on its own and plays with the **stable saves and settings**. Test release candidates only through the dev launcher (see [Test a release candidate](#test-a-release-candidate)).

## Overview

```
make-release.sh -v 1.0.0-rc.N   ->  RC in ~/Dev/OpenGothic-dev/releases/1.0.0-rc.N/   (agent or user)
run-dev.sh with OG_BIN=<RC>     ->  release checklist on dev data and dev saves      (user)
make-release.sh -v 1.0.0        ->  final build from the RC's commit                 (user or agent)
gh release create fork-v1.0.0   ->  published GitHub release on the fork            (user only)
install-release.sh fork-v1.0.0  ->  backup, then replace /Applications/OpenGothic.app (user only)
```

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
| Debug interface | never | yes | no |

Inside: `Contents/MacOS/Gothic2Notr`, `Contents/Info.plist`, `Contents/PkgInfo`, `Contents/Resources/opengothic.icns`. `Gothic2Notr` links only system libraries, so nothing else is needed. The bundle is signed ad hoc (`codesign -s -`) and **not notarized**; notarization needs a paid Apple developer account (the owner's decision, open). The architecture is arm64 (Apple Silicon) only.

## Build a release: `make-release.sh`

```sh
tools/release/make-release.sh -v 1.0.0-rc.1                 # RC of origin/master (fetched first)
tools/release/make-release.sh -v 1.0.0 -c <commit>          # final release of the tested RC's commit
tools/release/make-release.sh -v 1.0.0-rc.2 -n              # dry run: checks and plan only
```

| Option | Meaning |
| --- | --- |
| `-v <version>` | required; `X.Y.Z` or `X.Y.Z-rc.N` |
| `-c <commit>` | commit or ref to build, default `origin/master` |
| `-o <dir>` | releases root, default `$OG_DEV_DIR/releases` (`~/Dev/OpenGothic-dev/releases`) |
| `-k` | keep the scratch dir (clone, build dir, `configure.log`, `build.log`) |
| `--no-fetch` | skip `git fetch origin` |
| `-n` | dry run |

What it does:

1. Refuses when the output is inside `/Applications` or the stable data dir, or `<releases>/<version>` already exists (releases are never overwritten; use the next `-rc.N`).
2. Clones the commit into a scratch dir `<releases>/.work/<version>.XXXXXX/src` (`git clone --shared`, detached checkout), never builds in a working tree. Submodules come from the local checkout's module repos (`.git/modules`, offline) and fall back to their remotes.
3. Checks that the clone is clean (`git status --porcelain --ignore-submodules=none` empty, submodules at their pinned commits) before and after the build.
4. Configures and builds `Gothic2Notr` with `CMAKE_BUILD_TYPE=Release`, `OPENGOTHIC_DEBUG_INTERFACE=OFF` and `-DOPENGOTHIC_FORK_VERSION="<version>+<short commit>"` (via `CMAKE_CXX_FLAGS`), checks `CMakeCache.txt`.
5. Verifies the binary: `nm -C | grep -i debuginterface` is empty, links only `/System` and `/usr/lib` libraries.
6. Writes the bundle, signs it, checks `codesign --verify --deep --strict`.
7. Zips it with `ditto -c -k --keepParent`, writes the `.sha256`, unzips the zip again and checks the copy's signature and contents.
8. Writes `RELEASE_NOTES.md` from [`tools/release/RELEASE_NOTES.template.md`](../../tools/release/RELEASE_NOTES.template.md): the feature list (linking `docs/features/` at the built commit), install hint, `git log` since the last `fork-v*` tag before the commit (or since the fork base `3b571ef8`), and the checksum.
9. Removes the scratch dir (unless `-k`, or a step failed).

Output in `~/Dev/OpenGothic-dev/releases/<version>/`:

```
app.noindex/OpenGothic.app                       unzipped bundle (do not double-click; .noindex hides it from Spotlight)
OpenGothic-<version>-macos-arm64.zip             release asset
OpenGothic-<version>-macos-arm64.zip.sha256      release asset (shasum -a 256 format)
RELEASE_NOTES.md                                 notes for gh release create
```

A clean build takes about a minute on an M4 Max.

## Test a release candidate

Only through the dev launcher, so it uses the dev game data and the dev saves:

```sh
OG_BIN=~/Dev/OpenGothic-dev/releases/1.0.0-rc.2/app.noindex/OpenGothic.app/Contents/MacOS/Gothic2Notr tools/dev/run-dev.sh -window
```

Then run the [release checklist](release-checklist.md). Release builds have no debug interface: no debug hub, no `-headless-tick`; agents check them through `log.txt`, the process working dir (`lsof -a -p <pid> -d cwd`) and window captures ([`tools/dev/capture-dev-window.sh`](../../tools/dev/capture-dev-window.sh) `-p <pid>`).

To test with a real save, copy it from the stable data dir into the dev run dir under a free slot (reading the stable dir is fine, never write there):

```sh
cp ~/Library/Application\ Support/OpenGothic/save_slot_3.sav ~/Dev/OpenGothic-dev/run/save_slot_19.sav
OG_BIN=<RC>/app.noindex/OpenGothic.app/Contents/MacOS/Gothic2Notr tools/dev/run-dev.sh -window -nomenu -save 19
```

A failed check means a fix PR and a new RC (`-rc.N+1`); RCs are never patched in place.

## Publish (user only)

When the checklist passes:

1. Build the final version from the RC's commit (the full hash is the `OpenGothicForkCommit` key in the RC's `Info.plist`: `plutil -extract OpenGothicForkCommit raw <RC>/app.noindex/OpenGothic.app/Contents/Info.plist`):

   ```sh
   tools/release/make-release.sh -v 1.0.0 -c <rc commit>
   ```

   Start it once through the dev launcher (smoke: main menu, load a save).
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
tools/release/install-release.sh list                    # backups
tools/release/install-release.sh rollback ~/Dev/OpenGothic-backups/<timestamp>                # app only
tools/release/install-release.sh rollback ~/Dev/OpenGothic-backups/<timestamp> --with-saves   # app and saves
```

Quit the game first; the script refuses while `/Applications/OpenGothic.app` is running.

**Install** of `<tag>`:

1. Accepts only `fork-vX.Y.Z` tags of a published release of `Adam-Dev-Personal/OpenGothic` (`gh release view`: not draft, not prerelease) and downloads the zip and `.sha256` with `gh release download`.
2. Checks the sha256, that the zip holds only `OpenGothic.app`, the bundle id `io.github.adam-dev-personal.opengothic`, `OpenGothicForkVersion` = the tag's version, the executable and `codesign --verify --deep --strict`. Removes a quarantine flag from the checked copy (ad-hoc signed apps with one are blocked by Gatekeeper).
3. Prints the plan and asks `y/N`. `-n` stops before this point.
4. Backs up into `~/Dev/OpenGothic-backups/<yyyymmdd-hhmmss>/`: `OpenGothic.app` (a `ditto` copy of the current app) and `data/` with copies of `save_slot_*.sav`, `Saves/` and `Gothic.ini` from `~/Library/Application Support/OpenGothic`, plus `BACKUP_INFO.txt`. Each copy is compared with its original; the data dir itself is never changed.
5. Copies the new app next to the old one, swaps them with two `mv`s (on failure the old app stays), deletes the old copy (already backed up) and registers the new app with LaunchServices.

**Rollback** from a backup dir: backs up the current app (and, with `--with-saves`, the current saves) into a new backup dir first, then puts the backup's `OpenGothic.app` back (bundle id `io.github.adam-dev-personal.opengothic` or `com.macsourceports.OpenGothic`). Saves are restored only with `--with-saves`: entries of the same name are overwritten, other saves are kept.

The first install replaces the Mac Source Ports app (`com.macsourceports.OpenGothic`) with the fork's own bundle id. macOS treats it as a new app, so permissions granted to the old app (for example input monitoring or controllers, if any) may have to be granted again. Saves and `Gothic.ini` stay where they are and are used by the new app as before.

### Testing the install script (agents)

Only with scratch dirs, never with the real paths:

| Variable | Default | For tests |
| --- | --- | --- |
| `OG_INSTALL_APP_DIR` | `/Applications` | scratch dir with a fake `OpenGothic.app` |
| `OG_INSTALL_DATA_DIR` | `~/Library/Application Support/OpenGothic` | scratch dir with fake saves |
| `OG_BACKUP_DIR` | `~/Dev/OpenGothic-backups` | scratch dir |

`--from-file <zip>` (with `<zip>.sha256` next to it) installs a local zip, for example an RC, instead of a GitHub release. It is refused unless both `OG_INSTALL_APP_DIR` and `OG_INSTALL_DATA_DIR` point away from the real paths. Answers are read from stdin (`print y | ...`). LaunchServices registration is skipped outside `/Applications`.

## Release candidates so far

| RC | Commit | SHA-256 of the zip | Result |
| --- | --- | --- | --- |
| `1.0.0-rc.1` | `f714b813` | `24d10f2ec510b4a8b5eb774c479e7b50852d195cb0ed3ee88b6586e80c71401b` | built and smoke-started by T7; checklist pending |
