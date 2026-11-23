#!/usr/bin/env bash
# Cross-build Gridrunner++ for the Steam Frame (Linux ARM64) from an x86_64
# Linux host (WSL2 Ubuntu on Windows works). Builds the flat game and the VR
# variant against the pinned Steam Runtime sniper ARM64 sysroot, checks the
# ELFs and assembles the package directory.
#
#   tools/steam_frame/build.sh [work-dir]
#
# Needs: clang/clang++ and lld (18 is fine), cmake 3.22+, ninja, python3, curl,
# and binutils-aarch64-linux-gnu for readelf/ar. Everything it downloads is
# pinned by SHA-256 and kept under work-dir/cache for the next run.
set -euo pipefail

src="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../.." && pwd)"
work="${1:-${GRPP_FRAME_WORK:-$HOME/build/gridrunner-frame}}"
jobs="${GRPP_FRAME_JOBS:-8}"
mkdir -p -- "$work/cache"
work="$(cd -- "$work" && pwd)"
cache="$work/cache"

sysroot_url="https://repo.steampowered.com/steamrt-images-sniper/snapshots/3.0.20260415.224995/com.valvesoftware.SteamRuntime.Sdk-arm64-sniper-sysroot.tar.gz"
sysroot_sha="8e162d235aeb1e6d283ab028e2c7b933061abc1d59830829c9e311cc73b3dd20"
openxr_url="https://github.com/KhronosGroup/OpenXR-SDK/archive/refs/tags/release-1.1.63.tar.gz"
openxr_sha="5b8dac0608f49498fe8e95f562fe6bcf0bc781e561f137348a8c251d06a88b6f"
sdl_url="https://github.com/libsdl-org/SDL/releases/download/release-3.2.24/SDL3-3.2.24.tar.gz"
sdl_sha="81cc0fc17e5bf2c1754eeca9af9c47a76789ac5efdd165b3b91cbbe4b90bfb76"

fetch() { # url sha file
    if [[ ! -f "$cache/$3" ]]; then
        curl --fail --location --retry 3 --output "$cache/$3.part" "$1"
        mv -- "$cache/$3.part" "$cache/$3"
    fi
    echo "$2  $cache/$3" | sha256sum --check --quiet || { echo "SHA-256 mismatch: $3" >&2; exit 2; }
}
unpack() { # archive dir sha [tar options]
    local archive="$1" dir="$2" sha="$3"; shift 3
    if [[ ! -f "$dir/.grpp-sha256" || "$(cat -- "$dir/.grpp-sha256")" != "$sha" ]]; then
        rm -rf -- "$dir"
        mkdir -p -- "$dir"
        tar -xzf "$cache/$archive" -C "$dir" "$@"
        printf '%s\n' "$sha" > "$dir/.grpp-sha256"
    fi
}

fetch "$sysroot_url" "$sysroot_sha" sniper-arm64-sysroot.tar.gz
fetch "$openxr_url" "$openxr_sha" OpenXR-SDK-release-1.1.63.tar.gz
fetch "$sdl_url" "$sdl_sha" SDL3-3.2.24.tar.gz

sysroot="$work/sysroot"
unpack sniper-arm64-sysroot.tar.gz "$sysroot" "$sysroot_sha"
python3 "$src/tools/steam_frame/prepare_sysroot.py" "$sysroot"
unpack OpenXR-SDK-release-1.1.63.tar.gz "$work/openxr-src" "$openxr_sha" --strip-components=1
unpack SDL3-3.2.24.tar.gz "$work/sdl-src" "$sdl_sha" --strip-components=1

toolchain="$src/cmake/toolchains/linux-arm64-steamrt-sniper.cmake"
cross=(-G Ninja -DCMAKE_BUILD_TYPE=Release "-DCMAKE_TOOLCHAIN_FILE=$toolchain"
       "-DGRPP_STEAMRT_SYSROOT=$sysroot")

