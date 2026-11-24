# VR architecture

Current state of the VR presentation for the Steam Frame port. Everything here is behind
the `GRPP_VR` CMake option (default off). With it off, the flat build and its outputs
don't change. Platform and route notes are in `STEAM_FRAME.md`.

## Probe facts

- The game draws everything as `Canvas` `Draw` records in a 240x320 logical viewport
  (400x400 in Arse on Fire) panning over a world twice that size. Projection happens in game code, but it's a real 1/z
  perspective, so each draw's depth can be recovered without a flat screen.
- `Draw::depth` carries that depth for the diorama: the draw's distance as a ratio of the
  playfield's distance in its own projection. 0 means on the playfield. Only the VR
  renderer reads it.
  - Grid planes (`drawPreciseBackground`, compact modes 0-3): `projection / spacing / 512`,
    so the nearest plane (game depth 512) is 1 and the farthest (6144) is 12. Each plane's
    depth comes from `projectGrid` every frame, so planes travel toward the viewer and wrap
    at the far end exactly as in the flat game.
  - Stars (`drawPreciseStars`, splash only): `1 + 11 * depth / 2^24`, the same 1-12 range,
    following each star's own z every frame.
  - Glyphs arriving from depth (`SourceVisuals::glyphTrail`, spawners and effects):
    `TrailPoint::scale / 4096`. Scale 4096 projects 1:1 onto the playfield.
- Simulation and presentation are already split: `Game::step` at 200 Hz, `renderNative`
  rebuilds the canvas without advancing anything. The diorama only reads the canvas.
- The desktop glad table is GL core 3.3; on a GLES 3 context it skips the 3.2/3.3 names.
  The renderer used to need `glVertexAttribDivisor`, so its constructor still takes the
  context's `GetProcAddress`; beams aren't instanced any more and it needs nothing past
  the GLES 3.0 core.
- Desktop bench GPU in WSL: Mesa llvmpipe (software). Its timings are relative only.

## The diorama

The deck is a world-locked screen the size of the whole world: 480x640 in Standard, 800x800
in Arse on Fire. A design eye sits `deck_distance` in front of its centre, along its normal.
Every layer is built along rays from that design eye: a draw at deck point (x, y) with depth
ratio r lands at

`design_eye + (deck_point(x, y) - design_eye) * distance(r) / deck_distance`

So from the design eye the picture is exactly the flat game, and each eye sees real 3D
positions.

- Behind (r > c): `distance = deck_distance * (1 + deck_depth_scale * (r - c)) + gap`,
  where c is the ratio at which a layer crosses the deck: 1 for glyphs, which land on the
  playfield, and 2.5 (`BackgroundCrossRatio`, game depth 1280) for the grid and stars with
  the tunnel on (1 with it off). `deck_depth_scale` 1 is true perspective; the default 0.3
  puts the far grid about 4.3 m behind the deck. The 5 cm gap keeps the grid off the deck;
  with the tunnel on it closes over the last half plane (smoothstep), so planes come through
  the deck without a jump or a kink.
- In front (0 < r < c), with `deck_tunnel_forward` above 0: `forwardDistance(r, c)`. A
  plane crosses the deck at the speed it had behind it (deck_distance * deck_depth_scale per
  unit of r), then speeds up along a quadratic to reach the end of the run at r = 0.25
  (game depth 128), `deck_tunnel_forward` of the way from the deck to `deck_near_fade`. Its
  brightness fades out over the last 30 cm before that, so nothing reaches the face. The
  lattice keeps the game's own 1/z spread, so planes open out around you as they pass.
  Crossing at 2.5 rather than 1 puts two to three planes of each grid layer in front of the
  deck at once instead of one at most (planes are 512 apart in game depth, so only one fits
  between 512 and 128). From the design eye the picture is unchanged; only distances move.
- In front, a plane is drawn a canvas beyond each edge, where behind it was clipped to
  them. The part past the edge fades in over the first half plane in front (none of it at
  the crossing, where the clip was) and fades out linearly toward the end of that margin,
  so neither boundary pops as the lattice opens out.
- The third grid layer moves only with the stage advance (still in play, rushing through
  at a stage clear). It takes the same path as the others: in play its planes in front
  hold still, as they do behind, and at a stage clear they fly through with the rest. No
  motion is added to it.
- Effects come forward off the deck along its normal, each particle at its own depth
  (see "Effects in depth" below). The largest reach `deck_effect_forward` (0.9 m).
- HUD: 14 cm in front of the deck (where it sat before effects had depth). Effects nearer
  than it are kept out of its rectangles as each eye sees them.

Whole-world view: in play the game draws the world itself (`Game::worldCanvas`), from copies
of the player and both random generators, with a camera fixed at the centred pan. World
draws land at their world positions and the source's projection centres (glyphs arriving
from depth, spawner stars, the grid's vanishing point) sit at the world's centre, where a
centred pan puts them. The few draws the source makes in screen space are placed from the
real camera: the craft and its followers at camera + x, its death, exit and warp-in
translated by the camera, announcements centred. The source clips its sprites, fragments
and crosses to the canvas it draws on, and draws the craft's sequences on a phone-sized
canvas, so in the world view they used to stop dead at the old 240x320 window. The world
view now gives `SourceVisuals` a clip margin (presentation only; the flat paths keep 0):
a world's size past the world's edges, and twice that around the craft's own canvas, so
the pieces fly on across the whole deck and past it until the sequence ends. Play draws
past the deck are still clipped to the deck by the diorama; effects aren't. The HUD goes to the world's edges by anchor. The grid
recipe is evaluated over the whole world from the centred camera, so its parallax no longer
follows the craft. Nothing here reads or writes game state; `vr_world_isolation` checks it.

