# VR architecture

Current state of the VR presentation for the Steam Frame port. Everything here is behind
the `GRPP_VR` CMake option (default off). With it off, the flat build and its outputs
don't change. Platform and route notes are in `STEAM_FRAME.md`.

## Probe facts

- The game draws everything as `Canvas` `Draw` records in a 240x320 logical viewport
  (400x400 in Arse on Fire). Projection happens in game code, but it's a real 1/z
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
  The renderer needs `glVertexAttribDivisor`, so its constructor takes the context's
  `GetProcAddress`.
- Desktop bench GPU in WSL: Mesa llvmpipe (software). Its timings are relative only.

## The diorama

The playfield is a world-locked screen. A design eye sits `deck_distance` in front of its
centre, along its normal. Every layer behind it is built along rays from that design eye:
a draw at logical (x, y) with depth ratio r lands at

`design_eye + (deck_point(x, y) - design_eye) * k`, with
`k = (1 + deck_depth_scale * (r - 1)) + gap / deck_distance`

where `gap` is 5 cm for grid and stars and 0 for glyphs. So from the design eye the
picture is exactly the flat game, and each eye sees real 3D positions. `deck_depth_scale`
1 is true perspective (the far grid at 12x the deck distance); the default 0.3 puts it
about 5 m behind the deck. Ratios under 1 are clamped to the deck, so nothing comes in
front of the playfield and the HUD never sits behind what it overlaps.

Every layer is clipped to the four planes through the design eye and the playfield
edges, the 3D version of the flat scissor. From the design eye nothing shows outside the
playfield; move your head and you see the layers stacked behind it like a box.

Pitch (`deck_pitch`): the deck tilts its top away about a point that slides down the
seated gaze. At pitch p the view to the deck centre drops by p/2, so 45 degrees is looked
at 22.5 degrees down and a 90 degree table at 45. The design eye stays on the deck
normal, so the background layers fall away beneath the tilted deck.

## Key map

Port-specific keys under `vr.` (settings standard section 7), with environment
overrides. `DioramaPlacement::applyEnvironment` reads them; `repair` clamps them.

| Key | Override | Default | Range | Meaning |
| --- | --- | --- | --- | --- |
| `deck_distance` | `GRPP_VR_DECK_DISTANCE` | 1.5 m | 0.5-5 | Seated head to playfield centre |
| `deck_height` | `GRPP_VR_DECK_HEIGHT` | 1.2 m | 0.3-2.5 | Stage height of the seated design eye |
| `deck_width` | `GRPP_VR_DECK_WIDTH` | 0.9 m | 0.2-4 | Playfield width; height follows the edition (1.2 m at 3:4) |
| `deck_depth_scale` | `GRPP_VR_DECK_DEPTH_SCALE` | 0.3 | 0.02-2 | How far back the layers go; 1 is true perspective |
| `deck_pitch` | `GRPP_VR_DECK_PITCH` | 0 deg | 0-80 | 0 upright; tilts the top away like a table |

HUD lift (3 cm in front of the deck) and the background gap (5 cm) are constants in
`DioramaPlacement`, not keys yet.

## Draw inventory

| Draw kind | Flat rule | VR rule |
| --- | --- | --- |
| Grid planes (`decorative` beams and ramps, sheet -3) | Screen-space beams, GPU atlas (mode 12) | Regenerated with CPU ramps (compact 3, same look as the GPU grid), each plane at its own depth behind the deck |
| GPU grid marker (sheet -4) | Atlas draw | Not used; compact 3 replaces it |
| Stars (star span, sheet -3) | Screen-space dots | At their own z, fading in over the far quarter so the wrap doesn't pop |
| Glyph trails from depth (sheet -3, `depth` > 0) | Projected dots | At `scale / 4096` behind the deck |
| Playfield beams (ship shots, vectors, sheet -3) | Screen-space beams | On the deck plane |
| Sprites (sheet >= 0), fills (sheet -1), silhouette glow, intro gradient | Screen-space quads | Quads on the deck plane, same shader logic, perspective-correct |
| HUD (`hudAnchor` set) | Screen anchors | On a plane 3 cm in front of the deck, unclipped, world-locked (never rolls) |
| Menus and frontend | Screen space | On the deck plane |
| Clear colour (flash) | Viewport clear | A fill on the deck |
| Reference raster (sheet -2, Original) | Nearest texture | Original mode: the RGB565 raster as one texture on the deck |
| Enhanced title artwork | RGBA artwork textures | Not loaded yet: the source sprites show instead |
| Desktop cursor | Window overlay | None; the host's pointer owns it |

Beams in 3D: both endpoints are stage positions, projected per eye in the vertex shader
and expanded into the same screen-space capsule the flat `BeamMesh` builds, so the
phosphor core, halo, ramps and the logarithmic RGB10_A2/R8 accumulation and resolve are
the flat ones. Line width is constant in angle, 2 px per 720 px of playfield height, like
a vector monitor drawing every line alike. Energy is unchanged: the game already dims
far grid planes and glyphs. Near and far lines therefore read as they do flat, in both
eyes, while their positions carry the disparity.

## Frame protocol

- The host calls `DioramaRenderer::source(canvas, original, decorativeOffset)`, then
  `prepareFrame` once per XR frame, then `renderEye` for each eye.
- `prepareFrame` does all shared work: decoration resampling, depth placement, building
  one beam instance buffer and one sprite vertex buffer, one upload each (`glBufferData`
  orphaning), and the Original raster upload. It never touches game state.
- `renderEye` only sets the eye's matrices and draws: one instanced draw per beam run,
  one draw per sprite run, then the phosphor resolve into the eye's framebuffer. No
  readback and no buffer maps. The accumulation targets are shared and sized to the eye.
- `playfieldPoint` intersects a ray with the deck at any pitch and returns logical
  viewport coordinates; it returns false for rays that miss the deck rectangle, run
  parallel or hit it from behind.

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

Run the bench: `grpp_vr_bench <assets> <output dir>` from a `-DGRPP_VR=ON -DBUILD_TESTING=ON`
build (needs zlib for the PNG writer). It plays stage 8, writes `*-left.png`, `*-right.png`
and half-size `*-sbs.png` images, and exits non-zero if the disparity or `playfieldPoint`
checks fail.

## Open

- Enhanced title artwork textures, and the faint grid-dot aggregation the flat beam path
  does, aren't in the diorama yet.
- Grid cost: compact 3 makes about 12,000 beam instances on a busy recipe. On the
  Adreno 750 a whole eye measured 2.7 to 2.9 ms off-head (clock unknown) and 7 ms at the
  lowest clock; read `gpu_eye` from a worn run at 120 Hz before deciding whether to move
  the grid to an instanced 3D version of the GPU grid shader.
