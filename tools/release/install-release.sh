#!/bin/zsh
# Installs a published release of the fork (or, with --local, a final release
# built on this machine that is never published) as the stable app, or rolls back.
#
#   AGENTS MUST NOT RUN THIS SCRIPT (CLAUDE.md, hard rule 2). Only the user
#   runs it, after publishing a release or for a local release. Agents may test
#   it only with OG_INSTALL_APP_DIR, OG_INSTALL_DATA_DIR and OG_BACKUP_DIR all
#   pointing to scratch dirs, with --from-file or --local.
#
# Install (<tag> is fork-v<major>.<minor>.<patch>):
#   1. takes the zip and its .sha256 only from a published (not draft, not
#      prerelease) GitHub release of Adam-Dev-Personal/OpenGothic; with --local
#      from the given zip and the .sha256 next to it (see below),
#   2. checks the sha256, the bundle id, the version and the signature,
#   3. prints the plan and asks for confirmation (y/N),
#   4. backs up the current OpenGothic.app (ditto) and copies save_slot_*.sav,
#      the map files (*.ogmap), Saves/ and Gothic.ini into <backups>/<timestamp>/
#      (copies only: the data dir is never changed),
#   5. replaces OpenGothic.app.
#
# Rollback: restores OpenGothic.app from a chosen backup. The current app (and,
# with --with-saves, the current saves) are backed up first. Saves are restored
# only with --with-saves; extra saves in the data dir are kept. A shared pins
# file (playthrough_<id>.ogmap) that differs from the backup's is kept next to it
# as playthrough_<id>.ogmap.bak (older ones as .bak.2, .bak.3) before it is
# replaced; kept copies (.1-.3, .bak*, .stale*, .damaged*) are restored only
# where the data dir has none of that name (D-024).
#
# Usage:
#   tools/release/install-release.sh [-n] <tag>                       install a release
#   tools/release/install-release.sh [-n] --local <zip>               install a local final release
#   tools/release/install-release.sh [-n] rollback <backup> [--with-saves]
#   tools/release/install-release.sh list                             list backups
#   tools/release/install-release.sh [-n] --from-file <zip> [<tag>]   tests only, see below
#
#   -n           dry run: download and check, print the plan, change nothing
#   --local      install a final release built by make-release.sh and not published
#                (D-032): OpenGothic-<X.Y.Z>-macos-<arch>.zip with its .sha256 next
#                to it. Same checks, question and backup as for <tag>, no GitHub.
#                Also refuses release candidates and binaries with the debug
#                interface. Takes no <tag>: the version comes from the file name.
#   --from-file  install a local zip (with <zip>.sha256 next to it) instead of a
#                GitHub release. Allowed only when OG_INSTALL_APP_DIR is not
#                /Applications and OG_INSTALL_DATA_DIR is not the real data dir.
#
# Environment (overrides are for tests):
#   OG_INSTALL_APP_DIR   dir holding OpenGothic.app (default: /Applications)
#   OG_INSTALL_DATA_DIR  game data dir with saves   (default: ~/Library/Application Support/OpenGothic)
#   OG_BACKUP_DIR        backups root               (default: ~/Dev/OpenGothic-backups)
#
# See docs/tech/release.md.

set -u

die()  { print -u2 -- "install-release: $*"; exit 1 }
info() { print -- "install-release: $*" }

REPO_SLUG="Adam-Dev-Personal/OpenGothic"
BUNDLE_ID="io.github.adam-dev-personal.opengothic"
ROLLBACK_IDS=("$BUNDLE_ID" "com.macsourceports.OpenGothic")
APP_NAME="OpenGothic.app"
REAL_APP_DIR="/Applications"
REAL_DATA="$HOME/Library/Application Support/OpenGothic"

APP_DIR="${OG_INSTALL_APP_DIR:-$REAL_APP_DIR}"
DATA="${OG_INSTALL_DATA_DIR:-$REAL_DATA}"
BACKUPS="${OG_BACKUP_DIR:-$HOME/Dev/OpenGothic-backups}"

DRY=0
MODE="install"
TAG=""
FROM_FILE=""
LOCAL_FILE=""
ROLLBACK_SRC=""
WITH_SAVES=0

