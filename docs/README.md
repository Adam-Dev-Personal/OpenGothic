# Fork documentation

This folder documents the [Adam-Dev-Personal/OpenGothic](https://github.com/Adam-Dev-Personal/OpenGothic) fork of [Try/OpenGothic](https://github.com/Try/OpenGothic). Upstream's own docs stay where they are and are not edited here:

- [README.md](../README.md) - what OpenGothic is, how to play, build instructions, command-line arguments
- [CONTRIBUTING.md](../CONTRIBUTING.md) - project layout, build and verify, code and formatting rules
- [AGENTS.md](../AGENTS.md) - rules for coding agents

> **Stable vs dev:** the playable install (`/Applications/OpenGothic.app` and `~/Library/Application Support/OpenGothic`) is never touched by development work. Dev builds run only through [`tools/dev/run-dev.sh`](../tools/dev/run-dev.sh). See [tech/dev-environment.md](tech/dev-environment.md). The stable install changes only through a published release, installed by the user ([tech/release.md](tech/release.md)).

## Technical documentation (`tech/`)

How the fork is built, run and developed, and why.

| Page | Contents |
| --- | --- |
| [overview.md](tech/overview.md) | Fork purpose, relation to upstream, syncing upstream |
| [building.md](tech/building.md) | Building on macOS (Apple Silicon) |
| [dev-environment.md](tech/dev-environment.md) | Stable vs dev install, dev launcher, unattended runs, setup script, dev app bundle, window capture |
| [workflow.md](tech/workflow.md) | Branches, pull requests, docs-update rule, release policy |
| [decisions.md](tech/decisions.md) | Dated decision log |
| [release.md](tech/release.md) | Releases for macOS: versions and tags, `make-release.sh`, testing a release candidate, publishing, `install-release.sh` with backup and rollback |
| [release-checklist.md](tech/release-checklist.md) | Manual checks on a release candidate before it is published |
| [debug-interface.md](tech/debug-interface.md) | Debug-hub connection for tools and agents: build switch, states, data, commands, screenshots, flows, headless tick |
| [mouse-cursor.md](tech/mouse-cursor.md) | Cursor state in `MainWindow`, Alt modifier, menu hit-testing, HUD hook |
| [hints.md](tech/hints.md) | Dialog hints: hint table format, generator `gen-hints.py` (extract, AI batches, merge, review sheet, build-table, quest links), runtime (table loading, unlock rules, banner and map, H3 hook), release bundling |
| [map.md](tech/map.md) | World map: map key flow, map view without an item, per-world map items, document view, fog of war (store, save entry, drawing), own pins (store, save entry, mapping, UI), zoom and pan (view transform, input), quest list (tracked quest), general information (tracked journal topic) |

## Feature documentation (`features/`)

What the fork adds for players: behaviour, controls and settings.

| Page | Status |
| --- | --- |
| [features/README.md](features/README.md) | Feature list with status |
| [mouse-cursor.md](features/mouse-cursor.md) | In progress |
| [map.md](features/map.md) | In progress |
| [console-commands.md](features/console-commands.md) | In progress |

## Extending these docs

- New feature: add `features/<feature>.md` (copy the structure of an existing page) and a row in [features/README.md](features/README.md).
- New technical topic: add `tech/<topic>.md` and a row in the table above.
- New decision: append an entry to [tech/decisions.md](tech/decisions.md).
- Every feature PR updates the affected pages; see [tech/workflow.md](tech/workflow.md#docs-update-rule).
