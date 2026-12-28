#!/bin/zsh
# Builds a release (or release candidate) of the fork as a macOS app bundle,
# from a clean checkout of one commit, and packages it:
#
#   <releases>/<version>/app.noindex/OpenGothic.app              the bundle (ad-hoc signed; the
#                     .noindex folder keeps Spotlight and "open with" from finding it)
#   <releases>/<version>/OpenGothic-<version>-macos-arm64.zip    the bundle, zipped with ditto
#   <releases>/<version>/OpenGothic-<version>-macos-arm64.zip.sha256
#   <releases>/<version>/RELEASE_NOTES.md                        template + git log since the last fork tag
#
# The bundle gets the locally generated hint table $OG_DEV_DIR/generated/hints.tsv
# as Contents/Resources/hints.tsv if it exists (warning if not; the game then has
# no dialog hints). The table must have a valid header, at least one row and the
# checksum of the dev GOTHIC.DAT ($OG_DEV_DIR/gamedata), else the build stops
# (--hints-any-dat skips the checksum comparison). The table is never in the repo
# (D-025, docs/tech/hints.md).
#
# The build is a fresh Release build (CMAKE_BUILD_TYPE=Release) in a scratch
# clone of the commit, never in a working tree (D-016, D-017):
#
#   release candidate X.Y.Z-rc.N   OPENGOTHIC_DEBUG_INTERFACE=ON, reviewed in the
#                                  debug hub (release-review flow, Review tab);
#                                  the binary must contain the debug interface
#   final X.Y.Z                    OPENGOTHIC_DEBUG_INTERFACE=OFF, built from the
#                                  commit of the newest RC of X.Y.Z; the binary
#                                  must not contain the debug interface; started
#                                  once as a smoke check
#
# The script checks that the clone is clean before and after the build.
#
# It never writes to /Applications or the stable data dir, never tags and never
# publishes. Test a release candidate only through the dev launcher:
#
#   OG_BIN=<releases>/<version>/app.noindex/OpenGothic.app/Contents/MacOS/Gothic2Notr tools/dev/run-dev.sh -window -headless-tick
#
# Never open the RC's OpenGothic.app by double click: without the launcher it
# uses the stable data dir and its saves.
#
# Usage: tools/release/make-release.sh -v <version> [-c <commit>] [-o <releases dir>] [-k] [--no-fetch]
#                                      [--no-rc] [--ignore-review] [--no-smoke] [-n]
#   -v <version>     SemVer: 1.0.0 for a release, 1.0.0-rc.1 for a release candidate (required)
#   -c <commit>      commit or ref to build. RCs: default origin/master (fetched first).
#                    Finals: default the commit of the newest RC of the version; another
#                    commit needs --no-rc
#   -o <dir>         releases root (default: $OG_DEV_DIR/releases)
#   -k               keep the scratch dir (clone and build dir) afterwards
#   --no-fetch       do not run `git fetch origin` before resolving the commit
#   --no-rc          finals only: build without a (matching) RC, from -c or origin/master
#   --ignore-review  finals only: build even if the hub reports open or rejected review items
#   --no-smoke       finals only: skip the smoke start of the built app
#   --hints-any-dat  bundle hints.tsv even if it was made for another GOTHIC.DAT than the dev one
#   -n               dry run: run the checks (incl. the review summary), print the plan, write nothing
#
# Environment:
#   OG_DEV_DIR        dev environment root     (default: ~/Dev/OpenGothic-dev)
#   OG_STABLE_DIR     stable data dir to guard (default: ~/Library/Application Support/OpenGothic)
#   WARFISH_DEV_PORT  debug hub port for the review summary of finals (default: 7430)
#
# See docs/tech/release.md.

set -u

die()  { print -u2 -- "make-release: $*"; exit 1 }
info() { print -- "make-release: $*" }
warn() { print -u2 -- "make-release: warning: $*" }

