# Controls (Meta Quest Touch Plus)

The game still sees a Wii Remote with a Nunchuk attached. The Touch Plus
controllers are mapped onto them like this. The mapping lives in
`updateInput()` in `platform/src/xr/xr_app.cpp`.

| Touch Plus | Wii | In Super Mario Galaxy |
|---|---|---|
| Left thumbstick | Nunchuk stick | Move |
| **A** | A | Jump, talk, confirm. Hold to skip a cutscene or a dialogue |
| **B** | Shake the Remote | Spin |
| **Y** | Shake the Remote | Spin |
| Flick the right controller | Shake the Remote | Spin |
| Flick the left controller | Shake the Nunchuk | Spin, keeping the pointer steady |
| Right trigger | B | Shoot star bits, back/cancel in menus |
| Right controller aim | Pointer | Collect star bits, grab Pull Stars, point at menus (in play: while the right grip is held) |
| Left trigger | Z | Crouch, ground pound, long / backflip jumps (with A) |
| Left grip | C | Put the camera behind Mario: in the VR view, the view turns to face the way he does (smoothly up to *Recentre smoothly up to*, else behind a blink) |
| Menu (left) | + | Pause menu (one press) |
| X | − | Pause menu (one press) |
| Right stick left / right | D-pad left / right | In the VR view: turn it a step (45°) round Mario, behind a short blink. On the giant screen: turn the game camera around Mario in steps, where the level allows it. Pushing the stick right turns the view to the right; with *Invert camera* off (see the VR settings) it moves the camera to the right instead, as the Wii's D-pad did |
| Right stick up | D-pad up | First-person look (shown on the virtual screen); page up in lists |
| Right grip | — | The pointer while playing: it only exists while you squeeze (past about a third). Let go and the laser and the game's cursor are gone, as if the Wii Remote pointed off the screen: nothing is collected, grabbed or shot. Held, the laser is as opaque as you squeeze. Menus and the VR panels always have the pointer. In an observatory dome's galaxy choice, hold it to grab the view and turn it, wherever the laser points (A only picks the galaxy pointed at) |
| Right stick down | D-pad down | Page down in lists |

Rumble is played on both controllers' haptics.

## Tilt

Rolling the Star Ball and surfing on the Ray steer with the Wii Remote's
tilt. There, the right controller's orientation takes its place:

- **Star Ball:** hold the right controller level (it stands for the Wii
  Remote held straight up, as the sign asks). Tip it down to roll forward,
  raise it to roll back, and roll it left or right to steer.
- **Ray:** hold the right controller level, pointing ahead (the penguin's
  "point your Wii Remote at the screen"), and twist it left or right to
  turn.

Elsewhere, the game sees a Wii Remote held level and still, so aiming the
laser never counts as a shake.

## Pointing

- **The right grip:** while playing, the pointer only works while you
  squeeze the right grip. Released, nothing points: no laser, no cursor,
  and the game sees the Wii Remote pointing away from the screen (star
  bits are neither collected nor shot, Pull Stars not grabbed). Menus (the
  title, file select, pause menu, yes/no prompts, scenario select, the
  observatory's galaxy choice) and the VR settings panel always have the
  pointer, grip or not.
- **In gameplay (VR view):** a laser and reticle show where the right
  controller aims; the game's own cursor is hidden. Star bits, Pull Stars
  and enemies respond to the laser itself, near or far. The reticle swells
  and the controller ticks when the laser touches one. The laser stops at
  the first thing in its way that the pointer can act on (an enemy, a star
  bit, a Pull Star), or at the first surface, or runs far past Mario into
  open space. What lies behind the thing it stops at is out of reach, as
  behind a model on the Wii. Star
  bits you shoot leave from the controller and fly along the laser to its
  end.
- **On the giant screen:** the game's own star cursor shows where the
  controller points, as with a Wii Remote and a TV (while the grip is held);
  no laser is drawn to it. The laser only shows while you point at the VR
  settings panel.
- **In menus:** the pause menu and yes/no prompts appear on the HUD panel in
  front of you, and the title and file select appear on the virtual screen.
  Point at them directly, the same way you point a Wii Remote at a TV.

## View

- The screen, the VR view and the HUD panel are placed straight ahead of
  where you are and face when the game starts, and again when you put the
  headset back on. To recentre at any time, hold the Meta button on the
  right controller.
- By default the world is at 1/500 scale, with Mario about 1.5 m in front
  of you and 0.8 m below eye level.
- When scenery hides Mario from you, the part between you and him fades
  away until he is in view again.
- The first-person view happens on the virtual screen.
- A galaxy's scenario select (Mario flying to the galaxy and its stars to
  choose from) appears in 3D in front of you, like the file select.
