# GalaxyQuest

A Meta Quest 3 VR port of Super Mario Galaxy, built from the Petari
decompilation. `decomp/` is the game (with `#ifdef TARGET_PC` port changes),
`platform/` the port (GX renderer, input, VR presentation in
`platform/src/xr/`), `tools/` the scripts. `docs/TECHNICAL.md` describes how
it all works; `docs/CONTROLS.md` covers the settings and controls.

## Building

Builds run in the `melee-xr` distrobox (`distrobox enter melee-xr -- ...`):

- `ninja -C build-linux -j6`: desktop `libgame.so` and `petari_headless`
- `ninja -C build-android -j6 game`: the headset's `libgame.so`

The developer tooling (the panel's Dev and Camera tabs, the camera editor)
is behind the `GQ_DEV_TOOLS` CMake option, on by default; our builds keep
it on.

## Testing

Read [docs/TESTING.md](docs/TESTING.md) before running the game. In short:

- `tools/scenario.sh <scenario> [KEY=VALUE...]` runs a scenario
  (`tools/scenarios/*.env`) headless on the desktop. Output is in
  `out/scn/<name>/`: `summary.txt`, `sheet.png` and `sheet_xr.png`.
- `PETARI_BOOT=1` (the default there) gets through the menus.
- `PETARI_STAGE`, `PETARI_WARP` and `PETARI_VRSET` set the situation.
- `PETARI_INPUT` scripts the controller, timed from milestones
  (`play+2:A`).
- `PETARI_XRSIM=1` captures the headset's view, and lockstep captures
  motion.
- `tools/headset.sh` runs the same scenarios on the Quest.
- Look at the captures before concluding anything.

House rules:

- Test runs are silent: no game audio.
- On the headset:
  - Only use the test saves and test settings (the runner forces both).
  - Never leave `petari_debug.env` behind.
  - Don't take the headset while the user is playing.
