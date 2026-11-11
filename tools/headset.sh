#!/bin/bash
# Test runs in the Quest headset with a developer libgame.so (docs/TESTING.md).
#
#   tools/headset.sh deploy                 strip + install build-android/libgame.so into the app (closes it)
#   tools/headset.sh undeploy               remove it (the installed APK's own library is used again)
#   tools/headset.sh seed [<saves dir>]     copy saves (default out/seed-astro/testnand) to the test save folder
#   tools/headset.sh run <scenario> [K=V..] run a scenario (tools/scenario.sh's files), pull the log and shots
#   tools/headset.sh clean                  remove petari_debug.env (run does this itself, even on Ctrl-C)
#   tools/headset.sh replays                list the recorded replays (newest last) with their marks
#   tools/headset.sh pull-replay [<name>]   copy a replay (default the newest) to out/replays/<name>/,
#                                           with its session's log (log.txt; play it back with
#                                           tools/replay.sh)
#
# A run never touches the player's saves or settings: it always uses the
# test save folder (PETARI_SAVE_DIR) and, unless the scenario names one, the
# settings file test_vr.ini next to the game files (the defaults while it
# doesn't exist; PETARI_VRSET overrides on top).  The runner keys of
# tools/scenario.sh apply: NAME, SECONDS (default 120; the app ends sooner
# with PETARI_EXIT_AT), EXPECT (default play).  Output in out/hs/<NAME>/:
# log.txt, vrshots/ (with PETARI_VRSHOT_MS), summary.txt.  The headset must
# be awake; the proximity sensor is held "worn" while the run lasts.
# OSSHOTS=<s>:<n> takes n system screenshots (what the compositor shows,
# not the game's own images like vrshots), about 2 s apart, from s seconds
# after the play milestone, into out/hs/<NAME>/os/ (and off the headset).
set -u
cd "$(dirname "$0")/.."
PKG=com.galaxy.quest
FILES=/sdcard/Android/data/$PKG/files
TESTNAND=/data/user/0/$PKG/files/testnand
ADB=${ADB:-adb}
source tools/env.sh 2> /dev/null && ADB=$(find_adb 2> /dev/null || echo adb)

wake() { $ADB shell 'am broadcast -a com.oculus.vrpowermanager.prox_close > /dev/null; input keyevent KEYCODE_WAKEUP' > /dev/null 2>&1 || true; }
clean() {
  $ADB shell rm -f $FILES/petari_debug.env
}

case "${1:-}" in
replays)
  # Each session the player plays is recorded (port/replay.h).
  for r in $($ADB shell "run-as $PKG ls files/replays" 2> /dev/null | tr -d '\r'); do
    size=$($ADB shell "run-as $PKG stat -c %s files/replays/$r/tape.bin" 2> /dev/null | tr -d '\r')
    echo "$r  $(( ${size:-0} / 1024 )) KB of tape"
  done
  ;;
pull-replay)
  NAME=${2:-$($ADB shell "run-as $PKG ls files/replays" 2> /dev/null | tr -d '\r' | sort | tail -1)}
  [ -n "$NAME" ] || { echo "no replays on the headset" >&2; exit 1; }
  mkdir -p out/replays
  rm -rf "out/replays/$NAME"
  $ADB exec-out "run-as $PKG tar -C files/replays -cf - $NAME" | tar -C out/replays -xf - || exit 1
  # The session's log: log.txt in the folder (recorded with it); older
  # recordings have none, so the app's last two session logs come instead.
  if [ ! -s "out/replays/$NAME/log.txt" ]; then
    $ADB pull "$FILES/petari_log.txt" "out/replays/$NAME/app_log.txt" > /dev/null 2>&1
    $ADB pull "$FILES/petari_log.txt.prev" "out/replays/$NAME/app_log.prev.txt" > /dev/null 2>&1
    echo "no log.txt in the recording: the app's session logs as app_log*.txt"
  fi
  echo "out/replays/$NAME"
  python3 tools/tape.py "out/replays/$NAME"
  python3 tools/tape.py "out/replays/$NAME" marks
  ;;