BUNDLE_ID="io.github.adam-dev-personal.opengothic"
BUNDLE_NAME="OpenGothic"
EXE="Gothic2Notr"
ICON_NAME="opengothic"
REPO_SLUG="Adam-Dev-Personal/OpenGothic"
FORK_BASE="3b571ef8"   # upstream commit the fork started from (docs/tech/overview.md)
ARCH="arm64"

REPO="${0:A:h:h:h}"
DEV="${OG_DEV_DIR:-$HOME/Dev/OpenGothic-dev}"
STABLE="${OG_STABLE_DIR:-$HOME/Library/Application Support/OpenGothic}"
VERSION=""
REF="origin/master"
REF_GIVEN=0
ROOT=""
KEEP=0
FETCH=1
DRY=0
NO_RC=0
IGNORE_REVIEW=0
SMOKE=1
HINTS_ANY_DAT=0
SMOKE_TIMEOUT=30   # seconds until the main menu must be up
HUB_PORT="${WARFISH_DEV_PORT:-7430}"

while (( $# > 0 )); do
  case "$1" in
    -v) (( $# >= 2 )) || die "-v needs a version"; VERSION="$2"; shift 2 ;;
    -c) (( $# >= 2 )) || die "-c needs a commit"; REF="$2"; REF_GIVEN=1; shift 2 ;;
    -o) (( $# >= 2 )) || die "-o needs a path"; ROOT="$2"; shift 2 ;;
    -k) KEEP=1; shift ;;
    --no-fetch) FETCH=0; shift ;;
    --no-rc) NO_RC=1; shift ;;
    --ignore-review) IGNORE_REVIEW=1; shift ;;
    --no-smoke) SMOKE=0; shift ;;
    --hints-any-dat) HINTS_ANY_DAT=1; shift ;;
    -n|--dry-run) DRY=1; shift ;;
    -h|--help) sed -n '2,/^$/p' "${0:A}"; exit 0 ;;
    *) die "unknown argument: $1 (see --help)" ;;
  esac
done

# --- version -----------------------------------------------------------------

[[ -n "$VERSION" ]] || die "missing -v <version> (e.g. -v 1.0.0-rc.1)"
[[ "$VERSION" =~ '^(0|[1-9][0-9]*)\.(0|[1-9][0-9]*)\.(0|[1-9][0-9]*)(-rc\.[1-9][0-9]*)?$' ]] \
  || die "version must be <major>.<minor>.<patch> or <major>.<minor>.<patch>-rc.<n>: $VERSION"
SHORT_VERSION="${VERSION%%-*}"
[[ "$VERSION" == *-rc.* ]] && IS_RC=1 || IS_RC=0
# D-017: release candidates carry the debug interface for the hub review, finals never do.
(( IS_RC )) && DEBUG_IF=ON || DEBUG_IF=OFF
if (( IS_RC )); then
  (( NO_RC ))         && die "--no-rc is only for final versions"
  (( IGNORE_REVIEW )) && die "--ignore-review is only for final versions"
fi

# --- paths and guards --------------------------------------------------------

DEV="${DEV:A}"
STABLE="${STABLE:A}"
[[ -n "$ROOT" ]] || ROOT="$DEV/releases"
ROOT="${ROOT:A}"
OUT="$ROOT/$VERSION"
APP="$OUT/app.noindex/$BUNDLE_NAME.app"   # .noindex: not found by Spotlight, so it is not started by accident
ZIP_NAME="OpenGothic-$VERSION-macos-$ARCH.zip"
ZIP="$OUT/$ZIP_NAME"

