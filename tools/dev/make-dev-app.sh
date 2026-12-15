#!/bin/zsh
# Wraps a development build of OpenGothic into a macOS app bundle, so that
# macOS (and agent tools such as computer use) see it as its own app,
# "OpenGothic Dev", next to and clearly apart from the stable install.
#
#   <app>/Contents/Info.plist              bundle id io.github.adam-dev-personal.opengothic.dev
#   <app>/Contents/MacOS/opengothic-dev    launcher (CFBundleExecutable)
#   <app>/Contents/MacOS/Gothic2Notr       copy of the given binary
#   <app>/Contents/Resources/run-dev.sh    copy of tools/dev/run-dev.sh
#   <app>/Contents/Resources/dev-env       baked OG_DEV_DIR / OG_STABLE_DIR
#   <app>/Contents/Resources/opengothic-dev.icns  (icon.ico in grayscale, if sips can convert it)
#
# The launcher runs the bundled run-dev.sh with OG_BIN set to the bundled
# binary, so a start through `open` or Finder keeps the dev guarantees: -g is
# always <dev>/gamedata and the working dir (saves, Gothic.ini, log.txt) is
# always <dev>/run. The bundle is signed ad hoc (codesign -s -).
#
# Re-running the script updates an existing dev bundle in place (same path,
# same bundle id), so granted permissions keep pointing at it.
#
# Usage: tools/dev/make-dev-app.sh [-b <binary>] [-o <app>] [-i <icon>] [-n]
#   -b <binary>   Gothic2Notr to bundle  (default: build/opengothic/Gothic2Notr of this checkout)
#   -o <app>      bundle to create/update (default: $OG_DEV_DIR/OpenGothic Dev.app)
#   -i <icon>     icon file for the bundle (.icns as is; .png or .ico in grayscale; default: icon.ico of this checkout)
#   -n            dry run: run all checks, print the plan, write nothing
#
# Environment:
#   OG_DEV_DIR     dev environment root     (default: ~/Dev/OpenGothic-dev)
#   OG_STABLE_DIR  stable data dir to guard (default: ~/Library/Application Support/OpenGothic)
#
# Warns when the binary's build dir was not configured with
# -DOPENGOTHIC_DEBUG_INTERFACE=ON (agents drive dev builds via the debug hub).
#
# Refuses to write into the stable app bundle (/Applications/OpenGothic.app),
# the stable data dir, a bundle named OpenGothic.app, or an existing bundle
# with a different bundle id.
#
# See docs/tech/dev-environment.md.

set -u

die()  { print -u2 -- "make-dev-app: $*"; exit 1 }
info() { print -- "make-dev-app: $*" }

BUNDLE_ID="io.github.adam-dev-personal.opengothic.dev"
BUNDLE_NAME="OpenGothic Dev"
LAUNCHER="opengothic-dev"
EXE="Gothic2Notr"

REPO="${0:A:h:h:h}"
DEV="${OG_DEV_DIR:-$HOME/Dev/OpenGothic-dev}"
STABLE="${OG_STABLE_DIR:-$HOME/Library/Application Support/OpenGothic}"
BIN="$REPO/build/opengothic/$EXE"
APP=""
ICON="$REPO/icon.ico"
DRY=0

