#!/usr/bin/env bash
# Install and run Gridrunner++ VR on the Steam Frame over SSH, following the
# shared-Frame protocol: book it, check nothing else is running, register
# cleanup before the first change, release straight after.
#
#   tools/steam_frame/frame.sh install PACKAGE_DIR   # copy, register, set 120 Hz, verify
#   tools/steam_frame/frame.sh run SECONDS [dump]    # Steam launch, collect the log
#     dump = frame number: forced render off-head, both eyes dumped then
#     FRAME_DIAG_EXTRA="GRPP_VR_ARGS=--play GRPP_VR_DECK_PITCH=45" adds one-shot exports
#
# FRAME_HOST (default frame), FRAME_LOCK (default ~/.local/bin/frame-lock.sh),
# FRAME_SESSION (booking name), FRAME_PURPOSE, FRAME_REFRESH (default 120).
set -euo pipefail

host="${FRAME_HOST:-frame}"
lock="${FRAME_LOCK:-$HOME/.local/bin/frame-lock.sh}"
me="${FRAME_SESSION:-gridrunner-vr}"
purpose="${FRAME_PURPOSE:-Gridrunner VR port: install and probe runs}"
title=GridrunnerVR
dir="/home/steamos/devkit-game/$title"
logs=".local/share/Llamasoft/GridrunnerVR-logs"
here="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
out="${FRAME_OUT:-$PWD/frame-run}"

remote() { ssh -n -o ConnectTimeout=10 "$host" "$@"; }

claim() {
    local result
    if ! result=$("$lock" claim "$me" "$purpose" "${1:-15}"); then
        printf '%s\n' "$result" >&2
        exit 1
    fi
    case "$result" in
        "CLAIMED by $me"*) printf '%s\n' "$result" ;;
        *) printf '%s\n' "$result" >&2; exit 1 ;;
    esac
}

guard() {
    # Exit non-zero if any other title or VR app is running.
    local busy
    busy=$(remote 'ps -eo args | grep -E "[S]teamLaunch|[t]respasser-frame|[l]epton-steamlaunch|[d]evkit-game/" || true')
    if [[ -n "$busy" ]]; then
        echo "Something else is running on the Frame:" >&2
        printf '%s\n' "$busy" >&2
        return 1
    fi
}

appid() {
    ssh -o ConnectTimeout=10 "$host" "python3 - $title" < "$here/frame_appid.py"
}

stop_own() {
    local pids
    pids=$(remote "pgrep -f '[d]evkit-game/$title/grpp_enhanced_vr' || true")
    if [[ -n "$pids" ]]; then
        remote "kill $pids; sleep 2; pgrep -f '[d]evkit-game/$title/grpp_enhanced_vr' && kill -9 $pids || true"
        echo "stopped our own process: $pids"
    fi
}

case "${1:-}" in
install)
    package="${2:?package dir}"
    [[ -f "$package/grpp_enhanced_vr" && -f "$package/BUILD-METADATA.json" ]] || {
        echo "not a package: $package" >&2; exit 2; }
    claim 15
    trap '"$lock" release "$me"' EXIT INT TERM
    guard
    rsync -a --delete --exclude 'run-stdout.txt' "$package/" "$host:$dir/"
    parms=$(printf '{"gameid":"%s","directory":"%s","force_appid":"","argv":["LAUNCH-STEAM-FRAME.sh"],"env":{},"settings":{"steam_play":"0","compat_tool":"SteamLinuxRuntime_4-arm64"},"lepton_args":""}' "$title" "$dir")
    remote "python3 ~/devkit-utils/steam-client-create-shortcut --parms '$parms'"
    read -r id gameid < <(appid)
    echo "app id $id (game id $gameid)"
    vrcmd=/opt/steamvr/bin/linuxarm64/vrcmd
    remote "$vrcmd --set-settings-float steam.app.$id.preferredRefreshRate ${FRAME_REFRESH:-120} >/dev/null; $vrcmd --settings-float steam.app.$id.preferredRefreshRate"
    # The installed copy must hash the same as the build.
    remote "cd $dir && python3 -c 'import hashlib,json;m=json.load(open(\"BUILD-METADATA.json\"));bad=[f for f,h in m[\"files\"].items() if hashlib.sha256(open(f,\"rb\").read()).hexdigest()!=h];print(\"installed copy:\", \"ok\" if not bad else bad, len(m[\"files\"]), \"files\", m[\"source_revision\"][:12], m[\"source_state\"])'"
    ;;
run)
    seconds="${2:?seconds}"
    dump="${3:-}"
    claim $(( seconds / 60 + 5 ))
    armed=0
    cleanup() {
        stop_own || true
        [[ $armed == 1 ]] && remote "rm -f ~/$logs/diag.env" || true
        "$lock" release "$me"
    }
    trap cleanup EXIT INT TERM
    guard
    remote "pgrep -f '[d]evkit-game/$title/grpp_enhanced_vr'" && { echo "our previous run is still alive" >&2; exit 1; }
    if [[ -n "$dump" ]]; then
        # One-shot diagnostics: the launcher reads this file and deletes it.
        remote "mkdir -p ~/$logs/dumps && rm -f ~/$logs/dumps/*.ppm && printf 'export GRPP_VR_FORCE_RENDER=1\nexport GRPP_VR_DUMP_DIR=%s\nexport GRPP_VR_DUMP_FRAME=%s\n' \"\$HOME/$logs/dumps\" \"$dump\" > ~/$logs/diag.env"
        # FRAME_DIAG_EXTRA: more one-shot exports, e.g. "GRPP_VR_ARGS=--play GRPP_VR_DECK_PITCH=45".
        for kv in ${FRAME_DIAG_EXTRA:-}; do
            remote "printf 'export %s\n' '$kv' >> ~/$logs/diag.env"
        done
        armed=1
    fi
    read -r id gameid < <(appid)
    remote "printf 'steam://rungameid/%s\n' $gameid > ~/.steam/steam.pipe"
    echo "launched $title ($id); running ${seconds}s"
    sleep "$seconds"
    if [[ $armed == 1 ]] && remote "test -f ~/$logs/diag.env"; then
        echo "diagnostics file was not consumed: the launch didn't start" >&2
    fi
    stop_own
    mkdir -p "$out"
    scp -q "$host:$logs/run.log" "$out/run.log" || true
    [[ -n "$dump" ]] && scp -q "$host:$logs/dumps/*.ppm" "$out/" 2>/dev/null || true
    remote "rm -f ~/$logs/dumps/*.ppm"
    remote "grep -E 'Preferred refresh rate|Request to change refresh' ~/.local/share/Steam/logs/vrcompositor.txt | tail -2" || true
    echo "log: $out/run.log"
    ;;
*)
    sed -n '2,12p' "$0"
    exit 2
    ;;
esac
