#!/usr/bin/env bash
# Installs Gridrunner VR on a Steam Frame as an ordinary Steam library entry.
#
#   ./install-gridrunner-vr.sh                     on the Frame itself (a terminal or SSH)
#   ./install-gridrunner-vr.sh --frame steamos@frame.local
#                                                  from a computer that can SSH to the Frame:
#                                                  copies this folder over and runs it there
#   ./install-gridrunner-vr.sh --uninstall         takes the library entry and ~/Games/GridrunnerVR
#                                                  away again (your saves and settings stay)
#
# What it does on the Frame:
#   - puts the game in ~/Games/GridrunnerVR (re-running it upgrades in place)
#   - adds "Gridrunner VR" to the Steam library, run in Steam Linux Runtime 4 (arm64),
#     with library art, and sets SteamVR's rate for it to 120 Hz.
#     Steam restarts once for this, so don't run it while you're playing.
#
# Saves and settings live in ~/.local/share/Llamasoft/GridrunnerPlusPlus-Enhanced and the
# log in ~/.local/share/Llamasoft/GridrunnerVR-logs, so reinstalling never touches them.
# The game's assets are in this download, so there's nothing else to copy over.
#
# --name NAME installs under another library name and folder (for testing next to an
# existing install). It goes before --uninstall if you use both.
set -euo pipefail

here="$(cd "$(dirname "$0")" && pwd)"
pkg="GridrunnerVR"
name="Gridrunner VR"
folder="GridrunnerVR"
steam_root="$HOME/.local/share/Steam"

say() { printf '%s\n' "$*"; }
die() { printf 'install-gridrunner-vr: %s\n' "$*" >&2; exit 1; }

# ---- from a computer: run it on the Frame ------------------------------------
if [[ "${1:-}" == "--frame" ]]; then
    target="${2:-}"
    [[ -n "$target" ]] || die "--frame needs the headset's SSH address, like steamos@frame.local"
    shift 2
    tmp="/tmp/gridrunner-vr-install-$$"
    say "Copying the installer to $target ..."
    ssh "$target" "mkdir -p $tmp"
    scp -q -r "$here"/. "$target:$tmp/"
    status=0
    ssh -t "$target" "bash $tmp/install-gridrunner-vr.sh $(printf '%q ' "$@")" || status=$?
    ssh "$target" "rm -rf $tmp"
    exit $status
fi

if [[ "${1:-}" == "--name" ]]; then
    name="${2:?--name needs a name}"
    folder="${name//[^A-Za-z0-9._-]/}"
    [[ -n "$folder" ]] || die "--name needs some letters or digits"
    shift 2
fi
install_dir="$HOME/Games/$folder"

[[ "$(uname -m)" == "aarch64" && -d "$steam_root" ]] \
    || die "run this on the Steam Frame (or use --frame steamos@<headset> from a computer)"

game_running() { pgrep -f '[r]eaper SteamLaunch' >/dev/null 2>&1; }

# ---- uninstall ---------------------------------------------------------------
if [[ "${1:-}" == "--uninstall" ]]; then
    game_running && die "a game is running; quit it first (Steam restarts to drop the entry)"
    if [[ -f "$install_dir/steam/steam_shortcut.py" ]]; then
        python3 "$install_dir/steam/steam_shortcut.py" remove "$name"
    else
        python3 "$here/steam/steam_shortcut.py" remove "$name"
    fi
    rm -rf "$install_dir"
    say "$name is gone from the library. Your saves and settings are still in ~/.local/share/Llamasoft."
    exit 0
fi

[[ -f "$here/$pkg/grpp_enhanced_vr" && -f "$here/$pkg/LAUNCH-STEAM-FRAME.sh" ]] \
    || die "no $pkg folder next to this script"
game_running && die "a game is running; quit it first (Steam restarts once during the install)"

[[ -d "$steam_root/steamapps/common/SteamLinuxRuntime_4-arm64" ]] \
    || say "Heads up: Steam Linux Runtime 4 (arm64) isn't installed yet. Steam fetches it the first time you start the game."

# ---- files -------------------------------------------------------------------
# A fresh copy next to the old one, then swapped in, so a failed copy leaves the
# old install working. Nothing the game writes lives in here.
say "Installing to $install_dir ..."
mkdir -p "$HOME/Games"
new="$install_dir.new-$$"
rm -rf "$new"
cp -r "$here/$pkg" "$new"
mkdir -p "$new/steam"
cp "$here/steam/steam_shortcut.py" "$new/steam/"
cp -r "$here/steam/art" "$new/steam/art"
chmod +x "$new/LAUNCH-STEAM-FRAME.sh" "$new/grpp_enhanced_vr"
rm -rf "$install_dir.old"
[[ -e "$install_dir" ]] && mv "$install_dir" "$install_dir.old"
mv "$new" "$install_dir"
rm -rf "$install_dir.old"

# The installed copy must match what was built.
python3 - "$install_dir" <<'PY' || die "the installed files don't match the build; try running this again"
import hashlib, json, os, sys
root = sys.argv[1]
meta = json.load(open(os.path.join(root, "BUILD-METADATA.json")))
bad = [f for f, h in meta["files"].items()
       if hashlib.sha256(open(os.path.join(root, f), "rb").read()).hexdigest() != h]
if bad:
    print("mismatched:", bad[:5], file=sys.stderr)
    sys.exit(1)
print("Checked %d files (build %s)." % (len(meta["files"]), meta["source_revision"][:12]))
PY

# ---- the library entry -----------------------------------------------------------
say "Adding $name to the Steam library (Steam restarts for a moment) ..."
python3 "$install_dir/steam/steam_shortcut.py" add "$name" "$install_dir/LAUNCH-STEAM-FRAME.sh" "$install_dir" \
    --icon "$install_dir/steam/art/icon.png" --art "$install_dir/steam/art" \
    --compat SteamLinuxRuntime_4-arm64 --refresh 120

cat <<EOF

Done. Start $name from your Steam library.

Aim with the right controller and the ship follows. Hold the left View button for a
second to recentre the deck.

Saves and settings: ~/.local/share/Llamasoft/GridrunnerPlusPlus-Enhanced
Log, if something goes wrong: ~/.local/share/Llamasoft/GridrunnerVR-logs/run.log
EOF
