# Workflow

The fork is developed task by task, mostly by coding agents coordinated by a dev lead; the dev lead reviews and merges, the project owner sets direction (see [D-007](decisions.md#d-007-dev-lead-decides-and-merges)).

## Branches

- `master` is the fork's main branch. Nobody pushes to it directly.
- Every task gets its own branch from `master`: `task/<id>-<slug>`, for example `task/T1a-mouse-cursor-core`.
- Upstream syncs use `sync/upstream-<yyyymmdd>` ([overview.md](overview.md#syncing-upstream)).
- No force-pushes to shared branches.

## Pull requests

- One task, one draft PR, to the fork only:

  ```sh
  gh pr create --repo Adam-Dev-Personal/OpenGothic --base master --draft
  ```

- Never open PRs, issues or pushes against upstream Try/OpenGothic from this workflow.
- The PR description lists what was changed and which build, runtime and docs checks ran (and which could not run), as [CONTRIBUTING.md](../../CONTRIBUTING.md#build-and-verify) asks. Visible changes get screenshots.
- The dev lead merges after reviewing the PR against the task's done criteria. Worker agents never merge.

## Running the game

Agents and developers run dev builds only through [`tools/dev/run-dev.sh`](../../tools/dev/run-dev.sh). The stable install and its saves are off-limits ([dev-environment.md](dev-environment.md)).

## Docs-update rule

Every PR that changes behaviour updates the docs in the same PR:

- **Player-visible change** (new feature, changed controls or settings): update the page in [`docs/features/`](../features/README.md) and its status in the feature list. Describe behaviour, controls and settings, not code.
- **Technical change** (build, dev environment, architecture, tooling, new `Gothic.ini` keys and their handling): update the matching page in `docs/tech/`.
- **New decision** (product or architecture choice the owner made or approved): append it to [decisions.md](decisions.md).
- Status words in feature docs: **planned**, **in progress**, **done**. A feature becomes *done* when its PR is merged.

A PR with no docs change says why none was needed.

## Release policy

- The stable install (`/Applications/OpenGothic.app`, data and saves in `~/Library/Application Support/OpenGothic`) is replaced **only when the project owner publishes a real release of the fork** or installs a final release built locally and not published ([D-032](decisions.md#d-032-local-install-of-unpublished-releases)).
- Dev, staging and test builds never replace or write into it.
- The release process is defined in [release.md](release.md) ([D-016](decisions.md#d-016-release-process-for-macos)): agents build release candidates with `tools/release/make-release.sh` and test them through the dev launcher; the user runs the [release checklist](release-checklist.md), publishes the GitHub release and installs it with `tools/release/install-release.sh`, which backs up the old app and the saves first. A final that is not published is installed from its local zip with `install-release.sh --local`.
- Until the first fork release is installed, the stable install stays at the Mac Source Ports build 0.99.
