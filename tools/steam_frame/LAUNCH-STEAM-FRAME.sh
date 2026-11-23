#!/bin/sh
# Steam Frame launcher for Gridrunner++ VR. Steam runs it inside Steam Linux
# Runtime 4 (arm64). Saves and options live under $XDG_DATA_HOME, outside the
# install folder, so a reinstall keeps them.
here=$(cd "$(dirname "$0")" && pwd)
: "${XDG_DATA_HOME:=$HOME/.local/share}"
export XDG_DATA_HOME
logs="$XDG_DATA_HOME/Llamasoft/GridrunnerVR-logs"
mkdir -p "$logs"
[ -f "$logs/run.log" ] && mv -f "$logs/run.log" "$logs/run.previous.log"
# One-shot diagnostics (eye dumps) armed by tools/steam_frame/frame.sh.
if [ -f "$logs/diag.env" ]; then
    . "$logs/diag.env"
    rm -f "$logs/diag.env"
fi
cd "$here" || exit 1
# GRPP_VR_ARGS only comes from diag.env (e.g. --play for a dump in play).
# shellcheck disable=SC2086
exec "$here/grpp_enhanced_vr" --assets "$here/assets" ${GRPP_VR_ARGS:-} "$@" >"$logs/run.log" 2>&1