Panels: menus, the frontend, game over and Original's raster are a centred panel at 75% of
the deck height (x1.5 in Standard, x1.875 in Arse on Fire), with their own grid and stars
clipped to the panel and coming forward out of it. The pause menu is screen text on the HUD
plane over the frozen world, and the pointer hits that plane while paused. On a panel the
HUD plane's draws sit on the rays from the design eye rather than straight off the deck, so
from there they land where the flat game draws them. The level select draws its text twice
(the menu, then the game's screen text); straight off the deck the lifted copy came out 10%
larger and every line was doubled. The world deck's HUD keeps its anchors at the world's
edges.

Enhanced artwork: the title logos, the splash, Got You!, level up, sheepie save and the level
arrow load from the same files as the flat renderer (`loadEnhancedArtwork`), with the same
UVs, the title's aspect and the mirrored arrow, and replace the source sprites wherever flat
Enhanced does. They're mipmapped here (flat samples them plain linear): the deck is minified
two to three times and seen from a moving head, and plain linear minification shimmers as the
head moves. The cost is softer lettering, about 10% less peak light on the thin white
"ENHANCED EDITION" strokes. Original still shows its raster.

Flat against VR: `grpp_vr_compare <assets> <output dir>` renders the same moment through the
flat `GlesRenderer` (720x960) and through the diorama from the design eye at yaw 0 and pitch
0, with the eye's field set so the flat view's part of the deck is 960 px tall, crops it and
writes `*-sbs.png` (flat left, VR right) for the splash, the title, a menu, the level select,
a busy mid-wave moment and a death, and prints light, colour and line width.

Clipping: layers behind the deck are clipped to the four planes through the design eye and
the edges of what the canvas covers (the world, or a panel), the 3D version of the flat
scissor, and so are draws on the deck. Effects and the HUD aren't clipped. Content in front
of the deck isn't clipped to that box either: the box is a window onto what's behind the
deck, and in front of it you're in the room with the tunnel. Clipping it would cut lines off
at an invisible edge in mid-air as soon as you move your head. The near fade is what bounds
it. Forward lines are kept out of the HUD's rectangles as each eye sees them (per fragment,
from the real eye position onto the HUD plane), so the HUD is never behind a line that
crosses it.

Draw order is layer order, far to near: clear colour, behind, deck, effects, HUD, in
front. Sprites cover what came before them; beams add light. Effects are the one place the
depth buffer is used for order: effect sprites are depth-tested and written among
themselves and effect beams are tested against them (not written), so the nearest particle
wins whatever order the game drew them in.

## Effects in depth

Every effect draw carries `Draw::vrLift`, 0 (on the deck) to 1 (its class's full reach),
set where the game draws it from presentation data only. Nothing reads or writes entity
state or a random stream for it; `vr_world_isolation` still passes.

- Bursts: lift = (1 - exp(-spread / reach)) * share. Spread is how far the particle has
  moved from where it started, in logical px: a fragment's distance from its sprite's
  centre past its distance at rest (shatters, the craft breaking up or leaving), or a
  cross's radius (rings, the companion burst, reward bursts). So a burst starts on the
  deck where the body was and flies out toward you as it spreads. Share is 0.55 to 1 from
  a hash of the particle's place in the burst (tile, ring index, copy), fixed for its
  life, which gives the burst volume without any frame-to-frame jitter.
- Reach in px (63% of the way): shatter 8, rings 24, rewards 12, so a burst is clearly
  off the deck within its first few frames. Share is 0.6 to 1.
- The craft's own sequences (death, exit) don't use spread: lift by spread made
  its pieces fan out in a neat V. Each piece has its own profile, hashed from its place in
  the craft and fixed for its life, run on the sequence's progress (|transition ticks| /
  100): a quarter stay low (0.1 to 0.35 of the reach), the rest go 0.45 to 1, each starts
  up to 12 frames late and rises over 10 to 35 frames from zero slope. The exit's pieces
  still fly out like that: they start from the trail's places and spread across the whole
  deck, so few of them cross the craft, and the stage clear's warp-out is still a show.
- The core sprite is still the craft in play through the exit (you steer it and collect
  power-ups), and it rises to `deck_craft_rise` (0.9 m, never more than the large effect
  reach, so never nearer than 0.6 m from the eye) as the warp-in's counterpart. The warp-in's
  core comes down from the reach over its last 30%, fast at first and slowing to land; the
  exit's lifts off slowly and speeds up as it pulls away: rise x u^2, u = progress / 0.9, so
  it's at the top by tick 90 of 100 and held for the last 10 while the display lags catch
  up. Zero slope at the start, and the speed grows the whole way up. The game moves the exit
  and the warp-in on every 6 game frames (100 ms; the exit is about 10 s), so the height
  comes in stairs, 2 cm tall near the exit's top. The renderer smooths the craft's height at
  display time with two lags, reset when a craft shows up: 40 ms each for the warp-in and
  100 ms for the exit, since 40 ms would leave the rising core's speed pulsing by about a
  third every tick. The core isn't cut out of the HUD's
  rectangles, so a centred announcement can't punch a hole in the ship; the text is drawn
  over it.
- Whenever the craft is off the deck (the exit's rise, the warp-in's landing) it lights
  a soft round pool on the deck straight under it. It used to be a shadow, but the deck
  under the craft is mostly black, and a shadow can only dim light that's already there.
  The pool is the craft's own hue at full brightness (pink in play, violet for the exit's
  darker core), so it reads as the ship's light rather than a new colour. It's light, not
  a fill: drawn first in the playfield's pass with the beams' screen blend, falling off
  as (1 - r^2)^2 to nothing at its edge, so everything on the deck (pickups, shots, the
  world grid) is drawn over it or adds to it. Strength 0.45 x `deck_craft_glow`, coming
  in over the first centimetre (so it's gone as the craft lands), divided by its spread
  and fading by exp(-h / 0.3 m) higher up; its radius goes from half the craft's size to
  the craft's size (spread 1 + 5 x height, at most 2). In practice 0.40 at about 1.5 cm,
  0.25 at 8 cm, 0.15 at 10 cm and almost nothing at 90 cm. The
  strength shown follows that through two 100 ms lags, so it never pops: when the craft
  goes at the end of the exit, or drops the last 2 cm in one frame at the end of a
  warp-in, the glow fades out where it was over about 0.3 s.
- The warp-in and a power-up collection run the other way: the pieces converge onto the
  craft, so each piece starts in the air and lands. They share drawing 9's negative branch
  with the exit; the exit is the reverse transition, a collection has the craft's flag 128
  set (and lasts 20 ticks), the warp-in neither (50 ticks). They start deeper in front of
  you than the break-up: a quarter of the pieces at 0.4 to 0.6 of the reach, the rest 0.62
  to 1 (median about 0.78, so 0.70 m of the 0.9). Each piece holds at its height, then
  comes down on a smootherstep (zero slope and acceleration at both ends) over 30 to 60%
  of the warp-in or 40 to 65% of a collection, landing somewhere in the last 4 to 20%.
  Every piece holds for at least the first 15%. So the craft assembles out of the air in
  front of you a piece at a time and is whole on the deck at the end. The warp-in's core
  comes down over its last 30%. A collection's core stays on the deck: the craft is still in play
  there, and before this it jumped 0.75 m toward you for every power-up.
- Shattered enemies use the same per-piece profiles over the shatter's life (its scale runs
  0 to 65536 in 32 ticks) instead of their spread, which made a cone like the craft's V.