while (( $# > 0 )); do
  case "$1" in
    -b) (( $# >= 2 )) || die "-b needs a path"; BIN="$2"; shift 2 ;;
    -o) (( $# >= 2 )) || die "-o needs a path"; APP="$2"; shift 2 ;;
    -i) (( $# >= 2 )) || die "-i needs a path"; ICON="$2"; shift 2 ;;
    -n|--dry-run) DRY=1; shift ;;
    -h|--help) sed -n '2,39p' "${0:A}"; exit 0 ;;
    *) die "unknown argument: $1 (see --help)" ;;
  esac
done

DEV="${DEV:A}"
STABLE="${STABLE:A}"
[[ -n "$APP" ]] || APP="$DEV/$BUNDLE_NAME.app"
APP="${APP:A}"
BIN="${BIN:A}"

# APFS is case-insensitive by default, so compare lower-cased paths.
app_l="${(L)APP}"
dev_l="${(L)DEV}"
stable_l="${(L)STABLE}"
stable_app_l="/applications/opengothic.app"

inside() { [[ "$1" == "$2" || "$1" == "$2"/* ]] }

inside "$app_l" "$stable_app_l" && die "output ($APP) is the stable app bundle or inside it. Refusing."
inside "$app_l" "$stable_l"     && die "output ($APP) is inside the stable data dir ($STABLE). Refusing."
inside "$dev_l" "$stable_l"     && die "OG_DEV_DIR ($DEV) is inside the stable data dir ($STABLE). Refusing."
inside "$dev_l" "$stable_app_l" && die "OG_DEV_DIR ($DEV) is inside the stable app bundle. Refusing."
[[ "$app_l" == *.app ]]                  || die "output must end in .app: $APP"
[[ "${app_l:t}" != "opengothic.app" ]]   || die "output must not be named OpenGothic.app (the stable app's name): $APP"
[[ -d "${APP:h}" ]]                      || die "parent dir of the output does not exist: ${APP:h}"

[[ -f "$BIN" && -x "$BIN" ]] || die "binary not found or not executable: $BIN (build it, or pass -b)"
file -b "$BIN" | grep -q "Mach-O" || die "not a Mach-O executable: $BIN"
inside "${(L)BIN}" "$stable_app_l" && die "binary ($BIN) is the stable app's binary. Bundle a dev build instead."
[[ -f "$REPO/tools/dev/run-dev.sh" ]] || die "missing $REPO/tools/dev/run-dev.sh"

# Dev builds are configured with the debug-hub connection (docs/tech/building.md).
cache="${BIN:h:h}/CMakeCache.txt"
if [[ -f "$cache" ]]; then
  grep -q '^OPENGOTHIC_DEBUG_INTERFACE:BOOL=ON$' "$cache" \
    || info "warning: $cache does not have OPENGOTHIC_DEBUG_INTERFACE=ON; agents cannot drive this build via the debug hub (reconfigure with -DOPENGOTHIC_DEBUG_INTERFACE=ON)"
else
  info "warning: no CMakeCache.txt next to the binary; cannot check OPENGOTHIC_DEBUG_INTERFACE"
fi

if [[ -e "$APP" ]]; then
  [[ -d "$APP" ]] || die "output exists and is not a directory: $APP"
  existing_id=$(plutil -extract CFBundleIdentifier raw -o - "$APP/Contents/Info.plist" 2>/dev/null)
  [[ "$existing_id" == "$BUNDLE_ID" ]] \
    || die "output exists but is not a dev bundle (bundle id '${existing_id:-none}'). Refusing to overwrite: $APP"
  MODE="update"
else
  MODE="create"
fi

# Version info from the checkout the script lives in.
rev=$(git -C "$REPO" describe --always --dirty 2>/dev/null || print unknown)
count=$(git -C "$REPO" rev-list --count HEAD 2>/dev/null || print 0)
VERSION="0.0.$count"

info "$MODE $APP"
info "  bundle id  $BUNDLE_ID ($BUNDLE_NAME $VERSION, $rev)"
info "  binary     $BIN"
info "  dev dir    $DEV (gamedata/ via -g, run/ as working dir)"
(( DRY )) && { info "dry run: nothing written"; exit 0 }

C="$APP/Contents"
mkdir -p "$C/MacOS" "$C/Resources" || die "cannot create $C"

# Replace files instead of writing into them, so a running dev build keeps its
# (old) mapped binary.
cp -f "$BIN" "$C/MacOS/$EXE.new" && mv -f "$C/MacOS/$EXE.new" "$C/MacOS/$EXE" || die "cannot copy binary"
cp -f "$REPO/tools/dev/run-dev.sh" "$C/Resources/run-dev.sh" || die "cannot copy run-dev.sh"

print -r -- "# Written by tools/dev/make-dev-app.sh; read by Contents/MacOS/$LAUNCHER.
: \${OG_DEV_DIR:=${(q)DEV}}
: \${OG_STABLE_DIR:=${(q)STABLE}}" > "$C/Resources/dev-env" || die "cannot write dev-env"

cat > "$C/MacOS/$LAUNCHER" <<'EOF' || die "cannot write launcher"
#!/bin/zsh
# OpenGothic Dev launcher (generated by tools/dev/make-dev-app.sh).
# Starts the bundled Gothic2Notr through the bundled run-dev.sh, so -g is
# always $OG_DEV_DIR/gamedata and the working dir is always $OG_DEV_DIR/run.
# exec keeps the process id, so the game process is this app's process.
set -u
here="${0:A:h}"
source "$here/../Resources/dev-env" || exit 1
export OG_DEV_DIR OG_STABLE_DIR
export OG_BIN="$here/Gothic2Notr"
args=()
for a in "$@"; do
  [[ "$a" == -psn_* ]] || args+=("$a")   # process serial number from older Finder launches
done
exec /bin/zsh "$here/../Resources/run-dev.sh" "${args[@]}"
EOF
chmod 755 "$C/MacOS/$LAUNCHER" "$C/MacOS/$EXE" "$C/Resources/run-dev.sh"

ICON_KEY=""
if [[ -n "$ICON" && -f "$ICON" ]]; then
  if [[ "${(L)ICON}" == *.icns ]]; then
    cp -f "$ICON" "$C/Resources/$LAUNCHER.icns" && ICON_KEY="$LAUNCHER"
  else
    # Grayscale, so the dev app's Dock tile is easy to tell from the stable app's.
    tmp=$(mktemp -d) || die "mktemp failed"
    gray="/System/Library/ColorSync/Profiles/Generic Gray Gamma 2.2 Profile.icc"
    if sips -s format png "$ICON" --out "$tmp/icon.png" >/dev/null 2>&1 \
       && { [[ ! -f "$gray" ]] || sips --matchTo "$gray" "$tmp/icon.png" >/dev/null 2>&1 } \
       && sips -s format icns "$tmp/icon.png" --out "$C/Resources/$LAUNCHER.icns" >/dev/null 2>&1; then
      ICON_KEY="$LAUNCHER"
    else
      info "could not convert icon $ICON; bundle has no icon"
    fi
    rm -rf "$tmp"
  fi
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
	<string>$LAUNCHER</string>
	<key>CFBundleGetInfoString</key>
	<string>OpenGothic dev build $rev</string>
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
	<string>$VERSION</string>
	<key>CFBundleVersion</key>
	<string>$VERSION</string>
	<key>LSApplicationCategoryType</key>
	<string>public.app-category.games</string>
	<key>LSMinimumSystemVersion</key>
	<string>12.0</string>
	<key>NSHighResolutionCapable</key>
	<true/>
	<key>NSPrincipalClass</key>
	<string>NSApplication</string>
</dict>
</plist>
EOF
plutil -lint -s "$C/Info.plist" || die "invalid Info.plist"
print -n "APPL????" > "$C/PkgInfo"

# Ad-hoc signature: nested binary first, then the bundle (seals Resources and
# the launcher). Same identifier on every run.
codesign -s - -f -i "$BUNDLE_ID.game" "$C/MacOS/$EXE" >/dev/null 2>&1 || die "codesign of $EXE failed"
codesign -s - -f -i "$BUNDLE_ID" "$APP" >/dev/null 2>&1 || die "codesign of the bundle failed"
codesign --verify --strict "$APP" || die "signature check failed"

# Tell LaunchServices about the (updated) bundle.
/System/Library/Frameworks/CoreServices.framework/Frameworks/LaunchServices.framework/Support/lsregister -f "$APP" 2>/dev/null

info "done. Start it with:  open -n \"$APP\" --args -window"
