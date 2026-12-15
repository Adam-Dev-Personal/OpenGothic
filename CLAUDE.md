# CLAUDE.md

Fork of [Try/OpenGothic](https://github.com/Try/OpenGothic) (C++20 reimplementation of the Gothic 2 engine) with its own features. Before working, read:

- [AGENTS.md](AGENTS.md) and [CONTRIBUTING.md](CONTRIBUTING.md) - upstream code and contribution rules; they apply to all code here
- [docs/README.md](docs/README.md) - fork documentation: [tech](docs/tech/) and [features](docs/features/)

Build: [docs/tech/building.md](docs/tech/building.md). Workflow: [docs/tech/workflow.md](docs/tech/workflow.md).

## Hard rules

1. **Run the game only through the dev launcher** [`tools/dev/run-dev.sh`](tools/dev/run-dev.sh) (`OG_BIN=<your build>` for a worktree build). Never start `Gothic2Notr` directly: without `-g` it uses the stable data dir and overwrites its saves. See [docs/tech/dev-environment.md](docs/tech/dev-environment.md).
2. **Never touch the stable install or its saves**: do not write to, copy into, replace or delete anything in `/Applications/OpenGothic.app` or `~/Library/Application Support/OpenGothic`. It changes only when the project owner publishes a release.
   The stable install changes only through [`tools/release/install-release.sh`](tools/release/install-release.sh), run by the user; agents never run it against the real paths and never tag or publish releases ([docs/tech/release.md](docs/tech/release.md)).
3. **PRs only to the fork**: `gh pr create --repo Adam-Dev-Personal/OpenGothic --base master --draft`, from a `task/<id>-<slug>` branch. Never push, open PRs or file issues against upstream Try/OpenGothic. Workers never merge; only the dev-lead merges reviewed PRs into the fork (see [D-007](docs/tech/decisions.md#d-007-dev-lead-decides-and-merges)). Never push directly to `master`, never force-push.
4. **Every feature PR updates the docs**: `docs/features/` for player-visible behaviour, controls and settings; `docs/tech/` where build, environment or architecture change; [docs/tech/decisions.md](docs/tech/decisions.md) for new decisions. See the [docs-update rule](docs/tech/workflow.md#docs-update-rule).
5. **Do not edit upstream's `README.md`, `AGENTS.md` or `CONTRIBUTING.md`**; fork material goes into `docs/`, `tools/dev/` and this file.
