# Testing GalaxyQuest autonomously

This is the working guide for agents (and people) who need to run the game
without a human: boot it into a given situation, drive it with scripted
input, capture what it shows, and judge the result. Read it before any
test run. `docs/TECHNICAL.md` (Development tools) has the full table of
debug variables. This file covers how they fit together, the patterns that
work and the traps.

## The short version

```sh
# Build (inside the melee-xr distrobox, or with distrobox enter melee-xr -- ...)
ninja -C build-linux -j6                    # desktop: libgame.so + petari_headless
ninja -C build-android -j6 game             # headset: libgame.so

# Run a scenario on the desktop (headless, silent)
tools/scenario.sh boot-observatory          # smoke test: title -> file 1 -> Observatory
tools/scenario.sh good-egg-planet           # VR view on Good Egg's first planet
tools/scenario.sh good-egg-planet PETARI_VRSET="giant_screen=0;msaa=0" NAME=ge-nomsaa

# Look at the result
cat out/scn/<name>/summary.txt              # milestones, PASSED / CRASH / MISSING
# then open out/scn/<name>/sheet.png or sheet_xr.png (contact sheets) with your image viewer / Read tool
```

`tools/scenario.sh` exits 0 when the run passed, 1 on a crash or failed
start, and 2 when a milestone in `EXPECT` was never reached. The boot to
gameplay takes about 12 s. A `PETARI_STAGE` jump adds about 18 s.

## Concepts

### Scenarios

A scenario is a file of `KEY=VALUE` lines (`#` comments, no quoting: the
value is the rest of the line) in `tools/scenarios/<name>.env`. Pass it by
name or path, plus `KEY=VALUE` overrides on the command line. `PETARI_*`
keys (and any other environment variable) go to the game. These keys are
the runner's own:

| Key | Meaning | Default |
|---|---|---|
| `NAME` | Output folder, `out/scn/<NAME>/` (headset: `out/hs/<NAME>/`) | the scenario's file name |
| `SECONDS` | Longest run in wall seconds. Prefer `PETARI_EXIT_AT` to end runs | 120 |
| `SEED` | Save folder copied in as the run's saves; `none` for no saves | `out/seed-astro/testnand` |
| `DATA` | Game files | `out/cooked-eu` |
| `EXPECT` | Milestones that must be reached (comma-separated) | `play` |

The runner also sets `PETARI_BOOT=1` and silent audio unless overridden.
Each run starts from a fresh copy of the seed, so runs don't leak saves into
each other.

Write a new scenario file for anything you'll run more than once, with a
comment saying what it is for. Keep one-off variations as command-line
overrides with their own `NAME`.

### The test clock, milestones and time specs

Every timed hook runs on one clock: milliseconds since boot. Wall time is
used normally; in lockstep (below) it is game time. Fixed boot times break
whenever loading takes longer or a screen is slower. So **time everything
from milestones**, which the game records as it reaches them (logged as
`test: milestone <name> at <s> s <detail>`):

| Milestone | When |
|---|---|
| `files` | The file select's grid of files is up |
| `start` | A file's buttons (Start, Copy...) are up |
| `select` | A galaxy's scenario select (its stars to choose from) is up |
| `play1`, `play2`, ... | Each start of ordinary gameplay: half a second of a stage's action state, outside demos. The detail is `Stage:scenario` |
| `play` | `play1`; with `PETARI_STAGE`, the first gameplay start in that galaxy (the stage the test is about) |

A **time spec** is `[<anchor>+]<seconds>`. The anchor is `boot` (the
default) or a milestone. For example, `12` means 12 s after boot,
`play+2` means 2 s after the `play` milestone, and a bare `play` means at
it. A spec on an anchor that is never reached never fires. Ranges are
`play+2-5` (from 2 to 5 s after `play`; both ends on the same anchor).
Time specs work in `PETARI_INPUT`, `PETARI_WARP`, `PETARI_SWITCH`,
`PETARI_STARBITS`, `PETARI_SETEST`, `PETARI_SHOT_FROM`,
`PETARI_LOCKSTEP_FROM` and `PETARI_EXIT_AT`.

Code: `platform/include/port/test_director.h` (the clock, milestones and
spec parsing) and `platform/src/port/test_director.cpp`.

### Getting into the game: `PETARI_BOOT`

`PETARI_BOOT=1` drives controller 0 through the strap screen, the title
and the file select into the game, by milestones rather than by time:

1. It pulses A+B until `files`.
2. It points at the file and pulses A until `start`.
3. It points at Start and pulses A until `play1`.
4. It lets go after `play1`.

