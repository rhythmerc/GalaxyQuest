# How the port works

Technical notes for people working on the port. For playing, see the
[README](../README.md) and [CONTROLS.md](CONTROLS.md).

## Presentation in the headset

- Gameplay is shown in the **VR view**: the game world rendered in real VR
  around you, not on a screen, with its cameras (following, fixed, tower
  and others) placing it. Mario stands about 1.5 m in front of you and
  0.8 m below eye level, at 1/500 scale.
  You look around it and lean in with your own head, much like Max Mustard or
  Astro Bot. The camera never becomes first person, and the game camera's
  pitch and roll never move your view.
- The world follows Mario smoothly, with a small dead zone. Its "up" is
  against Mario's gravity, so he always stands upright. Its facing stays
  where it is (the game camera swinging round Mario turned the whole world
  around the player): the right stick turns it in 45 degree steps behind a
  short blink, and a new area starts from the game camera's facing. A
  sudden change of gravity (a switch, a room's wall becoming the floor)
  also happens behind a blink. The stick follows the VR view rather than
  the game camera's screen: pushing it forward always moves Mario away from
  you, even where the game camera turns upside down on small planets.
  Ordinary jumps don't move the world; it follows once Mario is 0.7 m above
  where he left the ground.
- A galaxy's opening shots play in the VR view, on the point each shot
  watches (`PORT_GX_CAMERA_OVERVIEW`): a blink at each cut, the world
  scaled so you are as far from that point as the game camera is (the shot
  reads as a model in front of you), its facing and up held through the
  shot. Mario's flight into the galaxy is treated as a launch star's
  flight: the VR view follows him, shrunk, until he lands.
- A launch star's flight is shown whole where it is short enough
  (`SpinDriverShootPath::calcVrFraming`: the path's bounds at the launch,
  `port_vr_transit_flight_framing`; GameScene's `PORT_GX_CAMERA_FLIGHT_PATH`
  with `PORT_GX_CAMERA_SPAN`, up to 10000 units across): the world held
  still, shrunk until the arc is about 2 m across, faced side on so it runs
  across the view, Mario flying over it; turned there behind one blink at
  the launch when the facing was over 30 degrees off (`framed` in the rig's
  log), and back on him behind a blink once he is down, as a vine's path.
  Longer flights are followed as below, but facing the flight from the
  launch (its path's heading), not measured once he is going: that blinked
  mid-flight, and the small planet view, dropped as he left the planet's
  reach, tilted the horizon in a frame (replay 20261107-125608, marks 3-4;
  now its shape stays the last planet's while the view eases out). Forced
  everywhere by the camera editor's *Follow flights* at Everywhere (`dev_flight_follow`),
  for one zone's launches by a `flight-follow` camera tweak (the
  inspector's *Follow flights from here*).
- Gravity turns: a sudden change of Mario's gravity (over 45 degrees at
  once), an up trailing his far, or the horizon lock's re-levelling is a
  blink, except with `PORT_GX_CAMERA_GRAVITY_SMOOTH` (a `gravity-smooth`
  camera tweak, or `gravity_smooth` everywhere; the camera editor's
  *Gravity turns*): the up then turns along the shortest arc to his, eased
  and at most 120 degrees a second (a half turn about the view's own
  right). On Good Egg's BlueStarZone planetoid, all flat faces, every
  edge was a blink (replay 20261108-094024 marks 2-3).
- Held demos (`PORT_GX_CAMERA_HOLD`): the VR view stays exactly where it
  was, no following, cuts or blinks, while the demo plays (the rig reuses
  its last placement). The dome's departure for a galaxy ("Mario flies
  out") is one: its camera went to the galaxy, to Mario, round him and out
  to the floor, four blinks in three seconds before the star select.
- Held shots (demos as the game camera's shots) put its watched point
  10 degrees below straight ahead (`RigParams::shotDrop`), mid-view, not
  where Mario stands in play (25-30 degrees down): the Dino Piranha's
  opening had its egg at the bottom edge under an empty sky.
- Each stage's facing on first entering it is kept (word 74, the stage's
  key; the rig's `stageFacing`), and the rig starts afresh in a stage it
  changes to. The Observatory's dome (`PORT_GX_CAMERA2_ENTRY_FACING`) faces
  that again whenever it is come back to: after a star its return demo
  left the view facing 40 degrees off (replay 20261108-094024 mark 4).
- A star's grab (`PORT_GX_CAMERA2_FACE_PLAYER`, word 73: the game's
  `PowerStarGet` and `GrandStarGet` shots): the VR view stays on Mario,
  level with his gravity, and turns behind one blink to face his front, so
  he poses at the player; the game camera's swoop round him (seen from
  the point it watched, it cut away and back within a frame) is not
  followed.
- Flying into a galaxy (`PORT_GX_CAMERA_FLY_IN`) the facing tracks his
  heading closely (no dead zone, 0.3 s, up to 3 rad/s), his back at a
  steady angle; elsewhere as below. His speed is measured afresh after a
  jump (over 15000 units/s in an update: the view coming back to him from
  an opening's shot set the fly-in's facing the wrong way round, then it
  hung at his side as the loose follow caught up), and trusted after six
  updates. A launch star without a shoot path is followed (framing one
  crashed the game).
- Through a flight (a launch star's, or the flight into a galaxy) the
  world faces the way Mario flies, measured from his movement along the
  ground: as he gets going (over 600 units/s) a blink puts the view behind
  his back if it was more than 30 degrees off, then the facing follows his
  heading loosely (only past a 25 degree dead zone, eased, at most 45
  degrees/s). The world shrinks to 0.7 of its size (`flight` in the rig's
  log for the blink), and the pivot stays exactly on Mario (any smoothing
  lag at flight speeds left him metres ahead, a speck). His movement is
  measured whenever he is there, so coming back to him from a galaxy's
  opening shots in the middle of the flight in faces his heading at once:
  one blink, not two (in lockstep, 0.8 s of black before).
  `PETARI_FLAT_ARRIVING=1` puts both back on the virtual screen (once the
  VR view flew the world around you through them).
- Cutscenes (DemoDirector demos) and conversations stay in the VR view,
  in the gameplay view, without cuts: a star or a vine appearing on the
  planet, a boss coming in and its fight's demos play where they are, and
  the player looks round for them. Only a demo watching a point over 8000
  units from Mario (a star's grab, shown away from the planet; the
  Observatory's return) sends the VR view there behind a blink, facing as
  the camera does, its up held still, scaled so the eye is as far from the
  point as the game camera (from a quarter to twice the usual size), and
  without the small planet view; a cut of the camera (its watched point
  jumping over 400 units in one update) is another blink, and back on
  Mario it blinks back to the facing from before. The rig logs these as
  `away`, `shot` and `back`. (Until 2026-11-06 demos watching over 2500
  units went away, and a demo's camera facing over 75 degrees from the
  VR view's was followed behind a blink, `facing`, and back after it,
  `home`: the user found those cuts awkward everywhere. `RigParams::
  eventTurns` brings the facing ones back.) A boss's roar and other
  screen blurs from the screen's centre (`MR::startCenterScreenBlur`, a
  flat picture effect) are left out of the VR view.
- Camera tweaks: which places get which of the VR view's camera behaviours
  below (towers, fixed views, level horizons, no small planet view) is
  data, not code. `platform/data/vr_camera.txt` (compiled in; its header
  gives the format: stage, zone, camera areas, behaviour, parameters) is
  followed by an overlay, `vr_camera.txt` beside `petari_vr.ini`, which
  the camera inspector writes (`PETARI_VRCAMERA`: another path). Later
  lines win within a behaviour's group, so the overlay overrides the
  table; the game looks at the overlay again every second
  (`port_vr_tweaks_version`) and `GameScene` applies it through
  `VrTweaks::find`. Recordings keep the overlay they had (`vr_camera.txt`
  in the folder) and `tools/replay.sh` plays them back with it. New kinds
  of behaviour are code (a rig mode, a flag in the camera record); where
  they apply is a line in the table.
- Where Mario is (`PortVrContext`: stage, zone, camera area, the game
  camera's area and type, the gravity he stands in, the small planet
  radius, the tweaks applied) is published every frame, logged as a `vr
  context` line once it has held for half a second, and logged with every
  mark (`vr event: mark at ...`). The camera inspector (the Camera tab's
  top rows) shows it live and has switches for this place: the horizon
  (gravity, faces, entrance), the small planet view, turning round the
  tower, a fixed view, demo shots, the zone's small planet settings; each
  writes an overlay line (`vr tweak: ...`).
- The camera editor (`vr_editor.cpp`, `GQ_DEV_TOOLS`; docs/CONTROLS.md):
  a long press of Menu (`xr_app.cpp`, + held back until the button is let
  go) opens it and `port_vr_editor_frozen` holds the game still:
  `GameSystem::frameLoop` draws but runs neither update nor calcAnim, so
  demos, bosses and the camera stop where they are, the controllers are
  not read, a replay's tape gets no frame (and no values from the frozen
  frames' draws: `port_replay_get`/`put` skip them), and the output is
  silent (`applySkipGain`). The game re-reads the tweaks as it draws, so a
  change shows on the frozen scene at once. Its panels are compositor
  layers (`kEditorLayer`, two). Changes go to the overlay at a scope
  (`port_vr_tweak_at`/`port_vr_tweak_clear`, `PORT_VR_SCOPE_ZONE` or
  `_AREA`), or to the global settings. `VrTweaks::find` takes the most
  specific line (a camera area's over its zone's over a `*` zone's), then
  the last; GameScene publishes where each value comes from
  (`PortVrContext::source`) and each scope's own lines (`scoped`, with
  `fromOverlay`) so the editor changes one parameter and keeps the
  others. New per-place values: `offset x= y= z=` (the anchor moved,
  metres at world size 1), `turn yaw=` (`RigParams::viewTurn`, applied in
  `rigAxes`, so the stick and the pointer follow it), `tilt deg=`
  (`viewTilt`, added to the rig's tilt) and `world scale=`, camera record
  words 53-58, eased with the others. A writer forces the overlay to be
  read again whatever its stamp (two edits in one second of the same size
  kept the first), and the editor's next step waits for the last change
  to come back (held repeats were faster than the game's frames).
  Headless: `PETARI_XRSIM_EDITOR="<time>:1;<time>:0"` opens and closes
  it, `PETARI_EDITORLOG=1` logs each control's stage point for
  `PETARI_XRSIM_AIM` (again whenever they move: another scope or scroll),
  `PETARI_XRSIM_GRAB="<range>:dx,dy,dz[,yaw]"` holds the right grip and
  moves the hand along the range. The grab (`editorGrab`): the hand's
  move divided by the world size is the offset's, its yaw turns the
  facing the way the hand turns, the left stick scales the distance;
  `editorPreview` hands vr_game the values while held (not eased) and
  until the lines written on letting go come back. *This view* writes the
  rig as it is (`rigPose`: pivot, turned facing, up, scale, anchor, tilt)
  as `fixed-pose pose=` (14 numbers), camera words 59-72 with
  `PORT_GX_CAMERA_POSE`; the rig holds it exactly, in and out behind a
  blink (`pose`), with no jump or gravity blinks while Mario moves in it.
  Shots: while the event camera man is current, GameScene names its shot
  by its camera chunk's name (`VrTweaks::shotId`, FNV-1a; logged as
  `e:<name>`), and the framing groups (zoom, offset, turn, tilt, world)
  look for lines keyed `stage * s:%08x` first (`PORT_VR_SCOPE_SHOT`, the
  most specific of all). A held shot's anchor is worked out each update
  from the parameters and the height taken at its cut, and the offset is
  added last in every mode but a held pose (`RigParams::viewOffset`), so
  the editor's changes show on a frozen shot at once.
  `PETARI_XRSIM_EDITOR=shot` opens the editor as the first shot comes on;
  opening it sets the test milestone `editor`.
- Per zone, the small planet view's settings (a `planet size= vantage=
  below= far= near=` tweak) go to the rig in the camera record (words
  47-51; 0: the global), over `RigParams` for that frame, and so does the
  VR view's distance (a `zoom distance=` tweak, word 52: a share of the
  global anchor, its height with it, so the view keeps its angle and
  only zooms). `vr_game.cpp` eases all six (0.35 s time constant), taken
  at once only when the VR view starts afresh: one planet can lie across
  two zones (Good Egg's planetoid between `StarEggRoadZone` and
  `ReverseGravityTowerZone`), and swapping them in a frame swung the eye
  round Mario at each crossing (replay 20261107-125608, mark 1).
- Demo shots (a `demo-shots` tweak, `PORT_GX_CAMERA_SHOTS`): in that zone
  every demo camera sends the VR view away, as the far demos do, and the
  rig frames each shot as the camera has it (on its watched point, facing
  as it does, scaled to its distance, from its height with the stage
  tilted as a fixed view's) and holds it still until the next cut, which
  is the watched point, the camera's eye or its facing jumping. The Dino
  Piranha's fight needs it: its demos move Mario and the boss about, which
  the gameplay view showed.
  `tools/camera_survey.py` turns a session's log into per-stage tables of
  where it went and what applied there, and lists its marks with where
  each was made.
- Round a structure the game camera circles, in chosen camera areas, the
  facing turns with Mario after all, so the structure never comes between
  the player and him. The `CAM_TYPE_*TOWER` cameras do this (84 of the 231
  stages use the plain tower, 26 the others), and so does
  `CAM_TYPE_TRUNDLE`, round a drum on its side (`PORT_GX_CAMERA_TOWER_
  TRUNDLE`: there Mario's up is nearly the line out from the axis, and
  the facing is along his way round it, that line crossed with the axis,
  as `CameraTrundle::calc` looks; Good Egg's `ReverseGravityTowerZone`
  `c:0002`, replay 20261107-125608 mark 12). The axis and its point are
  placed with the camera area's zone matrix, as those cameras do
  (`Camera::setZoneMtx`). Not every one should turn:
  the whole Comet Observatory is a tower area, and the world turning all
  through it was uncomfortable. So `GameScene` keeps a list of the areas
  (stage and camera area, as `vr event: camera` logs it: `AstroGalaxy`
  `c:000c`, the Observatory's domed tower), and in those it reads the
  area's axis (`CameraGeneralParam::mWPoint` and `mAxis`, as each of those
  cameras takes it) into the camera record (`PORT_GX_CAMERA_TOWER`, words
  34-39; `_INWARD` from inside one, facing out). The rig faces the axis
  from Mario's side, smoothly: eased, at most 45 degrees a second, with
  the turn vignette, coming into one facing elsewhere too. Snap turns
  taken there are kept as an offset from that facing. Turning in 45
  degree steps behind blinks was tried and found awkward, and so was a
  blink on the way in.
- The view behind Mario on request: the C button (the left grip) as the
  game's own camera answers it, counted in the camera record (word 46,
  so a press survives a skipped frame; words 43-45 his facing). The rig
  turns the facing to his along the ground: turned at `RigParams::
  turnSpeed` (constant, no easing) when it is within `recentreSmoothMax`
  (the Comfort tab's *Recentre smoothly up to*, 45 degrees), else behind
  a blink, whatever snap turns do; round a structure, as an offset of its
  facing. Snap turns
  are behind a blink, or with `snapTurnBlink` off turned at `turnSpeed`
  too (`RigState::turnLeft`).
  Not in a fixed room, on a vine's path, in a flight or away on a far
  point (`vr event: behind Mario` logs each). The pad is on the replay
  tape, so replays turn the same way.
- A fixed view, in chosen rooms (`GameScene`'s `kFixedView`: stage, zone
  and camera areas; Good Egg's walled room is `EggStarGalaxy`
  `MysteryGravityRoomZone` `c:000a`, with its side walls `c:000b` and
  `c:000c`): the room held still around you, instead of
  following Mario (`PORT_GX_CAMERA_FIXED_VIEW`; words 34-36 the eye, 37-39
  the room's centre, 40-42 its up). The room is the one whose camera area
  Mario is in (the `CubeCamera` area at his position, not the camera's
  own: that also covers a pipe's exit camera on the way in, and the side
  walls, whose own fixed cameras look from elsewhere). It is set once as
  he comes in (`fixedRoomView`):
  - the up is the zone's, as the game camera's there (`CameraFixedPoint`,
    ZoneUp), not Mario's gravity: he comes into Good Egg's room on the
    ceiling, upside down, as in the game;
  - the centre is the room's own, found with collision rays from the
    view area's centre to the walls, floor and ceiling;
  - the eye is on the room's axis through that centre, as deep as the
    game camera's fixed eye (`CAM_TYPE_EYEPOS_FIX`: its parameter in the
    zone's coordinates).
  The rig puts the centre level ahead, at the anchor's distance (the room
  vertically centred), scaled so the eye is where the game camera's is.
  Gravity flips inside (walking onto a wall) and snap turns change nothing,
  so no blinks. The view's direction is squared to the room's walls (the
  view area box's axis nearest the game camera's, whose eye stands in a
  corner 10 degrees off). The stick follows a camera at that eye looking
  at Mario, as a game camera there would (`publishCullView`), not the
  room's axes: `Mario::calcMoveDir` takes his ground's forward from the
  axes' right crossed with his up, and on a side wall his up is nearly
  that right, which turned both stick axes round on the left wall. In and out behind a blink (`view`), back to the facing from
  before. (Two earlier tries: the camera's own eye at the player's eyes put
  them 8 m over the room, looking level at the sky; the camera's view
  framed from its corner kept changing as the camera areas did, and came on
  only after the pipe's exit.)
- Level, in chosen zones (`GameScene`'s `kLevelZones`, stage and zone):
  the VR view holds a horizon there (`PORT_GX_CAMERA_LEVEL`, words 40-42)
  instead of following Mario's gravity everywhere. Two ways:
  - faces (`DiskGardenZone`, Good Egg's first planet, a disc with a pillar
    under it; `SoramameZone`, its bean planet and disc planetoid): a
    horizon for each face, the zone's up and its down. While his up is
    within about 25 degrees of a face's (|d| 0.9), its horizon; nearer the
    edge, on the disc's or a planet's own gravity (`DiskGravity`, which
    wraps round the rim, or a `PointGravity`), it blends over to his up
    (all his by |d| 0.5), so going round the edge turns with him, and the
    face he is on switches past |d| 0.7. On other gravity there (the
    pillar's `SegmentGravity`, a platform's parallel field) the face's
    horizon holds, so climbing doesn't tilt the world. Following the bean
    planet's point gravity leant the whole world near its ends.
  - entrance (`EggStarFlipPanelZone`, the flip panels' bent walkway): the
    up he had on first landing in the zone, held all through, not tilting
    at the bends. The gravity kinds
  are told apart by vtable (`gravityKind`; `PETARI_CAMLOG` logs the kind
  he stands in). In the zone a gravity change blinks only past 120
  degrees, not 45 (stepping over the disc's edge swings it 50-70 degrees
  at once), and the up trailing his far never blinks: the world turns.
- The small planet view comes only on a sphere's gravity (a
  `PointGravity`): the planet's radius is
  Mario's distance from its centre, taken as he stands on it. It holds
  while he is on other gravity near it (a pillar or platform on it) and
  ends once he stands under other gravity away from it, so it never
  changes mid-planetoid (`vr event: small planet` logs both). Its radius
  is Mario's distance from the centre, taken as he stands, so stepping up
  a planetoid's tiers (Good Egg's `c:00ca`, replay 20261107-125608 marks
  8-11) changes it: the rig eases from one to the next (`RigState::
  easedRadius`, 0.4 s half-life), where taking it at once dropped the
  whole planet in the view at each tier; far from it
  (a pipe or a launch star away) it ends at once, and with a teleport's
  blink the view changes at once too (it stayed shrunk until he landed,
  then zoomed in).
- Carried along a vine to the next planet (`Plant`;
  `port_vr_transit_begin_span` with its rail's ends,
  `PORT_GX_CAMERA_SPAN`, words 34-39): one zoom out to the whole path,
  eased from where the view was to the path's middle, the world shrunk
  until it is about 1.4 m long, its up and facing held; then one blink to
  Mario once he has landed (`span`), the next planet's view at once.
  Following him up the vine (as a launch star's flight, or as before, his
  gravity) swung the world round behind three blinks.
- A pipe's exit (`PORT_GX_CAMERA_TELEPORT`, Mario moved elsewhere at
  once) is a blink to him there, facing as the game camera does, as a new
  area is. It used to keep the facing from before the pipe, which could be anything there: out of Good Egg's walled room it
  was the one from before the room, behind a wall on the disc's underside
  (replay 20261106-214956, mark 1). It used to
  be measured from how fast gravity turned across Mario, which made small
  planets of a disc's rim and the corners between flat faces: on Good
  Egg's first planet it switched on and off as he walked.
  `PETARI_FLAT_DEMO=1` puts cutscenes back on the virtual screen
  (`PETARI_FLAT_TALK=1` conversations too). A launch star's own flight
  camera never sends the VR view away: it stays on Mario through the
  flight and until he is back on the ground.
- The giant screen (a switch on the VR settings panel, `giant_screen`)
  plays the whole game on a 16:9 virtual screen from the game's own camera
  instead of the VR view (the default at first start): 5.33 m wide,
  `screen_distance` away (4.5 m by default; a slider on the settings
  panel's Screen tab). The game draws its 16:9 picture
  squeezed into its 640x456 frame (the
  TV stretched it back out), so the screen's and the HUD panel's targets
  are 16:9 (2048x1152 and 1600x900). The screen's layer is mipmapped and
  asks the compositor for supersampling, since a distant screen shows
  fewer display pixels than it has texels.
- Stereoscopic 3D on the giant screen (`stereo_screen`, a switch on the
  settings panel): frames with a 3D camera are replayed twice into two
  screen targets, one for each eye, and go out as two quad layers with
  `XR_EYE_VISIBILITY_LEFT` and `_RIGHT` (both are published together once
  the right one is drawn, so the eyes never show different game frames).
  The Quest's compositor shows the two as one stereo quad with a swapchain
  for each eye. The two targets are `stereo_resolution` (0.8) times the
  single picture's size, 1638x922, drawn into the lower left part of the
  2048x1152 layer images and shown through the layers' image rectangles, so
  the compositor does the only scaling. Measured in the headset (Good Egg,
  app GPU time a frame): one picture 6.3 to 7.0 ms in play and 8.0 ms in the
  galaxy's opening shots; two at full size 10.6 and 13.2 ms (57 frames a
  second in the opening); two at 0.8 8.6 to 9.0 and 9.7 ms, 60 frames a
  second throughout.
  The replay keeps the game's camera, projection and viewports; the vertex
  shader shifts the 3D draws sideways in clip space by
  `a * min(C - w, m * w)`, with `w` the depth in front of the camera, which
  is the picture from a camera moved sideways with its frustum sheared to
  meet the other one's at depth `C`, the convergence. In distances between
  the player's eyes (the distance between the two eye poses the runtime
  reports), the two pictures then draw a point
  `stereo_far - stereo_depth * d / w` apart, `d` being Mario's depth:
  the farthest things `stereo_far` (0.95) behind the screen, the most the
  eyes can take, and Mario `stereo_depth` (1.75, "3D depth" on the settings
  panel) in front of that. So `a` is 0.95 eye distances and `C` is
  `d * stereo_depth / stereo_far`, following the camera with a 0.4 s
  half-life and jumping on cuts. A screen 4.5 m away leaves under a degree
  between itself and infinity, so a scene kept wholly behind it (the first
  version: 0.8 behind, Mario 0.52 before that) had hardly any depth; now
  Mario stands two metres in front of the screen and the foreground
  comes further out. Nothing is drawn more than 2.5 eye distances apart in
  front of the screen (`m`), 1.3 m from the player. The draws between the
  HUD markers are shifted as a whole to float in front of the scene they
  cover (`2 * stereo_depth - stereo_far` eye distances, at most the 2.5:
  1.3 m away), and widened by the shift so a fade still covers the picture;
  their scissor boxes move with them. The pointer's cursor (the draws
  between the pointer markers, inside the HUD's) is the exception while it
  points into the scene: floating with the HUD it stopped short of what it
  pointed at, and the eyes on the target saw it double. It gets the shift of
  the point under it instead, whose depth the game reports each frame
  (`port_vr_pointer_depth`: its own ray from the camera through the cursor
  against the map's collision, the far plane where it hits nothing), so it
  lies on the surface it points at. Only the map counts: over an enemy or
  a character it lies on the ground behind them.
  Skies are drawn at the far limit whatever their
  model's size. Other orthographic draws (post effects) are not shifted,
  screen-space texgens (water, heat haze) follow the
  shifted position, and each picture keeps its own EFB copies, as the
  VR view's eyes do.
- The app's space (screen, VR view, panels, controllers) is the runtime's
  LOCAL space moved to the head and turned to where it faces (about the
  vertical only) on the first tracked frame of each session, at launch and
  when the headset is put back on, and again when the player recentres
  (`XrEventDataReferenceSpaceChangePending` for LOCAL) or the head's pose
  jumps within a session's first five seconds (tracking settling after a
  wake-up). LOCAL alone can be stale when the game starts: launched right
  after the headset woke up, its origin was 2.15 m from the head, and the
  screen came up beside or behind the player.
- The HUD (coins, star bits, life meter, menus) sits on a transparent panel
  1 m in front of you.
- The first-person view appears on a large virtual screen. Changes
  between the two presentations fade through black.
- Scene changes from the VR view (into an Observatory dome and out, a
  galaxy's start) never show the virtual screen: the load's frames have
  no camera, and the renderer passes them over and keeps the last scene
  (`Renderer::setHoldForCamera`; the eyes are still drawn from the current
  head pose). It fades to black after 0.1 s of load, stays black until the
  new scene has settled for 0.3 s, and fades in on it in whichever
  presentation it wants. The picture of the last scene the game draws
  under the wipe (`SystemWipeHolder::drawGameScreenCapture`, flat: black
  but for the HUD) is skipped in the VR view. The boot is handled the
  same way: black from launch until the title has settled, then a fade
  in, where the title used to come up on the virtual screen first
  (`PETARI_SHOW_STRAP=1`: the screen from the start, with the strap
  screen). A fade dims the dark around the virtual screen too, and a
  fully black fade hides the screen.
- An observatory dome's galaxy choice is shown from the game camera, like
  the title and file select (`PORT_GX_CAMERA_MENU`): the dome round you,
  its view filling the HUD panel, so the pointer on the panel lands on
  the galaxy you aim at (`PETARI_FLAT_DOME=1`: on the virtual screen).
- The right Touch Plus controller is the Wii Remote pointer. In gameplay you
  aim it into the VR view to collect star bits, and the star bits you shoot
  leave from it. On menus it points at the HUD panel or the virtual screen.
- The headset refreshes at 120 Hz and the game runs at 60 Hz. With Meta's
  Application SpaceWarp the game's frames go to the headset with motion
  vectors, and the headset synthesizes the refresh in between: the world
  gliding past as the VR view follows Mario no longer shows each frame
  twice (a doubled, smeared look on grass and flowers). Without it (the
  `space_warp` setting) each game frame stays up for exactly two
  refreshes. The render resolution adapts to the GPU load (dynamic
  resolution), from 0.8 to 1.6 times the headset's recommended eye size.

## Status in detail

Working (played in the headset, and checked on it through the headless
runner described below):

- boot, title, file creation, prologue and gameplay; the save file is kept
  on the headset
- all 44 galaxies load and play (`tools/galaxy_tour.sh`), and 1,000 s of
  self-play in the observatory (`PETARI_WANDER`) runs without a crash and
  with memory flat
- the GX graphics pipeline, including TEV, Z textures and EFB copies, in
  GLES 3.2 with batched draws
- audio: the DSP mixer and streamed music, played through AAudio
- the prologue and ending movies (THP), with sound
- Wii Remote and Nunchuk emulation driven by Touch Plus, including tilt for
  the Star Ball and Ray surfing
- the VR view rig, HUD panel, virtual screen, giant screen, and culling
  against the headset's view

Known gaps:

- GPU time per eye: in the headset the old fixed 1428x1496 eye took
  4.3-5.5 ms in Gateway Galaxy (GPU at 456-640 MHz). At the GPU's lowest
  clock (285 MHz, headless) an eye takes 7.5 ms at 1428x1496, 9.5 ms at
  1680x1760 and 13.2 ms at 2184x2288; fixed foveation
  (`GL_QCOM_texture_foveated`) saves nothing measurable with this
  renderer. At 120 Hz each eye has one refresh (8.3 ms, including the
  compositor's 1-2.3 ms), which is what the dynamic resolution keeps to.
  In the headset, lying unworn on a desk (compositor 2.3 ms), Gateway
  Galaxy settles at 1.0-1.15 with the game at 59.5-60 fps and 0-7 late
  frames a second.
- Miis are not available (the console Mii database doesn't exist here). You
  pick an icon instead.
- The HOME menu is not implemented. The Meta button takes its place.
- The renderer cannot read the frame back to the game (`GXPeekARGB` and
  `GXPeekZ`). The sun's lens flare, which samples the frame, never shows.
  What the pointer is on is found by casting its ray against the level's
  collision instead.

## How it works

| Piece | Where | Notes |
|---|---|---|
| Game code | `decomp/` | Petari sources (CC0) with little-endian and 64-bit fixes and VR hooks, guarded by `TARGET_PC` / `__MWERKS__`; `git diff petari-base -- decomp` lists them |
| Memory | `platform/src/os/os_mem.cpp` | MEM1/MEM2 mapped at 0x80000000/0x90000000 in a reserved low 4 GB window; the game library loads at 0x98000000, so 32-bit pointers in data files stay valid |
| Data | `tools/cook/` | Offline conversion of RARC, J3D, KCL, BCSV, layouts, fonts, messages, particles and JAudio formats to little-endian. The few pieces of data the game's executable holds (the error screens' archive, the StoryEvent and GalaxyID tables) come from the player's `sys/main.dol` too (`dol_data.py`), loaded at boot by `platform/src/dvd/dol_data.cpp` |
| OS / SDK | `platform/src/{os,dvd,nand,input,sdk}` | Threads, alarms, interrupts, DVD, NAND saves, WPAD/KPAD, stubs |
| Graphics | `platform/src/gx/` | The GX FIFO is recorded per frame (`gx_recorder.cpp`) and replayed with generated GLSL (`gl_shadergen.cpp`, `gl_renderer.cpp`). Display lists are decoded once and reused while they and their vertex data are unchanged. Draws are batched through storage buffers. A worker thread prepares frames, and a compile thread plus an on-disk binary cache avoid shader stalls |
| Audio | `platform/src/audio/` | High-level emulation of the DSP mixer (AFC ADPCM, PCM, resampling, filters, volume ramps, FX delay lines). It renders one 80-sample sub-frame each time the game has updated the voices, as the console's DSP does: streamed music relies on following its voices that closely to loop. The game's audio blocks go into a ring that AAudio's callback drains at 48 kHz; the emulated audio interface starts a new block whenever about 32 ms remain queued, so the headset's audio clock paces the game's audio |
| Movies | `platform/src/sdk/thp_video.cpp` | Portable THP decoder (the SDK's is Broadway assembly). It writes Y/U/V straight into GX I8 textures, which the game's own TEV setup converts to RGB. 640x368 frames take about 1.7 ms on the Quest CPU. `tools/thp_test/` checks it on the PC |
| VR | `platform/src/xr/` | OpenXR app (`xr_app.cpp`), VR view rig (`vr_rig.cpp`), presentation (`vr_game.cpp`) |

The game records its camera, Mario's position and hints (whether the
VR view is allowed, and whether the pointer is on a menu) into the GX stream
from `GameScene::draw3D`. It also brackets `draw2D` with HUD markers, and
`GameSystem::draw` brackets what it draws over the scene the same way (the
save and error windows, the pointer's cursor, the system wipe: drawn into
the eyes' images instead, the save window covered the whole view out of
the pointer's reach). The renderer draws the perspective 3D scene through
each eye's VR matrices and sends the HUD draws to a separate panel.

In the VR view:

- The VR view holds Mario at its anchor, not the point the game camera
  watches: that point leads, trails or frames things for a camera 10-20 m
  away, while the VR eye sits a fixed distance from the anchor. Around the
  Dino Piranha's planet (Good Egg Galaxy, 840 units in radius) the
  watched point trailed Mario by up to 1000 units, through the planet,
  and the eye was inside the planet in 35% of a headless fight
  (`PETARI_CAMLOG`). The game says when to follow the watched point
  instead (`PORT_GX_CAMERA_CENTRE_PLAYER` off): a galaxy's opening shots,
  and event cameras watching a point over 2500 units from Mario (the
  VR view goes there and back behind blinks; not while a launch star
  carries Mario or until he lands after it). The game
  camera's own jump damping is replaced by the rig's: the pivot stays at
  the height Mario left the ground from (`PORT_GX_CAMERA_GROUNDED`) until
  he is 350 units above it. The world's up is smoothed less while it turns
  steadily (Mario running round a small planet), so it trails his gravity
  by at most about 12 degrees instead of 30-55, which had put the eye
  below his horizon.
- The game's letterbox bars (`CinemaFrame`, shown through a galaxy's whole
  opening) are left out of the VR view; the frame closing to black and
  opening from it becomes a fade of the whole view (`port_vr_wipe`).
- After a miss, Bowser's face closing the picture (`WipeKoopa`) is a fade
  of the whole view to black too (it closed as a flat layout on the HUD
  panel in front of the lit world). The lives left ticking down are drawn
  while the next scene loads, on frames without a camera, which the
  VR view passes over: `GameSequenceProgress::draw` marks those frames
  (`PORT_GX_MARK_HUD_OVER_BLACK`), and once the scene change is black the
  VR layer takes them after all (`Renderer::setTakeHudOverBlack`) and
  shows their 2D on the HUD panel over the black (`sHudOverBlack`).
- A comet mission's screen filter (`GalaxyCometScreenFilter`, a tint over
  the whole TV picture, darkest in the middle of its top) is left out of
  the VR view too: on the HUD panel it was a black patch in the middle of
  the view. On the virtual screen it is drawn as on a TV.
- On the giant screen no laser is drawn from the controller (the game's
  cursor is on the screen); it shows only while the ray is on one of the VR
  layer's own panels (`vr::setAimLength`) or the setup screen is up.
- In play (the game's pointer not on its 2D menus: no
  `PORT_GX_CAMERA_POINTER_UI`) the pointer only exists while the right grip
  is held (`vr::setPointerGrip`, on past 0.3, off under 0.2): released,
  `vr::pointerFromRay` reports the pointer off the screen,
  `port_vr_pointer_ray` and `port_vr_pointer_target_ray` give no ray and no
  laser is drawn, so nothing visible points and nothing invisible acts.
  Menus and the VR panels ignore the grip. The headless XR sim holds the
  grip unless `PETARI_XRSIM_GRIP` says otherwise.
- When level geometry hides Mario (a collision ray from the headset to him
  is blocked) and the game camera has a clear line to him (the same ray
  from its eye: where it is blocked too, the stage hides him on purpose,
  as inside Good Egg's glass tower, `ReverseGravityTowerZone`, and a hole
  there showed only the far side), the geometry between your eyes and him
  is dithered away (a `cutaway-off` camera tweak never does in its camera
  area, `cutaway` always does; the camera editor's *See through scenery*): a
  cone from each eye to Mario, plus a small sphere around the eye
  (`vr::setCutaway`). Shaders have a cutaway variant that is used only then,
  because its `discard` costs the GPU its early depth rejection (10-20% more
  GPU time while it is on).
- Star pointer targets, such as star bits, Pull Stars and enemies, are hit
  against the controller's aim ray in the game world
  (`port_vr_pointer_ray`), not the game camera's 2D cursor. The ray ends on
  the first map surface it meets, or as far past Mario as the original aims
  star bits past its camera (`MR::calcVrPointerAimEnd`); the laser is drawn
  that long (`port_vr_pointer_reach`). It ends sooner at the nearest star
  pointer target the game found pointed at the frame before (each target a
  visible actor checks, with its own radius: `MR::noteVrPointerTarget`, where
  the ray enters the target's sphere), and a target more than its radius
  plus the original's 60-unit depth margin behind that one is not pointed
  at, as the Wii's pointer depth (read from the drawn frame, models
  included) hid it. Map surfaces do not hide targets that way: the
  collision includes invisible walls. Shot star bits leave from the
  controller instead of from beside the game camera, which in the VR view
  is behind the player's head, and fly to the laser's end.
- The game draws its models through display lists, most of them strips of
  a few vertices (Good Egg Galaxy: about 18,000 draws in 500 list calls a
  frame). Decoding their vertices was most of the game thread's time. The
  recorder keeps each list's decoded vertices (`gx_recorder.cpp`, display
  list cache) and reuses them while the list's bytes, the vertex format
  state and the vertex array data it read are the same. The array data is
  checked with a hash, once per FIFO flush, so models the CPU deforms are
  decoded again. A list of draws alone is replayed without being parsed.
  The worker adds a draw that follows one with the same state to its batch
  without working the state out again. In Good Egg Galaxy (headless) the
  game thread went from 6-8 ms to about 4 ms a frame and the worker from
  about 5 ms to 2 ms; a frame is about 200 batches. `PETARI_DLCHECK=1`
  decodes every cached draw again and compares.
- A recorded frame ends at the flip that shows a new XFB, so when the game
  draws two of its frames within one retrace, both are in one recording
  (logged: `gx: recorded frame N holds 2 display copies`). Only the last
  is drawn: the worker drops what comes before the last display copy's
  frame. Replayed whole (until 2026-11-11), the second frame's clear quad
  painted the EFB clear colour (30,30,200 in the Observatory) over the
  first, whose geometry stood a little off (a recording has one game
  camera, the last), and the second frame's scene, drawn against that depth
  (the VR eyes leave the closing Z clear out), left whatever it drew a
  little further back in that colour: the VR view's occasional flashes of
  bright blue. `PETARI_ALL_FRAMES=1` draws them all again (A/B);
  `PETARI_GLITEMS_MULTI=1` logs such frames' items.
- Frame pacing (`renderFrame` in `xr_app.cpp`): the display runs at 120 Hz
  and the game's video retrace comes from the frame loop every second
  refresh (`port_vi_retrace`), so each 60 Hz game frame is shown for
  exactly two refreshes. The left eye of a game frame is rendered on the
  first refresh of a pair (its swapchain image stays acquired), the right
  eye on the second, and both images are released together; the set is
  submitted from the next refresh on, for two refreshes, while the other
  of two swapchain sets is rendered. Each refresh carries one eye of GPU
  work: the runtime holds the frame loop back when a refresh's work
  overruns it. And the compositor only ever gets a set whose two eyes are
  finished and show the same game frame: submitting each eye as it was
  rendered let late frames show the two eyes of different game frames.
  The game hands each frame to the renderer's worker as it is presented,
  and the per-frame buffers rotate between three sets
  (`Renderer::Impl::upload`), so neither preparation nor uploads wait for
  the GPU. At other refresh rates (thermal throttling drops to 72 Hz) both
  eyes are rendered every refresh and the game keeps a free-running
  59.94 Hz clock.
- The game's speed does not hang on the display's (`vi.cpp`): the 59.94 Hz
  clock keeps a due time for the next retrace even while the display times
  them. A display retrace on time (or a little early: the display's 60 Hz
  is a touch faster) raises it and sets the phase; when the display is more
  than a quarter of a frame late (a refresh missed: a GPU too slow, a
  Quest 2, a headset saving battery), the clock raises the retrace itself
  and keeps its own cadence, and the display's late one is skipped. The
  game stays at full speed and only the picture drops frames (before, each
  missed refresh delayed the game, which ran slow). The log reports
  `vi: the display fell behind` with the retraces the clock raised and the
  game's rate, every 10 s while it happens.
- Application SpaceWarp (`XR_FB_space_warp`, the `space_warp` setting, on
  by default at 120 Hz): the runtime runs the frame loop at 60 Hz; each
  frame renders both eyes plus, per eye, motion vectors (`GL_RGBA16F`) and
  depth (`GL_DEPTH24_STENCIL8`) at the size the runtime recommends, and the
  compositor synthesizes every other refresh from them. With it the doubled
  image goes away: at 120 Hz a frame shown on two refreshes of a
  low-persistence display is seen twice in the same place while the eye
  follows the world moving past, so everything the VR view scrolls looked
  smeared. Motion vectors are this frame's normalized device coordinates
  minus the last frame's for the point seen at each pixel, the head's
  motion included (as in Meta's samples). They are worked out from the
  scene's depth (`vr::renderMotion`): the game marks where its 3D scene is
  complete (`PORT_GX_MARK_SCENE_DEPTH`, before the image effects and the
  Z clear), and there the renderer copies the eye's depth and stencil at
  the motion vector size. A point is taken to stay put in the world while
  the rig and the head move; Mario's draws (between
  `PORT_GX_MARK_PLAYER_*`, in `MarioActor::draw` and the player decoration
  buffers) leave 1 in the stencil buffer, and those pixels move with his
  centre instead. The HUD panel and the virtual screen stay put in the
  room. Enemies and other objects that move on their own still move at 60
  frames a second (their pixels get the motion of the world around them).
  Frames after a rig jump, a change between the VR view and the virtual
  screen, or a warp of Mario are marked not to be extrapolated. The eyes
  always go to the same pair of swapchains: the compositor keeps its
  SpaceWarp state per eye swapchain, and alternating between two sets (as
  the paired refreshes do) made it start over every frame and synthesize
  nothing (VrApi `ASW=0`; `AppMVSource ... InitEyeTexDependentResource` in
  logcat every frame). With it working, VrApi shows `ASW=120, Type=App`.
  It does not save GPU time here: the game makes 60 frames a second and
  each was already rendered once (shown on two refreshes); the compositor's
  synthesis adds about 0.3-0.5 ms a refresh.
  `appSpaceDeltaPose` is the rig's motion (the room's pose in the world
  relative to the last frame's). Depth written for the far background
  stops just short of the far plane, so the compositor keeps the motion
  vectors given there.
- Dynamic resolution (`vr_game.cpp`): each eye renders into a target of
  the current scale, between 0.8 and the `resolution` setting (1.6 times
  the recommended size); the composite resamples it into swapchains of a
  fixed size (the setting, at most 1.25 times the recommended size, about
  the display's own density in the middle). Targets exactly the size
  rendered matter on this tiled GPU: rendering part of a larger target
  still loads and stores the whole of it in every render pass. The scale
  steps down when the frame loop misses refreshes in the VR view, or when
  GPU timer queries on the eyes come close to the refresh. Both ways it
  goes by a model ms = k * (fixed + scale^2): only the pixel part changes
  with the scale. The fixed share is learned from the scale's own changes
  (the cost just before and after one; logged as `vr: render cost`),
  starting from 60% at 1.0: on the Quest most of an eye's cost does not
  depend on its size, and taken as all pixels one heavy moment dropped the
  scale from 1.2 to 0.55 and it climbed back in small bites. Going up is
  judged on the last 3 s of readings (the last second of timer queries):
  the average scaled to the new size must fit 82% of the budget and the
  slowest the 92% limit, and a step measured in the last 4 s counts with
  its own time. After one fresh reading and 1.2 s it goes as far as fits,
  up to six steps; not for 4 s past a scale that missed refreshes. A
  scene change brings it down to 1.0 if it was above, and judges it afresh
  on the new scene once that fades in: the title had let it climb to 1.75,
  and the Observatory came up at that and missed 19 refreshes. Earlier
  rules waited for 24 readings (minutes from 0.5), held 20 s after misses,
  and judged on every reading since the last change, so once the scale
  stopped moving a heavy moment's readings held it down for good. Each
  step up is logged (`vr: render scale up`, with the time now and
  predicted).
- Direct rendering (`vr::setEyeImage`, `PETARI_DIRECT=0` turns it off):
  the eye swapchains have both eyes as the two layers of each image, and
  the VR view's multiview pass renders straight into the lower left of
  them at the render scale (`Renderer::createExternalTarget` /
  `attachColor`: depth of its own, the image as color; EFB copies
  normalize by the texture's size). The game's colours are sRGB-encoded
  values blended as on the console, so the pass runs with
  `GL_FRAMEBUFFER_SRGB_EXT` off and the images sample with
  `GL_SKIP_DECODE_EXT` (EFB copies read the bytes back as written);
  without `GL_EXT_sRGB_write_control` and `GL_EXT_texture_sRGB_decode` it
  stays off. renderEye then only draws the fade, vignette and wipe as a
  blend over the picture (`kDimFs`: dst * alpha + rgb in linear light, the
  same result as the composite's), then the controllers. The composite
  still serves the eye-by-eye paths (paired refreshes without SpaceWarp, a
  frame whose programs aren't ready), the room showing through,
  and scales above the swapchain's. The headless A/B (`PETARI_MV_AB=1`,
  `PETARI_MSAA=0`) matches the composite to within 2 levels. Quest 3,
  Observatory launch pad with the orb ahead, scale fixed at 1.0, 2026-11-03:
  composite 14.6 ms a frame (both eyes), direct 13.9-14.1. External
  targets clear their whole texture: clearing only the part rendered cost
  1 ms more on the Quest (14.9), and Mesa's llvmpipe corrupted its heap on
  a scissored clear of a multiview framebuffer. Rendering into the corner
  of a larger image still costs: 13.8 ms with a 1.25x swapchain against
  13.0 with one of the render size (foveation high in both).
- Where the Comet Observatory's GPU time goes (Quest 3, launch pad with
  the orb ahead, scale 1.0, 13.9 ms a frame for both eyes, ~40k draws;
  `PETARI_GLSWEEP` and `PETARI_NOCOPY`, 2026-11-03): the opaque scenery
  (the first 80% of the draws) 8.1 ms; each EFB copy in the middle of the
  eyes' pass about 0.7 ms (it stores both eyes' colour and depth and
  loads them back): Mario's shadow takes two (the shadow volumes' alpha,
  copied whole for a full-screen darkening, and his silhouette drawn into
  a 160x160 strip at the EFB's right edge and copied as the shadow
  texture; `CollisionShadow::drawAndCaptureTex`), the indirect objects
  one (`CaptureScreenDirector`, the whole picture as RGB565 before they
  draw). No copies at all: 11.6 ms; half-size copies save only 0.7 ms
  (the pass breaks are the cost, not the copies). No bloom, depth of
  field or heat haze in that view; the `screen_effects` setting leaves
  the last two out of the VR view anyway.
- The VR eyes keep their pass whole past Mario's shadow (`gpu::setShadowPrepass`,
  `gpu::setShadowFetch`; markers `PORT_GX_MARK_SHADOW_STRIP_*` and
  `PORT_GX_MARK_FETCH_*` in the decomp): his silhouette strip is drawn and
  copied in a small part target of its own (`EfbTarget::originX/Y`) before
  the eyes' pass starts, from the frame's clear instead of whatever the
  scene left in that corner; and the full-screen darkening reads the
  framebuffer's alpha (`GL_EXT_shader_framebuffer_fetch`, `ShaderUid::fetchTex`)
  instead of a copy of it. The same frame with both copies made as
  recorded (`PETARI_MV_AB=shadow`) is identical outside the HUD (whose
  edges differ in any A/B). Observatory orb view on the Quest 3 (scale
  1.0, foveation high): 13.1-13.3 ms a frame before, 11.0 after.
  On by default again since 2026-11-08: SpaceWarp's motion pass ends with
  the stencil test passing only Mario's tag (`GL_EQUAL`), and the eyes'
  pass set it back to `GL_ALWAYS` only at its first draw writing the tags;
  the outline, the first thing drawn in its target and writing no depth,
  failed it on the cleared stencil, so on the headset nothing of it was
  drawn (the desktop has no motion pass). The eyes now set the test at
  their start and the motion pass leaves it at `GL_ALWAYS`.
- Per-pass GPU time on the Quest: `adb shell ovrgpuprofiler -e com.galaxy.quest`
  (detailed mode, for apps started after it), start the app, then
  `ovrgpuprofiler -t 0.2` (a render stage trace: each surface, its bins and
  its binning / render / load / store / blit / preempt times); turn it off
  again with `ovrgpuprofiler -d`. The runtime's app GPU time includes the
  compositor preempting our passes, and sequential sweeps drift with the
  clocks, so this is the trustworthy breakdown. Observatory orb view, scale
  1.0, no MSAA, 2026-11-03, per frame: the eyes' main pass 10.8-12.2 ms of
  which binning 1.4, rendering 6.6, stores 0.3 and compositor preemption
  2.2-3.5; the indirect capture's copy 0.5; the pass's tail after it
  (mostly the SpaceWarp depth snapshot blit) 0.4-1.5; the HUD target
  (1600x900, three surfaces, with depth) and the balloon targets ~0.9; the
  controllers and laser in each eye ~0.45 (each loads the eye's depth).
  The ~37,500 GX draws already go out as ~370 batches (`PETARI_BATCHSTATS`),
  so draw count is not the floor: binning, preemption, the HUD and the
  snapshot are. The snapshot is now two small passes at its own size (depth
  by `gl_FragDepth`, the player tags by stencil indices) instead of a
  depth-stencil blit, which took 0.2 or 1.4 ms on alternate frames (0.44 ms
  for both eyes every frame now; the same average, without the spikes).
  Same frame against the blit (`PETARI_MV_AB=snap` with `PETARI_XRSIM_MV`;
  `PETARI_SNAP_BLIT=1` keeps the blit): identical depth; on the Quest the
  player tags match (~265 px a shot both ways). With 2x MSAA each eye's
  snapshot costs 0.6-0.8 ms either way (reading the depth resolves its
  samples), and the main pass renders in 36 bins instead of 18 (8.4 ms
  against 6.7; binning the same).
  Binning (the GPU's position-only pass over all geometry) was 1.45 ms;
  the vertex shader now reads the GX projection only where a position
  needs it (not for VR draws, whose fog alone uses it): 1.32 ms. Doubling
  the position's chain of reads (draw record, slot, matrix rows) as a test
  cost 0.26 ms more, so the rest (~1 ms) is the hardware binning ~120k
  triangles for both eyes, not our shader.
- Where the eyes' pass goes at scale 1.25 (Observatory spawn view, 2x MSAA,
  SpaceWarp, foveation medium, `ovrgpuprofiler -t` with render-stage
  metrics, 2026-11-11): app GPU about 16 ms a frame, the pass's rendering
  11-12 ms of it. It is bound by fragment shading: ~35 M fragments for both
  eyes (about 3.2 per pixel of each eye), ~106 ALU instructions each,
  shaders 75% busy, texture stalls under 2%. With the shaders' output
  replaced (`PETARI_GLVIS=red`, the TEV math dead) the rendering takes 6.6
  ms and 15 instructions a fragment, so the TEV is ~5 ms of it. Tried
  without gain: the TEV in floats instead of integers (bit-exact, 108
  instructions against 106: the compiler handles the integer math well),
  the per-draw registers and konsts pre-scaled on the CPU and the 8-bit
  masks only on register inputs (105).
  The fragment shaders read their state from storage buffers, and with
  those the Quest's driver tested depth only after shading: nothing was
  rejected early (the profiler's "LRZ pixels killed" stayed 0 whatever was
  turned off). Shaders that discard nothing and leave the depth alone now
  declare `layout(early_fragment_tests)` (the same results by definition;
  the alpha-tested, cutaway and Z texture ones keep late tests;
  `PETARI_LATE_Z=1` turns it off). The game's frame-start clear quad
  (`MainLoopFramework::clearEfb`: the clear colour, depth from a Z texture
  with the test ALWAYS) shaded the whole eye only to repeat the eyes' own
  clear; the VR eyes clear its colour instead (`gpu::setClearQuadFix`, the
  Dev tab's *Clear, not the clear quad*, `PETARI_CLEARQUAD=0|1`). Both
  together: 35 -> 21 M fragments, rendering 11.1 -> 9.2 ms, app GPU
  ~16.1 -> ~14.5 ms a frame. A depth prepass of the opaque draws
  (`gpu::setDepthPrepass`, Dev *Depth prepass*, `PETARI_PREPASS=0|1`; per
  stretch between EFB copies, the snapshot and Z clears; only draws that
  overwrite whatever they cover: LEQUAL with writes, no blending, all
  channels, no discard, no depth of their own; the vertex shaders declare
  `invariant gl_Position` so both programs place them alike) then lets the
  LRZ reject ~9.6 M pixels, but shades only 1.2 M fragments fewer and
  costs 0.8 ms more binning: 10.7 ms of rendering, slower. It stays off.
  `PETARI_MV_AB=prepass` renders the same frame without both and compares
  (identical outside the HUD and the laser, which differ in any A/B).
  Without SpaceWarp a profiler "frame" holds one eye (paired refreshes):
  compare SpaceWarp frames only with SpaceWarp frames.
- Fixed foveated rendering (`foveation`: off, low, medium (default),
  high): `XR_FB_foveation` on the eye swapchains (scaled bins, a level
  profile from `XR_FB_foveation_configuration`, applied with
  `xrUpdateSwapchainFB` whenever the setting changes), so it covers the
  direct pass. Orb view at 1.0: off 13.9-14.1 ms, high 13.0-13.3. That is
  little because the orb, the costly part, sits in the middle of the view.
  `GL_QCOM_texture_foveated` on our own eye targets (still set on them
  for the eye-by-eye paths) showed no change in detail and about 0.5 ms;
  setting the QCOM focal point on the swapchain images ourselves (on the
  part rendered, falloff scaled to it) did worse than the runtime's
  profile (13.4 vs 13.0 ms). `PETARI_NO_FOVEATION` leaves the extension
  off; `PETARI_VRSHOT_FULL` saves VR shots at full size (the coarse bins
  show at the edges). An earlier headless test found no
  gain, but it foveated a single-view target the game never renders the
  VR view into. A missed refresh counts only when the frame loop's own work
  was not late (it took under three quarters of the refresh) and the
  session has focus: in a play session the GPU needed 2.6-3.6 ms of the
  8.3 ms per eye, yet refreshes the CPU missed held the scale at 0.8-1.05.
  The GL timer undercounts on this tiler: VrApi puts the app at 10-14 ms
  of GPU per 60 Hz frame (both eyes) at scale 0.8-0.9 in the castle
  garden, the GPU 90-97% busy at its top clock (640 MHz), so the scale
  stays there. Most of an eye's cost does not depend on its size (the
  game's draws and EFB copies: headless, an eye takes about 9 ms at
  0.8x and 1.0x, 12 ms at 1.25x).
- The VR view goes to the compositor at its render size, as the lower
  left part of the swapchain image (`imageRect`): the compositor scales it
  to the display once, instead of after a bilinear pass in the app. The
  virtual screen still fills the whole image. Meta Quest Super Resolution
  (`XR_FB_composition_layer_settings`' quality sharpening on the eye
  layer) was tried and dropped (2026-11-04): no visible gain in the
  headset, as was AMD FidelityFX CAS in the composite before it.
- Passthrough around the giant screen (`passthrough`, off by default):
  Meta's `XR_FB_passthrough` (the manifest declares
  `com.oculus.feature.PASSTHROUGH`, without which the runtime does not list
  the extension). The feature and one reconstruction layer are made the
  first time the setting asks for them, and paused while it does not. While
  they run, the frame's first layer is the passthrough layer, and the eye
  layer goes out with `XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT`:
  around the screen the eye images are cleared to transparent black instead
  of the dark (premultiplied alpha; the laser and the skip ring blend into
  them as before), so the room shows there. The clear's alpha fades over
  0.3 s when the setting changes. The VR view's eye images are opaque. In
  the headless simulator a flat grey-green stands for the room. Measured
  in the headset (unworn, Good Egg on the giant screen, SpaceWarp on): the
  compositor's GPU time goes from 1.9 ms a refresh to 3.1-4.2 ms and the
  GPU from 65% to 82% busy; the game still shows 592-599 of its 600 frames
  in 10 s (597-600 without), with 6-22 refreshes missed instead of 0-6.
- The HUD panel (with the pause menu and dialogs) and the VR settings panel
  go to the compositor as quad layers of their own (`XrCompositionLayerQuad`,
  premultiplied, sRGB; `vr::uiLayer`), as Meta recommends for text: sampled
  once, at full sharpness whatever the eye images' render size. With Super
  Resolution they had been drawn into the eye image at render size and
  lost about a third of their pixels. The HUD's layer only goes out while
  the game draws something into it (a layer costs the compositor its area
  on every refresh), and the settings panel draws the pointer's reticle into
  its own image (the laser, in the eye layer, is under it).
  `PETARI_XRSIM_LAYERS=1` does the same in the headless simulator.
- The screen's 3D pictures (the giant screen's gameplay) have a render
  scale of their own, moved by the same rules as the eyes' (and by the
  runtime's counters only): from 1 (2048x1152) down to three quarters of
  `min_resolution`. A smaller picture is drawn into a target of exactly
  its size and goes into the lower left part of the screen layer's image,
  shown through the layer's image rectangle, as the stereo pair's pictures
  are (each `stereo_resolution` times the scaled size). Frames without a
  3D camera (menus, movies) stay at the full size. Each of the two scales
  is judged afresh when the presentation changes.
  `PETARI_FIXED_SCALE` holds whichever is in use.
- The dynamic resolution reads Meta's performance counters
  (`XR_META_performance_metrics`: the app's and the compositor's GPU time,
  the GPU's utilization) when the runtime has them, and judges the eyes by
  them instead of GL timer queries, which miss the tiler's resolves (the
  user's session: timer 3.3-3.9 ms an eye at scale 0.8-0.95 while refreshes
  were missed). An eye's budget is the refresh minus the compositor's GPU
  time; the scale goes down past 92% of it and up to what is predicted to
  stay under 82%. The counters are logged every 10 s
  (`vr: runtime counters`). `min_resolution` (0.8) is the floor; headless
  (`PETARI_FIXED_SCALE`, Good Egg start), a frame costs 17.4 ms of GPU at
  0.8, 23.2 at 1.0, 27.0 at 1.1 and 32.5 at 1.25.
- The `msaa` setting (on by default;
  `PETARI_MSAA=0|2|4` overrides it) gives the VR view's eye targets 2x
  MSAA. They render to their textures multisampled
  (`GL_EXT_multisampled_render_to_texture2` eye by eye,
  `GL_OVR_multiview_multisampled_render_to_texture` with multiview): the
  samples stay in tile memory and are resolved into the textures as each
  render pass ends, so EFB copies, SpaceWarp's depth snapshot and the
  composite read resolved pictures, at no extra bandwidth. GPUs without
  the first (desktop) get multisampled renderbuffers resolved by blits
  (`PETARI_MSAA_BLIT=1` forces them for tests); never on Android. The HUD,
  the screen's pictures and the copies stay single-sampled. The samples
  do not outlive a pass: after an EFB copy each pixel goes on with one
  sample's depth. Good Egg draws its sky after two mid-frame copies, and
  the sky then filled whole edge pixels or none of them (the edges came
  out blended with the clear colour or not at all), so MSAA eyes draw the
  sky sections just before the first copy (`PETARI_SKY_FIRST=0` turns it
  off; without MSAA the picture is the same). Draws after a copy that lie
  on earlier geometry (decals, second passes) still lose a few whole
  pixels where per-sample depth meets the reloaded depth (about 70 an eye
  in Good Egg, a one-pixel line on Mario's overalls). Cost (Quest 3,
  Observatory orb view, foveation high, 2026-11-03): 11.0 -> 12.7 ms a
  frame at scale 1.0, 9.4 -> 10.5 at 0.7, and 10.25 -> 12.45 with no EFB
  copies at all: not the pass breaks but twice the samples, so about twice
  the bins, each drawing every batch that touches it (the view has ~40k
  draws). Each pass break costs more with MSAA (framebuffer fetch saves
  1.7 ms there against 0.75 without).
  The Quest 3's driver leaves a pass that resumes such a target after a
  break unresolved for anything that reads the textures on the GPU
  (sampling, blits, the compositor): they keep the picture as it was at
  the break, so whatever is drawn after an EFB copy never reached the
  headset. With the shadow's darkening copied (`dev_shadow_fetch` off) the
  copy comes early and Mario, the fountain at the launch star and most
  small objects were missing; with the defaults, whatever followed the
  indirect capture and SpaceWarp's snapshot. Once a texture has been
  rendered to multisampled in a frame, nothing drawn into it afterwards
  reaches the GPU's readers, through the multisampled framebuffer or a
  plain one (only a `glReadPixels` makes it, by the CPU: a GPU blit or
  copy of the same pixel or a `glFinish` does not). The read (into a
  buffer object, 2026-11-11, 9342b7d) made the CPU wait for the GPU every
  frame: the frame loop ran late (150-600 refreshes missed in 10 s) and
  the dynamic resolution fell to 0.5 with the GPU three quarters busy. So
  a frame that draws into the eyes after a break (an EFB copy, the HUD's
  or a balloon's target, SpaceWarp's snapshot) is drawn single-sampled
  from its start (`EfbTarget::msaaOff`, `ssFbo`: a plain framebuffer of the
  same textures); the others keep MSAA. With the defaults that is rare
  (the Observatory: 1 frame in 600; with `dev_shadow_fetch` off, every
  frame). Logged every 10 s (`gl: N of M MSAA eye renders single-sampled`).
  Our own
  read-backs (vrshots, the copy dumps, the probe) always saw the right
  picture, which is why the bug hid from every earlier test: system
  screenshots (`OSSHOTS` in `tools/headset.sh`) show what the headset does.
  `PETARI_MV_AB=noaa` compares a capture against the same frame without
  MSAA (`<shot>_ref.png`). `PETARI_MV_AB=shadow` compares it against the
  same frame with multiview and the EFB copies the shadow paths leave out
  made as recorded (`gpu::gCopiesAsRecorded`).
- The app asks for Meta's SustainedHigh CPU and GPU level range
  (`XR_EXT_performance_settings`, the `high_clocks` setting). Without it
  the system ran the CPU at level 2 (1.38 GHz) in gameplay. It also queries
  Meta's recommended eye size each frame (`XR_META_recommended_layer_resolution`,
  Meta's dynamic resolution for native apps; logged as `vr: runtime
  recommends ...`), which the runtime requires before it grants GPU level 5;
  the clock was already at the GPU's top, 640 MHz, in gameplay. The
  recommendation itself (the swapchain's maximum while the GPU was 95%
  busy) is not followed.
- Characters are lit as seen from the headset: the game's actor lights are
  mostly "FollowCamera" lights, placed in view space, and the rim light
  (`GX_LIGHT2`, alpha channel) sits on the camera. Lit from the game
  camera, a face seen from the front in the VR view took the rim across it
  and looked white. `LightFunction` places those lights relative to the
  headset while the VR view is shown (`port_vr_cull_view`), and the vertex
  shader moves any remaining light at the view space origin to the eye.
- A dome's galaxy choice is shown from the game camera as the file select
  is (`PORT_GX_CAMERA_MENU` with `PORT_GX_CAMERA_DOME`). The galaxies are
  picked with the controller's 3D ray (`port_vr_pointer_target_ray`, the
  ray taken back through the menu view into the world) while the 2D
  cursor stays on the HUD panel for the back button and the yes/no prompt
  (held at the panel's edge when the ray misses it, so the game keeps
  testing its targets). The galaxies' name plates hang in the room at
  their galaxies, as the talk balloons do (8 balloon panels now).
- The first-person view is shown on the virtual screen.
- A galaxy's scenario select (Mario flying to the galaxy, then its stars
  to choose from; while `ScenarioSelectScene::isExecForeground`) is a scene
  of its own drawn over the game's, 2D and 3D with a camera of its own. It
  hands the VR layer that camera (`PORT_GX_CAMERA_SCENARIO` with `MENU`,
  the watched point at the stars' depth, the focal length) in its `draw`,
  before its draws (a frame's first camera applies to the draws after it;
  sent from `calcViewAndEntry` it came too late, and the stars were drawn
  flat, the same in both eyes, which the headset's asymmetric eye
  projections put apart). The scene beneath sends none while the stars
  are being chosen (`isScenarioSelecting`); once one is, the galaxy's
  opening shots under the leaving layout are its again. It is shown from
  that camera as the file select is: its stars in front of you, its 2D
  between HUD markers on the HUD panel. Its backdrop, a flat picture,
  showed as a rectangle with edges in the VR view: there the
  Observatory dome's sky (`AstroDomeSkyA`, stationed for it) goes all
  round instead, its zenith ahead, drawn first from a draw buffer of its
  own between sky markers, in its own colours
  (`ScenarioSelectScene::drawVrSky`).
  `PETARI_FLAT_SCENARIO=1` puts it all on the virtual screen. It is
  drawn over the
  scene's fade, closed while it is up, and the VR layer draws fades over
  the whole view: the scene controller reports that fade covered
  (`port_vr_wipe_covered`) before drawing the scenario select, whose own
  wipes still count.
- Switching between the VR view and the virtual screen waits until the
  wish has held 0.3 s, and the VR view goes dark while a frame has no
  camera: scene changes (entering a terrace, the title's start) had single
  frames without one that flashed the virtual screen.
- So are launch and sling star flights (from the launch until the star lets
  go of Mario) and trips through pipes: the objects report themselves with
  `port_vr_transit_begin`. The game camera frames those on its own terms. A
  flight crosses space faster than the VR view follows, while the world
  turned with the gravity of each planet on the way, and for a pipe the
  camera pulls back to show the whole planet, which put the viewer inside
  it.
- Screen wipes (fades, and the ring that closes on Mario) cover the whole
  view instead of the HUD panel, always in black (the game's white fade,
  Mario launching from a dome into a galaxy's star select, filled the
  whole view with white). A camera cut's cover (`CameraCover`: a picture
  of the frame before the cut, drawn flat over a few frames) is skipped in
  the VR view, which blinks for cuts itself; on the HUD panel it flashed
  like the virtual screen. A closed one leaves a marker in the frame
  (`PORT_GX_MARK_WIPE`): the HUD drawn before it is erased (it is under
  the wipe), and what is drawn after it (the save prompt on returning from
  a galaxy, over a fade to black) keeps the HUD panel and the laser lit and
  the virtual screen shown (`Renderer::drawsOverWipe`); both were dark, and
  the save had to be done blind.
- Water and heat haze sample a capture of the screen where each surface
  lands on it. The renderer recognises those texture coordinates (they
  match the game camera's projection) and uses the eye's screen position
  instead, since in VR the capture holds that eye's view. Each eye keeps
  its own EFB copies, keyed by destination address like texture memory,
  so effects that read the previous frame's capture (the crystals Toads
  are trapped in) see that eye's last view.
- Environment maps (J3D's Envmap texgens: shiny gems, metal) are looked up
  from the game camera's view of each normal, computed once on the CPU,
  so both eyes saw the same reflection, painted on at the surface's depth
  (the red gem in Good Egg's rocks). The renderer recognises them (a
  normal's 2x4 matrix that, with the position matrix's rotation undone,
  keeps to the view's xy; `Builder::envTexGens`) and in the VR view the
  shader swaps in the normal of the eye's own reflected ray, so each eye
  gets its highlight, and it moves with the head.
- Skies are modelled around the game camera, which in the VR view is
  metres from your eyes; the game marks their draws and the renderer draws
  them around the eye, at the far plane.
- The game pauses whenever the headset session loses input focus (headset
  off, or the system menu open), and returning opens its pause menu.
- Holding A skips cutscenes (`platform/src/port/cutscene_skip.cpp`).
  `GameScene::update` reports which kind is running. Movies, the galaxy
  intro camera and the fly-in take the request through their own skip
  paths. Other cutscenes (DemoDirector demos) have no general way to end
  early, so the game logic runs fast-forward, undrawn and muted, with A
  pressed for text boxes: held for two updates, released for one.
  Cutscene dialogue (`TalkStateEvent`) turns a page only while A is held on
  from the update before, so the earlier press on alternate updates never
  got through a talk: the fast-forward gave up after 10,800 updates (about
  8 s of a dark view ignoring the buttons) and the talk went on as before.
  A yes/no choice stops it (`YesNoController`). The VR layer draws the hold
  ring and dims the view while this runs. A scene change stops it too
  (`GameSystemSceneController::isChangingScene`, `port_skip_scene_change`):
  fast-forwarded through Mario's jump out of a dome into the star select,
  the game stopped for good. The next part of a scene is skipped on only
  while A has been held since the skip without a break; a new press (the
  one confirming a galaxy right after a lecture was skipped) is the
  player's own.
- The setup screen (`vr_setup.cpp`): without converted game files in the
  folder chosen before (`game_path`) or in the app's own `files/game`, the
  app does not boot the game but shows a panel listing the folders on the
  headset that hold them. A thread searches the app's own storage folder
  and, with Android's all files access (`MANAGE_EXTERNAL_STORAGE`, asked
  for through JNI in `xr_app.cpp`), the shared storage four levels deep.
  A folder counts when it has `sys/fst.bin` and `files/`, and is converted
  when `files/ObjectData/Coin.arc` starts `CRAR` (the disc's own archives
  are Yaz0). Picking one saves `game_path` and boots the game from it.
- The disc's region (`port_dvd_identify` in `dvd.cpp`): each region's disc
  keeps its texts and translated layouts in language folders of its own
  (`EuEnglish`, `UsEnglish`, `JpJapanese`, `KrKorean`...), and the game
  picks the folder from the disc's game code and the console's language
  (`Language.cpp`, whose table the port indexes by the code in low memory
  instead of the Korean build's fixed row). The port reads the region off
  those folders in the disc's file table (`sys/fst.bin`, which every
  conversion has and every file lookup goes through), puts the matching
  code (`RMGP01`, `RMGE01`...) at 0x80000000 and answers `SCGetLanguage`
  with a language that disc has: the one of the `language` setting when the
  disc has its texts (the European disc: English, French, German, Spanish,
  Italian; the American one: English, French, Spanish), otherwise the
  disc's first. The game reads it once, when `GameSystemObjHolder` is made,
  so a change on the settings panel shows at the next start. (The European
  disc's `EuDutch` folder holds the English texts again: not offered.) With
  a wrong code the game asks for another region's folder and stops at its
  first text archive (`FileRipper`: "File isn't exist").
  The European and American discs' other files are the same but for a few
  object placements (Gusty Garden, Rolling Gizmo) and the wording of the
  texts. A folder whose file table names none of those text folders, or
  whose copy lacks the texts, shows as "Unknown disc" on the setup screen.
- Every save file can be played with Mario or Luigi from the start
  (`FileSelector::isUserFileAppearLuigi`): the Mario/Luigi switch the game
  shows once Mario has finished it is on every file's start screen.
- The camera's turns (`invert_camera`, on by default): the game moves its
  camera round Mario the way the D-pad is pressed, so the view turns the
  other way. With the setting, `CameraLocalUtil`'s two tests of the D-pad
  for the camera swap sides (so do the two arrows of the camera guide,
  `CameraInfo`), and the VR view's snap turn takes the other sign: pushing
  the right stick right turns the view to the right. Pages and menus read
  the D-pad themselves and keep their sides.
- The settings (`petari_vr.ini`): one table in `vr_game.cpp`
  (`vr::Setting`: key, range, default, how to read and change it) serves
  the file's loader and the settings panel (`vr_settings.cpp`), whose four
  tabs are tables of rows over those keys (a switch, a stepper or a
  slider). The panel writes only the lines of the settings changed on it.

## Development tools

How to write and run tests (scenarios, milestones, scripted input, the
headset runner) is in [TESTING.md](TESTING.md). This section is the
reference. Times in the variables below are time specs:
`[<anchor>+]<seconds>`, seconds since boot or after a test milestone
(`play+2`; `port/test_director.h`).

`tools/run_headless.sh <seconds> [--no-push]` pushes the build and boots it
from an adb shell, without VR. It saves PNG captures to
`/data/local/tmp/petari/shots` and symbolises crashes. Behaviour is
controlled with environment variables:

| Variable | Effect |
|---|---|
| `PETARI_INPUT` | Scripted controller input, e.g. `"play+1-6:SY=1,play+7:A"` (entries `<spec>[-<t1>]:<item>\|...`). Items are `A B 1 2 PLUS MINUS HOME Z C UP DOWN LEFT RIGHT SPIN SX= SY= PX= PY= PITCH= ROLL=` |
| `PETARI_BOOT=1` | Drive controller 0 through the title and file 1 (`2`: file 2; `x,y`: that pointer position) into the game, by milestones; stops at `play1` |
| `PETARI_EXIT_AT=spec` | End the run then (headless) or close the app (headset), e.g. `play+20`, after logging the milestones |
| `PETARI_VRSET="key=v;..."` | VR settings over the settings file's (e.g. `giant_screen=0;msaa=0`), not written back |
| `PETARI_SHOT_MS`, `PETARI_SHOT_FROM=spec` | Capture interval (default 2000); first capture at the spec, none before it (e.g. `play`) |
| `PETARI_VRTEST`, `PETARI_VRHEAD="x,y,z,yaw,pitch"`, `PETARI_VRSIZE=WxH[,WxH...]`, `PETARI_FOVEATE=gain[,gain...]` | Also render the frame through the VR rig; time an eye at each size (and with fixed foveation at each gain, 0 = none) |
| `PETARI_GLSTEPS=a,b,...`, `PETARI_GLITEMS=n`, `PETARI_DUMP=n`, `PETARI_COPYDUMP=dir`, `PETARI_COPYDUMP_EYE=1` | Partial renders (also of the VR test view), batch list of every nth prepared frame (1: all; markers, depth state and the player tag per batch), register dump with the first n textures (default 16), EFB copies as PNGs (of the left eye with `PETARI_COPYDUMP_EYE`) |
| `PETARI_STAGE="Galaxy[:scenario]"` | Enter that galaxy two seconds into ordinary gameplay (e.g. `HeavensDoorGalaxy:1`; `@EggStarGalaxy` goes through its scenario select, as a dome does, which the plain form runs hidden); `tools/galaxy_tour.sh` runs a list of galaxies and collects captures and crash reports in `out/tour/` |
| `PETARI_LOCKSTEP_FROM=spec`, `PETARI_LOCKSTEP_SHOT=n` | Headless with `PETARI_XRSIM`: from the spec on (after the first capture), the game advances one frame per simulated headset frame (both on a 60 Hz clock, `port_vi_lockstep`), however slowly the pictures render, so motion (the VR view's follow, flights, blinks) reads as in the headset, and `PETARI_INPUT` and the test clock run on game time from then; every n frames (6) one is saved as `shots/lock_NNNNN_xr.png` |
| `PETARI_RECORD=<folder>`, `PETARI_REPLAY=<folder>`, `PETARI_REPLAY_MARK_AT=spec`, `PETARI_REPLAY_LEAD=s` | Replays (`port/replay.h`; TESTING.md, Replays): record a tape of what the game reads each frame (with the saves and settings it began with), or play one back; a test mark; the `leadN` milestones' lead before each mark (5 s). The headset records each session itself (`record_replays`) |
| `PETARI_FAST_UNTIL=spec` | Headless: until then the game runs unbound, a retrace as soon as each frame is done (`port_vi_fast`), nothing drawn, the clock on game time; then on as usual from that time. Replays reach their marks this way |
| `PETARI_MOVIE=n` | Play movie n (0 = PrologueA .. 6 = EndingB) two seconds into gameplay in a stage with a movie player (the castle garden or the observatory) |
| `PETARI_NERVES=N`, `PETARI_THREADS=1` | Trace N state-machine transitions; dump emulated threads at exit |
| `PETARI_WANDER=s` | From s seconds on, play by itself (pseudo-random stick, jumps, spins, crouches) for soak tests. The runner logs its memory use every 30 s |
| `PETARI_GLSWEEP="t0,period,steps[,from,to]"` | Perf bisection: from t0 s, every `period` s the frame stops after a growing share of its draws (from `from` to `to`, 0-1); each step logged, read with the runtime counters |
| `PETARI_NOCOPY=1` / `=f<n>` | Skip the frame's EFB copies (all, or only copy format n: 4 RGB565, 7 A8) |
| `PETARI_BATCHSTATS=n` | Every nth frame: GX draws, GL batches, shader keys, vertices and indices, and what ended each batch (logged as `batches:`; Observatory orb view: ~37,500 GX draws in ~370 batches, ~190k vertices) |
| `PETARI_GLDEBUG=1` | Headset: a GL debug context; the driver's errors and warnings go to the log (the first 200) |
| `PETARI_SHADOW_DUMP_AT=<time spec>` | The Dev panel's *Dump the shadow's copies* then (headset: into `shadowdump/<n>/` beside the log, `PETARI_SHADOW_DUMP_COUNT` dumps half a second apart; desktop: `./shadowdump`), with each outline draw's GL state and what it left logged |
| `PETARI_GLITEMS_FROM=n`, `PETARI_GLITEMS_TO=n` | With `PETARI_GLITEMS`: only the frames numbered within |
| `PETARI_GLITEMS_STATE=1` | With `PETARI_GLITEMS`: each batch's material, ambient and light 0 colours, TEV registers and konst 0 |
| `PETARI_GLITEMS_MULTI=1` | The items of the first three recorded frames holding more than one of the game's frames |
| `PETARI_ALL_FRAMES=1` | Draw every game frame a recording holds, not only the last (the old behaviour: A/B of the blue flashes) |
| `PETARI_LATE_Z=1` | No `early_fragment_tests` in the fragment shaders (A/B of the early depth tests) |
| `PETARI_PREPASS=0\|1` | The VR eyes' depth prepass off / on, over the Dev switch |
| `PETARI_CLEARQUAD=0\|1` | The game's clear quad drawn / turned into a clear in the VR eyes, over the Dev switch |
| `PETARI_MSAA_PROBE=1` | At start, test whether a multisampled target's depth outlives a render pass break, for each way of attaching it (logged; on the Quest 3 all keep it) |
| `PETARI_NO_FETCH=1` | No framebuffer fetch: Mario's shadow darkening reads a copy of the frame's alpha, as recorded |
| `PETARI_COPYSCALE=f` | The eyes' EFB copies at f of their size |
| `PETARI_DIRECT=0` | Composite the VR view into the eye images instead of rendering it straight into them |
| `PETARI_NO_FOVEATION=1` | Leave `XR_FB_foveation` off (the eye swapchains made without it) |
| `PETARI_VRSHOT_FULL=1` | VR shots (`PETARI_VRSHOT_MS`) at full size instead of half |
| `PETARI_FOVEA="fx,fy,gain,area"` | `GL_QCOM_texture_foveated` parameters for every layer of the eye targets (eye-by-eye paths) |
| `PETARI_NO_BLOOM=1` | Keep the game's bloom off (perf comparisons) |
| `PETARI_XRSIM=1`, `PETARI_XRHEAD="yaw,pitch"` | Run the headset presentation (`vr_game.cpp`) with two simulated eyes and save both swapchain images side by side (`frame_NNN_xr.png`) |
| `PETARI_XRSIM_MV=1` | With `PETARI_XRSIM`, render SpaceWarp's motion vectors and depth too and save the left eye's as `frame_NNN_xr_mv.png` (red/green: horizontal/vertical motion around grey, 1/40 of the view per frame saturates; blue: 0 world, 128 fixed in the room, 255 Mario), with their average per kind of pixel in the log |
| `PETARI_VRLIGHT_OFF=1` | Light the characters from the game camera in VR as the console did (no headset-relative lights; for A/B captures) |
| `PETARI_XRSIM_FPS=72`, `PETARI_PERFLOG=1` | Keep rendering the simulated headset view at that rate after the first capture; log game and renderer frame times every 10 s (the app logs them in the headset too whenever the game drops below 58 fps) |
| `PETARI_CUTTEST=1` | Keep the VR cutaway on and three times as wide, so it shows in captures |
| `PETARI_WAV=path`, `PETARI_AUDIOLOG=1` | Record the game's audio; log audio pacing every 10 s (otherwise only late blocks and underruns are logged, in the headset too) |
| `PETARI_SELOG=1`, `PETARI_DSPLOG=1` | Log each sound effect's start and end (and those still running long after their stop); list the DSP voices playing once a second |
| `PETARI_SETEST="t0-t1:NAME:volume:fx;..."` | Play a level sound (e.g. `SE_SM_LV_RABBIT_RUS_HOLE:100:60`) on Mario each frame from t0 to t1 (a range spec, e.g. `play+1-4`), as an actor near him would |
| `PETARI_WARP="spec:x,y,z;..."` | Put Mario at those world positions at each spec (zone placements are rotated: `MR::makeMtxTR` order) |
| `PETARI_SWITCH="spec:id;..."` | Turn on global stage switch `id` (1000 and up, as placements number them) at the spec, e.g. `104:1125` opens the Luma's cage on Gateway Galaxy's small planet; `t:Zone/id` turns on switch `id` of that zone, e.g. `102:HeavensDoorInsideZone/0` opens the Grand Star's cage |
| `PETARI_POSLOG=1` | Log the player's position (and whether on the ground) once a second |
| `PETARI_CAMLOG=1` | Log the active game camera (kind, type, chunk), where it watches, its up and how far that is from Mario's, and where the VR eye is relative to the player twice a second and on camera changes; "blocked" when map geometry lies between the player and the eye |
| `PETARI_CUBEDUMP=1` | Log the stage's camera areas within 30000 units of Mario once he is in one (id, zone and its name, camera type, centre, size), then each camera area he goes into: for choosing areas and zones for `GameScene`'s tables (towers, fixed views, level zones) |
| `PETARI_STARBITS="spec:n"` | Give Mario n star bits at the spec (to test shooting them) |
| `PETARI_XRSIM_BUDGET=ms` | GPU time allowed per eye in `PETARI_XRSIM`, to exercise the dynamic resolution (without it the scale stays at 1) |
| `PETARI_XRSIM_SWAPSCALE=s` | Size of `PETARI_XRSIM`'s swapchain images relative to the recommended eye size (default the `resolution` setting, at most 1.25), e.g. larger than the render size to time the composite's scaling |
| `PETARI_FIXED_SCALE="t:scale;..."` | Hold the VR render scale at each value from t s after boot on (instead of the dynamic resolution), to time the eyes at each scale; also read from `petari_debug.env` |
| `PETARI_XRSIM_LAYERS=1` | In `PETARI_XRSIM`, send the HUD and settings panels out as UI layers as the headset does, and composite their images into the captures in the compositor's stead |
| `PETARI_XRSIM_TURN="t:dir;..."` | In `PETARI_XRSIM`, snap-turn the VR view at time spec t (docs/TESTING.md) (the right stick in the headset; dir 1 right, -1 left) |
| `PETARI_XRSIM_STEPS=n`, `PETARI_XRSIM_SMALL=1`, `PETARI_RIGLOG=1` | Display frames simulated per `PETARI_XRSIM` capture (default 40; 1 with `PETARI_XRSIM_FPS` for a continuous sequence); save only the left eye at half size; log VR view rig jumps and fast turns |
| `PETARI_ASYNC=1`, `PETARI_NOCOPY=1` | Use the worker-thread renderer path; perf experiments |
| `PETARI_DLCHECK=1`, `PETARI_NODLCACHE=1` | Decode every draw the display list cache supplies as well and log any difference; turn the cache off |
| `PETARI_XRSIM_AIM="t0-t1:x,y,z[:A];..."`, `PETARI_VRINI=path` | Aim the simulated controller at stage point x,y,z over a time range (`12-13`, `play+6-7`; only on rendered frames, so with `PETARI_XRSIM_FPS`), holding A with `:A` (to work the VR settings panel); the settings file `PETARI_XRSIM` reads and the panel writes |
| `PETARI_PANELLOG=1` | Log the stage point of every control of the VR settings panel (tab by tab), to aim at with `PETARI_XRSIM_AIM` |
| `PETARI_LANGUAGE=name` | The game's language (`french`, `spanish`...) instead of the `language` setting, which the headless runner reads too late (with `PETARI_VRINI`, after the game has started) |

The VR app takes the same variables from `petari_debug.env` (`NAME=value`
lines) next to the game data, in
`/sdcard/Android/data/com.galaxy.quest/files/`, when that file exists:
`PETARI_INPUT` then scripts the controllers from boot, and
`PETARI_SAVE_DIR=<dir>` keeps a test away from the player's saves (files
copied there with adb need `chmod -R 777`, or the game hangs on a black
screen after the strap warning, unable to read them), and
`PETARI_VRSHOT_MS=<ms>` saves both eyes of the headset's picture every
that many ms to `vrshots/` (the headset's own screenshots don't show the
app), with SpaceWarp the left eye's motion vectors as `_mv.png` next to
each, and the virtual screen's layers as `_screen.png` (`_screenL.png` and
`_screenR.png` for a stereo pair). With the proximity sensor overridden (`metavr device proximity
--disable`) a session runs without anyone wearing the headset, as long as
the headset is unlocked. Delete the file afterwards.

Other helpers:

- `tools/pnginfo.py`: capture summary and half-size copies.
- `tools/contact_sheet.py out.png <columns> <png>...`: tiles captures, such as a galaxy tour's, into one image.
- `tools/symbolize_data.py`: map addresses to symbols.
- `tools/find_ptr_casts.py`: find hidden 64-bit pointer truncations.
