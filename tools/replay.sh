#!/bin/bash
# Plays a replay back on the desktop, headless, in the simulated headset
# (port/replay.h; docs/TESTING.md, Replays).
#
#   tools/replay.sh <replay folder> [KEY=VALUE ...]
#
# The folder is one recorded on the headset (tools/headset.sh pull-replay)
# or with PETARI_RECORD.  The game starts from the saves and settings the
# recording began with and is fed its tape; the simulated headset takes the
# recorded head and controller poses.  KEY=VALUE as for tools/scenario.sh
# (NAME, SECONDS, PETARI_*...).  The defaults depend on the marks (both
# thumbsticks pressed in while recording):
#   marks:    unbound (as fast as the game goes, nothing drawn) to 5 s
#             before the first (milestone lead1), then to 3 s after it
#             (mark1) in lockstep (game time, as in the headset), a capture
#             every 6 frames (0.1 s)
#   no marks: unbound to 10 s before the end (tail), then a capture a second
# MARK=<n>: that mark instead of the first (fast to its lead, lockstep and
# captures from there to 3 s after it).  PETARI_REPLAY_LEAD alone only
# moves the leads, not where the captures start: aimed at a later mark
# without MARK, a replay captures in lockstep all the way from mark 1.
# Milestones: lead1.. and mark1.. (marks), tail, drift (Mario left the
# tape), end (the tape ran out).  Output in out/scn/<NAME>/ (NAME: replay-<folder>).
set -u
cd "$(dirname "$0")/.."
[ $# -ge 1 ] || { sed -n '2,21p' "$0" | sed 's/^# \{0,1\}//'; exit 1; }
DIR=${1%/}
shift
[ -f "$DIR/tape.bin" ] || { echo "no tape at $DIR/tape.bin" >&2; exit 1; }
NAME=replay-$(basename "$DIR")
MARK=1
for a in "$@"; do case $a in NAME=*) NAME=${a#NAME=} ;; MARK=*) MARK=${a#MARK=} ;; esac; done

# The settings file: a copy, so nothing the run does writes to the replay.
mkdir -p out/replay-ini
INI=out/replay-ini/$NAME.ini
rm -f "$INI"
[ -f "$DIR/petari_vr.ini" ] && cp "$DIR/petari_vr.ini" "$INI"
# The camera tweaks' overlay the session had (none: none, not one lying
# about in out/replay-ini).
TWEAKS=out/replay-ini/$NAME.vr_camera.txt
rm -f "$TWEAKS"
[ -f "$DIR/vr_camera.txt" ] && cp "$DIR/vr_camera.txt" "$TWEAKS"

MARKS=$(python3 tools/tape.py "$DIR" marks | wc -l)
ARGS=(NAME="$NAME" SEED="$DIR/nand" PETARI_BOOT=0 PETARI_REPLAY="$DIR" PETARI_REPLAY_PIN=1 PETARI_VRCAMERA="$TWEAKS" PETARI_VRINI="$INI" PETARI_XRSIM=1 PETARI_XRSIM_LAYERS=1 EXPECT=end
      SECONDS=$(( $(python3 tools/tape.py "$DIR" | sed -n 's/^\([0-9]*\) frames.*/\1/p') / 60 * 3 + 120 )))
if [ "$MARKS" -gt 0 ]; then
  ARGS+=(PETARI_FAST_UNTIL=lead$MARK PETARI_SHOT_FROM=lead$MARK PETARI_SHOT_MS=600000 PETARI_LOCKSTEP_FROM=lead$MARK PETARI_LOCKSTEP_SHOT=6
         PETARI_EXIT_AT=mark$MARK+3 EXPECT=mark$MARK)
else
  ARGS+=(PETARI_FAST_UNTIL=tail PETARI_SHOT_FROM=tail PETARI_SHOT_MS=1000 PETARI_EXIT_AT=end+1)
fi
[ -d "$DIR/nand" ] || ARGS+=(SEED=none)
python3 tools/tape.py "$DIR"
exec tools/scenario.sh tools/scenarios/replay.env "${ARGS[@]}" "$@"
