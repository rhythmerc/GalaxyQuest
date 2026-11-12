#!/bin/sh
# Puts the gear's models and tuning where the game on the headset reads them
# (platform/src/xr/vr_gear.cpp): a "gear" folder beside its settings.  The
# game looks at the folder once a second, so a pushed file shows up while it
# runs, with the Dev tab's "Gear demo" on.
#
#   tools/gear/push.sh              the GLBs in platform/data/gear and out/gear/gear.txt (if there is one)
#   tools/gear/push.sh tuning       only out/gear/gear.txt
#   tools/gear/push.sh clear        removes the folder: back to the models compiled in
#
# out/gear/gear.txt is yours to edit: start from platform/data/gear/gear.txt.
set -u
cd "$(dirname "$0")/../.."
PKG=com.galaxy.quest
DIR=/sdcard/Android/data/$PKG/files/gear
ADB=${ADB:-adb}
. tools/env.sh 2> /dev/null && ADB=$(find_adb 2> /dev/null || echo adb)

case "${1:-}" in
clear)
  $ADB shell rm -rf $DIR
  ;;
tuning)
  [ -f out/gear/gear.txt ] || { echo "no out/gear/gear.txt (copy platform/data/gear/gear.txt there)" >&2; exit 1; }
  $ADB shell mkdir -p $DIR && $ADB push out/gear/gear.txt $DIR/gear.txt
  ;;
*)
  $ADB shell mkdir -p $DIR || exit 1
  for f in collector shooter starbit_small; do
    $ADB push platform/data/gear/$f.glb $DIR/$f.glb || exit 1
  done
  [ -f out/gear/gear.txt ] && $ADB push out/gear/gear.txt $DIR/gear.txt
  ;;
esac
