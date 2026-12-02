# Gridrunner VR

This is a Steam Frame VR port of Gridrunner++, the 2002 Llamasoft shooter. I made it for myself and I'm putting it up in case it's useful to someone else.

It's built on [Gridrunner++ Enhanced Edition](https://github.com/Frogacuda/Gridrunner-Enhanced-Edition) by Travis Fahs and contributors, a native C++ rebuild of the PC game from a decompilation. All the game logic, the assets and the flat renderer are theirs, and so is the original game. This repo adds a VR renderer and an OpenXR host on top. The branch is `steam-frame`, and the Enhanced Edition commit it started from is `f6bcbd5` (v1.2.0). The Enhanced Edition's own README is in [docs/UPSTREAM_README.md](docs/UPSTREAM_README.md).

## Install

Download `GridrunnerVR-v0.1.0-SteamFrame-install.zip` from the [latest release](https://github.com/astromaddie/gridrunner-vr/releases/latest). It's the full game with its assets, so all you need is a Steam Frame. Unzip it and run this on the Frame (Desktop Mode terminal or SSH):

```sh
./install-gridrunner-vr.sh
```

Or run `./install-gridrunner-vr.sh --frame steamos@frame.local` from a computer that can SSH to the Frame. It puts the game in `~/Games/GridrunnerVR`, adds Gridrunner VR to your Steam library with art and sets SteamVR's rate for it to 120 Hz. Steam restarts once. Running it again upgrades and keeps your saves, and `--uninstall` takes it back out.

## What it does on the Frame

The whole playfield stands about 1.5 m in front of you as a deck, 1.2 m wide. The grid planes and stars sit behind it at their own depths, and the tunnel keeps coming past the deck toward you. Explosions, the craft's pieces and the warp-in fly out off the deck in stereo. There's an Enhanced artwork mode, same as the flat game, and menus get a pointer beam.

You aim with your right controller and the ship follows, like touch Control 1 in the flat game. The simulation is the flat game's own, stepped once per frame and drawn twice, so gameplay doesn't change. It sets SteamVR's rate for the app to 120 Hz before launch.

The deck's distance, height, width, tilt, how far the tunnel and effects come forward, and a few other things are settings. They're listed in the key map in [docs/VR_ARCHITECTURE.md](docs/VR_ARCHITECTURE.md), each with an environment variable override.

## Controls

| Frame control | Game |
| --- | --- |
| Right controller aim | Ship target anywhere on the deck, menu pointer |
| R trigger | Secondary fire in Arse on Fire, menu select |
| A | Confirm, bomb |
| B | Secondary fire in Arse on Fire, back in menus |
| X | Alternate craft |
| R Menu | Start, pause |
| L View, short press | Back (pauses a live run) |
| L View, hold for 1 s | Recentre |
| Left stick, D-pad | Move, menu navigation |

Index and Touch controllers have fallback bindings for the same actions.

## What you need

A Steam Frame, and the Steam Frame build of this repo. The game's assets ship in the repo, the same as in the Enhanced Edition. Gridrunner++ is Llamasoft's game, so see the license section below before you reuse any of them.

## Building from source

The Frame build is a Linux ARM64 cross build against the Steam Runtime sniper sysroot. On Windows you do it in WSL2 with Ubuntu 24.04:

```sh
sudo apt install clang lld cmake ninja-build python3 curl rsync binutils-aarch64-linux-gnu
git clone https://github.com/astromaddie/gridrunner-vr ~/gridrunner && cd ~/gridrunner
tools/steam_frame/build.sh ~/build/gridrunner-frame
```

That downloads the sysroot (about 3 GB unpacked), the OpenXR SDK and SDL, builds the flat and VR games and puts the package in `package/GridrunnerVR/`.

To install and launch it on the Frame over SSH:

```sh
tools/steam_frame/frame.sh install ~/build/gridrunner-frame/package/GridrunnerVR
tools/steam_frame/frame.sh run 40
```

The scripts are written for my setup (an SSH host called `frame`, a booking script for sharing the headset), so expect to adjust them. [docs/STEAM_FRAME.md](docs/STEAM_FRAME.md) covers the build, install, launcher and run options in full, and [docs/VR_ARCHITECTURE.md](docs/VR_ARCHITECTURE.md) covers the renderer, the key map and the measurements.

The flat game still builds the usual way, and the VR code is behind the `GRPP_VR` CMake option, which is off by default. See the Enhanced Edition README for the Windows and Android builds.

## Not done yet

The GPU numbers in the docs come from standby and forced-render runs, so the cost of the whole-world grid at 120 Hz and the top GPU clock is still an open item. If it's too high, the docs list what to trim first. The same goes for the beam renderer at about 2160 px per eye. The docs have the details.

Only the Steam Frame is targeted. I don't plan to add other headsets, and this is a personal project, so I'm not promising support.

## License

Same terms as the Enhanced Edition, and they're split. My code and the Enhanced Edition contributors' code are 0BSD. The original game, its artwork, audio, text and level data stay with Llamasoft and their rights holders, and being in this repo doesn't give you permission to reuse them in another project. Third-party code keeps its own licenses. See [LICENSE.txt](LICENSE.txt), [THIRD-PARTY-NOTICES.txt](THIRD-PARTY-NOTICES.txt) and the [LICENSES](LICENSES) folder.