deploy)
  NDKBIN=$(ndk_llvm_bin 2> /dev/null)
  [ -x "$NDKBIN/llvm-strip" ] || NDKBIN=$(ls -d "$HOME"/Android/ndk/29.*/toolchains/llvm/prebuilt/*/bin 2> /dev/null | sort -V | tail -1)
  [ -x "$NDKBIN/llvm-strip" ] || { echo "no NDK llvm-strip (set ANDROID_NDK_HOME)" >&2; exit 1; }
  mkdir -p out/hs
  "$NDKBIN/llvm-strip" --strip-unneeded -o out/hs/libgame.so build-android/libgame.so || exit 1
  $ADB push out/hs/libgame.so /data/local/tmp/gq_libgame.so > /dev/null || exit 1
  $ADB shell chmod 644 /data/local/tmp/gq_libgame.so
  $ADB shell am force-stop $PKG
  $ADB shell "run-as $PKG sh -c 'rm -f files/libgame.so; cp /data/local/tmp/gq_libgame.so files/libgame.so && chmod 444 files/libgame.so && ls -l files/libgame.so'"
  ;;
undeploy)
  $ADB shell am force-stop $PKG
  $ADB shell "run-as $PKG rm -f files/libgame.so"
  echo "developer libgame.so removed"
  ;;
seed)
  SRC=${2:-out/seed-astro/testnand}
  [ -d "$SRC" ] || { echo "no saves at $SRC" >&2; exit 1; }
  tar -C "$SRC" -cf out/hs-seed.tar . && $ADB push out/hs-seed.tar /data/local/tmp/gq_seed.tar > /dev/null || exit 1
  $ADB shell am force-stop $PKG
  # The game hangs after the strap screen on saves it can't read: 777.
  $ADB shell "run-as $PKG sh -c 'rm -rf files/testnand && mkdir -p files/testnand && tar -C files/testnand -xf /data/local/tmp/gq_seed.tar && chmod -R 777 files/testnand'" && echo "test saves from $SRC"
  rm -f out/hs-seed.tar
  ;;
clean)
  clean
  ;;
run)
  [ $# -ge 2 ] || { echo "usage: $0 run <scenario> [KEY=VALUE ...]" >&2; exit 1; }
  SCN=$2
  shift 2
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
  while IFS= read -r line || [ -n "$line" ]; do
    line=${line%$'\r'}
    [[ "$line" =~ ^[[:space:]]*(#|$) ]] && continue
    put "$line"
  done < "$SCN"
  for a in "$@"; do put "$a"; done
  # Never the player's saves or settings.
  put PETARI_SAVE_DIR=$TESTNAND
  [ -z "${KV[PETARI_VRINI]+x}" ] && put PETARI_VRINI=$FILES/test_vr.ini
  NAME=${KV[NAME]:-$(basename "$SCN" .env)}
  SECS=${KV[SECONDS]:-120}
  EXPECT=${KV[EXPECT]:-play}
  OUT=out/hs/$NAME
  rm -rf "$OUT"
  mkdir -p "$OUT"
  : > "$OUT/debug.env"
  for k in "${ORDER[@]}"; do
    case $k in NAME|SECONDS|SEED|DATA|EXPECT|OSSHOTS|PETARI_XRSIM*|SDL_*) continue ;; esac
    echo "$k=${KV[$k]}" >> "$OUT/debug.env"
  done
  if ! $ADB shell "run-as $PKG ls files/testnand" > /dev/null 2>&1; then
    echo "no test saves on the headset: tools/headset.sh seed" >&2
    exit 1
  fi
  trap 'clean; exit 130' INT TERM
  $ADB shell rm -rf $FILES/vrshots
  $ADB push "$OUT/debug.env" $FILES/petari_debug.env > /dev/null || exit 1
  wake
  $ADB shell am force-stop $PKG
  sleep 1
  $ADB shell am start -n $PKG/android.app.NativeActivity > /dev/null
  sleep 3
  OSPID=
  if [ -n "${KV[OSSHOTS]:-}" ]; then
    # System screenshots (metacam): the compositor's view.
    (
      osdelay=${KV[OSSHOTS]%%:*} oscount=${KV[OSSHOTS]#*:}
      for ((w = 0; w < SECS; w++)); do
        $ADB shell cat $FILES/petari_log.txt 2> /dev/null | grep -q "test: milestone play at" && break
        sleep 1
      done
      sleep "$osdelay"
      for ((i = 0; i < oscount; i++)); do
        $ADB shell am startservice -n com.oculus.metacam/.capture.CaptureService -a TAKE_SCREENSHOT > /dev/null 2>&1
        sleep 2
      done
    ) &
    OSPID=$!
    OSBEFORE=$($ADB shell ls /sdcard/Oculus/Screenshots 2> /dev/null | tr -d '\r' | sort)
  fi
  # Until the app ends itself (PETARI_EXIT_AT) or SECONDS are up.
  for ((t = 3; t < SECS; t += 2)); do
    ((t % 20 < 2)) && wake
    $ADB shell pidof $PKG > /dev/null 2>&1 || break
    sleep 2
  done
  $ADB shell am force-stop $PKG
  clean
  trap - INT TERM
  $ADB pull $FILES/petari_log.txt "$OUT/log.txt" > /dev/null
  if [ -n "${KV[PETARI_VRSHOT_MS]:-}" ]; then $ADB pull $FILES/vrshots "$OUT/" > /dev/null 2>&1; fi
  if [ -n "$OSPID" ]; then
    kill $OSPID 2> /dev/null
    mkdir -p "$OUT/os"
    OSAFTER=$($ADB shell ls /sdcard/Oculus/Screenshots 2> /dev/null | tr -d '\r' | sort)
    for f in $(comm -13 <(echo "$OSBEFORE") <(echo "$OSAFTER") | grep "^$PKG-"); do
      # Pulled, then taken out of the player's gallery.
      $ADB pull /sdcard/Oculus/Screenshots/$f "$OUT/os/" > /dev/null 2>&1 && $ADB shell rm -f /sdcard/Oculus/Screenshots/$f
    done
  fi
  RESULT=0
  {
    echo "scenario $SCN as $NAME on the headset"
    sed 's/^/  /' "$OUT/debug.env"
    grep -E "test: (milestone|summary)|PETARI_EXIT_AT|PETARI_BOOT" "$OUT/log.txt" | sed 's/^/  /'
    if grep -qE "=== crash ===|Fatal signal" "$OUT/log.txt"; then
      echo "CRASH: see $OUT/log.txt"
      RESULT=1
    fi
    for m in ${EXPECT//,/ }; do
      grep -q "test: milestone $m at" "$OUT/log.txt" || { echo "MISSING milestone $m"; [ $RESULT -eq 0 ] && RESULT=2; }
    done
    [ -d "$OUT/vrshots" ] && echo "shots: $(ls "$OUT/vrshots" | wc -l) in $OUT/vrshots"
    [ -d "$OUT/os" ] && echo "system screenshots: $(ls "$OUT/os" | wc -l) in $OUT/os"
    [ $RESULT -eq 0 ] && echo PASSED
  } > "$OUT/summary.txt"
  cat "$OUT/summary.txt"
  exit $RESULT
  ;;
*)
  sed -n '2,18p' "$0" | sed 's/^# \{0,1\}//'
  exit 1
  ;;
esac