- The craft's trail: the followers behind it (drawing 0, one silhouette every 4 ticks back
  along its path, sheep power minus one of them, so up to 8) sink back behind the deck
  with age, `deck_trail_depth` * (1 - exp(-(age / 14)^1.5)), age in game updates (4 a
  follower): a third of the depth at 8, 70% at 16, 97% at the oldest (32), so the trail
  streams back into the tunnel and reads even with one or two followers. They go straight
  back along the deck normal, so they shrink a little and drift toward the tunnel's centre
  as they go. The followers still fire from their places on the deck. A follower's age is
  fixed by its place in the trail, so its depth never moves frame to frame, and it doesn't
  jump when the sheep power changes. The craft itself stays on the deck. They're their own
  layer (`VrLayer::Trail`). Since they're behind the playfield now, they're clipped to its
  box like the layers back there, and they're drawn first, writing depth: the grid and
  stars behind the deck are depth-tested against them (so a grid plane in front of a
  follower still lights over it and one behind it is hidden), and the playfield covers
  them. `deck_trail_depth` 0 puts them back on the deck. Before 2026-11-24 the trail rose
  toward you; the old key `deck_trail_forward` still reads as the depth.
- The sheepiezapper's bolt arcs toward you: each beam endpoint at 4t(1 - t) * 0.5 by its
  place t along the line from the craft to the target, so both ends stay on the deck and
  the middle comes out 35 cm. The target spark sits at its end, on the deck.
- Classes and reach in metres at the defaults: large (the craft, the bolt) 0.90, medium
  (shatters, rewards) 0.90 * 0.55 = 0.495, small (rings, companion burst) 0.90 * 0.3 =
  0.27. `deck_effect_forward` is capped at `deck_distance - deck_near_fade - 0.1`, so
  effects always stay at least 10 cm behind the near fade (0.6 m from the eye at the
  defaults, 20 cm behind it).

The HUD stays where it was and readable: effect fragments nearer than the HUD plane are
discarded inside the HUD's rectangles as each eye sees them (the rule forward lines
already used), and parts behind it are covered by the HUD as before. Moving the HUD nearer
than the effects would put it 0.7 m out from the deck, with a big vergence jump from the
play to read the score, and leave the corners hanging in mid-air.

Pitch (`deck_pitch`): the deck tilts its top away about a point that slides down the
seated gaze. At pitch p the view to the deck centre drops by p/2, so 45 degrees is looked
at 22.5 degrees down and a 90 degree table at 45. The design eye stays on the deck
normal, so the background layers fall away beneath the tilted deck.

Size: the default deck is 1.2 m wide at 1.5 m (1.6 m tall in Standard): 43.6 degrees wide
(+-21.8) and 56.1 tall (+-28.1). The whole world sits inside the Frame's view at once; the
centre third needs no head movement at all, and the top and bottom rows are a 28 degree
glance, about where eye-only looking stops being comfortable, so a small nod covers them.
A logical pixel is 2.5 mm (0.1 degree), so the ship is about 1.5 degrees across. Arse on
Fire's square world is 1.2 x 1.2 m, +-21.8 degrees both ways. Going wider than this puts
the HUD corners past a comfortable glance; going smaller makes the craft hard to read.

## Pointer

A thin beam from the right hand's aim pose (the pose the host already uses for
`playfieldPoint`, synced at the frame's predicted display time) and a 7 mm dot laid flat on
the surface it hits, 1 cm toward you, with the beam ending 2 cm short. The host passes it
each frame through `EyeRenderer::pointer(PointerState)` before `prepareFrame`.

Everything is drawn into the eye pictures (no quad layers), so the in-eye rule applies: the
pointer is depth-tested against the eye picture and covered parts show faintly (beam 1/4,
dot 1/2). Lifted sprites (effects, HUD) write the eye's depth while they're drawn, far to
near, with empty texels discarded; beams don't, since they're light rather than surfaces.
The pointer is drawn after the phosphor resolve and samples that depth.

It shows in menus, pause and the other frontend screens as above. In live play it runs from
the hand to the craft instead (`pointer_in_play`, on by default): the craft sits where you
point, so the beam is a tether rather than a cursor, and there's no dot (the craft is where
it lands).

- Colour: a hue that goes once round the colour wheel every 6 s (a cosine palette, RGB 120
  degrees apart), lifted a quarter of the way to white like a phosphor line's core. It
  sweeps slowly and never flashes.
- Fade: full strength from 8% of the way out of the hand until 35 cm before the craft, then
  down to nothing, ending 3 cm short, so the craft is never covered.
