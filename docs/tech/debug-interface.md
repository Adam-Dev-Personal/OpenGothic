# Debug interface

**Status: planned** (task T4, right after the mouse cursor core T1a). This page is filled in by T4.

## Goal

Dev builds connect to the Warfish debug-hub so tools, CI and coding agents can work with a running game without a human at the keyboard:

- read game state and data (for example player position, inventory, current screen),
- navigate screens and menus,
- trigger actions (for example teleport, give items, set the time),
- take screenshots.

Decision: [decisions.md D-006](decisions.md#d-006-debug-interface-for-tools-and-agents).

## Fixed so far

| | |
| --- | --- |
| Hub endpoint | `ws://127.0.0.1:7430` (local only) |
| Protocol | `debug-interface v2` |
| Spec | `docs/DEBUG-INTERFACE.md` in the Warfish Studio dev MCP repository (`warfish-studio-dev-mcp`) |
| Builds | dev builds only; not shipped in release builds |
| How to run | through the dev launcher only ([dev-environment.md](dev-environment.md)) |

## To be documented by T4

- build switch that enables the interface and keeps it out of release builds,
- connection and reconnect behaviour,
- exposed states, data and actions, with their names,
- how agents and CI use it, with examples.
