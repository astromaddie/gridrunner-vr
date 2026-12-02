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

Since the same day the deck shows the whole world at once instead of the
panning phone-shaped window, 1.2 m wide at 1.5 m, and the tunnel keeps coming past the
playfield toward you while explosions and the like rise off it in three layers. Menus get a
pointer beam. Details and the reasons for the numbers are in `VR_ARCHITECTURE.md`.

`include/grpp/vr_view.hpp` is the seam between the VR host and the renderer. The diorama
renderer, its key map and evidence are in `VR_ARCHITECTURE.md`.

## Building for the Frame

The Frame build is a Linux ARM64 cross build with host Clang and LLD against
the Steam Runtime 3 (sniper) ARM64 SDK sysroot, the same setup as Star Fox
Enhanced. `tools/steam_frame/build.sh` does all of it: it downloads the sysroot,
the OpenXR SDK 1.1.63 and SDL 3.2.24 (each pinned by SHA-256, cached in the work
dir), builds a static OpenXR loader, builds the flat game (`grpp_enhanced`) and
the VR game (`grpp_enhanced_vr`, `-DGRPP_VR=ON`), checks the ELFs and puts the
package together. `GRPP_VR` is off by default and nothing else changes with it
off.

On Windows, use WSL2 with Ubuntu 24.04:

```sh
sudo apt install clang lld cmake ninja-build python3 curl rsync binutils-aarch64-linux-gnu
git clone <this repo> ~/gridrunner && cd ~/gridrunner
tools/steam_frame/build.sh ~/build/gridrunner-frame
```

Keep the clone and the work dir inside the WSL filesystem (or on a fast drive);
the sysroot is about 3 GB unpacked. On x86_64 Linux it's the same commands. On
a Mac, run them in an x86_64 or arm64 Ubuntu container. The Frame itself can't
be the build host for this route without its own toolchain.

What you get in the work dir:

- `flat/grpp_enhanced`, the flat game for ARM64 Linux;
- `package/GridrunnerVR/`: `grpp_enhanced_vr`, `libSDL3.so.0` (found through a
  `$ORIGIN` runpath), the game's `assets/`, `LAUNCH-STEAM-FRAME.sh`, notices and
  `BUILD-METADATA.json` (source revision and the SHA-256 of every file);
- `ELF-CHECK.json` from `tools/steam_frame/validate_elf.py`: AArch64, interpreter
  `/lib/ld-linux-aarch64.so.1`, nothing newer than GLIBC 2.31 / GLIBCXX 3.4.28
  (the sniper floor, under Steam Linux Runtime 4's 2.41 / 3.4.33 and the host's
  2.39), and every NEEDED library either base runtime or in the package.

The sniper sysroot's GCC 10 libstdc++ has no `std::bit_cast`; the game doesn't
use it today. The OpenXR loader is linked in statically.

## Installing and running

`tools/steam_frame/frame.sh` does the Frame side over SSH (from WSL here) and
follows the shared booking: claim, check nothing else is running, release.

```sh
tools/steam_frame/frame.sh install ~/build/gridrunner-frame/package/GridrunnerVR
tools/steam_frame/frame.sh run 40          # Steam launch, 40 s, pulls run.log
tools/steam_frame/frame.sh run 40 240      # forced render off-head, both eyes dumped at frame 240
FRAME_DIAG_EXTRA="GRPP_VR_ARGS=--play GRPP_VR_DECK_PITCH=45" tools/steam_frame/frame.sh run 40 300
```

`install` copies the package to `~/devkit-game/GridrunnerVR/`, registers it as a
devkit title (`SteamLinuxRuntime_4-arm64`, `steam_play=0`, `LAUNCH-STEAM-FRAME.sh`),
sets SteamVR's per-app rate for its app id to 120 Hz with `vrcmd`, reads it back
and hash-checks the installed copy. The rate is only ever set before launch; the
game never asks for a change. `run` launches through `steam.pipe`, because only a
Steam launch gets controllers, focus and the per-app rate.