`PETARI_BOOT=2` picks file 2. `PETARI_BOOT=x,y` points at any pointer
position for the file. It needs a save in that slot: a new file runs the
Mii and prologue flow, which the driver doesn't handle. Your own
`PETARI_INPUT` still applies on top, so keep boot-time presses out of it.

### Seeds (saves)

`out/seed-astro/testnand` is the standard seed: file 1 in the Comet
Observatory with 2 stars. It is not in git (it holds game data).

- **From the headset:** `python tools/saves.py backup` takes a backup,
  whose `nand` folder is a seed.
- **From a run:** the game saves into `out/scn/<name>/nand/` like a
  console, so copy that folder after a scripted run that got further (a
  star collected, a dome opened), and pass it as `SEED=`.

Seeds belong to a disc region: the EU seed goes with `out/cooked-eu`.

## Spawning into a situation

Put these together in a scenario file. All of them are hooks in
`decomp/src/Game/Scene/GameScene.cpp` (look for `PETARI_`).

- **Galaxy and star:** `PETARI_STAGE=EggStarGalaxy:2` jumps to star 2 two
  seconds after `play1`, without showing the star select.
  `@EggStarGalaxy` goes through its star select instead, as a dome does.
  `tools/galaxy_tour.sh` lists galaxy names.
- **Mario's position:** `PETARI_WARP=play+1:x,y,z` (game units; several
  entries joined by `;`). To find coordinates, run once with
  `PETARI_POSLOG=1` (logs `port: player at x y z` every second) and walk
  there, or read them from the stage's placement data. Example: the
  Observatory launch pad is `2825,787,-3750`. Warping into the air is fine
  (he falls). Warping into another zone works if that zone is loaded.
- **Puzzles and cages:** `PETARI_SWITCH=play+1:1125` turns on a global
  switch. `play+1:ZoneName/0` turns on a zone's switch.
