#!/bin/bash
# Desktop development (Linux): the headset app against Monado's simulated
# headset, or the game headless.
#   tools/run_desktop.sh build                configure (first time) and build build-linux/
#   tools/run_desktop.sh run [game folder]    start Monado (xr-sim) if it isn't running, then the app
#   tools/run_desktop.sh headless [seconds]   boot without VR; snapshots in out/headless-desktop/shots
# The game folder defaults to out/cooked (tools/cook/cook.py's output).  The
# app keeps its files (saves, petari_vr.ini, petari_debug.env, petari_log.txt,
# vrshots/) in $GALAXYQUEST_HOME, else ~/.local/share/GalaxyQuest.
#
# Runs in a distrobox (XR_BOX, default melee-xr) holding Monado, the OpenXR
# loader, clang/lld 22 with libc++, and the EGL, GLES and SDL2 dev packages:
# see ~/projects/xr-toolchain.  Monado's keys are at the top of its
# bin/xr-sim; click into Monado's debug window first.  `xr-sim stop` ends it.
# Ctrl+C quits the app.
set -e
cd "$(dirname "$0")/.."
BOX=${XR_BOX:-melee-xr}
TOOLCHAIN=${XR_TOOLCHAIN:-$HOME/projects/xr-toolchain}
if [ ! -e /run/.containerenv ] && [ -z "${CONTAINER_ID:-}" ]; then
  exec distrobox enter "$BOX" -- bash "$PWD/tools/run_desktop.sh" "$@"
fi
source "$TOOLCHAIN/env.sh"
BUILD=${BUILD:-build-linux}

build() {
  if [ ! -f $BUILD/build.ninja ]; then
    cmake -S . -B $BUILD -G Ninja -DCMAKE_C_COMPILER=clang-22 -DCMAKE_CXX_COMPILER=clang++-22 \
      -DCMAKE_BUILD_TYPE=${CONFIG:-RelWithDebInfo}
  fi
  ninja -C $BUILD ${JOBS:+-j$JOBS}
}

case "${1:-}" in
build)
  build
  ;;
run)
  build
  if ! pgrep -x monado-service > /dev/null; then
    echo "==> starting Monado (stop it with $TOOLCHAIN/bin/xr-sim stop)"
    rm -f "$XDG_RUNTIME_DIR/monado_comp_ipc"  # left by a service that was killed
    nohup "$TOOLCHAIN/bin/xr-sim" > "$XDG_RUNTIME_DIR/xr-sim.log" 2>&1 &
    for _ in $(seq 50); do [ -S "$XDG_RUNTIME_DIR/monado_comp_ipc" ] && break; sleep 0.2; done
  fi
  exec $BUILD/galaxyquest "${2:-out/cooked}"
  ;;
headless)
  build
  OUT=out/headless-desktop
  rm -rf $OUT/shots && mkdir -p $OUT/nand $OUT/shots
  exec $BUILD/petari_headless out/cooked $OUT/nand "${2:-30}"
  ;;
*)
  sed -n '2,15p' "$0" | sed 's/^# \{0,1\}//'
  exit 2
  ;;
esac