- Choosing a galaxy in an observatory dome shows the dome in 3D in front
  of you. Point the controller straight at a galaxy to pick it; the
  galaxies' names float next to them.
- Arriving in a galaxy, its opening shots appear as small models in front
  of you, and the view follows Mario's flight in.
- Cutscenes play in the VR view. When one shows something far from Mario,
  the view blinks over to it, and blinks back to Mario when it's done. When
  a cutscene's camera turns to look at Mario from another side (as he
  poses with a star), the view blinks round to it, and back afterwards.
- On launch stars, and flying into a galaxy, the view blinks to behind
  Mario as he gets going and then turns slowly with his flight.

## Skipping cutscenes and dialogues

Hold **A** during a cutscene or a dialogue to skip it. After a moment a ring appears at
the lower right of your view and fills while you keep holding. When it is
full, the cutscene is skipped. If you let go early, the ring drains away and
the cutscene carries on. A short press still advances text as usual.

- Movies, the camera tour when you arrive in a galaxy, and Mario's flight
  into it stop at once, the way the game skips them itself.
- Other cutscenes run to their end at high speed while the view is dark and
  the ring spins. Text boxes are advanced for you. If a cutscene asks a
  yes/no question, skipping stops there so you can answer it.
- A dialogue (talking to a Luma, a Toad and so on, most of which are no
  cutscene) runs to its end the same way, all its pages, not just the one
  on screen; it too stops at a yes/no question.

To skip again, let go of A first. The A you held never reaches the game as
a jump. Holding A from before a cutscene started doesn't count.
`skip_hold` in the comfort settings below sets how long to hold.

## Playing as Luigi