The launcher keeps everything that has to survive under `$XDG_DATA_HOME`
(`~/.local/share` when unset): saves and options in
`Llamasoft/GridrunnerPlusPlus-Enhanced/` (SDL's pref path), logs in
`Llamasoft/GridrunnerVR-logs/run.log`. Eye dumps are armed with a one-shot
`diag.env` in the logs folder, which the launcher reads and deletes. A forced
render also keeps the game running off-head, and `GRPP_VR_ARGS` in that file
(say `--play`) goes on the command line, so a dump can come from play.

### Release package

`python3 tools/steam_frame/package_release.py VERSION WORK_DIR OUT_DIR` turns a finished
build into `GridrunnerVR-vVERSION-SteamFrame-install.zip` and `SHA256SUMS`. The ZIP holds
the package, `install-gridrunner-vr.sh`, `steam/steam_shortcut.py` (FrameZDoom's) and the
library art in `tools/steam_frame/art` (made by `make_library_art.py` from `resources/`).
The installer copies the package to `~/Games/GridrunnerVR`, checks it against
`BUILD-METADATA.json`, and adds an ordinary (non-devkit) shortcut called Gridrunner VR
with compat tool `SteamLinuxRuntime_4-arm64`, the art, and SteamVR's per-app rate at
120 Hz for the shortcut's own app id. Steam is stopped and started once for the shortcut.
It doesn't touch the devkit title `frame.sh` registers. `--name` installs a second copy
under another name, which is how a release gets tested next to an existing install.

## VR host

`src/xr/` behind `GRPP_VR`:

- `xr_host.cpp`: instance and session with `XR_KHR_opengl_enable` and only two
  optional extensions, each checked first (`XR_VALVE_frame_controller_interaction`,
  `XR_FB_display_refresh_rate`, the latter only to log the offered and current
  rate). GL binding is Xlib/GLX on SDL's x11 driver (gamescope's Xwayland), with
  the FBConfig taken from the drawable, since Zink's context query can return -1.
  Swapchain formats and blend modes are enumerated and logged; it takes
  `GL_SRGB8_ALPHA8` with framebuffer sRGB off, because the game's colours are
  already gamma-encoded, so they're encoded once. Eyes are sized from an absolute
  2160 (`GRPP_VR_EYE`), clamped to the runtime's max, with a 24-bit depth
  renderbuffer each. One projection layer every frame the runtime wants pixels.
- Frame loop: `xrWaitFrame` paces the main loop; the window is never swapped. The
  game keeps its own `FixedCadence` on its own clock and is never stepped per
  eye. The renderer gets `prepareFrame` once per XR frame with the predicted
  display time, then `renderEye` per eye. Each finished eye is flushed, there's
  one `glFinish` before both images are released (the Zink hand-over recipe),
  and GPU time comes from timestamp queries read a few frames late.
- The content for the next frame (`s.draw()`, `source`, `prepareFrame`) is built
  after both eyes are flushed, while the GPU draws them, so the CPU build and the
  GPU overlap instead of running back to back. The pointer is still rebuilt every
  frame from that frame's aim (`refreshPointer`). Game content is one frame older
  at display; head tracking isn't. `GRPP_VR_PREPARE_AHEAD=0` builds each frame's
  content in its own frame, as before. Releasing an image before its work is
  done isn't an option here: SteamVR's GL path through Zink doesn't wait for it
  (it shows as a half-drawn eye), so the one wait stays in the frame.
- Focus: the simulation runs only while the session is `FOCUSED`. Standby
  (`SYNCHRONIZED`, `shouldRender` false) and focus loss freeze it, drop held
  input and stop sound, and the loop keeps polling and ending frames.
- `[vr-perf]` every 10 s (sfvr's formatter, vendored in `third_party/sfvr`):
  fps, missed refreshes counted from `predictedDisplayTime` steps, the wait in
  `xrWaitFrame`, the app's own time between frames, eye render, the final wait,
  thread CPU, per-eye CPU, GPU, the display period and the eye size. `cpu=` is
  sfvr's sum of every stage, `thread` included, so it isn't a frame time; the
  frame's wall time is wait + app + render + finish. After the eye size:
  `content`, `build` and `issue` split `render` (the game's canvas, the
  diorama build and upload, the eyes' GL calls), `ahead` says whether content is
  prepared a frame ahead, `gpu_lag` is eye 0's flush to the GPU starting it and
  `gpu_tail` the GPU finishing to the wait returning (GL_TIMESTAMP on the CPU
  against the queries).
- The eye renderer is the diorama (`src/vr/diorama_renderer.cpp`, see
  `VR_ARCHITECTURE.md`). Each XR frame the host hands it the game's canvas
  (`source(canvas, original, decorativeOffset)`) after `s.draw()` and before
  `prepareFrame`, reloads its sprite pages when the edition or stage pages change,
  and passes `SDL_GL_GetProcAddress` as its loader. The play space is LOCAL with
  the starting head put at `deck_height` (1.2 m by default), so the deck meets
  you at eye level seated or standing; a View hold re-anchors it the same way.
- `GRPP_VR_PROBE=1` swaps in the two-eye probe (`probe_renderer.cpp`): left eye
  dark red with a white square top left, right eye dark blue with a yellow square
  top right, and a grey panel where the deck would be. It's for bring-up checks
  when the picture itself is in doubt.

The VR build asks SDL for a desktop GL 4.3 core context (Zink gives 4.6), since
SteamVR's GL binding needs 4.3 or newer. Mesa takes GLSL ES 3.00 on desktop core
contexts through `ARB_ES3_compatibility`, so the game's renderer and its shaders
are used as they are; the renderer's context check accepts GL 4 in this build.

### Controls

Controllers come in through OpenXR actions and go into the game's own pad path:
button edges call the same handler SDL pad presses do, and held buttons and the
stick are OR-merged into the game's pad reads. No keys are injected. The SDL
gamepad still works alongside.

| Frame control | Game |
| --- | --- |
| Right controller aim | Absolute ship target anywhere in the world (like touch Control 1), menu pointer with a beam |
| R trigger | Like the left mouse button on the pointed spot: menu select, secondary fire in Arse on Fire |
| A | Confirm, bomb |
| B | Secondary fire in Arse on Fire, back in menus |
| X | Alternate craft |
| R Menu | Start / pause |
| L View, short press | Back (pauses a live run, like Escape) |
| L View, hold 1 s | Recentre (buzz) |
| Left stick, D-pad | Move, menu navigation |

Index and Touch get fallback bindings with the same actions (Menu on the right
stick click on Index). Every suggested profile's result, the active profile and
each action's bound sources are logged.

### Frame evidence (2026-11-23, SteamVR OpenXR 2.19.4, Mesa 27.0.0-devel)

Steam launches of the probe build:

- Binding: `GL 4.3 (Core Profile) ... zink Vulkan 1.4 (Turnip Adreno 750)`, Xlib/GLX
  with FBConfig 153 from the drawable (the context query agreed this time), and
  the runtime accepts GL 4.3 to 4.6. The probe's `#version 300 es` program and the
  game's own renderer shaders compile and link on it.
- Swapchain formats offered: `0x8c41 0x8c43 0x81a5 0x81a6 0x8cac`; we use
  `0x8c43` (`GL_SRGB8_ALPHA8`). Blend modes 1 and 3; we use 1 (opaque).
- Refresh: the per-app key `steam.app.2575777534.preferredRefreshRate` reads back
  120, the compositor logs "Preferred refresh rate ... is 120.00Hz", and the FB
  extension offers 120 with 120 current. Eyes 2160² (recommended 1728²).
- Bindings: the Frame profile (16 bindings, D-pad included), Index and Touch all
  return `XR_SUCCESS`, and the action set attaches.
- Standby (state 3, `shouldRender` false) freezes the game, as it should: 0 host
  updates over the run.
- Two-eye gate, from a forced render (`GRPP_VR_FORCE_RENDER=1` in the one-shot
  `diag.env`, fixed straight-ahead pose, dump at frame 240): the left eye is dark
  red with the white marker top left, the right eye dark blue with the yellow
  marker top right, and the grey panel sits at column 1260 in the left eye and 898
  in the right (2160 wide), with the green pointer dot on it. `glGetError` is 0
  after each eye.

Diorama runs (same day, merged build, `--play`, forced render, dumps at frame
300): both eyes show the game in play on the deck at pitch 0 and at 45, and
`gpu_eye` (timestamp queries, read four frames late) gives 2.7 to 2.9 ms per eye
in the first window and about 7 ms per eye later, when standby's 8 fps lets the
GPU drop to 231 MHz. Details in `VR_ARCHITECTURE.md`.

Not covered, because they need the session `FOCUSED`: the loop
holding 120 Hz in `[vr-perf]` (standby throttles `xrWaitFrame` to 10 to 36 fps,
so those numbers say nothing about cost; GPU time was about 1 ms a frame for the
probe), the active interaction profile and the bound sources for each action
(logged on the first focused frame), and physical presses reaching the game.

## Open

- A focused run of the diorama build: `[vr-perf]` at 120 Hz with missed near 0 and
  `gpu_eye` at the top GPU clock, the
  `active profile` and `bound` lines, and each control in the table above doing
  its job in the menus and in play.
- Beam renderer cost at about 2160² per eye, times two, on the Adreno 750.
