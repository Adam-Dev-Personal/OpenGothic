# Fork overview

## Purpose

OpenGothic is an open-source reimplementation of the Gothic 2: Night of the Raven engine in C++20 ([upstream README](../../README.md)). This fork builds on it to improve Gothic 2 with its own features:

- quality-of-life improvements,
- performance work,
- a world map with markers ([features/map.md](../features/map.md)),
- mouse-driven UI ([features/mouse-cursor.md](../features/mouse-cursor.md)),
- agent- and tool-driven development: a debug interface that lets tools, CI and coding agents inspect and drive the game ([debug-interface.md](debug-interface.md)).

Why a fork and not a script mod or a Union plugin: see [decisions.md](decisions.md#d-001-build-on-an-opengothic-fork).

## Relation to upstream

| | Repository | Git remote |
| --- | --- | --- |
| Upstream | [Try/OpenGothic](https://github.com/Try/OpenGothic) | `upstream` |
| Fork | [Adam-Dev-Personal/OpenGothic](https://github.com/Adam-Dev-Personal/OpenGothic) | `origin` |

- Upstream's code style and contribution rules apply to all code in the fork: [CONTRIBUTING.md](../../CONTRIBUTING.md), [AGENTS.md](../../AGENTS.md).
- The fork does not edit upstream's `README.md`, `AGENTS.md` or `CONTRIBUTING.md`, so upstream syncs merge without conflicts. Fork-only material lives in files upstream does not have: `docs/`, `tools/dev/`, `CLAUDE.md`.
- Pull requests go to the fork only, never to upstream ([workflow.md](workflow.md)). A fix that is useful upstream as well can be offered upstream separately, by a human, following upstream's rules.
- Keep fork changes to engine code small and local, so upstream changes merge cleanly.

## Syncing upstream

Sync on its own branch and merge it like any other change:

```sh
git fetch upstream
git switch -c sync/upstream-$(date +%Y%m%d) master
git merge upstream/master
git submodule update --init --recursive
cmake --build build --target Gothic2Notr     # must still build
gh pr create --repo Adam-Dev-Personal/OpenGothic --base master --draft \
  --title "Sync upstream $(date +%Y-%m-%d)"
```

- Resolve conflicts in favour of upstream unless a fork feature depends on the change; note each resolution in the PR.
- After the build, smoke-test through the dev launcher ([dev-environment.md](dev-environment.md)).
- If upstream changes behaviour a fork feature relies on, update the affected docs in the same PR.

## Code map for fork work

See the project layout in [CONTRIBUTING.md](../../CONTRIBUTING.md#project-layout). Places fork features touch most:

| Area | Path |
| --- | --- |
| Command line, data path detection | `common/commandline.cpp` |
| Game state, `Gothic.ini` handling | `common/gothic.cpp` |
| UI, menus, inventory, dialogs | `common/ui/` |
| Game entry point | `game/main.cpp` |