- It always ends on the deck under the craft, where its glow is: also while the core
  rises through a stage clear or comes down through a warp-in (the core is marked as the
  craft in drawing 9's negative branch), so steering still reads as the ship being on the
  playfield. It's depth-tested against the lifted core, so it shows at 1/4 where it runs
  under it. It never just goes. When there's no craft at all (after the exit, a
  death's break-up, the gap before a warp-in) its end slides over 0.2 s to where the aim
  meets the deck and the menu's dot grows there, in the same colour, with a 4 cm taper
  into the dot; it slides back onto the craft the same way when one shows up. Collecting
  a power-up and the stage's intro text don't change it: the craft is on the deck. In
  pause it's the menu pointer on the HUD plane, as before.
- Depth: the same in-eye rule as the menu pointer. It's depth-tested against the lifted
  sprites (effects, the HUD) and shows at 1/4 where they cover it. It ends at the craft,
  so it never crosses the deck; the trail is behind it.
- Sound: `Audio::render` keeps the RMS of each block it mixes (both channels, after the
  clip; the device asks for 5 to 21 ms at a time) in an atomic, and the host reads it once
  per XR frame into `SoundPulse`: -26 dB is 0 and -10 dB is 1, rising with a 50 ms time
  constant and falling with 350 ms. The beam's light is 0.55 + 0.45 * `pointer_pulse` *
  pulse, so at the default 0.6 it moves between 0.55 and 0.82 of full, and at the most
  (1.0) between 0.55 and 1.0. Photosensitivity: it never goes dark (the floor is 0.55),
  the 350 ms release keeps big swings to about 1.5 a second at most, which is under the 3 a
  second flash limit, and it's one 3 px line, a tiny part of the view. The mixed level is
  ahead of what you hear by the device buffer (10 to 40 ms), which reads as in time.

## Key map

Port-specific keys under `vr.` (settings standard section 7), with environment
overrides. `DioramaPlacement::applyEnvironment` reads them; `repair` clamps them.

| Key | Override | Default | Range | Meaning |
| --- | --- | --- | --- | --- |
| `deck_distance` | `GRPP_VR_DECK_DISTANCE` | 1.5 m | 0.5-5 | Seated head to playfield centre |
| `deck_height` | `GRPP_VR_DECK_HEIGHT` | 1.2 m | 0.3-2.5 | Stage height of the seated design eye |
| `deck_width` | `GRPP_VR_DECK_WIDTH` | 1.2 m | 0.2-4 | World width; height follows the edition (1.6 m at 3:4) |
| `deck_depth_scale` | `GRPP_VR_DECK_DEPTH_SCALE` | 0.3 | 0.02-2 | How far back the layers go; 1 is true perspective |
| `deck_pitch` | `GRPP_VR_DECK_PITCH` | 0 deg | 0-80 | 0 upright; tilts the top away like a table |
| `deck_tunnel_forward` | `GRPP_VR_DECK_TUNNEL_FORWARD` | 1 | 0-1 | How far the tunnel comes toward you: 0 stops it at the deck, 1 runs it to the near fade |
| `deck_effect_forward` | `GRPP_VR_DECK_EFFECT_FORWARD` | 0.9 m | 0-1, and 10 cm behind the near fade | How far the largest effects (the craft breaking up, the bolt) come toward you at full spread |
| `deck_effect_medium` | `GRPP_VR_DECK_EFFECT_MEDIUM` | 0.55 | 0-1 | Shatters and reward bursts, as a share of `deck_effect_forward` |
| `deck_effect_small` | `GRPP_VR_DECK_EFFECT_SMALL` | 0.3 | 0-1 | Impact rings and the companion burst, as a share of `deck_effect_forward` |
| `deck_near_fade` | `GRPP_VR_DECK_NEAR_FADE` | 0.4 m | 0.3-1.5 | Nothing in front of the deck is left by this distance from the eye |
| `deck_trail_depth` | `GRPP_VR_DECK_TRAIL_DEPTH` | 0.25 m | 0-1 | How far the oldest follower in the craft's trail sinks behind the deck; 0 keeps the trail on the deck. The old `deck_trail_forward` (`GRPP_VR_DECK_TRAIL_FORWARD`) reads as this when it isn't set. Experimental |
| `deck_craft_rise` | `GRPP_VR_DECK_CRAFT_RISE` | 0.9 m | 0-1 | How far the craft's core rises off the deck through a stage clear, where it's still in play; never more than `deck_effect_forward`'s reach. It lights a glow on the deck and the tether stays on the deck. The old `deck_craft_hover` (`GRPP_VR_DECK_CRAFT_HOVER`) reads as this when it isn't set |
| `deck_craft_glow` | `GRPP_VR_DECK_CRAFT_GLOW` | 1 | 0-2 | Strength of the glow on the deck under the craft while it's off the deck (stage clear, warp-in); 0 turns it off |
| `pointer_in_play` | `GRPP_VR_POINTER_IN_PLAY` | 1 | 0 or 1 | In live play the pointer runs from the hand to the craft; 0 hides it in play, as before |
| `pointer_pulse` | `GRPP_VR_POINTER_PULSE` | 0.6 | 0-1 | How much the play pointer's light follows the game's sound: light 0.55 + 0.45 * this * level |

The HUD lift (14 cm) and the background gap (5 cm) are constants in `DioramaPlacement`,
not keys. The old `deck_effect_lift` (`GRPP_VR_DECK_EFFECT_LIFT`, the top of three flat
layers at 4, 8 and 12 cm) is still read: it sets `deck_effect_forward` when that isn't
given, so an old 0.12 means the craft's particles reach 12 cm.

## Draw inventory

| Draw kind | Flat rule | VR rule |
| --- | --- | --- |
| Grid planes (`decorative` beams and ramps, sheet -3) | Screen-space beams, GPU atlas (mode 12) | Regenerated with CPU ramps (compact 3), over the whole world from the centred camera; each plane at its own depth behind the deck, through it at game depth 1280 (`forwardFrom`) and on to 128 (`nearestDepth`), drawn a canvas beyond each edge (`forwardMargin`) once in front |
| GPU grid marker (sheet -4) | Atlas draw | Not used; compact 3 replaces it |
| Stars (star span, sheet -3, splash) | Screen-space dots | At `12 z / 2^24` (the game projects by 1/z, so z is the true depth); behind, through the panel at ratio 2.5 like the grid, and in front of it; kept a canvas beyond each edge |
| Glyphs from depth (`glyphTrail`, sheet -3, `depth` > 0): arriving waves, the warp-in, score and reward glyphs | Projected dots | At `scale / 4096`: behind when above 1, in front when below (score glyphs start near you and fly away into the tunnel) |
| The craft's trail (drawing 0's followers) | Silhouettes | `VrLayer::Trail`: each follower lifted by its age, up to `deck_trail_forward` |
| Ship (drawing 0), primary shots (2), secondary shots (15), pickups and heads (3), bodies (6), enemy shots and chain shots (10), companion (13), spawner stars (11), world grid cells and lasers | Screen-space sprites and beams | On the deck: one gameplay plane, so hits read right |
| Impact rings (drawing 12: hit enemies, destroyed pods), companion burst (13 at scale >= 1) | As above | Small effects (`VrLayer::Effect1`), each cross at its own depth by radius |
| Shattered enemies (drawing 1), reward bursts (5, no constructor in this source yet) | As above | Medium effects: shatter fragments on per-piece profiles over the shatter's life, reward crosses by spread |
| The craft breaking up, leaving at a stage clear, warping in or collecting a power-up (drawing 9), the sheepiezapper lightning and target spark (HUD pass) | As above | Large effects: per-piece profiles (rising for the death and exit, landing for the warp-in and a collection), the bolt in an arc; the exit's core rises `deck_craft_rise` up with a glow on the deck under it, a collection's core stays on the deck; drawing 9 no longer stops at the old view's edges |
| Death and revival announcements (drawing 16), stage intro text, the warp-out sprite | Screen space | Screen text (`VrLayer::Screen`): centred on the deck, on the HUD plane |
| HUD (`hudAnchor` set) | Screen anchors | At the world deck's edges by anchor, on the HUD plane, unclipped, world-locked |
| Pause menu, game over prompt | Centred overlay | Screen text on the HUD plane over the frozen world |
| Menus and frontend | Screen space | A centred panel on the deck |
| Clear colour (flash) | Viewport clear | A fill over the canvas's area |
| Reference raster (sheet -2, Original) | Nearest texture | Original mode: the RGB565 raster of the panning view, as a panel |
| Enhanced artwork (title logos, splash, announcements, level arrow) | RGBA artwork textures, linear | The same textures, mipmapped, wherever flat Enhanced draws them |
| Desktop cursor | Window overlay | None; the VR pointer replaces it in menus |

