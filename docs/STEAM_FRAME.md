# Steam Frame VR

Current state of the Steam Frame VR port of Gridrunner++ Enhanced Edition. Branch
`steam-frame`. Upstream is Frogacuda/Gridrunner-Enhanced-Edition at `f6bcbd5` (v1.2.0).

## Base

- Native C++17 rebuild from a decompilation of the 2002 Windows release. About 9,400
  lines in `src/`. SDL3 3.2.24 for host services, its own GLES 3.0 renderer
  (`gles_renderer`, `beam_renderer`), no depth buffer.
- Simulation: `Game::step` at the source's 30 ms decisions, with `NativeMotion` at
  200 Hz. `FixedCadence` advances from deadlines, so the display rate doesn't change
  gameplay. Presentation is rebuilt from game state without advancing it
  (`renderNative`). That's the split VR needs: one simulation, two eye passes.
- The Windows and Android builds are tested upstream. Apple is experimental. Linux isn't
  validated upstream.

## What the picture is made of

All drawing goes through `Canvas` as a list of `Draw` records in a 240x320 logical
viewport (400x400 in Arse on Fire). Projection happens in game code, before the
renderer, but it's a real 1/z perspective:

| Layer | Where | Depth information |
| --- | --- | --- |
| Grid planes behind the playfield | `background.cpp` (`DecorativeGrid`) | Planes at depth 4096 down to 512 in steps of 512, `x = dx / depth` |
| Starfield | `background.cpp` (`DecorativeStars`) | 1,000 stars with x, y, z |
| Enemies arriving from the distance | `formations.cpp`, `chains.cpp`, `visuals.cpp` (`glyphTrail`) | `Entity::depth` and per-point `TrailPoint::scale`, projected with `x / depth` |
| Ship, shots, pickups, playfield actors | `visuals.cpp` | On the playfield plane |
| Score, lives, multiplier | HUD anchors (`HudAnchor`) | Screen space |
| Menus and frontend | `frontend.cpp` | Screen space |

So stereo can come from each draw's own depth: carry the depth on `Draw`, emit 3D
positions, and project per eye. It doesn't need a flat screen.

## Route

Linux ARM64, cross-compiled against the Steam Runtime sniper sysroot, with the
setup from Star Fox Enhanced (also C++ and SDL3). It needs an OpenXR host and a
GL binding through Zink. The shaders are GLES 3.0. The Android APK in Lepton would
also work, since an ARM64 Android build already exists.

## Probe facts

2026-11-23, x86_64 Linux in WSL2 (GCC, Ninja, SDL3 3.2.24 from source):

- `grpp_enhanced` and all check programs build after one missing `<algorithm>`
  include (`tests/cursor_render_checks.cpp`).
- 33 of 51 CTest checks passed on the first run.
  - `text` and `frontend_original` failed because their fixtures are committed with
    CRLF and the checks read them in binary mode. On Windows, text mode strips the CR.
    Both pass after stripping the CR in the reader.
  - `display_isolation` fails on Linux at tick 0. The two games it compares differ only
    in struct padding: `PlayerState` byte 77 and `WorldState` byte 10 (after
    `bool forecast`). The check FNV-hashes raw struct bytes, padding included.
    It's a test artefact, not a simulation difference. Left as is.
  - The 15 `app_*` and `input_burst_*` checks need a non-blocking swap
    (`SDL_GL_SetSwapInterval(0)`), and WSLg's GL refuses it. Not a code problem;
    they need a real display.

## VR presentation (decided 2026-11-23)

A depth diorama. The playfield stands about 1.5 m in front of you, with the grid
planes and stars stacked behind it at their own depths and enemies flying out of
the distance in stereo. Its pitch is a setting: 0° is upright, and tilting it back
lays the whole diorama down like a table, for trying a tilted deck later. The ship
follows where the controller points on the playfield, like touch Control 1.

`include/grpp/vr_view.hpp` is the seam between the VR host and the renderer. The diorama
renderer, its key map and evidence are in `VR_ARCHITECTURE.md`.

## Open

- ARM64 cross build, OpenXR host, first two-eye probe on the Frame.
- Beam renderer cost at about 2160² per eye, times two, on the Adreno 750.
