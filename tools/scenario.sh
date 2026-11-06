#!/bin/bash
# Runs a test scenario on the desktop, headless (docs/TESTING.md).
#
#   tools/scenario.sh <scenario> [KEY=VALUE ...]
#
# <scenario> is a file of KEY=VALUE lines ('#' comments), or the name of
# one in tools/scenarios/ (without .env).  KEY=VALUE arguments override the
# file.  PETARI_* keys go to the game as environment variables; these are
# the runner's own:
#   NAME      output folder name (default: the scenario's)        out/scn/<NAME>/
#   SECONDS   longest run, wall seconds (default 120); PETARI_EXIT_AT ends it sooner
#   SEED      save folder copied in as the run's saves (default out/seed-astro/testnand;
#             "none" starts without saves)
#   DATA      game files (default out/cooked-eu)
#   EXPECT    milestones that must be reached, comma-separated (default: play)
#
# Defaults: PETARI_BOOT=1 (through the title and file 1 into the game) and
# silent audio.  Writes out/scn/<NAME>/: run.txt (the log), shots/,
# sheet.png (the flat captures) and sheet_xr.png (the simulated headset's
# left eye, with PETARI_XRSIM=1), summary.txt.  Exit status: 0 passed, 1
# crashed or failed to start, 2 a milestone in EXPECT was not reached.
set -u
cd "$(dirname "$0")/.."
ROOT=$(pwd)

if [ $# -lt 1 ]; then
  sed -n '2,24p' "$0" | sed 's/^# \{0,1\}//'
  exit 1
fi
SCN=$1
shift
if [ ! -f "$SCN" ] && [ -f "tools/scenarios/$SCN.env" ]; then SCN=tools/scenarios/$SCN.env; fi
[ -f "$SCN" ] || { echo "no scenario $SCN" >&2; exit 1; }

declare -A KV
ORDER=()
put() {
  local k=${1%%=*} v=${1#*=}
  [ -z "${KV[$k]+x}" ] && ORDER+=("$k")
  KV[$k]=$v
}
put PETARI_BOOT=1
put SDL_AUDIODRIVER=dummy
while IFS= read -r line || [ -n "$line" ]; do
  line=${line%$'\r'}
  [[ "$line" =~ ^[[:space:]]*(#|$) ]] && continue
  put "$line"
done < "$SCN"
for a in "$@"; do put "$a"; done

NAME=${KV[NAME]:-$(basename "$SCN" .env)}
SECS=${KV[SECONDS]:-120}

# Not on a nearly full disk: a run's captures can be gigabytes (the game
# stops capturing below PETARI_MIN_FREE_GB too, headless.c).
MINFREE=${KV[PETARI_MIN_FREE_GB]:-20}
FREEGB=$(df -P -BG out 2> /dev/null | awk 'NR == 2 { sub("G", "", $4); print $4 }')
if [ -n "$FREEGB" ] && [ "$FREEGB" -lt "${MINFREE%.*}" ]; then
  echo "only ${FREEGB} GB free on the disk under out/ (PETARI_MIN_FREE_GB ${MINFREE}): not starting $NAME" >&2
  exit 1
fi
SEED=${KV[SEED]:-out/seed-astro/testnand}
DATA=${KV[DATA]:-out/cooked-eu}
EXPECT=${KV[EXPECT]:-play}
OUT=out/scn/$NAME

rm -rf "$OUT"
mkdir -p "$OUT/nand" "$OUT/shots"
if [ "$SEED" != none ]; then
  [ -d "$SEED" ] || { echo "no seed saves at $SEED (see docs/TESTING.md, Seeds)" >&2; exit 1; }
  cp -r "$SEED"/. "$OUT/nand/"
fi
[ -x build-linux/petari_headless ] || { echo "build-linux/petari_headless missing: ninja -C build-linux" >&2; exit 1; }

ENVS=()
for k in "${ORDER[@]}"; do
  case $k in NAME|SECONDS|SEED|DATA|EXPECT) continue ;; esac
  ENVS+=("$k=${KV[$k]}")
done
{
  echo "scenario $SCN as $NAME, up to $SECS s"
  for e in "${ENVS[@]}"; do echo "  $e"; done
} > "$OUT/summary.txt"

RUN=(env "${ENVS[@]}" timeout $((SECS + 30)) build-linux/petari_headless "$DATA" "$OUT/nand" "$SECS")
if [ -f /run/.containerenv ] || [ -n "${CONTAINER_ID:-}" ] || ! command -v distrobox > /dev/null; then
  "${RUN[@]}" > "$OUT/run.txt" 2>&1
else
  distrobox enter melee-xr -- bash -c 'cd "$1" && shift && "$@"' _ "$ROOT" "${RUN[@]}" > "$OUT/run.txt" 2>&1
fi
STATUS=$?

python3 - "$OUT" << 'PY'
import os, sys
d = sys.argv[1]
try:
    from PIL import Image
except ImportError:
    print('no Pillow: no contact sheets'); sys.exit(0)
shots = os.path.join(d, 'shots')
def sheet(files, out, crop_left):
    if not files: return
    ims = []
    for f in files:
        im = Image.open(os.path.join(shots, f)).convert('RGB')
        if crop_left: im = im.crop((0, 0, im.width // 2, im.height))
        ims.append(im.resize((400, int(400 * im.height / im.width))))
    W = 4; h = max(i.height for i in ims); H = (len(ims) + W - 1) // W
    s = Image.new('RGB', (400 * W, h * H))
    for k, im in enumerate(ims): s.paste(im, ((k % W) * 400, (k // W) * h))
    s.save(os.path.join(d, out))
fs = sorted(os.listdir(shots))
sheet([f for f in fs if f.startswith('frame_') and f.endswith('.png') and '_xr' not in f], 'sheet.png', False)
sheet([f for f in fs if f.endswith('_xr.png')], 'sheet_xr.png', True)
PY

LOG=$OUT/run.txt
RESULT=0
{
  echo "exit status $STATUS"
  grep -E "test: (milestone|summary)|PETARI_EXIT_AT|PETARI_BOOT" "$LOG" | sed 's/^/  /'
  if grep -q "=== crash ===" "$LOG" || [ $STATUS -ne 0 ]; then
    echo "CRASH or failure: see $LOG"
    sed -n '/=== crash ===/,+25p' "$LOG" | sed 's/^/  /'
    RESULT=1
  fi
  for m in ${EXPECT//,/ }; do
    if ! grep -q "test: milestone $m at" "$LOG"; then
      echo "MISSING milestone $m"
      [ $RESULT -eq 0 ] && RESULT=2
    fi
  done
  echo "shots: $(ls "$OUT/shots" | grep -c png) in $OUT/shots"
  [ $RESULT -eq 0 ] && echo PASSED
} >> "$OUT/summary.txt"
cat "$OUT/summary.txt"
exit $RESULT