The layer tags are set where the source draws (`SourceVisuals::entity` by drawing mode, and
the zap and screen text in `Game::hud`). The flat renderers ignore them.

Beams in 3D: both endpoints are stage positions, projected per eye in the vertex shader
and expanded into the same screen-space capsule the flat `BeamMesh` builds, so the
phosphor core, halo, ramps and the logarithmic RGB10_A2/R8 accumulation and resolve are
the flat ones. Line width is constant in angle, 2 px per 720 px of the flat game's screen
height (half the world deck's height), like a vector monitor drawing every line alike.
Near and far lines therefore read as they do flat, in both eyes, while their positions
carry the disparity.

## Frame protocol

- The host calls `DioramaRenderer::source(canvas, original, decorativeOffset, layout)` (the
  layout says whether the canvas is the whole world or a panel), `pointer(state)`, then
  `prepareFrame` once per XR frame, then `renderEye` for each eye.
- `prepareFrame` does all shared work: decoration resampling, depth placement, building
  one beam buffer and one sprite vertex buffer, one upload each (`glBufferData`
  orphaning; the beams then go by a GPU copy into an RGBA32F texture, five texels a
  beam, 800 beams a row), and the Original raster upload. It never touches game state. The
  resampled grid and stars go into kept scratch canvases and are read in place of
  the source's spans, so the canvas is never copied (5.0 to 3.1 ms on the bench,
  same content hash over 120 frames, all 49 bench images byte-identical).
- `renderEye` only sets the eye's matrices and draws: one indexed draw per beam run (four
  vertices a beam, which the vertex shader turns into a beam index and fetches),
  one draw per sprite run, then the phosphor resolve into the eye's framebuffer. No
  readback and no buffer maps. The accumulation targets are shared and sized to the eye.
- `playfieldPoint` intersects a ray with the deck (the HUD plane while paused) at any pitch
  and returns deck coordinates, the whole world; it returns false for rays that miss the
  deck rectangle, run parallel or hit it from behind. The host maps them back: in play a
  world point W is the game's pointer W / 2, because the source puts the craft at
  camera + x with the camera at x (`Game::sourceStep`); panels divide out their scale.

## Evidence

| Feature | Build | Unattended evidence | Wearer |
| --- | --- | --- | --- |
| Stereo diorama, pitch 0/45/60, yaw +-30, 20 cm head shift | 2026-11-23 `vr-renderer` | `grpp_vr_bench` dumps at 2160x2160 per eye, 64 mm IPD | Not yet |
| Grid planes travel in depth | 2026-11-23 | Side and top views 30 ticks apart; plane distances printed per frame | Not yet |
| Disparity | 2026-11-23 | Rendered dot on the deck: 46.08 px measured, 46.08 expected; far grid depth (6.45 m): 10.71 px, 10.72 expected | |
| `playfieldPoint` | 2026-11-23 | Rays through nine deck points at pitch 0/30/45/60: worst error 0.00004 logical px | |
| Per-eye GPU time | 2026-11-23 | Timer queries, llvmpipe: about 51 ms per eye at 2160x2160 with 12,348 beams (relative only) | |
| Diorama on the Frame, in play | 2026-11-23 `vr-host` | Steam launch, forced render off-head, `--play`, both eyes dumped at 2160x2160 at pitch 0 and 45: grid, ship, shots, glyph trails and HUD on the deck in both eyes, `glGetError` 0 | Not yet |
| Per-eye GPU time, Adreno 750 | 2026-11-23 `vr-host` | Timestamp queries read four frames late, in play: 2.7 to 2.9 ms per eye in the first 10 s window (36 fps, clock not sampled); 6.9 to 7.5 ms per eye in later windows with the GPU at its lowest clock, 231 MHz, because standby holds the loop at 8 fps. Scaled to 903 MHz that's about 1.8 ms, but a top-clock number needs a worn run | Not yet |

