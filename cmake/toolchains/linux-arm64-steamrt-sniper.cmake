# Clang/LLD cross toolchain for the Steam Frame (Linux ARM64) against the
# Steam Runtime 3 "sniper" ARM64 SDK sysroot. Adapted from Star Fox Enhanced's
# cmake/toolchains/linux-arm64-steamrt-sniper.cmake. CMake, Ninja and Python
# stay host programs; every target header, library and .pc file comes from the
# sysroot. tools/steam_frame/build.sh fetches and pins the sysroot.
if(NOT DEFINED GRPP_STEAMRT_SYSROOT OR NOT IS_DIRECTORY "${GRPP_STEAMRT_SYSROOT}/usr/include")
    message(FATAL_ERROR "Set GRPP_STEAMRT_SYSROOT to the extracted sniper ARM64 sysroot")
endif()
get_filename_component(GRPP_STEAMRT_SYSROOT "${GRPP_STEAMRT_SYSROOT}" REALPATH)

set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR aarch64)
set(CMAKE_SYSROOT "${GRPP_STEAMRT_SYSROOT}")

# Ubuntu ships clang-18 without the unversioned names unless clang is installed too.
find_program(GRPP_CLANG NAMES clang clang-18 PATHS /usr/lib/llvm-18/bin NO_CMAKE_FIND_ROOT_PATH REQUIRED)
find_program(GRPP_CLANGXX NAMES clang++ clang++-18 PATHS /usr/lib/llvm-18/bin NO_CMAKE_FIND_ROOT_PATH REQUIRED)
set(CMAKE_C_COMPILER "${GRPP_CLANG}" CACHE FILEPATH "Host Clang")
set(CMAKE_CXX_COMPILER "${GRPP_CLANGXX}" CACHE FILEPATH "Host Clang++")
set(CMAKE_C_COMPILER_TARGET aarch64-linux-gnu)
set(CMAKE_CXX_COMPILER_TARGET aarch64-linux-gnu)
find_program(GRPP_AR NAMES llvm-ar llvm-ar-18 aarch64-linux-gnu-ar NO_CMAKE_FIND_ROOT_PATH REQUIRED)
find_program(GRPP_RANLIB NAMES llvm-ranlib llvm-ranlib-18 aarch64-linux-gnu-ranlib NO_CMAKE_FIND_ROOT_PATH REQUIRED)
set(CMAKE_AR "${GRPP_AR}" CACHE FILEPATH "Archiver")
set(CMAKE_RANLIB "${GRPP_RANLIB}" CACHE FILEPATH "Ranlib")

# Point Clang at the SDK's own GCC 10 tree so libstdc++ never comes from the host.
file(GLOB _grpp_gcc LIST_DIRECTORIES TRUE "${GRPP_STEAMRT_SYSROOT}/usr/lib/gcc/aarch64-linux-gnu/*")
list(FILTER _grpp_gcc INCLUDE REGEX "/[0-9][^/]*$")
if(NOT _grpp_gcc)
    message(FATAL_ERROR "No GCC install in the sysroot (usr/lib/gcc/aarch64-linux-gnu)")
endif()
list(SORT _grpp_gcc COMPARE NATURAL ORDER DESCENDING)
list(GET _grpp_gcc 0 _grpp_gcc_dir)
set(CMAKE_C_FLAGS_INIT "--gcc-install-dir=${_grpp_gcc_dir}")
set(CMAKE_CXX_FLAGS_INIT "-stdlib=libstdc++ --gcc-install-dir=${_grpp_gcc_dir}")
unset(_grpp_gcc)
unset(_grpp_gcc_dir)
set(CMAKE_EXE_LINKER_FLAGS_INIT "-fuse-ld=lld")
set(CMAKE_SHARED_LINKER_FLAGS_INIT "-fuse-ld=lld")
set(CMAKE_MODULE_LINKER_FLAGS_INIT "-fuse-ld=lld")

set(CMAKE_FIND_ROOT_PATH "${GRPP_STEAMRT_SYSROOT}")
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)
set(CMAKE_FIND_USE_PACKAGE_REGISTRY OFF)
set(CMAKE_FIND_USE_SYSTEM_PACKAGE_REGISTRY OFF)

set(ENV{PKG_CONFIG_SYSROOT_DIR} "${GRPP_STEAMRT_SYSROOT}")
set(ENV{PKG_CONFIG_LIBDIR}
    "${GRPP_STEAMRT_SYSROOT}/usr/lib/aarch64-linux-gnu/pkgconfig:${GRPP_STEAMRT_SYSROOT}/usr/lib/pkgconfig:${GRPP_STEAMRT_SYSROOT}/usr/share/pkgconfig")
unset(ENV{PKG_CONFIG_PATH})

list(APPEND CMAKE_TRY_COMPILE_PLATFORM_VARIABLES GRPP_STEAMRT_SYSROOT)
