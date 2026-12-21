#!/bin/zsh
# Launches a development build of OpenGothic against the dev environment.
# It never uses the stable install or its save games: game data comes from
# $OG_DEV_DIR/gamedata (passed with -g, which disables the macOS auto-detection
# of ~/Library/Application Support/OpenGothic) and saves, Gothic.ini and log.txt
# land in $OG_DEV_DIR/run (the working directory).
#
# Usage:   tools/dev/run-dev.sh [OpenGothic arguments...]
# Example: tools/dev/run-dev.sh -nomenu -save 1
#
# Environment:
#   OG_DEV_DIR     dev environment root     (default: ~/Dev/OpenGothic-dev)
#   OG_BIN         Gothic2Notr binary       (default: ~/Dev/OpenGothic/build/opengothic/Gothic2Notr)
#   OG_STABLE_DIR  stable data dir to guard (default: ~/Library/Application Support/OpenGothic)
#   OG_HINTS       dialog hint table        (default: $OG_DEV_DIR/generated/hints.tsv; only set when unset,
#                  see docs/tech/hints.md - a missing table just turns the hints off)
#
# See docs/tech/dev-environment.md.

set -u

DEV="${OG_DEV_DIR:-$HOME/Dev/OpenGothic-dev}"
BIN="${OG_BIN:-$HOME/Dev/OpenGothic/build/opengothic/Gothic2Notr}"
STABLE="${OG_STABLE_DIR:-$HOME/Library/Application Support/OpenGothic}"

die() { print -u2 -- "run-dev: $*"; exit 1 }

DEV="${DEV:A}"
STABLE="${STABLE:A}"

# APFS is case-insensitive by default, so compare lower-cased paths.
dev_l="${(L)DEV}"
stable_l="${(L)STABLE}"
if [[ "$dev_l" == "$stable_l" || "$dev_l" == "$stable_l"/* ]]; then
  die "OG_DEV_DIR ($DEV) is inside the stable data dir ($STABLE). Refusing to run."
fi
if [[ "$dev_l" == /applications/opengothic.app || "$dev_l" == /applications/opengothic.app/* ]]; then
  die "OG_DEV_DIR ($DEV) is inside the stable app bundle. Refusing to run."
fi

[[ -d "$DEV/gamedata" ]] || die "missing $DEV/gamedata - create the dev environment with tools/dev/setup-dev-env.sh"
[[ -d "$DEV/run" ]]      || die "missing $DEV/run - create the dev environment with tools/dev/setup-dev-env.sh"
[[ -x "$BIN" ]]          || die "binary not found or not executable: $BIN (build it, or set OG_BIN)"

for arg in "$@"; do
  if [[ "$arg" == "-g" ]]; then
    die "do not pass -g; the launcher always uses $DEV/gamedata"
  fi
done

# dialog hints (L15-H2): the game reads OG_HINTS; keep a value the caller set
export OG_HINTS="${OG_HINTS:-$DEV/generated/hints.tsv}"

cd "$DEV/run" || die "cannot cd into $DEV/run"
exec "$BIN" -g "$DEV/gamedata" "$@"
