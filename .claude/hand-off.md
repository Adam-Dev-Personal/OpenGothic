---
base_branch: master
draft: true
reviewers: []
labels: []
before_after: false
---

# Hand-off config (OpenGothic fork)

Read [CLAUDE.md](../CLAUDE.md) first. In particular:

- PRs go **only to the fork**: `gh pr create --repo Adam-Dev-Personal/OpenGothic --base master --draft`. Never upstream Try/OpenGothic.
- Never start the game without the dev guarantees (`-g` to the dev game data, working dir `~/Dev/OpenGothic-dev/run`). The ways below keep them.
- Never touch `/Applications/OpenGothic.app` or `~/Library/Application Support/OpenGothic`.
- Stop only game processes you started, by process id.

## Pre-push checks

- Build with the debug-hub connection, as in [docs/tech/building.md](../docs/tech/building.md):

  ```sh
  git submodule update --init --recursive
  cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DOPENGOTHIC_DEBUG_INTERFACE=ON
  cmake --build build --target Gothic2Notr          # shared engine code: also --target Spacer
  ```
- Edited shell scripts: `zsh -n tools/dev/<script>.sh`.
- Edited C++: clang-format 21+ on the changed lines ([CONTRIBUTING.md](../CONTRIBUTING.md#c-formatting)).
- Docs updated per the [docs-update rule](../docs/tech/workflow.md#docs-update-rule).

## Screenshots

How to run the app (from the worktree root, after building):

```sh
tools/dev/make-dev-app.sh -b "$PWD/build/opengothic/Gothic2Notr"        # refresh "OpenGothic Dev.app" with this build
open -n ~/Dev/OpenGothic-dev/"OpenGothic Dev.app" --args -window         # main menu, windowed
open -n ~/Dev/OpenGothic-dev/"OpenGothic Dev.app" --args -window -nomenu # straight into a new game
pid=$(pgrep -f "OpenGothic Dev.app/Contents/MacOS/Gothic2Notr")          # remember it; stop with: kill $pid
```

Wait about 5 s for the main menu (longer for `-nomenu`, until `log.txt` in `~/Dev/OpenGothic-dev/run/` stops growing). Other flags: `-save <slot>` loads a dev save, `-devmode` enables Marvin-style dev keys. `-window` is the usual choice for agents; fullscreen takes over the user's screen.

How to capture (first that fits):

1. **Window capture, no input needed** - works with no computer-use grant, also when the window is covered:

   ```sh
   tools/dev/capture-dev-window.sh -w 1600 "$OUT_DIR/01-main-menu.png"
   ```

   Window captures never show the mouse cursor.
2. **Computer use** (needed to click, type, hover, hold keys): `request_access` for `io.github.adam-dev-personal.opengothic.dev` ("OpenGothic Dev"). The user approves the card once per session; when nobody answers, report it as a QUESTION (category permission), do not work around it. Then drive the window with the `app_*` tools (`app_screenshot`, `app_click`, `app_key`, ...) using that bundle id. Save images for the PR from `capture-dev-window.sh` (option 1) or with `computer_batch` + `save_to_disk` when the cursor must be visible. Input is aborted ("user interrupt") while the user is active on the Mac, so automated UI checks need a hands-off window agreed with the dev-lead. Without one, list the checks in the PR as manual checks for the user.

Screens worth capturing (pick the ones the change touches):

- main menu (with an entry hovered for cursor/menu work)
- *Options* sub-menus, e.g. a slider in *Video* or *Audio*
- in-world after *New Game* (Khorinis start), with Alt held for cursor work
- inventory (Tab), dialog choices (talk to an NPC), status screen, quest log (key bindings: `[KEYS]` in `~/Dev/OpenGothic-dev/run/Gothic.ini` or *Options -> Controls*)

Afterwards: stop the game (`kill $pid`), and restore any change you made to `~/Dev/OpenGothic-dev/run/Gothic.ini` (copy it away before you edit it).

## Extra steps

none