# APFS is case-insensitive by default, so compare lower-cased paths.
inside() { [[ "${(L)1}" == "${(L)2}" || "${(L)1}" == "${(L)2}"/* ]] }

inside "$ROOT" /Applications && die "releases dir ($ROOT) is inside /Applications. Refusing."
inside "$ROOT" "$STABLE"     && die "releases dir ($ROOT) is inside the stable data dir ($STABLE). Refusing."
inside "$STABLE" "$ROOT"     && die "the stable data dir is inside the releases dir ($ROOT). Refusing."
[[ -e "$OUT" ]] && die "$OUT already exists. Releases are never overwritten; pick the next version (e.g. the next -rc.N)."

for tool in git cmake ninja glslangValidator codesign ditto shasum plutil sips nm otool lipo; do
  command -v "$tool" >/dev/null 2>&1 || die "missing tool: $tool (see docs/tech/building.md)"
done

git -C "$REPO" rev-parse --git-dir >/dev/null 2>&1 || die "not a git checkout: $REPO"
COMMON="$(git -C "$REPO" rev-parse --path-format=absolute --git-common-dir)" || die "cannot find the git dir of $REPO"
TEMPLATE="$REPO/tools/release/RELEASE_NOTES.template.md"
[[ -f "$TEMPLATE" ]] || die "missing $TEMPLATE"

if (( FETCH && ! DRY )); then
  info "git fetch origin"
  git -C "$REPO" fetch --quiet origin || die "git fetch origin failed (use --no-fetch to build a local commit)"
fi
# --- finals: the commit of the newest RC of this version (D-017) -------------

RC_VERSION="" RC_SHA="" RC_PLIST=""
if (( ! IS_RC )); then
  best=0
  for d in "$ROOT/$VERSION"-rc.*(N/); do
    n="${d##*-rc.}"
    [[ "$n" == <-> ]] && (( n > best )) || continue
    plist="$d/app.noindex/$BUNDLE_NAME.app/Contents/Info.plist"
    [[ -f "$plist" ]] || continue
    best=$n RC_VERSION="${d:t}" RC_PLIST="$plist"
  done
  if [[ -n "$RC_VERSION" ]]; then
    RC_SHA="$(plutil -extract OpenGothicForkCommit raw "$RC_PLIST" 2>/dev/null)" \
      || die "cannot read OpenGothicForkCommit from $RC_PLIST"
  fi
  if (( ! NO_RC )); then
    [[ -n "$RC_VERSION" ]] || die "no release candidate of $VERSION in $ROOT. Build and review $VERSION-rc.N first, or pass --no-rc."
    (( REF_GIVEN )) || REF="$RC_SHA"
  fi
fi

SHA="$(git -C "$REPO" rev-parse --verify --quiet "$REF^{commit}")" || die "unknown commit: $REF"
if (( ! IS_RC && ! NO_RC )) && [[ "$SHA" != "$RC_SHA" ]]; then
  die "commit $SHA is not the commit of $RC_VERSION ($RC_SHA). A final is built from its reviewed RC; pass --no-rc to build another commit."
fi
SHORT="${SHA[1,8]}"
BUILD_NO="$(git -C "$REPO" rev-list --count "$SHA")"
SINCE="$(git -C "$REPO" describe --tags --abbrev=0 --match 'fork-v*' "$SHA" 2>/dev/null)" || SINCE="$FORK_BASE"

# --- finals: review summary from the debug hub (D-017) ------------------------

# Counts the hub's review items of the RC's build (product.version ends with
# "<rc version>+<short commit>") and asks before building a final from an RC
# with open or rejected items. Without a hub or without review tools (hub before
# 2.1) it prints a note and goes on.
review_gate() {
  local url="http://127.0.0.1:$HUB_PORT/api/tool/list_review_items" resp build line
  if ! command -v curl >/dev/null 2>&1 || ! command -v jq >/dev/null 2>&1; then
    info "review     curl or jq missing, no review summary"; return 0
  fi
  resp="$(curl -s -m 5 -X POST -H 'content-type: application/json' \
          --data '{"productId":"opengothic","status":"all"}' "$url" 2>/dev/null)"
  if [[ -z "$resp" ]]; then
    info "review     no debug hub on port $HUB_PORT, no review summary"; return 0
  fi
  if ! print -r -- "$resp" | jq -e '.structuredContent.items | arrays' >/dev/null 2>&1; then
    info "review     the hub on port $HUB_PORT has no review tools (hub before 2.1), no review summary"; return 0
  fi
  build="$RC_VERSION+${RC_SHA[1,8]}"
  line="$(print -r -- "$resp" | jq -r --arg b "$build" '
    [.structuredContent.items[] | select((.latest.version // "") | endswith($b))] as $m
    | [ ($m | map(select(.status == "approved")) | length),
        ($m | map(select(.status == "new" or .status == "changed")) | length),
        ($m | map(select(.status == "rejected")) | length),
        ((.structuredContent.items | length) - ($m | length)),
        ([$m[] | select(.status != "approved") | "\(.scenarioId) (\(.status))"] | join(", ")) ] | @tsv')" \
    || { info "review     cannot read the hub's answer, no review summary"; return 0 }
  local approved open rejected other pending
  IFS=$'\t' read -r approved open rejected other pending <<< "$line"
  info "review     $RC_VERSION on hub port $HUB_PORT: $approved approved, $open open, $rejected rejected ($other other items have no capture of $build)"
  [[ -n "$pending" ]] && info "           not approved: $pending"
  if (( open + rejected == 0 && approved > 0 )); then
    return 0
  fi
  (( approved + open + rejected == 0 )) && info "review     nothing of $RC_VERSION was captured: run the release-review flow on the RC first"
  if (( IGNORE_REVIEW )); then
    info "review     not fully approved, continuing (--ignore-review)"; return 0
  fi
  if (( DRY )); then
    info "review     not fully approved: a real run asks before building (refuses without a terminal unless --ignore-review)"; return 0
  fi
  if [[ -t 0 ]]; then
    read -q "?make-release: $RC_VERSION is not fully approved. Build $VERSION anyway? [y/N] " || { print; die "stopped: review $RC_VERSION in the hub's Review tab first" }
    print
    return 0
  fi
  die "$RC_VERSION is not fully approved in the hub's Review tab; approve it, or pass --ignore-review"
}

info "version    $VERSION (bundle $SHORT_VERSION, build $BUILD_NO)$( (( IS_RC )) && print ', release candidate')"
info "commit     $SHA ($REF)"
(( IS_RC )) || info "from RC    ${RC_VERSION:-none (--no-rc)}"
info "debug interface $DEBUG_IF$( (( IS_RC )) && print ' (release candidate: for the hub review, not for players)')"
info "changes    since $SINCE"
info "output     $OUT"
info "bundle id  $BUNDLE_ID"
HINTS="$DEV/generated/hints.tsv"
if [[ ! -f "$HINTS" ]]; then
  HINTS=""
  warn "hints      no $DEV/generated/hints.tsv: the release has no dialog hints (docs/tech/hints.md)"
else
  # Same header rules as the game and gen-hints.py read_table (docs/tech/hints.md#table-format-hintstsv-schema-1).
  hints_fix="rebuild it with tools/dev/gen-hints.py build-table"
  hints_l1="$(sed -n 1p "$HINTS")"
  hints_l2="$(sed -n 2p "$HINTS")"
  [[ "$hints_l1" =~ '^# opengothic-hints v[0-9]+ gothic_dat_sha256=[0-9a-f]{64}$' ]] \
    || die "$HINTS is not a hint table (line 1 must be '# opengothic-hints v<n> gothic_dat_sha256=<64 hex>'); $hints_fix"
  [[ "$hints_l2" == $'hint_id\tsource\tworld\ttargets' ]] \
    || die "$HINTS is not a hint table (line 2 must be the column line 'hint_id<TAB>source<TAB>world<TAB>targets'); $hints_fix"
  hints_rows=$(tail -n +3 "$HINTS" | grep -cv -e '^#' -e '^$')
  (( hints_rows > 0 )) || die "$HINTS has no rows; $hints_fix (or remove it to release without hints)"
  hints_linked=$(grep -c $'^#quest\t' "$HINTS")
  (( hints_linked > 0 )) || warn "hints      no hint belongs to a quest, so the map never shows stored hints; run tools/dev/gen-hints.py link-quests --table $HINTS --gamedata $DEV/gamedata"
  hints_notes=$(grep -c $'^#note\t' "$HINTS")
  (( hints_notes > 0 )) || warn "hints      no journal topic has people or places, so \"General information\" on the map stays empty; run tools/dev/gen-hints.py link-notes --table $HINTS --gamedata $DEV/gamedata --dumps $DEV/generated/dumps (and --overrides, docs/tech/hints.md)"
  hints_sha="${hints_l1##*gothic_dat_sha256=}"
  dat_sha="$(python3 -I -B "$REPO/tools/dev/gen-hints.py" dat-sha --gamedata "$DEV/gamedata" 2>/dev/null)"
  if [[ "$dat_sha" == "$hints_sha" ]]; then
    info "hints      $HINTS ($hints_rows rows, $hints_linked hints with a quest, $hints_notes note lines, GOTHIC.DAT checksum matches $DEV/gamedata), bundled as Resources/hints.tsv"
  elif (( HINTS_ANY_DAT )); then
    info "hints      $HINTS ($hints_rows rows, $hints_linked hints with a quest, $hints_notes note lines), bundled as Resources/hints.tsv; made for GOTHIC.DAT $hints_sha, dev GOTHIC.DAT is ${dat_sha:-not found} (--hints-any-dat)"
  elif [[ -z "$dat_sha" ]]; then
    die "cannot read the dev GOTHIC.DAT under $DEV/gamedata to check $HINTS; fix the dev game data or pass --hints-any-dat"
  else
    die "$HINTS was made for GOTHIC.DAT $hints_sha, but the dev GOTHIC.DAT ($DEV/gamedata) is $dat_sha: the game would turn hints off. Regenerate the table (docs/tech/hints.md) or pass --hints-any-dat"
  fi
fi
(( IS_RC )) || info "smoke      $( (( SMOKE )) && print "start once with a scratch OG_DEV_DIR, main menu within ${SMOKE_TIMEOUT}s" || print 'skipped (--no-smoke)')"
if (( ! IS_RC )) && [[ -n "$RC_VERSION" ]] && (( ! NO_RC )); then
  review_gate
fi
(( DRY )) && { info "dry run: nothing written"; exit 0 }

# --- scratch clone -----------------------------------------------------------

mkdir -p "$ROOT/.work" || die "cannot create $ROOT/.work"
WORK="$(mktemp -d "$ROOT/.work/$VERSION.XXXXXX")" || die "mktemp failed"
SRC="$WORK/src"
BUILD="$WORK/build"
cleanup() {
  if (( KEEP )); then info "scratch dir kept: $WORK"
  else rm -rf "$WORK"; rmdir "$ROOT/.work" 2>/dev/null; fi
}
trap cleanup EXIT

info "clone $SHORT into $SRC"
git clone --quiet --shared --no-checkout "$COMMON" "$SRC" || die "git clone failed"
git -C "$SRC" -c advice.detachedHead=false checkout --quiet "$SHA" || die "checkout of $SHA failed"

# Submodules: prefer the module repos of the local checkout (fast, offline),
# fall back to their remotes if a pinned commit is missing there.
mirrors=(-c protocol.file.allow=always)
for cfg in "$COMMON"/modules/**/config(N.); do
  d="${cfg:h}"
  [[ -d "$d/objects" ]] || continue
  url="$(git config -f "$cfg" remote.origin.url 2>/dev/null)" || continue
  [[ -n "$url" && "$url" != /* ]] && mirrors+=(-c "url.$d.insteadOf=$url")
done
info "submodules ($(( (${#mirrors} - 2) / 2 )) local mirrors)"
if ! git -C "$SRC" "${mirrors[@]}" submodule --quiet update --init --recursive; then
  info "local mirrors incomplete, fetching submodules from their remotes"
  git -C "$SRC" submodule --quiet update --init --recursive || die "submodule update failed"
fi

check_clean() {
  local st
  st="$(git -C "$SRC" status --porcelain --ignore-submodules=none)" || die "git status failed"
  [[ -z "$st" ]] || die "checkout is not clean ($1):\n$st"
  git -C "$SRC" submodule status --recursive | grep -q '^[-+U]' && die "submodules not at their pinned commits ($1)"
  return 0
}
check_clean "before build"

# --- build -------------------------------------------------------------------

info "configure (Release, debug interface $DEBUG_IF)"
cmake -S "$SRC" -B "$BUILD" -G Ninja \
      -DCMAKE_BUILD_TYPE=Release \
      -DOPENGOTHIC_DEBUG_INTERFACE=$DEBUG_IF \
      -DOPENGOTHIC_DEBUG_INTERFACE_TESTS=OFF \
      "-DCMAKE_CXX_FLAGS=-DOPENGOTHIC_FORK_VERSION=\\\"$VERSION+$SHORT\\\"" \
      > "$WORK/configure.log" 2>&1 || { KEEP=1; die "configure failed, see $WORK/configure.log" }
grep -q "^OPENGOTHIC_DEBUG_INTERFACE:BOOL=$DEBUG_IF\$" "$BUILD/CMakeCache.txt" || { KEEP=1; die "CMakeCache.txt does not have OPENGOTHIC_DEBUG_INTERFACE=$DEBUG_IF" }
if (( ! IS_RC )) && grep -q '^OPENGOTHIC_DEBUG_INTERFACE:BOOL=ON$' "$BUILD/CMakeCache.txt"; then
  KEEP=1; die "a final release must not contain the debug interface. Refusing."
fi
# CMakeLists.txt warns about the debug interface in a Release build; for RCs that is intended (D-017).
(( IS_RC )) && grep -q 'OPENGOTHIC_DEBUG_INTERFACE is ON for build type' "$WORK/configure.log" \
  && info "expected CMake warning: debug interface ON in a Release build (release candidate)"

info "build $EXE (log: $WORK/build.log)"
if ! cmake --build "$BUILD" --target "$EXE" > "$WORK/build.log" 2>&1; then
  KEEP=1
  tail -n 30 "$WORK/build.log" >&2
  die "build failed, see $WORK/build.log"
fi
check_clean "after build"

BIN="$BUILD/opengothic/$EXE"
[[ -x "$BIN" ]] || die "build produced no $BIN"

# --- verify the binary -------------------------------------------------------

di="$(nm -C "$BIN" 2>/dev/null | grep -ci debuginterface)"
if (( IS_RC )); then
  (( di > 0 )) || { KEEP=1; die "release candidate has no debug-interface symbols; the hub review needs them" }
  di_text="debug interface present ($di symbols)"
else
  (( di == 0 )) || { KEEP=1; die "binary contains $di debug-interface symbols:\n$(nm -C "$BIN" | grep -i debuginterface | head -5)" }
  di_text="no debug-interface symbols"
fi
archs="$(lipo -archs "$BIN")" || die "lipo failed"
foreign="$(otool -L "$BIN" | tail -n +2 | awk '{print $1}' | grep -v -e '^/System/' -e '^/usr/lib/')"
[[ -z "$foreign" ]] || die "binary links libraries outside the system, the bundle would need them:\n$foreign"
info "binary ok: $archs, system libraries only, $di_text"

# --- bundle ------------------------------------------------------------------

C="$APP/Contents"
mkdir -p "$C/MacOS" "$C/Resources" || die "cannot create $C"
cp "$BIN" "$C/MacOS/$EXE" && chmod 755 "$C/MacOS/$EXE" || die "cannot copy the binary"

tmp="$WORK/icon"
mkdir -p "$tmp"
if sips -s format png "$SRC/icon.ico" --out "$tmp/icon.png" >/dev/null 2>&1 \
   && sips -s format icns "$tmp/icon.png" --out "$C/Resources/$ICON_NAME.icns" >/dev/null 2>&1; then
  ICON_KEY="$ICON_NAME"
else
  die "cannot convert icon.ico to icns"
fi

cat > "$C/Info.plist" <<EOF || die "cannot write Info.plist"
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
	<key>CFBundleDevelopmentRegion</key>
	<string>en</string>
	<key>CFBundleDisplayName</key>
	<string>$BUNDLE_NAME</string>
	<key>CFBundleExecutable</key>
	<string>$EXE</string>
	<key>CFBundleGetInfoString</key>
	<string>OpenGothic fork $VERSION ($SHORT)$( (( IS_RC )) && print ' - release candidate with debug interface, not for players')</string>
	<key>CFBundleIconFile</key>
	<string>$ICON_KEY</string>
	<key>CFBundleIdentifier</key>
	<string>$BUNDLE_ID</string>
	<key>CFBundleInfoDictionaryVersion</key>
	<string>6.0</string>
	<key>CFBundleName</key>
	<string>$BUNDLE_NAME</string>
	<key>CFBundlePackageType</key>
	<string>APPL</string>
	<key>CFBundleShortVersionString</key>
	<string>$SHORT_VERSION</string>
	<key>CFBundleVersion</key>
	<string>$BUILD_NO</string>
	<key>LSApplicationCategoryType</key>
	<string>public.app-category.games</string>
	<key>LSMinimumSystemVersion</key>
	<string>12.0</string>
	<key>NSHighResolutionCapable</key>
	<true/>
	<key>NSPrincipalClass</key>
	<string>NSApplication</string>
	<key>OpenGothicForkCommit</key>
	<string>$SHA</string>
	<key>OpenGothicForkVersion</key>
	<string>$VERSION</string>
</dict>
</plist>
EOF
plutil -lint -s "$C/Info.plist" || die "invalid Info.plist"
print -n "APPL????" > "$C/PkgInfo"
if [[ -n "$HINTS" ]]; then
  cp "$HINTS" "$C/Resources/hints.tsv" && chmod 644 "$C/Resources/hints.tsv" || die "cannot copy $HINTS"
fi

codesign -s - -f -i "$BUNDLE_ID" "$APP" >/dev/null 2>&1 || die "codesign failed"
codesign --verify --deep --strict "$APP" || die "signature check failed"
info "bundle ok: $APP"

# --- finals: smoke start (D-017) ---------------------------------------------

# The reviewed RC binary is not the shipped binary, so the final is started once
# through the dev launcher with a scratch OG_DEV_DIR (game data symlinked, own run
# dir, no saves) until the main menu's music starts, which needs the menu scripts.
smoke() {
  local dir="$WORK/smoke" log="$WORK/smoke/stdout.log" pid t=0 ok=0
  [[ -d "$DEV/gamedata" ]] || die "smoke: no game data in $DEV/gamedata (use --no-smoke)"
  mkdir -p "$dir/run" && ln -s "$DEV/gamedata" "$dir/gamedata" || die "smoke: cannot create $dir"
  info "smoke: starting $EXE (window; stopped by pid within ${SMOKE_TIMEOUT}s)"
  OG_DEV_DIR="$dir" OG_BIN="$C/MacOS/$EXE" "$REPO/tools/dev/run-dev.sh" -window > "$log" 2>&1 &
  pid=$!
  while (( t < SMOKE_TIMEOUT * 2 )); do
    if grep -q 'DmPerformance: Playing segment' "$log" 2>/dev/null; then ok=1; break; fi
    kill -0 $pid 2>/dev/null || break
    sleep 0.5; (( t++ ))
  done
  if kill -0 $pid 2>/dev/null; then
    kill $pid 2>/dev/null
    for i in {1..10}; do kill -0 $pid 2>/dev/null || break; sleep 0.5; done
    kill -0 $pid 2>/dev/null && kill -9 $pid 2>/dev/null
  fi
  wait $pid 2>/dev/null
  local first="$(head -n 1 "$log")"
  if (( ! ok )); then
    KEEP=1; rm -rf "$OUT"
    die "smoke: no main menu within ${SMOKE_TIMEOUT}s (or the game exited); see $log. $OUT was removed."
  fi
  if [[ "$first" != "OpenGothic fork $VERSION+$SHORT" ]]; then
    KEEP=1; rm -rf "$OUT"
    die "smoke: the game reports \"$first\", expected \"OpenGothic fork $VERSION+$SHORT\"; $OUT was removed."
  fi
  grep -q '^debug-interface' "$log" && { KEEP=1; rm -rf "$OUT"; die "smoke: the final logs debug-interface lines; $OUT was removed." }
  info "smoke ok: \"$first\", main menu after $(( t / 2 ))s"
}
(( ! IS_RC && SMOKE )) && smoke

# --- zip and checksum --------------------------------------------------------

ditto -c -k --keepParent "$APP" "$ZIP" || die "zip failed"
( cd "$OUT" && shasum -a 256 "$ZIP_NAME" > "$ZIP_NAME.sha256" ) || die "shasum failed"
SUM="$(awk '{print $1}' "$ZIP.sha256")"

# The zip must hold the same, validly signed bundle.
mkdir -p "$WORK/unzip"
ditto -x -k "$ZIP" "$WORK/unzip" || die "cannot unzip $ZIP"
codesign --verify --deep --strict "$WORK/unzip/$BUNDLE_NAME.app" || die "signature check of the zipped bundle failed"
diff -rq "$APP" "$WORK/unzip/$BUNDLE_NAME.app" >/dev/null || die "zipped bundle differs from $APP"
info "zip ok: $ZIP_NAME ($SUM)"

# --- release notes -----------------------------------------------------------

changes="$(git -C "$REPO" log --no-merges --format='- %s (%h)' "$SINCE..$SHA")"
[[ -n "$changes" ]] || changes="- no changes"
since_label="$SINCE"
[[ "$SINCE" == "$FORK_BASE" ]] && since_label="the fork base (upstream $FORK_BASE, after v0.99)"
docs="https://github.com/$REPO_SLUG/blob/$SHA/docs"
notes="$(<"$TEMPLATE")"
if (( IS_RC )); then
  rc_note="> **Release candidate with debug interface - not for players.** It is built for the review in the Warfish debug hub; the final $SHORT_VERSION is built from the same commit without the debug interface. Never install it with install-release.sh and never open it by double click.

"
  debug_note="**Debug interface** - a connection for development tools and agents. This release candidate contains it for the review in the debug hub; the final release does not."
else
  rc_note=""
  debug_note="**Debug interface** - a connection for development tools and agents. It exists only in dev builds and release candidates and is not part of this release."
fi
notes="${notes//\{\{RC_NOTE\}\}$'\n\n'/$rc_note}"
notes="${notes//\{\{DEBUG_INTERFACE\}\}/$debug_note}"
notes="${notes//\{\{VERSION\}\}/$VERSION}"
notes="${notes//\{\{TAG\}\}/fork-v$SHORT_VERSION}"
notes="${notes//\{\{COMMIT\}\}/$SHA}"
notes="${notes//\{\{SHORT\}\}/$SHORT}"
notes="${notes//\{\{DATE\}\}/$(date +%Y-%m-%d)}"
notes="${notes//\{\{ZIP\}\}/$ZIP_NAME}"
notes="${notes//\{\{SHA256\}\}/$SUM}"
notes="${notes//\{\{DOCS\}\}/$docs}"
notes="${notes//\{\{SINCE\}\}/$since_label}"
notes="${notes//\{\{CHANGES\}\}/$changes}"
print -r -- "$notes" > "$OUT/RELEASE_NOTES.md" || die "cannot write RELEASE_NOTES.md"

info "done: $OUT"
info "  $ZIP_NAME"
info "  $ZIP_NAME.sha256  $SUM"
info "  RELEASE_NOTES.md"
info "  app.noindex/$BUNDLE_NAME.app   (do not double-click)"
info "test it only through the dev launcher:"
if (( IS_RC )); then
  info "  OG_BIN=\"$C/MacOS/$EXE\" tools/dev/run-dev.sh -window -headless-tick"
  info "then run the release-review flow and approve it in the hub's Review tab (docs/tech/release-checklist.md)."
  info "release candidates are never tagged or published."
else
  info "  OG_BIN=\"$C/MacOS/$EXE\" tools/dev/run-dev.sh -window"
fi
exit 0