# Static OpenXR loader, so the package carries no loader .so of its own.
if [[ ! -f "$work/openxr/lib/libopenxr_loader.a" ]]; then
    cmake -S "$work/openxr-src" -B "$work/openxr-build" "${cross[@]}" \
        -DDYNAMIC_LOADER=OFF -DBUILD_TESTS=OFF -DBUILD_API_LAYERS=OFF \
        -DBUILD_WITH_WAYLAND_HEADERS=OFF -DBUILD_WITH_XCB_HEADERS=OFF \
        -DCMAKE_INSTALL_PREFIX="$work/openxr" -DCMAKE_INSTALL_LIBDIR=lib
    cmake --build "$work/openxr-build" --parallel "$jobs"
    cmake --install "$work/openxr-build"
fi

# SDL: X11 only. The Frame's session is X11 (gamescope's Xwayland), and the
# host's wayland-scanner writes protocol code newer than sniper's libwayland.
app=(-DSDL3_SOURCE_DIR="$work/sdl-src" -DSDL_WAYLAND=OFF -DBUILD_TESTING=OFF '-DCMAKE_BUILD_RPATH=$ORIGIN'
     -DCMAKE_BUILD_WITH_INSTALL_RPATH=ON '-DCMAKE_INSTALL_RPATH=$ORIGIN')
cmake -S "$src" -B "$work/flat" "${cross[@]}" "${app[@]}" -DGRPP_VR=OFF
cmake --build "$work/flat" --target grpp_app --parallel "$jobs"
cmake -S "$src" -B "$work/vr" "${cross[@]}" "${app[@]}" -DGRPP_VR=ON \
    -DOpenXR_DIR="$work/openxr/lib/cmake/openxr"
cmake --build "$work/vr" --target grpp_app --parallel "$jobs"

# Package: binary, the game's own assets, SDL3, launcher and notices.
package="$work/package/GridrunnerVR"
rm -rf -- "$package"
mkdir -p -- "$package"
cp -- "$work/vr/grpp_enhanced_vr" "$package/"
cp -L -- "$work/vr/SDL3/libSDL3.so.0" "$package/libSDL3.so.0"
cp -r -- "$src/assets" "$package/assets"
cp -- "$src/tools/steam_frame/LAUNCH-STEAM-FRAME.sh" "$package/"
chmod +x "$package/LAUNCH-STEAM-FRAME.sh" "$package/grpp_enhanced_vr"
cp -- "$src/README.md" "$src/LICENSE.txt" "$src/THIRD-PARTY-NOTICES.txt" "$package/"
cp -r -- "$src/LICENSES" "$package/LICENSES"
cp -- "$src/third_party/sfvr/LICENSE" "$package/LICENSES/sfvr-LICENSE.txt"
cp -- "$work/openxr-src/LICENSE" "$package/LICENSES/OpenXR-SDK-LICENSE.txt"
bash -n "$package/LAUNCH-STEAM-FRAME.sh"

# The flat game as a plain folder too (run it with --assets assets).
flat="$work/package/GridrunnerFlat"
rm -rf -- "$flat"
mkdir -p -- "$flat"
cp -- "$work/flat/grpp_enhanced" "$flat/"
cp -L -- "$work/flat/SDL3/libSDL3.so.0" "$flat/libSDL3.so.0"
cp -r -- "$src/assets" "$flat/assets"

python3 "$src/tools/steam_frame/validate_elf.py" --sysroot "$sysroot" \
    --output "$work/ELF-CHECK.json" \
    "grpp_enhanced=$flat/grpp_enhanced" \
    "grpp_enhanced_vr=$package/grpp_enhanced_vr" \
    "libSDL3.so.0=$package/libSDL3.so.0"
python3 "$src/tools/steam_frame/write_metadata.py" --source "$src" --package "$package" \
    --pin "sysroot=$sysroot_sha" --pin "openxr-sdk-1.1.63=$openxr_sha" --pin "sdl-3.2.24=$sdl_sha"

echo "Flat build: $flat"
echo "Package: $package"
