# OpenGothic fork {{VERSION}}

macOS build (Apple Silicon) of the [Adam-Dev-Personal/OpenGothic](https://github.com/Adam-Dev-Personal/OpenGothic) fork of [OpenGothic](https://github.com/Try/OpenGothic), built from commit `{{SHORT}}` on {{DATE}}. You need your own Gothic II: Night of the Raven game data.

## What the fork adds

- **Mouse cursor** - menus, inventory, trading, looting, dialog choices and the quest log work with the mouse. During play, hold Option to show the cursor. [Details]({{DOCS}}/features/mouse-cursor.md)
- **Map without a map item** - M opens the map of the current world (Khorinis, Valley of Mines, Jharkendar) with your position, even if you carry no map. [Details]({{DOCS}}/features/map.md)
- **Fog of war** - areas you have not explored are covered on the map and uncovered as you walk; the full map of a world removes the fog. Saved with your game. [Details]({{DOCS}}/features/map.md#phase-1-map-and-fog-of-war)
- **Own map pins** - place pins with an icon and a label on the map; they are saved per world and also show on real map items. [Details]({{DOCS}}/features/map.md#phase-2-own-pins)
- **Debug interface** - a connection for development tools and agents. It exists only in dev builds and is not part of this release.

Existing saves keep working: saves without fog or pins load with an empty fog and no pins. The fog and the pins are stored in extra save entries that builds without these features ignore.

## Install

Install from a checkout of the fork with its install script, which checks the download, backs up the current app and your saves first, and asks before it changes anything:

```sh
tools/release/install-release.sh {{TAG}}
```

The app is signed ad hoc and not notarized. See [docs/tech/release.md]({{DOCS}}/tech/release.md).

## Changes since {{SINCE}}

{{CHANGES}}

## Checksum

SHA-256 of `{{ZIP}}`:

```
{{SHA256}}
```