while (( $# > 0 )); do
  case "$1" in
    -n|--dry-run) DRY=1; shift ;;
    --from-file) (( $# >= 2 )) || die "--from-file needs a zip"; FROM_FILE="$2"; shift 2 ;;
    --local) (( $# >= 2 )) && [[ -n "$2" ]] || die "--local needs a zip"; LOCAL_FILE="$2"; shift 2 ;;
    --with-saves) WITH_SAVES=1; shift ;;
    -h|--help) sed -n '2,51p' "${0:A}"; exit 0 ;;
    rollback) MODE="rollback"; shift ;;
    list) MODE="list"; shift ;;
    -*) die "unknown option: $1 (see --help)" ;;
    *) if [[ "$MODE" == "rollback" && -z "$ROLLBACK_SRC" ]]; then ROLLBACK_SRC="$1"
       elif [[ "$MODE" == "install" && -z "$TAG" ]]; then TAG="$1"
       else die "unexpected argument: $1 (see --help)"; fi
       shift ;;
  esac
done

APP_DIR="${APP_DIR:A}"
DATA="${DATA:A}"
BACKUPS="${BACKUPS:A}"
APP="$APP_DIR/$APP_NAME"

# APFS is case-insensitive by default, so compare lower-cased paths.
inside() { [[ "${(L)1}" == "${(L)2}" || "${(L)1}" == "${(L)2}"/* ]] }
same()   { [[ "${(L)1}" == "${(L)2}" ]] }

inside "$BACKUPS" "$APP"  && die "backups dir ($BACKUPS) is inside $APP. Refusing."
inside "$BACKUPS" "$DATA" && die "backups dir ($BACKUPS) is inside the data dir ($DATA). Refusing."
inside "$BACKUPS" "$APP_DIR" && die "backups dir ($BACKUPS) is inside the app dir ($APP_DIR). Refusing."
[[ -d "$APP_DIR" ]] || die "app dir does not exist: $APP_DIR"

if [[ -n "$FROM_FILE" ]]; then
  [[ "$MODE" == "install" ]] || die "--from-file works only for installs"
  same "$APP_DIR" "$REAL_APP_DIR" && die "--from-file is for tests only: set OG_INSTALL_APP_DIR to a scratch dir"
  same "$DATA" "${REAL_DATA:A}"   && die "--from-file is for tests only: set OG_INSTALL_DATA_DIR to a scratch dir"
fi

if [[ -n "$LOCAL_FILE" ]]; then
  [[ "$MODE" == "install" ]] || die "--local works only for installs"
  [[ -z "$FROM_FILE" ]] || die "--local and --from-file exclude each other"
  [[ -z "$TAG" ]] || die "--local takes no tag (the version comes from the zip's name): $TAG"
fi

plist() { plutil -extract "$2" raw -o - "$1/Contents/Info.plist" 2>/dev/null }

describe_app() {   # <app> -> "id version"
  [[ -d "$1" ]] || { print -- "none"; return }
  local v="$(plist "$1" OpenGothicForkVersion)"
  [[ -n "$v" ]] || v="$(plist "$1" CFBundleShortVersionString)"
  print -- "$(plist "$1" CFBundleIdentifier) ${v:-?}"
}

game_running() {
  local l
  for l in "${(@f)$(ps -axo command=)}"; do
    [[ "$l" == "$APP/Contents/MacOS/"* ]] && return 0
  done
  return 1
}

refuse_running() { game_running && die "OpenGothic is running from $APP. Quit the game first.${1:+ $1}"; return 0 }

# No data dir means no saves to back up, which must not pass as "0 saves".
check_data() {
  [[ -d "$DATA" ]] || die "data dir does not exist, so the saves cannot be backed up: $DATA"
  [[ -r "$DATA" && -x "$DATA" ]] && ls "$DATA" >/dev/null 2>&1 \
    || die "data dir is not readable for $(id -un), so the saves cannot be backed up: $DATA"
}

confirm() {
  local ans=""
  print -n -- "$1 [y/N] "
  read -r ans || true
  [[ "$ans" == [yY] || "$ans" == [yY][eE][sS] ]]
}

new_backup_dir() {
  local base="$BACKUPS/$(date +%Y%m%d-%H%M%S)" d n=1
  d="$base"
  while [[ -e "$d" ]]; do d="$base-$n"; (( n++ )); done
  print -- "$d"
}

save_files() {   # data entries to back up, relative to $1
  local f
  for f in "$1"/save_slot_*.sav(N.); do print -- "${f:t}"; done
  # map sidecars and shared pins (D-024): save_slot_<n>.ogmap, playthrough_<id>.ogmap and their kept copies
  # (generations .1-.3, .bak, .stale, .damaged, each up to .3); never the *.tmp files of a write in progress
  for f in "$1"/save_slot_*.ogmap(|.stale|.stale.2|.stale.3|.damaged|.damaged.2|.damaged.3)(N.) \
           "$1"/playthrough_*.ogmap(|.1|.2|.3|.bak|.bak.2|.bak.3|.damaged|.damaged.2|.damaged.3)(N.); do
    print -- "${f:t}"
  done
  [[ -d "$1/Saves" ]] && print -- "Saves"
  [[ -f "$1/Gothic.ini" ]] && print -- "Gothic.ini"
  return 0
}

# Copies the app and (optionally) the saves into backup dir $1. $2 = reason, $3 = 1 to include saves.
make_backup() {
  local bk="$1" reason="$2" saves="$3" e
  mkdir -p "$bk" || die "cannot create $bk"
  {
    print -- "OpenGothic backup, $(date '+%Y-%m-%d %H:%M:%S')"
    print -- "reason: $reason"
    print -- "app:    $APP ($(describe_app "$APP"))"
    print -- "data:   $DATA"
  } > "$bk/BACKUP_INFO.txt"
  if [[ -d "$APP" ]]; then
    ditto "$APP" "$bk/$APP_NAME" || die "backup of $APP failed"
    diff -rq "$APP" "$bk/$APP_NAME" >/dev/null || die "backup of $APP differs from the original; nothing was replaced"
    info "backed up $APP -> $bk/$APP_NAME"
  else
    print -- "no app was installed" >> "$bk/BACKUP_INFO.txt"
  fi
  (( saves )) || return 0
  local list=("${(@f)$(save_files "$DATA")}")
  list=(${list:#})
  if (( ${#list} == 0 )); then
    print -- "no saves found" >> "$bk/BACKUP_INFO.txt"
    return 0
  fi
  mkdir -p "$bk/data" || die "cannot create $bk/data"
  for e in "${list[@]}"; do
    if [[ -d "$DATA/$e" ]]; then ditto "$DATA/$e" "$bk/data/$e" || die "backup of $DATA/$e failed"
    else cp -p "$DATA/$e" "$bk/data/$e" || die "backup of $DATA/$e failed"; fi
    diff -rq "$DATA/$e" "$bk/data/$e" >/dev/null || die "backup of $DATA/$e differs from the original; nothing was replaced"
    print -- "saved:  data/$e" >> "$bk/BACKUP_INFO.txt"
  done
  info "backed up ${#list} entries of $DATA -> $bk/data"
}

# Keeps file $1 as $1.bak before a restore replaces it (an older .bak becomes .bak.2, then .bak.3).
keep_bak() {
  local f="$1"
  if [[ -f "$f.bak.2" ]]; then mv -f "$f.bak.2" "$f.bak.3" || return 1; fi
  if [[ -f "$f.bak" ]]; then mv -f "$f.bak" "$f.bak.2" || return 1; fi
  cp -p "$f" "$f.bak"
}

# Replaces $APP with the bundle at $1 (same volume moves, so a failure leaves the old app).
# The current app is already backed up in $BK. HUP, INT and TERM are ignored during the
# swap (also by the mv processes), so an interrupt cannot leave $APP missing.
replace_app() {
  local src="$1" new="$APP_DIR/.OpenGothic.app.installing.$$" old="$APP_DIR/.OpenGothic.app.replaced.$$"
  ditto "$src" "$new" || { rm -rf "$new"; die "cannot copy the new app into $APP_DIR" }
  trap '' HUP INT TERM
  if game_running; then
    rm -rf "$new"
    die "OpenGothic was started from $APP meanwhile. Quit the game and run this again; the app was not replaced (backup made: $BK)."
  fi
  if [[ -d "$APP" ]]; then
    mv "$APP" "$old" || { rm -rf "$new"; die "cannot move the current app aside" }
  fi
  if ! mv "$new" "$APP"; then
    [[ -d "$old" ]] && mv "$old" "$APP"
    rm -rf "$new"
    die "cannot move the new app into place; the old app is unchanged"
  fi
  [[ -d "$old" ]] && rm -rf "$old"   # backed up and verified before
  trap - HUP INT TERM
  # Tell LaunchServices about the new bundle (not for scratch dirs in tests).
  same "$APP_DIR" "$REAL_APP_DIR" \
    && /System/Library/Frameworks/CoreServices.framework/Frameworks/LaunchServices.framework/Support/lsregister -f "$APP" 2>/dev/null
  if ! codesign --verify --deep --strict "$APP"; then
    local msg="installed app fails the signature check: $APP"
    [[ "$MODE" == "rollback" ]] && msg+=$'\n'"  it was restored from $SRC, which may be damaged$( (( WITH_SAVES )) && print '; the saves were not restored')"
    if [[ -d "$BK/$APP_NAME" ]]; then
      msg+=$'\n'"  the app from before is in the backup $BK"
      msg+=$'\n'"  put it back with: tools/release/install-release.sh rollback \"$BK\""
    else
      msg+=$'\n'"  the backup $BK holds no app (none was installed before)"
    fi
    die "$msg"
  fi
  info "installed $APP ($(describe_app "$APP"))"
}

check_writable() {
  [[ -w "$APP_DIR" ]] || die "$APP_DIR is not writable for $(id -un)"
  [[ ! -e "$APP" || -w "$APP" ]] || die "$APP is not writable for $(id -un)"
  refuse_running
}

# --- list --------------------------------------------------------------------

if [[ "$MODE" == "list" ]]; then
  [[ -d "$BACKUPS" ]] || { info "no backups in $BACKUPS"; exit 0 }
  for d in "$BACKUPS"/*(N/On); do
    print -- "${d}"
    sed -n '2,3p' "$d/BACKUP_INFO.txt" 2>/dev/null | sed 's/^/    /'
  done
  exit 0
fi

# --- rollback ----------------------------------------------------------------

if [[ "$MODE" == "rollback" ]]; then
  if [[ -z "$ROLLBACK_SRC" ]]; then
    info "choose a backup: install-release.sh rollback <backup dir> [--with-saves]"
    exec "${0:A}" list
  fi
  SRC="${ROLLBACK_SRC:A}"
  [[ -d "$SRC/$APP_NAME" ]] || die "no $APP_NAME in $SRC"
  src_id="$(plist "$SRC/$APP_NAME" CFBundleIdentifier)"
  (( ${ROLLBACK_IDS[(Ie)$src_id]} )) || die "backup app has bundle id '${src_id:-none}', expected one of: ${ROLLBACK_IDS[*]}"
  codesign --verify --deep --strict "$SRC/$APP_NAME" 2>/dev/null || info "warning: the backed-up app's signature does not verify"
  restore=()
  if (( WITH_SAVES )); then
    [[ -d "$SRC/data" ]] || die "backup has no saves (no $SRC/data)"
    check_data
    restore=("${(@f)$(save_files "$SRC/data")}")
    restore=(${restore:#})
  fi
  BK="$(new_backup_dir)"

  info "rollback plan:"
  info "  current app  $APP ($(describe_app "$APP"))"
  info "  restore      $SRC/$APP_NAME ($(describe_app "$SRC/$APP_NAME"))"
  info "  backup first $BK (current app$( (( WITH_SAVES )) && print ' and saves'))"
  if (( WITH_SAVES )); then
    info "  saves        copy ${#restore} entries from $SRC/data into $DATA (same names are overwritten, others kept;"
    info "               a differing playthrough_*.ogmap is kept as .bak first; kept map copies are not overwritten): ${restore[*]}"
  else
    info "  saves        not touched (add --with-saves to restore them)"
  fi
  (( DRY )) && { info "dry run: nothing changed"; exit 0 }
  check_writable
  confirm "Roll back $APP?" || die "aborted, nothing changed"
  refuse_running "Nothing changed."

  make_backup "$BK" "before rollback to $SRC" "$WITH_SAVES"
  replace_app "$SRC/$APP_NAME"
  done_n=0 kept=() skipped=()
  for e in "${restore[@]}"; do
    # kept map copies (generations, .bak, .stale, .damaged) never replace the data dir's own
    if [[ "$e" == *.ogmap.* && -e "$DATA/$e" ]]; then skipped+=("$e"); continue; fi
    # shared pins: the current file stays next to the restored one (when in doubt, keep pins)
    if [[ "$e" == playthrough_*.ogmap && -f "$DATA/$e" ]] && ! cmp -s "$SRC/data/$e" "$DATA/$e"; then
      keep_bak "$DATA/$e" || die "cannot keep $DATA/$e as $e.bak; restore stopped (restored so far: $done_n)"
      kept+=("$e")
    fi
    if [[ -d "$SRC/data/$e" ]]; then ditto "$SRC/data/$e" "$DATA/$e" || die "restoring $e failed"
    else cp -p "$SRC/data/$e" "$DATA/$e" || die "restoring $e failed"; fi
    (( done_n++ ))
  done
  (( done_n )) && info "restored $done_n save entries into $DATA"
  (( ${#kept} )) && info "kept the current shared pins as .bak: ${kept[*]}"
  (( ${#skipped} )) && info "not overwritten (the data dir has its own): ${skipped[*]}"
  info "done. The state before the rollback is in $BK"
  exit 0
fi

# --- install -----------------------------------------------------------------

if [[ -n "$TAG" ]]; then
  [[ "$TAG" =~ '^fork-v(0|[1-9][0-9]*)\.(0|[1-9][0-9]*)\.(0|[1-9][0-9]*)$' ]] \
    || die "tag must be fork-v<major>.<minor>.<patch> (release candidates are never installed): $TAG"
  WANT_VERSION="${TAG#fork-v}"
  WANT_FROM="the tag $TAG"
elif [[ -n "$LOCAL_FILE" ]]; then
  LOCAL_FILE="${LOCAL_FILE:A}"
  [[ "${LOCAL_FILE:t}" =~ '^OpenGothic-((0|[1-9][0-9]*)\.(0|[1-9][0-9]*)\.(0|[1-9][0-9]*))-macos-[A-Za-z0-9_]+\.zip$' ]] \
    || die "--local needs a final release OpenGothic-<major>.<minor>.<patch>-macos-<arch>.zip (release candidates are never installed): ${LOCAL_FILE:t}"
  WANT_VERSION="${match[1]}"
  WANT_FROM="the file name ${LOCAL_FILE:t}"
else
  [[ -n "$FROM_FILE" ]] || die "missing <tag> (e.g. fork-v1.0.0); see --help"
  WANT_VERSION=""
  WANT_FROM=""
fi

for tool in ditto shasum plutil codesign; do
  command -v "$tool" >/dev/null 2>&1 || die "missing tool: $tool"
done

check_data

if [[ -n "$LOCAL_FILE" ]]; then
  command -v nm >/dev/null 2>&1 || die "missing tool: nm (xcode-select --install)"
fi

TMP="$(mktemp -d -t opengothic-install)" || die "mktemp failed"
trap 'rm -rf "$TMP"' EXIT
mkdir -p "$TMP/dl" "$TMP/x"

if [[ -n "$FROM_FILE" ]]; then
  FROM_FILE="${FROM_FILE:A}"
  [[ -f "$FROM_FILE" && -f "$FROM_FILE.sha256" ]] || die "need $FROM_FILE and $FROM_FILE.sha256"
  cp "$FROM_FILE" "$FROM_FILE.sha256" "$TMP/dl/" || die "cannot copy $FROM_FILE"
  SOURCE="local file $FROM_FILE (test)"
elif [[ -n "$LOCAL_FILE" ]]; then
  [[ -f "$LOCAL_FILE" && -f "$LOCAL_FILE.sha256" ]] || die "need $LOCAL_FILE and $LOCAL_FILE.sha256"
  cp "$LOCAL_FILE" "$LOCAL_FILE.sha256" "$TMP/dl/" || die "cannot copy $LOCAL_FILE"
  SOURCE="local release $LOCAL_FILE (not published)"
else
  command -v gh >/dev/null 2>&1 || die "missing tool: gh (brew install gh, then gh auth login)"
  meta="$(gh release view "$TAG" --repo "$REPO_SLUG" --json tagName,isDraft,isPrerelease \
          --jq '[.tagName, .isDraft, .isPrerelease] | @tsv' 2>&1)" \
    || die "no release $TAG in $REPO_SLUG: $meta"
  [[ "$meta" == "$TAG"$'\t'"false"$'\t'"false" ]] \
    || die "release $TAG is a draft or a prerelease (tag, draft, prerelease: ${meta//$'\t'/, }). Only published releases are installed."
  gh release download "$TAG" --repo "$REPO_SLUG" --dir "$TMP/dl" \
     --pattern 'OpenGothic-*-macos-*.zip' --pattern 'OpenGothic-*-macos-*.zip.sha256' \
    || die "download of $TAG failed"
  SOURCE="GitHub release $TAG of $REPO_SLUG"
fi

zips=("$TMP"/dl/*.zip(N))
(( ${#zips} == 1 )) || die "expected exactly one zip in the release, found ${#zips}"
ZIP="${zips[1]}"
ZIP_NAME="${ZIP:t}"
[[ -f "$ZIP.sha256" ]] || die "missing $ZIP_NAME.sha256 in the release"
[[ "$(wc -l < "$ZIP.sha256" | tr -d ' ')" == 1 ]] || die "$ZIP_NAME.sha256 must hold exactly one line"
[[ "$(awk '{print $2}' "$ZIP.sha256")" == "$ZIP_NAME" ]] || die "$ZIP_NAME.sha256 is for another file"
( cd "$TMP/dl" && shasum -a 256 -c -s "$ZIP_NAME.sha256" ) || die "sha256 mismatch for $ZIP_NAME"
SUM="$(awk '{print $1}' "$ZIP.sha256")"

ditto -x -k "$ZIP" "$TMP/x" || die "cannot unzip $ZIP_NAME"
entries=("$TMP"/x/*(DN))
(( ${#entries} == 1 )) && [[ "${entries[1]:t}" == "$APP_NAME" ]] || die "zip must contain only $APP_NAME"
NEW="$TMP/x/$APP_NAME"
new_id="$(plist "$NEW" CFBundleIdentifier)"
new_ver="$(plist "$NEW" OpenGothicForkVersion)"
new_exe="$(plist "$NEW" CFBundleExecutable)"
[[ "$new_id" == "$BUNDLE_ID" ]] || die "bundle id is '${new_id:-none}', expected $BUNDLE_ID"
[[ -n "$new_ver" ]] || die "bundle has no OpenGothicForkVersion"
if [[ -n "$WANT_VERSION" ]]; then
  [[ "$new_ver" == "$WANT_VERSION" ]] || die "bundle version $new_ver does not match $WANT_FROM"
elif [[ "$new_ver" == *-* ]]; then
  info "note: $new_ver is a release candidate (allowed only with --from-file in tests)"
fi
[[ -n "$new_exe" && -x "$NEW/Contents/MacOS/$new_exe" ]] || die "bundle executable missing: $new_exe"
file -b "$NEW/Contents/MacOS/$new_exe" | grep -q "Mach-O" || die "bundle executable is not a Mach-O binary"
codesign --verify --deep --strict "$NEW" || die "signature check of $APP_NAME failed"
if [[ -n "$LOCAL_FILE" ]]; then
  # No publishing step vouches for a local zip, so check what make-release.sh promises
  # for finals: no debug interface (symbols, and its log texts in case of a stripped binary).
  syms="$(nm -C "$NEW/Contents/MacOS/$new_exe" 2>/dev/null)" && [[ -n "$syms" ]] \
    || die "cannot read the symbols of $new_exe, so the debug interface cannot be ruled out"
  if print -r -- "$syms" | grep -i debuginterface >/dev/null \
     || LC_ALL=C grep -aF 'debug-interface: ' "$NEW/Contents/MacOS/$new_exe" >/dev/null; then
    die "the binary contains the debug interface (release candidate or dev build). Only finals are installed."
  fi
  [[ "$(plist "$NEW" CFBundleGetInfoString)" != *"release candidate"* ]] || die "the bundle says it is a release candidate"
fi
# The app is ad-hoc signed, not notarized: a quarantine flag would make
# Gatekeeper block it. The download was checked against its sha256 above.
xattr -dr com.apple.quarantine "$NEW" 2>/dev/null

BK="$(new_backup_dir)"
saves=("${(@f)$(save_files "$DATA")}")
saves=(${saves:#})

info "install plan:"
info "  source       $SOURCE"
info "  download     $ZIP_NAME (sha256 $SUM, verified)"
info "  new app      $new_id $new_ver (commit $(plist "$NEW" OpenGothicForkCommit | cut -c1-8)), signature ok"
if [[ -n "$LOCAL_FILE" ]]; then
  info "  checked      final version, no debug interface; hint table: $([[ -f "$NEW/Contents/Resources/hints.tsv" ]] && print included || print none)"
fi
info "  current app  $APP ($(describe_app "$APP"))"
info "  backup to    $BK"
info "                 $APP_NAME (ditto copy of the current app)"
info "                 data/: ${#saves} entries copied from $DATA (${saves[*]:-none}); the data dir is not changed"
info "  then         replace $APP"
(( DRY )) && { info "dry run: nothing changed"; exit 0 }
check_writable
confirm "Replace $APP with OpenGothic fork $new_ver?" || die "aborted, nothing changed"
refuse_running "Nothing changed."

make_backup "$BK" "install of $new_ver ($SOURCE)" 1
replace_app "$NEW"
info "done. Backup: $BK"
info "roll back with: tools/release/install-release.sh rollback \"$BK\""
exit 0
