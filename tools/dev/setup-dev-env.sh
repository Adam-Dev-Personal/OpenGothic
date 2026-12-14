#!/bin/zsh
# Creates an OpenGothic dev environment from an existing Gothic 2 data dir.
#
#   <target>/gamedata/  APFS clone (cp -c) of <source>, without save games and
#                       without the top-level Gothic.ini
#   <target>/run/       working dir for tools/dev/run-dev.sh; gets a copy of
#                       <source>/Gothic.ini (dev saves and log.txt go here too)
#
# The source is only read. Excluded at the top level of <source>:
#   save_slot_*.sav, Gothic.ini, Saves/, .DS_Store
# (system/Gothic.ini is game data and is kept.)
#
# Usage: tools/dev/setup-dev-env.sh [-n] [-s <source>] [-t <target>] [--no-clone]
#   -s <source>   Gothic data dir  (default: $OG_SOURCE_DIR or ~/Library/Application Support/OpenGothic)
#   -t <target>   dev env root     (default: $OG_DEV_DIR or ~/Dev/OpenGothic-dev)
#   -n            dry run: run all checks, print the plan, write nothing
#   --no-clone    use a regular copy instead of an APFS clone (non-APFS volumes)
#
# Refuses to run when the target is inside the stable data dir
# ($OG_STABLE_DIR, default ~/Library/Application Support/OpenGothic) or the
# stable app bundle, when target and source overlap, or when <target>/gamedata
# or <target>/run already exist. It never deletes or overwrites anything.
#
# See docs/tech/dev-environment.md.

set -u

die()  { print -u2 -- "setup-dev-env: $*"; exit 1 }
info() { print -- "setup-dev-env: $*" }

SOURCE="${OG_SOURCE_DIR:-$HOME/Library/Application Support/OpenGothic}"
TARGET="${OG_DEV_DIR:-$HOME/Dev/OpenGothic-dev}"
STABLE="${OG_STABLE_DIR:-$HOME/Library/Application Support/OpenGothic}"
DRY=0
CLONE=1

while (( $# > 0 )); do
  case "$1" in
    -s) (( $# >= 2 )) || die "-s needs a path"; SOURCE="$2"; shift 2 ;;
    -t) (( $# >= 2 )) || die "-t needs a path"; TARGET="$2"; shift 2 ;;
    -n|--dry-run) DRY=1; shift ;;
    --no-clone) CLONE=0; shift ;;
    -h|--help) sed -n '2,25p' "${0:A}"; exit 0 ;;
    *) die "unknown argument: $1 (see --help)" ;;
  esac
done

[[ -n "$SOURCE" && -n "$TARGET" ]] || die "source and target must not be empty"

# Resolve to absolute paths (symlinks and .. resolved, also for paths that do
# not exist yet). All guards run before anything is written.
SOURCE="${SOURCE:A}"
TARGET="${TARGET:A}"
STABLE="${STABLE:A}"

# APFS is case-insensitive by default, so compare lower-cased paths.
src_l="${(L)SOURCE}"
tgt_l="${(L)TARGET}"
stable_l="${(L)STABLE}"
app_l="/applications/opengothic.app"

inside() { [[ "$1" == "$2" || "$1" == "$2"/* ]] }

inside "$tgt_l" "$stable_l" && die "target ($TARGET) is inside the stable data dir ($STABLE). Refusing."
inside "$tgt_l" "$app_l"    && die "target ($TARGET) is inside the stable app bundle. Refusing."
[[ "$tgt_l" == "$src_l" ]]  && die "target equals source ($SOURCE). Refusing."
inside "$tgt_l" "$src_l"    && die "target ($TARGET) is inside the source ($SOURCE). Refusing."
inside "$src_l" "$tgt_l"    && die "source ($SOURCE) is inside the target ($TARGET). Refusing."
[[ "$tgt_l" == "/" || "$tgt_l" == "${(L)HOME:A}" ]] && die "target must be a dedicated directory, not $TARGET. Refusing."

[[ -d "$SOURCE" ]] || die "source is not a directory: $SOURCE"
[[ -d "$SOURCE/Data" && -d "$SOURCE/_work" ]] \
  || die "source does not look like Gothic 2 data (expected Data/ and _work/): $SOURCE"

[[ -e "$TARGET/gamedata" ]] && die "$TARGET/gamedata already exists. Remove or move it yourself, or choose another target."
[[ -e "$TARGET/run" ]]      && die "$TARGET/run already exists. Remove or move it yourself, or choose another target."
[[ -e "$TARGET" && ! -d "$TARGET" ]] && die "target exists and is not a directory: $TARGET"

# Plan: top-level entries of the source, minus exclusions.
entries=()
skipped=()
for entry in "$SOURCE"/*(DN); do
  name="${entry:t}"
  case "$name" in
    save_slot_*.sav|Gothic.ini|Saves|.DS_Store) skipped+=("$name") ;;
    *) entries+=("$name") ;;
  esac
done
(( ${#entries} > 0 )) || die "nothing to copy from $SOURCE"

if (( CLONE )); then cp_flags=(-c -R -p); mode="APFS clone"; else cp_flags=(-R -p); mode="regular copy"; fi

info "source:   $SOURCE (read only)"
info "target:   $TARGET"
info "mode:     $mode"
info "copy:     ${(j:, :)entries}"
info "skip:     ${(j:, :)skipped:-<nothing>}"
if [[ -f "$SOURCE/Gothic.ini" ]]; then
  info "settings: $SOURCE/Gothic.ini -> $TARGET/run/Gothic.ini"
else
  info "settings: no Gothic.ini in source; the game creates one in run/ on first start"
fi

if (( DRY )); then
  info "dry run - nothing written"
  exit 0
fi

mkdir -p "$TARGET/gamedata" "$TARGET/run" || die "cannot create $TARGET/gamedata and $TARGET/run"

for name in "${entries[@]}"; do
  cp "${cp_flags[@]}" "$SOURCE/$name" "$TARGET/gamedata/" \
    || die "copy of $name failed. $TARGET is incomplete; remove it yourself and retry (use --no-clone on non-APFS volumes)."
done

if [[ -f "$SOURCE/Gothic.ini" ]]; then
  cp -p "$SOURCE/Gothic.ini" "$TARGET/run/Gothic.ini" || die "copy of Gothic.ini failed"
fi

info "done. Start the game with: OG_DEV_DIR=\"$TARGET\" tools/dev/run-dev.sh"
