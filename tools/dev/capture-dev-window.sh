#!/bin/zsh
# Captures the window of a running OpenGothic dev build to a PNG, even when the
# window is covered by other windows. Needs no computer-use grant, only the
# Screen Recording permission of the calling app (terminal, Claude).
# The mouse cursor is not part of window captures.
#
# Usage: tools/dev/capture-dev-window.sh [-p <pid>] [-w <max px>] <out.png>
#   -p <pid>     game process (default: the only running dev build: OpenGothic
#                Dev.app or a Gothic2Notr under a build/ dir; the stable app is never matched)
#   -w <max px>  also scale the image down so its longer side is at most this
#                (e.g. 1600 for PR screenshots; default: full Retina resolution)
#
# Prints the window id and the output path.
# See docs/tech/dev-environment.md.

set -u

die() { print -u2 -- "capture-dev-window: $*"; exit 1 }

PID=""
MAX=""
while (( $# > 0 )); do
  case "$1" in
    -p) (( $# >= 2 )) || die "-p needs a pid"; PID="$2"; shift 2 ;;
    -w) (( $# >= 2 )) || die "-w needs a size"; MAX="$2"; shift 2 ;;
    -h|--help) sed -n '2,15p' "${0:A}"; exit 0 ;;
    -*) die "unknown argument: $1 (see --help)" ;;
    *) break ;;
  esac
done
(( $# == 1 )) || die "need exactly one output file (see --help)"
OUT="${1:A}"
[[ -d "${OUT:h}" ]] || die "output dir does not exist: ${OUT:h}"

if [[ -z "$PID" ]]; then
  pids=(${(f)"$(pgrep -f 'OpenGothic Dev\.app/Contents/MacOS/Gothic2Notr|/build[^ ]*/opengothic/Gothic2Notr')"})
  (( ${#pids} == 1 )) || die "found ${#pids} running dev builds (${pids[*]}); pass -p <pid>"
  PID="${pids[1]}"
fi
[[ "$PID" == <-> ]] || die "not a pid: $PID"
ps -o command= -p "$PID" | grep -q "^/Applications/OpenGothic.app/" && die "pid $PID is the stable app. Refusing."

# Largest normal-layer window of the process (CoreGraphics via JavaScript for Automation).
WID=$(osascript -l JavaScript - "$PID" <<'EOF'
ObjC.import('CoreGraphics');
function run(argv) {
  const pid = parseInt(argv[0]);
  const list = ObjC.castRefToObject($.CGWindowListCopyWindowInfo($.kCGWindowListOptionAll, 0));
  let best = 0, area = 0;
  for (let i = 0; i < list.count; i++) {
    const w = list.objectAtIndex(i);
    if (w.objectForKey('kCGWindowOwnerPID').intValue !== pid) continue;
    if (w.objectForKey('kCGWindowLayer').intValue !== 0) continue;
    const b = w.objectForKey('kCGWindowBounds');
    const a = b.objectForKey('Width').intValue * b.objectForKey('Height').intValue;
    if (a > area) { area = a; best = w.objectForKey('kCGWindowNumber').intValue; }
  }
  return String(best);
}
EOF
)
[[ "$WID" == <-> && "$WID" != 0 ]] || die "no window found for pid $PID"

screencapture -x -o -l "$WID" "$OUT" || die "screencapture failed (Screen Recording permission?)"
if [[ -n "$MAX" ]]; then
  sips -Z "$MAX" "$OUT" >/dev/null || die "sips could not scale $OUT"
fi
print -- "window $WID -> $OUT"