- **Star bits:** `PETARI_STARBITS=play:50`.
- **Movies:** `PETARI_MOVIE=n` (castle garden or Observatory).
- **VR settings:** `PETARI_VRSET="giant_screen=0;msaa=0;foveation=3"`
  overrides keys of `petari_vr.ini` without writing it (the keys are in
  `vr_game.cpp`'s settings table and `docs/CONTROLS.md`).
  `PETARI_VRINI=path` uses a whole other file. Use `giant_screen=0` for
  the VR view and `1` for the giant screen.
- **The view:** `PETARI_XRHEAD="yaw,pitch"` is the simulated head's
  direction (pitch -20 by default). `PETARI_XRSIM_TURN="play+3:1"` snap
  turns the VR view.
- **Camera tweaks:** `PETARI_VRCAMERA=<file>` is the overlay to use (by
  default `vr_camera.txt` beside the settings file;
  `tools/replay.sh` uses the recording's). `PETARI_XRSIM_TWEAK=
  "<time>:<behaviour>;..."` presses the camera inspector's switches
  (`port_vr_tweak_here`) for where Mario is then; the simulated headset
  must be running (captures). `tools/camera_survey.py <replay folder or
  log>` reports where a session went (its `vr context` lines) and its
  marks.
- **The VR settings panel on a tab:** `PETARI_PANEL_TAB=<tab>[:<row>]`
  opens it on that tab, scrolled so that row (from 1) is the first shown
  (e.g. `Comfort:3`).
- **The VR settings panel:** pause with `PETARI_INPUT=play+4:PLUS`, then
  aim the simulated controller with
  `PETARI_XRSIM_AIM="<range>:x,y,z[:A];..."` (stage points; with
  `PETARI_PANELLOG=1` the log lists every control's point, once the panel
  first opens). Hover first, then press: `play+6-6.5:P;play+6.5-7:P:A`.
  Aims only act on rendered headset frames, so add `PETARI_XRSIM_FPS=15`
  and a first capture before the aim (`PETARI_SHOT_FROM=play+2`).
  `PETARI_XRSIM_LAYERS=1` draws the panel into the captures.

## Scripting input

`PETARI_INPUT` is a comma-separated list of `<time or range>:<item>|<item>...`.
A single time is a 0.15 s tap; a range holds. Items:

| Item | What |
|---|---|
| `A B 1 2 PLUS MINUS HOME Z C UP DOWN LEFT RIGHT` | Buttons (Wii remote + Nunchuk) |
| `SX=<f> SY=<f>` | Nunchuk stick, -1..1, right / up positive (`SY=1` runs "forward", away from the camera) |
| `PX=<f> PY=<f>` | Pointer on the screen, -1..1, right / down positive |
| `SPIN` | A remote shake (spin attack) for the range |
| `PITCH=<deg> ROLL=<deg>` | The remote's tilt (tilt-steered sections) |

Examples:

- `play+1-6:SY=1` runs forward (up on the stick) for 5 s.
- `play+2:A` is one jump.
- `play+3-3.5:SPIN` spins.
- `play+1-9:SX=1|SY=0.6` runs in a curve.

Timing-sensitive moves (jumps chained on landing, long jumps) depend on
the game's frame timing: script them in lockstep and check the captures.

Entries on different anchors can be mixed. `PETARI_WANDER=<s>` (seconds
since boot) plays by itself (random stick, jumps, spins) for soak tests.

The headless launcher feeds input from its own thread every 4 ms, so
presses land on time even while a slow capture blocks the main thread. The
log has a line for every button change: `headless: 31.20 s buttons 0800`.

## Capturing

- **Flat captures** (`shots/frame_NNN.png`) are the game's own picture
  (the giant screen's view), every `PETARI_SHOT_MS` (2000) from
  `PETARI_SHOT_FROM` (a spec; set it to `play` or later so no time is spent
  on menus).
- **The headset view:** `PETARI_XRSIM=1` also renders each capture through
  the VR presentation with two simulated eyes, `shots/frame_NNN_xr.png`
  (both eyes side by side; `PETARI_XRSIM_SMALL=1` saves only the left eye
  at half size). A capture simulates 40 display frames
  (`PETARI_XRSIM_STEPS`), so the VR view has settled. In the VR view this
  takes seconds per capture: keep `PETARI_SHOT_MS` at 3000 or more.
- **Motion:** `PETARI_LOCKSTEP_FROM=play+1` switches to lockstep: one game
  frame per simulated headset frame, on game time. The clock, the input
  script and `PETARI_EXIT_AT` follow game time, so a scripted jump looks
  the way it would in the headset, however slow rendering is. Every
  `PETARI_LOCKSTEP_SHOT` frames (6) one goes to `shots/lock_NNNNN_xr.png`.
  Lockstep only starts after the first capture, so set `PETARI_SHOT_FROM`
  at or before it. It is slow: a few game seconds take a minute or more.
  Example: `tools/scenarios/observatory-drop-lockstep.env`.
- **SpaceWarp:** `PETARI_XRSIM_MV=1` also saves the motion vectors.
  `PETARI_XRSIM_LAYERS=1` composites the HUD and panel layers as the
  headset does.
- **Contact sheets:** `tools/scenario.sh` writes `sheet.png` (flat) and
  `sheet_xr.png` (left eyes), four captures across, in order.

## Judging the result

1. **`summary.txt`** shows PASSED, CRASH (with the symbolised backtrace
   from `run.txt`) or MISSING milestone, plus the milestone times. A
   MISSING `play` usually means the boot or the stage jump failed: look at
   `sheet.png` to see where it stopped.
2. **Look at the pictures.** A capture is the only evidence of what the
   player sees. Check that the frame shows what the scenario meant to set
   up before judging the change you are testing (wrong galaxy, Mario dead,
   a dialog in the way). In Good Egg, Mario walking straight ahead runs
   into enemies and launch stars: keep walks short.
3. **Logs** (`run.txt`):
   - `PETARI_POSLOG=1`: positions.
   - `PETARI_CAMLOG=1`: the game camera and the VR eye.
   - `PETARI_RIGLOG=1`: VR view rig jumps and fast turns.
   - `PETARI_PERFLOG=1`: frame times.
   - `PETARI_NERVES=N`: state-machine changes.
   - `port:` lines are the hooks acting (`warping the player`,
     `jumping to`).
4. **A/B comparisons:** run the same scenario twice with one override
   changed and a different `NAME`. Compare captures taken at the same
   anchor-relative times. Wall-clock runs are not frame-exact, so expect
   small differences in what moves; use lockstep when timing matters. For
   rendering changes in one frame, use the same-frame A/B modes in
   TECHNICAL.md (`PETARI_MV_AB`).
5. **Sharing with the user:** they often read on a phone. Publish images
   (e.g. the tailnet-share skill) rather than giving local paths.

## The headset

`tools/headset.sh` runs the same scenario files on the Quest 3:

```sh
tools/headset.sh deploy                     # after ninja -C build-android game; closes the app
tools/headset.sh seed                       # once: test saves from out/seed-astro/testnand
tools/headset.sh run boot-observatory PETARI_VRSHOT_MS=3000
cat out/hs/boot-observatory/summary.txt     # log.txt and vrshots/ beside it
```

What a headset run does:

- It writes the scenario's `PETARI_*` keys to `petari_debug.env` next to
  the game files.
- It forces the test saves (`PETARI_SAVE_DIR`) and a test settings file
  (`test_vr.ini`), unless the scenario names one.
- It launches the app and keeps the proximity sensor "worn".
- It waits until the app exits (`PETARI_EXIT_AT`) or `SECONDS` run out.
- It always deletes `petari_debug.env` afterwards, even on Ctrl-C.
- It pulls `log.txt`, and `vrshots/` with `PETARI_VRSHOT_MS`.
- `OSSHOTS=<s>:<n>` takes n system screenshots (the compositor's view,
  one eye, 1440x1440), about 2 s apart, from s seconds after `play`, into
  `os/`. Vrshots read the eye images back through the game's GL context;
  a driver fault can make what the headset shows differ from that (the
  MSAA bug of 2026-11-11 was invisible to vrshots and plain in system
  screenshots). Use them whenever the question is "what does the player
  see".

`PETARI_XRSIM*` and lockstep are desktop-only.

Rules for the headset:

- **Don't take it while the user is using it.** If `adb shell pidof
  com.galaxy.quest` shows the game running and you didn't start it, ask
  first. `deploy` and `run` close their session.
- **Never touch the user's saves or `petari_vr.ini`.** The runner forces
  the test ones. Don't override `PETARI_SAVE_DIR` with the real save
  folder.
- **Never leave `petari_debug.env` behind.** If a run was interrupted
  hard, run `tools/headset.sh clean`.
- **Connecting:** the headset is often on wireless ADB. `adb mdns
  services` lists it. Connect by the mdns name only; also connecting by
  IP makes two devices and adb fails.
- **GPU profiling** (`ovrgpuprofiler`) is in TECHNICAL.md. Always turn its
  detailed mode off (`-d`) afterwards.

## Replays

Every session played on the headset is recorded, so a problem seen there
can be played back here exactly as it happened. The tape holds what the
game read each frame: the controller, and every value the VR layer handed it
(pointer rays, the culling view, movement axes, the skip and pause
requests...). The game is deterministic given those, so it plays out the
same. It also holds the head and controller poses (the simulated headset
takes them), settings changed on the VR panel, Mario's position (for the
drift check) and the player's marks. Code: `port/replay.h`,
`platform/src/port/replay.cpp`.

- **On the headset:** the Game tab's *Record replays* (on) keeps the last
  10 sessions in the app's `files/replays/<date-time>/`: `tape.bin`, the
  saves when the session began (`nand/`), `petari_vr.ini` and the
  session's log (`log.txt`, from the recording's start: the system log
  keeps only minutes, and timings the desktop can't replay, such as how
  long a load took, are only there). Tests
  (`PETARI_SAVE_DIR`) aren't recorded unless `PETARI_RECORD` names a
  folder. Pressing both thumbsticks in together **marks** the moment (a
  buzz in both hands confirms).
- **Getting them:** `tools/headset.sh replays` lists them;
  `tools/headset.sh pull-replay [<name>]` copies one (default the newest)
  to `out/replays/<name>/` and prints its length and marks. Its
  `log.txt` comes with it (for older recordings without one, the app's
  last two session logs, `app_log*.txt`). Read it alongside the captures:
  it holds what only happened in real time on the headset.
- **Playing back:** `tools/replay.sh out/replays/<name> [KEY=VALUE...]`.
  With marks it runs to 5 s before the first (`lead1`), then in lockstep
  with a capture every 0.1 s to 3 s after it (`mark1+3`). Without, a
  capture every 5 s to the end. Override with the usual keys
  (`PETARI_SHOT_FROM=lead2`, `PETARI_EXIT_AT=mark2+3`,
  `PETARI_REPLAY_LEAD=10`). For a later mark use `MARK=<n>`: it moves the
  fast run, the lockstep, the captures and the exit to that mark together.
  `PETARI_REPLAY_LEAD` alone only moves the leads: aimed at mark 9 without
  `MARK=9`, a replay captures in lockstep all the way from mark 1. Up to there it runs unbound
  (`PETARI_FAST_UNTIL`): each frame straight after the last, nothing drawn,
  about 30 game seconds a wall second. Without marks it runs unbound to
  10 s before the end (`tail`), then captures a second apart.
- **Milestones:** `leadN` (`PETARI_REPLAY_LEAD` seconds before mark N, 5),
  `markN`, `tail` (10 s before the tape's end), `drift` (Mario left the recorded path) and `end` (the tape ran
  out; the game then goes on live).
- **Reading the result:** the log's `replay:` lines end with a summary:
  values missed (the game asked for something the tape didn't have there),
  frames held for loading, and whether Mario stayed on the tape. The first
  drift is logged with the frame and both positions, and so are the first
  20 missed values and the first of each other kind after them.
  `tools/replay.sh` sets `PETARI_REPLAY_PIN=1`: once Mario is over a unit
  off the tape he is put back on it each frame (the headset's and the
  desktop's arithmetic differ in the last bits, and a gravity edge makes
  that units within seconds), so later marks are reached; the summary
  counts the frames put back. A run can still leave the tape for good
  (a sync point skipped past the marks): check the milestones.
- **Integer division by zero** gives 0 (the remainder the dividend) on
  the desktop too, as on the console and the headset's ARM: x86 traps on
  it, and the game does it now and then (a flip panel, a particle
  emitter). `platform/src/os/x86_divide.cpp` catches the trap and logs
  the first few (`x86: integer division by zero at ...`).
- **Desktop recordings:** `PETARI_RECORD=<folder>` with any scenario, and
  `PETARI_REPLAY_MARK_AT=<time spec>` to place a mark. Replay with the same
  debug variables the recording had (`PETARI_STAGE`, `PETARI_WARP`...); the
  headset's own sessions have none.
- `tools/tape.py <folder> [frames <a> [<b>] | marks]` reads a tape.

Loading takes a different number of frames on each machine: each scene's
start is a sync point, where the tape waits for the game or skips ahead.
Anything else the game waits on with a variable number of frames (a
save's write, for one) would shift the tape; `drift` and the missed values
show where. The desktop build fuses multiply-adds (`-mfma`) as the
headset's ARM does, so the two compute the same.

## Traps

- **Wall-clock runs are slower than real time** whenever a capture blocks.
  The game keeps running in its own threads, and input stays on time
  thanks to the input thread, but a capture shows the game at whatever
  moment it finished. Use lockstep when you need "the frame at exactly
  t".
- **The headless runner reads the VR settings late:** at the first
  `PETARI_XRSIM` capture, not at boot. Settings that change the game
  itself (language) need their own variable (`PETARI_LANGUAGE`).
- **Demos don't count as gameplay**, so `play` waits for a galaxy's
  opening demo to end. With `PETARI_STAGE` the intro flight is skipped,
  but some galaxies start with a cutscene that needs A. Add
  `play2+0-10:A`-style taps sparingly, or watch `sheet.png`.
- **`playN` numbering counts every stage entered.** After a death and
  retry, or a dome, numbers shift. Prefer `play` (the target galaxy) and
  ranges near it.
- **Audio is silent** in desktop test runs (dummy driver). Don't enable
  `PETARI_AUDIO` unless the test is about sound; the user doesn't want
  test runs making noise.
- **Captures can fill the disk.** A replay left capturing in lockstep from
  mark 1 (see `MARK=<n>`) wrote 3360x1760 pictures ten times a game
  second for an hour and filled all of `/var/home`. Now a run doesn't
  start with under 20 GB free (`tools/scenario.sh`), and the game stops
  capturing and ends the run (exit status 3, failing) below
  `PETARI_MIN_FREE_GB` (20) free or after `PETARI_MAX_SHOTS` (5000)
  captures.
- **Two headless runs at once share the shader cache**
  (`~/.cache/GalaxyQuest/headless_shaders.bin`). Only the first writes it
  (a lock beside it, `.lock`; the others log that they only read it).
  Before that lock, two runs writing it corrupted it, and every later run
  crashed in the driver as it loaded the cache ("double free or
  corruption" in `glProgramBinary`, from `loadShaderCache`): move the file
  aside if that is ever seen again.
- **Platform code on a game thread allocates from the game's heap**
  unless it holds a `PortHostAllocScope` (`port/heap_routing.h`). Hooks
  that grow containers there starve the game, which then crashes far
  away (a layout without its materials).
- **`grep` in this environment** may be a shell function wrapping
  another tool. Use `/usr/bin/grep` in one-liners if output looks wrong.

## Adding a hook

- Time it with `port_test_spec_ms` / `port_test_reached` /
  `port_test_range_ms` (`port/test_director.h`), never with
  `PETARI_T0_MS` directly, so it takes anchors and follows the lockstep
  clock.
- Mark new milestones with `port_test_mark("name", detail)` where the game
  reaches them (decomp code: inside `#ifdef TARGET_PC`).
- Pass a new variable to the Android headless runner in
  `tools/run_headless.sh`'s list. The desktop and headset runners pass
  everything.
- Document it in TECHNICAL.md's table, and here if it changes how tests
  are written.