Every save file can be played with Mario or Luigi, a new one included:
you do not need to finish the game with Mario first. On a file's start
screen (the one with **Play This File**, which also follows creating a
file), point at the Mario/Luigi button under the file's details and press
A. The file's bar turns green for Luigi. Mario and Luigi keep separate
progress in the same file; the button switches between them. The file's
icon is your own choice either way (Luigi's is among the icons too).

## Pausing

A single press of X or the Menu button opens the pause menu (on the Wii, +
or - had to be held for a fifth of a second, and not while A or B was held
or during a spin). Where the game does not allow pausing for a moment
(while Mario is being hit, during a screen transition) the menu opens as
soon as it does, up to 1.5 s after the press; during cutscenes it does not
open, as on the Wii.

Opening the system menu or taking the headset off pauses the game. When you
come back during play, the game's pause menu is open.

## Camera editor

(Developer builds: the `GQ_DEV_TOOLS` CMake option, on in ours.) Hold the
Menu button for half a second, anywhere (in play, in a cutscene, in a boss
fight's demo), to hold the game still and open the camera editor; hold it
again, press it briefly, or click *Resume* to go on. (In these builds a
short press of Menu opens the pause menu as you let go of it.) Nothing
moves and the sound is off while it is open, but the scene is still drawn
from the VR view's camera, so every change shows at once; look round
freely.

Two panels stand either side of where you were looking:

- **Camera** (left): every camera value of the VR view here in one list.
  *Edit for* says where changes go: **Everywhere** (the global settings,
  saved in `petari_vr.ini`: distance, height, tilt, world size, the small
  planet view and its tuning, seeing through scenery, following flights,
  gravity turns),
  this **Zone**, this camera **Area** (lines in `vr_camera.txt` beside
  the settings file), or, while a cutscene's
  or a boss fight's camera is on, this **Shot** (that camera's shot,
  wherever it plays in the stage: its distance, move, turn, tilt and world
  size; the editor starts there when you open it in one). At a zone or an area
  the rows are: distance (a share of the global one), move up, right and
  nearer (metres at world size 1), turn left and tilt (degrees), world size
  (a share of the global one), the horizon, gravity turns (*Blink*: a
  sudden change of Mario's gravity, over a box's edge or a gravity switch,
  happens at once behind a short blink; *Smooth*: the world turns to it,
  at most 120 degrees a second, never a blink), the small planet view (Auto,
  Off, or its own settings, with their five rows), turning round the tower
  (in a tower camera's area), the fixed view (an area only), seeing through
  scenery, demos as held shots and following flights. Each row's chip says
  where the value in use comes from: *All* (the global settings), *Zone*,
  *Area* or *Shot*. A chip of the scope you are editing, from your own overlay, is
  solid: tap it to remove that line and take the wider one's value again.
  A shot's line wins over a camera area's, and an area's over its zone's,
  whichever came first.
- **Where** (right): the stage, zone and camera area Mario is in, the game
  camera's area and type, the gravity he stands in, and *Resume*.

Changes ease in over about a second, as crossing into the place would.

**Placing the VR view by hand:** squeeze the right grip with the laser off
the panels and move your hand: the VR view moves with it (at a zone or an
area being edited); twist your hand to turn it, push the left stick up or
down to bring it nearer or send it further. It is written there (*Move*,
*Turn left*, *Distance*) as you let go.

**Fixed view:** Off, *Game's fixed eye* (the camera area's own fixed eye,
as for Good Egg's walled room), or *This view*: the view exactly as you see
it now, held still for the place (`fixed-pose`) while Mario moves about in
it, in and out behind a blink. Set it up with the other rows and the grip
first, then choose *This view*.

## VR settings

While the pause menu is open (press the Menu button or X), a VR settings
panel appears to the right of its buttons, slightly turned towards you. Aim
the right controller at it and press A or pull the trigger. It holds every
setting of `petari_vr.ini` (see below) on four tabs: click a tab's name at
the top to open it. **−** and **+** change a value by a step (hold to
repeat), a switch turns with a click anywhere on its row, and **Defaults**
puts the settings of the open tab back to their defaults. A setting that
has no effect as things are (the 3D depth while the 3D is off) is dimmed.

**Screen**

- **Giant screen** (on by default) plays the game on a big 16:9 virtual
  screen from the game's own camera, as on a TV; off, the game plays in
  the VR view, the world around you.
- **Screen distance**: how far away the screen is, 2.5 m to 10 m in steps
  of 0.5 m, 4.5 m by default. Drag the slider or use − and +; the mark
  under the slider is the default. The screen is 5.33 m wide, so it spans
  61 degrees at 4.5 m and 30 degrees (a TV seen from the couch) at 10 m.
- **View tilt** (off by default, −20 to 90 degrees in steps of 5) lifts the
  screen and everything with it (the panels, the pointer) round your head,
  to play looking up, reclined or lying down (60 to 90 degrees). The
  controllers stay lined up with what you see, and their tilt (the Star
  Ball, Ray surfing) is read from the tilted view, so it works lying back
  too. It stays as you set it when you recentre the view.
- **Passthrough** (off by default) shows your own room around the giant
  screen, through the headset's cameras, instead of the dark. It fades in
  and out as you switch it. It only shows on the giant screen: the VR view
  fills the whole view with the game's world. The headset draws the room on
  every refresh, which takes some of the GPU's time.
- **Stereoscopic 3D** (off by default) shows the giant screen's picture in
  3D: the game is drawn once for each eye, from its own camera moved a
  little to either side. The sky and distant scenery lie far behind the
  screen, Mario stands a little in front of it and the ground before him
  comes out towards you. The HUD, the text and the menus float in front of
  the scene; the pointer's star cursor lies on whatever it points at in the
  scene (and with the menus while you point at those). The switch does
  nothing while the giant screen is off (the VR view is 3D anyway).
- **3D depth** (1.75 by default, 0.25 to 3) is how deep that 3D is. Around
  0.5 the whole scene stays behind the screen, like a window, and the
  effect is slight: a screen 4.5 m away leaves little room for depth behind
  it. More brings Mario and the world out of the screen towards you, which
  is where the depth shows; too much is tiring to look at. The paused scene
  changes as you press, so you can pick by eye. Moving the screen nearer
  deepens it too.
- **3D far depth** (0.95 by default, 0.5 to 1) is how far behind the screen
  the farthest things are drawn: at 1 they look infinitely far away.
- **3D resolution** (0.8 by default, 0.5 to 1) is the size of each eye's
  picture relative to the single one. The GPU draws two pictures of the
  game each frame instead of one, so each is a little smaller; 1 is
  sharpest, but frames come late in busy scenes.

**VR view**

- **Distance**: how far in front of you Mario stands, 0.6 m to 4 m,
  1.5 m by default (slider, or − and + for 10 cm).
- **Height**: how far below your eyes he stands, 0.8 m by default.
- **View tilt** (off by default, −20 to 90 degrees in steps of 5): the
  world is below your eyes, so you look down at Mario the whole time. A
  tilt lifts the whole world round your head, as the screen's own does
  (above): about 30 degrees brings Mario straight ahead, so you can play
  without bending your neck and see past a planet's horizon; more is for
  playing reclined or lying down. The ground then slopes up away from you.
- **World size**: the size of the world, 1.0 by default (1.5 is half as big
  again). Mario's distance and height above are for size 1.0 and grow with
  it, so Mario keeps his size in your view and only the world around you
  changes.
- **Follow smoothing** and **Turn smoothing**: how gently the world follows
  Mario and turns with his gravity (the seconds it takes to close half the
  gap; more is gentler), 0.12 s and 0.35 s by default.
- **Turn vignette**: how much the edges of the view darken while the world
  turns, from 0 (not at all) to 1 (the default).
- **Blink on snap turns** (on by default): a snap turn (the right stick)
  is done at once behind a blink. Off, the view turns there at the turn
  speed instead.
- **Turn speed** (180°/s by default, 30 to 720): how fast the view turns
  for your own turns: snap turns without a blink and recentring. A
  constant speed, no easing in or out.
- **Recentre smoothly up to** (45° by default, 0 to 180° in steps of 15):
  the left grip turns the view behind Mario, to face the way he faces.
  A turn up to this angle turns at the turn speed (with the turn
  vignette); a larger one is done behind a blink, even with *Blink on snap
  turns* off. 0: always a blink; 180: always turned. Snap turns move in fixed 45° steps, so this is how
  to line the view up with a hallway or a path.
- **See through scenery** (on by default): scenery that hides Mario from
  you fades away between you and him, but not where the game's own camera
  has him hidden too (the stage hides him there on purpose, as inside Good
  Egg's glass tower). The camera editor's *See through scenery* row, at a
  zone or a camera area, overrides that there: Auto, Off or Always.
- **Menu distance** (1.0 m, 0.6 to 4 m): how far away the panel with the
  menus, pop-ups (the save prompt) and the game's HUD is. It keeps its size
  in your view; the VR settings panel moves with it.
- **Menu size** (100%, 50% to 200%): how large that panel is in your view.
  The title's and file select's 3D scenes grow with it, so their buttons
  stay over them; talk balloons and the star bit counter keep their size.
- **Turn with the camera** (off by default): the world turns with the game
  camera as it swings round Mario, as early versions did; off, the world
  keeps its facing and the right stick turns it in steps.

**Picture**

- **Smooth motion** turns SpaceWarp on or off (on by default): with it the
  headset makes the in-between frames from the game's motion, so grass,
  flowers and the ground stay sharp while the view follows Mario; off,
  each game frame is shown twice and moving scenery looks doubled. It
  takes effect at once, to compare.
- **Foveated rendering** (Medium by default; Off, Low, Medium, High) draws
  the edges of the view in less detail than the middle, where the lenses
  blur it anyway, so the GPU has more time for the rest. Higher saves more
  but the edges look softer.
- **Anti-aliasing** (on by default) smooths the VR view's edges with 2x
  MSAA. It takes effect at once, to compare.
- **Lowest resolution** (0.80 by default) is as far as the game may lower
  its render resolution when the GPU is busy; "Now" shows the resolution it
  renders at. 1.00 is Meta's standard eye size. Higher stays sharper, but
  when the GPU cannot keep up frames come late and the view stutters. Once
  the scene gets lighter again the resolution climbs back within seconds.
  On the giant screen the same happens to the screen's picture: it is
  drawn at its full size (2048x1152) while the GPU keeps up, and smaller
  when it does not (passthrough and the stereoscopic 3D both take GPU
  time), down to three quarters of this setting: 0.60 of the full size at
  the default, which is still close to what the display can show of a
  screen 4.5 m away. The row then shows the picture's size instead.
- **Highest resolution** (1.60 by default) is as far as it may raise it
  while the GPU has time to spare. Lower it to save battery.
- **Refresh rate**: the display's, among those the headset offers. At
  120 Hz (the default) the game's 60 frames a second fit the display
  exactly; other rates make moving things judder, and SpaceWarp only works
  at 120.
- **High clocks** (on by default) asks the headset for high CPU and GPU
  clock levels; off, the system runs them slower to save battery, and more
  frames come late. It takes effect the next time the app starts.
- **Same view both eyes** (off, `dev_symmetric_fov`; a test): symmetric
  projection, as Meta recommends. Both eyes render the same field of view,
  the widest of the two in each direction, and the eye images are about a
  fifth wider to keep the detail. The picture is the same; the GPU may do
  less work (Meta measures 5-15% where geometry is the cost). It takes
  effect the next time the app starts; the log says
  `vr: symmetric projection: fov ...` with how much wider.
- **Visibility mask** (off, `dev_visibility_mask`; a test): nothing is
  drawn where the headset's lenses hide the picture (the runtime's hidden
  area, `XR_KHR_visibility_mask`), nor, with *Same view both eyes*,
  outside each eye's own field of view: those pixels are marked nearest
  in the depth buffer before the scene, so the GPU skips them. Applies at
  once.

**Game**

- **Language**: the language of the game's texts, among those your disc
  has: English, French, German, Spanish and Italian on the European disc,
  English, French and Spanish on the American one. English by default. The
  game reads it when it starts, so a change shows the next time you start
  the app (the panel says so until then).
- **Invert camera** (on by default): pushing the right stick to the right
  turns the view to the right, in the VR view and on the giant screen (the
  camera itself goes round Mario to the left). Off, the stick moves the
  camera the way you push it, as the Wii's D-pad did. It only swaps the
  camera's turns: the D-pad's left and right still turn pages the usual
  way.
- **Controllers**: your controllers in your hands, with their buttons,
  trigger, grip and stick moving as you press them: *Solid* (the default),
  *Translucent* (a see-through blue shell) or *Off*.
- **Spin shake strength**: how sharp a flick of either controller must be
  to spin, 20% to 160% in steps of 10%. Lower values need a gentler shake.
  A flick is the controller's velocity changing suddenly (by 3.25 m/s
  within 0.1 s at the default, 100%), so moving your hands quickly no
  longer spins; speed alone counted until 2026-11-12. Drag the slider or
  use − and +; the mark under the slider is the default. Changes apply
  immediately to both controllers; B and Y still spin as usual.
- **Hold A to skip**: how long to hold A to skip a cutscene or a dialogue,
  1 s by default; at 0 ("Off") nothing is skipped.
- **Record replays** (on): each session is recorded for bug reports (the
  last 10 kept, in the app's internal files; from the next start). Press
  **both thumbsticks in together** to mark a moment worth looking at; both
  controllers buzz. See TESTING.md, Replays.

A tab with more settings than fit scrolls: a bar with a chevron above or
below the rows shows there are more; click it, or push the right stick up
or down while pointing at the panel.

The camera's values, globally and for each place (the horizon, the small
planet view and its tuning, turning round towers, fixed views, demo shots,
seeing through scenery, following flights, the VR view's distance, offset,
turn, tilt and world size) are in the camera editor (a long press of Menu;
see *Camera editor* above), which replaced the Camera tab and its
inspector. Its lines go to `vr_camera.txt` beside `petari_vr.ini`, apply at
once and come back with the session's replay; lines worth keeping move
into `platform/data/vr_camera.txt` in the repository.

**Dev** (the button beside *Defaults*): switches for comparing ways of
rendering, saved like the rest (`dev_*` lines).

- **First person** (off; developer builds): a rough first-person view, for
  fun: you are Mario, life size (a game unit a centimetre), his feet on
  your real floor (the headset's own floor level) where you stood as you
  switched it on, so you look out from your own height, sitting or
  standing. Up is Mario's (against his gravity), so the ground under you
  stays the floor on planets, walls and ceilings: it turns smoothly with
  the turn vignette, and a sudden flip of over 60 degrees is a blink. The
  stick goes where you look, along the ground; the right stick's snap turns
  turn you the way it is pushed (whatever *Invert camera* says); A jumps,
  and you with him. The HUD follows you lazily: once you turn over 30
  degrees from it, or step 0.3 m away, it eases back in front of you (the
  settings panel with it). The controllers, the laser and star bits work
  as usual; Mario himself is not drawn. A global switch only: never a
  place's.
- **Gear demo** (off; developer builds): the first-person gear to try in
  your hands, in place of the controllers: the star bit collector in the
  left, the shooter in the right, each on a hose from the bottom of its
  grip to a pack behind you (not drawn). The left trigger spins the
  collector's fan and lights its ring; the right takes a star bit out of
  the shooter's chamber, and the bits in it slosh as you move. It changes
  nothing in the game. **Hose route** moves where the hoses meet the pack:
  over the shoulders, under the arms or low on the back.
  `platform/data/gear/README.md` has how to send new models and numbers
  to it while it runs.

- **Shadow outline apart** (on): Mario's shadow outline is drawn before
  the eyes' picture instead of in its corner, sparing the GPU a break
  (about 0.7 ms). It was off from 2026-11-06 to 2026-11-08 while his
  shadow went missing with it on the Quest: SpaceWarp's motion pass left
  the stencil test set to pass only on Mario's tag, and the outline, the
  first thing drawn in its target, failed it everywhere (the desktop has
  no motion pass). Fixed; turn it off to compare.
- **Shadow fetch** (on, where the GPU can): his shadow's darkening reads
  the picture itself instead of a copy of it.
- **Clear, not the clear quad** (on): the game starts each frame by
  drawing a full-screen quad of its clear colour; in the VR view it is a
  clear instead (the picture is the same, the GPU shades a whole screen of
  pixels less). Turn it off to compare.
- **Depth prepass** (off): the eyes draw the depth of their opaque
  geometry first, so each pixel is shaded about once. The same picture,
  but measured slower on the Quest 3 (the extra geometry pass costs more
  than the shading it saves); kept to compare.
- **Outline apart: from the corner** (off): with *Shadow outline apart*
  on, its target covers the whole frame from the lower left corner instead
  of just the part copied, so none of its draws has a negative viewport
  origin (the circle mask's full-screen viewport starts about 1,100 pixels
  left of and below the small target). A diagnosis switch: if Mario's
  shadow comes back with it, the headset's driver mishandles those
  viewports; it costs the small target's saving.
- **Dump the shadow's copies** (a button: it turns itself off): the next
  frame's EFB copies (Mario's shadow outline among them) and the outline
  target, layer 0 of each, are written beside `petari_vr.ini` as
  `shadowdump-*.png`, colour and alpha apart (rows bottom up). For telling
  on the headset where the shadow is lost; delete them afterwards.
- **Foveation on the corner** (off): with dynamic resolution the eye is
  drawn in the lower left of the headset's eye image, while the runtime
  centres its foveation on the whole image. On, each frame centres it on
  the part drawn (where your lens' centre is), with the fovea and falloff
  scaled to that part.
- **Pointer colour** (off): on, the laser and its reticle (also on the VR
  panels) take the colour set below instead of a pale blue beam and a pale
  yellow reticle. **Pointer hue** (0 to 360: red 0, green 120, blue 240; the
  swatch beside the value shows the colour), **Saturation** (0, white, to
  1) and **Brightness** (0.1 to 1) set it; they start at the reticle's
  yellow. The game's own star cursor on the giant screen keeps its colours.

**Camera** (the button beside *Dev*): the vanilla camera, and the
small-planet view's tuning (`dev_planet_*` lines). The hints of the radii
show the ground's radius under Mario now and how far the view is in.

- **Vanilla camera** (off, `dev_vanilla_camera`): in play your view is the
  game's own camera, exactly as the TV showed it: its turns, scripted
  shots, pitch and all, at the VR view's world size. You can look around
  from it. The VR view's rig (following, levelling, blinks, the
  small-planet view) is not used, the right stick moves the game's camera
  as the Wii's D-pad did, and the left stick moves Mario relative to the
  game's camera. For comparing the original camera work with the VR view's.

- **Planet size** (0.40): the planet's radius in the view, as a share of
  Mario's distance from you. Larger values make it bigger.
- **Vantage** (25°): how high above Mario's horizon you look down on him.
- **Centre below** (8°): how far below straight ahead the planet's centre
  sits. The whole VR view tilts round your head to put it there.
- **Far radius** (4500) and **Near radius** (2200), in game units: the
  view begins on planets smaller than the far radius and is fully in at
  the near one. Megaleg's Moon's first planet measures about 2000. Only
  round planets (a sphere's gravity) count; discs, boxes and the like keep
  the usual view.

The paused scene behind the menu changes as you change a setting, so you
can judge it before you carry on. When the menu closes, the settings you
changed are written to `petari_vr.ini` (each as its own line; the rest of
the file stays as it is, and settings you never touched keep following the
defaults).

## Comfort settings

Every setting of the VR settings panel is a line of `petari_vr.ini`, next to
the game data in `/sdcard/Android/data/com.galaxy.quest/files/`. The panel
writes it for you; you can also create or edit it yourself, with any of
these lines. The file is read when the app starts.

```
# Size of the world (1 = default, 1.5 = half as big again)
diorama_scale = 1
# Where Mario stands: metres below your eyes and in front of you at world
# size 1 (both grow with diorama_scale; the distance can also be set on the
# VR settings panel in the pause menu)
diorama_height = 0.8
diorama_distance = 1.5
# How quickly the world follows Mario and turns with his gravity (seconds
# to close half the gap; larger is gentler). On a small planet it turns a
# little quicker (at most 115 degrees a second) while the view
# would otherwise sink below Mario's horizon; a sudden change of gravity (a
# gravity switch, a room's wall becoming the floor) happens at once behind a
# short blink instead, unless gravity_smooth is 1 (the camera editor's
# Gravity turns: Smooth, at Everywhere): then the world turns to it, at
# most 120 degrees a second.  A place's own Gravity turns decides there.
# (seconds to close half the gap; larger is gentler)
follow_smoothing = 0.12
turn_smoothing = 0.35
gravity_smooth = 0
# Darkening at the edges while the world turns (0 = off, 1 = full)
vignette = 1
# Fade out scenery that hides Mario (0 = off)
cutaway = 1
# Seconds to hold A to skip a cutscene (0 = never skip)
skip_hold = 1
# 1: pushing the right stick right turns the view to the right (the camera
# goes round Mario to the left); 0: the stick moves the camera the way it is
# pushed, as the Wii's D-pad did
invert_camera = 1
# Your controllers, drawn in your hands: 1 solid, 2 translucent blue,
# 0 hidden
controllers = 1
# How sharp a flick of either controller must be to spin (0.2 to 1.6;
# 1 = 100%, the default: its velocity changing by 3.25 m/s within 0.1 s).
# Lower needs a gentler shake.
spin_shake_strength = 1
# The game's language, among those the disc has: english, french, german,
# spanish or italian on the European disc, english, french or spanish on
# the American one (the Japanese and Korean discs have their own only).
# Read when the game starts.
language = english
# Largest render resolution, relative to the headset's recommended eye
# size (1680x1760 on Quest 3). The resolution rises towards this while the
# GPU has time to spare and drops (down to min_resolution) as soon as
# frames are missed. Lower it to save battery.
resolution = 1.6
# The lowest render resolution (0.5 to 1.25; also on the VR settings panel).
# The giant screen's picture goes down to three quarters of it (0.6 of its
# full 2048x1152) while the GPU cannot keep up.
min_resolution = 0.8
# Display refresh rate in Hz. At 120 the game's 60 frames a second fit
# the display exactly; other rates make moving things judder.
refresh_rate = 120
# Application SpaceWarp (at 120 Hz): the headset synthesizes the refresh
# between two game frames from motion vectors the app gives it, so the
# world moving past (as the view follows Mario) looks sharp instead of
# doubled. 0 shows each game frame twice instead.
space_warp = 1
# The game's depth of field blur and heat haze in the VR view (they stay on
# the giant screen). Off by default: each copies the whole picture, which
# costs the Quest about 4 ms a frame in the Comet Observatory.
screen_effects = 0
# 2x MSAA (anti-aliasing) on the VR view: smoother edges, 0 turns it off.
# In the heaviest places it costs about 1.7 ms a frame (some resolution).
msaa = 1
# Foveated rendering: less detail towards the edges of the view, for
# speed. 0 off, 1 low, 2 medium, 3 high.
foveation = 2
# Play on a giant 16:9 screen from the game's own camera (1, the default)
# or in the VR view (0), and how far away that screen is, in metres (it is
# 5.33 m wide: 61 degrees across at 4.5 m, 30 degrees at 10 m).
giant_screen = 1
screen_distance = 4.5
# How far the view is lifted (pitched up round your head), in degrees, on
# the giant screen and in the VR view (-45 to 90, 0 = off): to play looking
# straight ahead instead of down, reclined or lying down.
screen_tilt = 0
diorama_tilt = 0
# 1 shows your room around the giant screen (the headset's passthrough)
# instead of the dark; 0 is the default
passthrough = 0
# The giant screen in stereoscopic 3D (1; 0, the default, shows both eyes
# the same picture). stereo_depth is how deep it looks (0.25 to 3, "3D
# depth" on the VR settings panel): how far in front of the farthest things
# Mario is drawn, in distances between your eyes; about 0.5 keeps everything
# behind the screen, more brings the world out of it. stereo_far is how far
# apart the farthest things are drawn, in distances between your eyes (0.5
# to 1): at 1 they look infinitely far away, and it cannot be more.
# stereo_resolution is the size of each of the two pictures relative to the
# single one (0.5 to 1): 1 is sharpest but takes the GPU a quarter longer
# than 0.8, and frames come late in busy scenes.
stereo_screen = 0
stereo_depth = 1.75
stereo_far = 0.95
stereo_resolution = 0.8
# The folder of the game's files, as chosen on the setup screen (the app's
# own files/game when there is no such line).
# game_path = /storage/emulated/0/Download/cooked
# 1 turns the VR view with the game camera as it swings round Mario (as
# early versions did); 0 keeps the world's facing, and the right stick
# turns it in 45 degree steps.
turn_with_camera = 0
# Ask the headset for high CPU and GPU clock levels (Meta's SustainedHigh,
# the CPU at 1.92 GHz on Quest 3). 0 leaves the clocks to the system, which
# runs the CPU slower to save battery, and more frames come late.
high_clocks = 1
```

To copy it over: `adb push petari_vr.ini /sdcard/Android/data/com.galaxy.quest/files/`.

## Checking performance

After a session, `tools/app_log.sh` shows the app's log. Every 10 s of
gameplay it contains a line like

```
vr: render scale 1.10-1.25 (now 1.20, 3 changes); eye GPU 5.2 ms avg 6.4 max of 8.3; 2 refreshes missed
```

with the range of render resolutions used, and a line
`vr: the frame loop missed N refreshes (M with its own work late)` whenever
refreshes were missed. Only the misses the frame loop was not late for (the
GPU work overran the refresh) lower the resolution: when the loop's own CPU
work runs late, a lower resolution would not help.

With SpaceWarp on, a line `vr: SpaceWarp: N frames with motion vectors in
the last 10 s, M not to extrapolate` follows every 10 s (about 600 frames,
the game's 60 a second; the frames not to extrapolate are cuts, such as the
fade between the VR view and the virtual screen), and
`adb logcat -s VrApi` shows `FPS=60/120` and `ASW=120, Type=App` (the frames a second shown, the synthesized ones included).