| Whole world on the deck | 2026-11-23 `vr-depth-world` | `world-*` dumps at a busy stage 8 moment, pitch 0 and 45, yaw +30, 20 cm head shift | Not yet |
| World view never touches the game | 2026-11-23 | `vr_world_isolation`: 4000 ticks per edition, world view drawn every tick, state hashes identical to a plain run | |
| Pointing across the world | 2026-11-23 | `playfieldPoint` on 480x640 at pitch 0/30/45/60: worst 0.00007 logical px. Craft held at five pointed targets: within 0.6 px of each | |
| Tunnel through the deck | 2026-11-23 | Mapping at ratio 1: 0.45 mm step, 0.462 m per ratio behind vs 0.474 in front. Planes followed over 300 native ticks: 9 crossings, largest step 9.9 mm against 32 mm elsewhere near the deck. `cross-*` dumps 2 ticks apart | |
| Disparity in front | 2026-11-23 | Top effect layer (1.38 m): 50.09 px, expected 50.09, +4.01 px crossed against the deck. Glyph at ratio 0.6 (1.13 m): 61.09 px, expected 61.08, +15.01 px crossed | |
| Pointer | 2026-11-23 | `pointer-menu`, `pointer-pause`, `pointer-behind-effect`: dot under a 12 cm lifted block at 0.50 of its open brightness, beam 6 cm short of the deck at 0.25 | Not yet |
| Content a frame ahead, Frame | 2026-11-23 `vr-perf` | Forced runs in standby, `--play`, first 10 s window (36 fps, clocks low, so relative only): ahead off render 6.09 + finish 10.93 ms, ahead on 6.41 + 5.13; `gpu_lag` 0.8 to 1.3 ms, `gpu_tail` 0.1 to 0.3 ms. `TU_DEBUG=sysmem` read 4.0 ms per eye against 4.8 in the same booking, one run each, not adopted | Not yet |
| GPU per eye, whole world | 2026-11-23 | llvmpipe, relative only, busy stage 8 moment: 55,676 beams, 99-112 ms per eye at pitch 0 and 45, against 88-90 ms for the old panning view's 15,521 beams in the same bench (about 1.2x) | |
| Tight beam footprints, beams by vertex index | 2026-11-23 `vr-gpu-grid` | llvmpipe: whole world 96.0/99.7 to 56.2/60.1 ms per eye, panning view 80.8/84.0 to 50.1/52.3. Frame, forced standby runs, `--play`: first window 4.78 to 3.35 ms per eye, lowest clock 8.45 to 6.95. All 49 dumps against the previous round: worst pixel 30 at one clip edge, then 6, mean under 0.00003 a channel; frame to frame change of the faint far dots the same to four decimals | Not yet |
| Effects in depth | 2026-11-23 `vr-burst-depth` | `burst-*` dumps: a craft break-up, an enemy shatter and an impact ring, side views and eye pairs 18 ticks apart plus a 20 cm head shift. Craft break-up 113 to 139 fragments, lift median 0.24 m, 90% 0.41, max 0.57; shatter fragments 0 to 0.18 m over 36 ticks, still rising; ring crosses 0.03 to 0.20 m. Nearest effect 0.93 m from the eye (near fade 0.5). Particle at full reach (0.8 m): 86.40 px, expected 86.40, +40.32 px crossed. Pointer under a 12 cm effect: dot x0.50, beam x0.25. llvmpipe whole world 57.4/63.0 to 60.2/65.6 ms per eye, with the unchanged panning view moving 55.7 to 59.2 in the same runs (noise). Frame, forced standby run, `--play`: first window 3.14/3.22 ms per eye (3.35 last round), lowest clock 6.88/6.95 (6.95) | Not yet |
| More in front, no phone edge | 2026-11-23 `vr-more-forward` | Same bench before and after (`seq-*`, `side-near-p00`, `top-p00`, `world-p00-yaw0`). The craft's sequences followed every 3 ticks: death (stage 8) 0 pieces past the old 240x320 view before, 36,668 after (up to 396 a frame, 1104 px past it); exit (stage 1, the stage clear) 0 before, 95,358 after (up to 437 a frame, 1280 px, the margin); warp-in 0 before, 23,492 after. Lift over each sequence, median/90%/max: death 0.12/0.30/0.57 m before, 0.57/0.81/0.90 after; exit 0.18/0.37/0.59 before, 0.67/0.84/0.90; warp-in 0.17/0.32/0.57 before, 0.63/0.83/0.90. The bench's `craft-breakup` moment (12 ticks into the warp-in) median 0.24 to 0.69 m. Shatter 36 ticks in: median 0.11 to 0.29 m, max 0.18 to 0.37; rings median 0.12-0.15 to 0.19-0.23, max 0.20 to 0.27. Nearest effect 0.60 m from the eye (near fade 0.4), its disparity 115.19 px, expected 115.20, +69.10 px crossed. Beams in front at the busy moment 1,804 to 4,294 (all beams 55,676 to 57,714); nearest grid in front 1.24 to 0.67 m, splash stars to 0.44 m. Crossing at ratio 2.5: 0.45 mm step, 0.462 m per ratio behind vs 0.450 in front; 9 crossings in 300 ticks, largest step 9.4 mm against 12.5 mm elsewhere. Pointer under a 12 cm effect still x0.50/x0.25. llvmpipe, one run each, same machine: whole world pitch 0 59.2/64.7 to 62.3/67.4 ms per eye (1.05x/1.04x), pitch 45 66.5/73.6 to 72.8/78.2 (1.09x/1.06x), warp-in moment 40.5/43.4 to 46.4/49.0 (1.15x/1.13x), the panning view 57.1 to 61.7; CPU build 3.70 to 4.02 ms. Frame, forced run, `--play`: the headset was awake and facing away from the deck (both builds' dumps black), so its 0.55/0.53 to 0.58/0.54 ms per eye isn't a content cost; the render thread's CPU build went 4.37 to 5.00 ms (thread 5.0 to 5.6 ms of 8.33) | |
| Craft cloud, core flies off | 2026-11-23 `vr-craft-burst` | Same bench before and after, `seq-*-top` (45 degrees down from above the seat) and `seq-*-side` (53 degrees from the right): the death's pieces made a sharp V before and a scattered cloud after. Per-frame correlation of a piece's lift with its sideways distance from the craft: death 0.74 to 0.05, exit 0.37 to 0.01, warp-in 0.50 to 0.01. Lift median/90%/max over the sequences: death 0.57/0.81/0.90 to 0.26/0.74/0.90 m, exit 0.67/0.84/0.90 to 0.43/0.79/0.90, warp-in 0.63/0.83/0.90 to 0.21/0.69/0.90. Core lift every 30 ticks of the exit: 25, 37, 41, 43, 44, 45 cm and held at 45 before; 9, 32, 57, 75, 84, 88, 90 and held at 90 after. Nearest effect 0.60 m from the eye. Beam counts and llvmpipe times unchanged (57,714 beams, 59.8/65.4 against 64.0/69.2 ms per eye in one run each) | |
| Enhanced artwork, flat against VR | 2026-11-23 `vr-enhanced-parity` | `grpp_vr_compare`, flat 720x960 against the design eye, same moment. Light VR/flat: splash x0.98, title x0.97, about menu x0.96, level select x1.20 before the panel HUD fix and x0.95 after; orange menu text 244.8/100.7/4.2 in both. What's left on panels is the stars (far stars fade over the last quarter of their travel in VR) and the mipmapped artwork; the tunnel off changes nothing (x0.96 to x0.97). Line width across one beam: 3.13 px in both, 0.100 degrees. The grid, same lattice: light x1.02. Busy moment and death: VR x0.84 and x1.02, from the whole world (grid from the centred camera, HUD at the world's edges, announcements centred on the world, effects lifted). Play beams and content hash unchanged on the bench (57,714, 7baace1dbbad2100); llvmpipe 59.1/65.2 against 60.8/65.5 ms per eye, one run each. Frame, forced runs, `--play`, same booking, headset awake but facing off the deck: `gpu_eye` 1.26/1.55 before, 1.27/1.56 after | |
| Trail, converging sequences, shatter profiles, play pointer | 2026-11-24 `vr-trails-pointer` | Bench round (`round-trails.txt`; the session chases power-ups so the craft collects some). Trail at sheep power 2: the follower 9 cm up (3.6 before the curve change, 0 flat), no change frame to frame over 30 ticks, nearest 1.41 m from the eye. Warp-in median/90%/max 0.21/0.69/0.90 m before, 0.22/0.70/0.90 after, piece median every 12 ticks 59 down to 0 in both (the old exit profile run backwards already landed the pieces; now each piece has its own landing time). Power-up collection 0.24/0.70/0.90 m, piece median 57, 54, 46, 38, 26, 15, 6, 1, 0 cm every 12 ticks, core 0 cm the whole way (it used to sit at 75 cm). Shatter median every 12 ticks 11, 21, 28, 30 ... 38 cm before, 3, 14, 24, 30 ... 32 after, max 0.47 to 0.48 m. Nearest effect 0.60 m (near fade 0.4). Play pointer: hue sweeps red, magenta, blue, cyan, green, yellow over 0 to 5 s; light added along the beam 334 at 30 to 70% of the way, 269 at 80%, 94 at 90%, 25 at 95%, 0 at 99%; faint across a 45 cm lifted block. Sound pulse over the game's own sounds through the real mixer (`audio-trace.txt`): light 0.69 while firing, 0.77 just after the death, 0.63 in the tail after, top 0.80, largest change in one frame 0.022. Busy moment content hash unchanged (d9ef9d76eeb0c410). Frame, forced runs in one booking, headset awake, `--play`, trail and play pointer off/on by key: `gpu_eye` 2.67-2.84/2.92-3.16 and 2.14-2.33/2.20-2.42 off, 2.23-2.37/2.34-2.45 and 0.71-0.76 on (the last facing away), so the spread is where the headset faced, not the change | |
| Trail into depth, tether through a stage clear | 2026-11-24 `vr-trail-invert` | Bench round, before (6c5fb00) and after. Trail at sheep power 2: the follower 9 cm in front of the deck before, 9 cm behind it after (renderer's deepest 0.088 m), no change frame to frame over 30 ticks; `trail-t0-side` and `-oblique` show it behind the deck. Stage clear on stage 1, one prepared frame per game update at 60 Hz: the play pointer shown on 695 of 695 frames, its end on the core to 0.0 mm the whole exit while the core rose to 0.90 m, then with no craft (frame 604 on) its end went from 83 cm off the deck to on it within 20 frames, with the dot (`clear-pointer-k*`). Full bench passes; `vr_world_isolation` passes | |
| Small hover and a shadow at a stage clear | 2026-11-24 `vr-exit-shadow` | Bench round, stage clear on stage 1 at 60 Hz (`clear-*`). Core lift before: 1 - exp(-(p/0.15)^2) of 0.90 m, up to about 5 cm a game tick, ticks about 6 frames apart. After: up to 8.00 cm, every 6 frames 0.00 at frame 12, 0.49 at 102, 2.06 at 174, 4.16 at 240, 6.04 at 300, 7.38 at 360, 7.95 at 420, 8.00 from about 440 to the end at 604; largest change in one frame 0.42 mm. Tether end on the deck point under the craft to 0.0 mm the whole exit, shown on 695 of 695 frames. Shadow darkening comes in from 1 mm up, reaching 0.82 by 2 cm up and 0.74 at the top, edge 4 to 14 mm. A 5x5 sprite pasted on the deck over the shadow stays whole (`clear-shadow-pickup`); with and without the shadow, the light in the changed box goes x0.93 there, since the deck under the craft is mostly black between the grid's crosses at that moment | |
| More depth for the warp-in and a collection | 2026-11-24 `vr-spawn-depth` | Bench round, before (f5cb57a) and after. Warp-in lift median/90%/max 0.22/0.70/0.90 m before, 0.51/0.83/0.90 after; piece median every 12 ticks 59, 59, 58, 57, 56, 54, 51, 48, 45, 42, 38, 34, 29, 24, 20, 15, 11, 7, 4, 2, 1, 0 cm before, 59, 71 (held to tick 96), 70, 70, 68, 65, 60, 54, 45, 36, 25, 15, 7, 2, 0 after. Power-up collection 0.24/0.70/0.90 m before, 0.49/0.82/0.90 after; piece median 57, 54, 46, 38, 26, 15, 6, 1, 0 cm before, 71, 71, 71, 68, 57, 36, 14, 2, 0 after; core 0 cm the whole way in both. Warp-in core unchanged (90 down to 2). Lowest start 0.36 m (0.09 before). Steepest drop in one game tick, from the profile: warp-in 7.7 to 11.3 cm, collection 19 to 21 cm. Nearest effect 0.600 m from the eye (near fade 0.4). Full bench and CTest pass, `vr_world_isolation` included | |
| A glow under the hovering craft instead of a shadow | 2026-11-24 `vr-hover-glow` | Bench round at 60 Hz, one game tick a frame (`clear-*`, `warpin-glow-*`). Stage clear on stage 1: glow 0.004 from 0.09 cm up, 0.40 at its top around 1.4 cm, 0.33 at 4 cm, 0.25 from 8 cm to the end of the hover; radius 21 to 30 mm; after the craft goes (frame 604) 0.11, 0.05, 0.02, 0.005, gone by 630. Warp-in from tick 2287: 0.004 at 90 cm, 0.146 at 10 cm, 0.26 at 2.7 cm, then the core drops the last 2 cm in a frame and the glow fades out over about 0.3 s. Largest change in one frame 0.015 (stage clear) and 0.017 (warp-in); the bench fails above 0.02. A 5x5 pickup pasted into the glow at the top of the hover: its 65 bright pixels are identical with and without the glow (`clear-glow-pickup`, `clear-noglow-pickup`); the light in the glow's box goes from 15/6/8 to 36/6/53 mean RGB. Full bench and CTest pass, `vr_world_isolation` included | |
| The stage clear's core rises to the reach | 2026-11-24 `vr-exit-rise` | Bench round, stage clear on stage 1 (`clear-*`). Before: up to 8.00 cm, largest step in one frame 0.042 cm at 60 Hz. After, at 60 Hz: 0.13 cm at frame 36, 0.94 at 72, 3.27 at 120, 15.3 at 240, 36.2 at 360, 66.1 at 480, 89.0 at 558, 90.00 from about 590 until the craft goes at 604; 5.8 cm at a quarter of the exit, 25.3 at half; never down; largest step 0.185 cm a frame in the first half and 0.339 in the second. At 120 Hz (game at 60 underneath): every 0.5 s 0, 0.17, 0.85, 2.1, 3.9, 6.2, 9.1, 12.6, 16.6, 21.2, 26.3, 32.0, 38.2, 45.0, 52.3, 60.2, 68.7, 77.7, 87.3, 90.0 cm; largest step 0.170 cm a frame, largest change between one frame's step and the next 0.0081 cm (with the warp-in's 40 ms lags it'd be about 0.06). At 90 Hz 0.227 cm and 0.0137 cm. Glow up to 0.393, largest change in one frame 0.019. Tether end on the deck point under the craft to 0.0 mm, shown on 695 of 695 frames. Warp-in trace unchanged. Full bench and CTest pass, `vr_world_isolation` included | |

Run the bench: `grpp_vr_bench <assets> <output dir>` from a `-DGRPP_VR=ON -DBUILD_TESTING=ON`
build (needs zlib for the PNG writer). It plays stage 8 to its busiest mid-wave moment,
writes `*-left.png`, `*-right.png` and half-size `*-sbs.png` images, and exits non-zero if
the tunnel continuity, disparity, `playfieldPoint`, pointer-to-craft or pointer occlusion
checks fail.

## Open

- GPU cost of the whole-world grid: a worn run needs to confirm `gpu_eye` at 120 Hz with
  the tight footprints (see Grid cost below). Standby runs scale the old worn 3.2/3.4 ms
  per eye to roughly 2.3 to 2.8. More of the tunnel in front added 4 to 9% per eye on
  llvmpipe at the busy moment, which would put that at about 2.4 to 3.0, near the 2.8 ms an
  eye that both eyes at 120 Hz allow. The Frame run that round faced away from the deck, so
  a worn `gpu_eye` is what settles it. If it's over, crossing at ratio 2
  (`BackgroundCrossRatio`) keeps about half the extra planes.
- `SourceVisuals::glyphTrail` reads one byte past a glyph row in some effects (AddressSanitizer,
  `visuals.cpp` row loop, `text[column]` with `column >= text.size()`). It's in the source
  path, not the VR one, and predates this work.

- Faint grid-dot aggregation: not done, on purpose. The flat beam path's merge of faint dots
  sharing a pixel (`BeamRenderer::draw`) only sees CPU grid dots, and flat Enhanced never
  makes any: it resamples the grid in mode 12, the GPU Arms and Cell Atlas, which draws every
  shade dot on its own like the diorama does. At the busy stage 8 moment the flat Enhanced
  canvas has 0 CPU grid dots. The same lattice on the deck from the design eye against flat
  (`busy-mid-wave-grid-same`): light x1.02, lit pixels 0.0627 against 0.0616. Merging in VR
  would cut beams (of 39,768 grid dots, 20,032 are faint and 12,119 share a pixel with
  another at the Frame's density from the design eye), but it would move VR off the flat
  picture, and since the planes travel every frame, which dots share a pixel changes every
  frame, and a sum of faint dots that each round away on their own can make a dot that
  doesn't. That's a flicker risk I didn't build it to measure. One beam per dotted arm was
  already tried and was slower on the Adreno (Grid cost below).
- Grid cost: a busy stage 8 recipe makes 55,676 beams, 45,240 of them single grid dots
  (the dotted planes, 15 shades a lattice arm) and 4,024 ramps. Most are faint, so their
  quads ran out to a halo reach (about 10 to 13 px at 2160) that added nothing: each quad
  now ends where every term of its light and core exposure is under 0.45 of a step of the
  RGB10 and R8 targets, which rounds away on blending (`GRPP_VR_TIGHT_BEAMS=0` restores
  the full reach). Forced standby runs, same booking: first window 4.73-4.84 ms per eye
  before, 3.35-3.42 after (0.71x); at the lowest clock 8.3-8.5 before, 6.9-7.0 after.
  At 1080 per eye the time only fell to 1.9-2.1 ms, so about half of what's left doesn't
  scale with pixels.
  Tried and dropped: one beam per dotted arm (55,676 beams down to 13,500, CPU build
  5.5 to 1.6 ms), with the shades summed in the fragment shader. It was slower on the GPU
  (3.77 against 3.56 ms per eye in the first window, 7.6 against 7.1 at the lowest clock)
  and changes brightness where far dots overlap, because each separately blended dot
  rounds to the target (llvmpipe truncates; the Adreno's rounding isn't known).
