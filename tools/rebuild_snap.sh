#!/bin/bash

# rebuild_snap.sh - Clean, rebuild, and in-place reinstall the Washi snap package locally using LXD.

set -euo pipefail

# Always execute from the repository root directory
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "$SCRIPT_DIR/.." && pwd)"
cd "$REPO_ROOT"

SNAP_NAME="washi"
LXD_PROJECT="snapcraft"
SNAPCRAFT_RETRIES="${SNAPCRAFT_RETRIES:-3}"
SNAPCRAFT_RETRY_DELAY="${SNAPCRAFT_RETRY_DELAY:-10}"
CRAFT_DISK_DEVICES=("disk-/root/project" "disk-/tmp/craft-state")
WAS_RUNNING=0

[[ "$SNAPCRAFT_RETRIES" =~ ^[1-9][0-9]*$ ]] || SNAPCRAFT_RETRIES=3
[[ "$SNAPCRAFT_RETRY_DELAY" =~ ^[0-9]+$ ]] || SNAPCRAFT_RETRY_DELAY=10

# List the LXD instances that belong to this project's Snapcraft build.
snapcraft_instances() {
    command -v lxc >/dev/null 2>&1 || return 0
    lxc --project "$LXD_PROJECT" list --format csv -c n 2>/dev/null |
        while IFS= read -r instance; do
            [[ "$instance" == "snapcraft-${SNAP_NAME}-"* ]] && printf '%s\n' "$instance"
        done
}

# A snapcraft command can still be running in another terminal. Never touch
# its LXD instance while that is the case.
snapcraft_is_running() {
    pgrep -x snapcraft >/dev/null 2>&1 ||
        pgrep -f '/snap/snapcraft/' >/dev/null 2>&1
}

# Remove disk devices that craft-providers adds while a build runs and
# normally removes on exit. A cancelled build leaves them behind, and the
# next invocation fails with "Error: The device already exists".
cleanup_stale_devices() {
    command -v lxc >/dev/null 2>&1 || return 0
    snapcraft_is_running && return 0

    local instance ref device
    while IFS= read -r instance; do
        [[ -n "$instance" ]] || continue
        ref="local:$instance"

        for device in "${CRAFT_DISK_DEVICES[@]}"; do
            lxc --project "$LXD_PROJECT" config device list "$ref" 2>/dev/null |
                grep -qxF "$device" || continue

            echo "--- Removing stale LXD device '$device' from $instance ---"
            if ! lxc --project "$LXD_PROJECT" config device remove "$ref" "$device" >/dev/null; then
                echo "Warning: could not remove stale device '$device' from $instance" >&2
            fi
        done
    done < <(snapcraft_instances)
}

# Abort snap changes that an interrupted run left in "Doing". Without this,
# a retry fails with 'has "install-snap" change in progress'. The instance is
# disposable, so starting it briefly to cancel the change is safe.
abort_stuck_snap_changes() {
    command -v lxc >/dev/null 2>&1 || return 0
    snapcraft_is_running && return 0

    local instance ref state change_id started
    while IFS= read -r instance; do
        [[ -n "$instance" ]] || continue
        ref="local:$instance"
        started=0
        state="$(lxc --project "$LXD_PROJECT" info "$ref" 2>/dev/null |
            awk '/^Status:/ {print $2}')" || true

        if [[ "$state" == "STOPPED" ]]; then
            echo "--- Starting $instance to cancel stuck snap changes ---"
            lxc --project "$LXD_PROJECT" start "$ref" >/dev/null 2>&1 || continue
            started=1
            for _ in {1..20}; do
                lxc --project "$LXD_PROJECT" exec "$ref" -- snap changes >/dev/null 2>&1 && break
                sleep 0.5
            done
        elif [[ "$state" != "RUNNING" ]]; then
            continue
        fi

        while IFS= read -r change_id; do
            [[ -n "$change_id" ]] || continue
            echo "--- Aborting stuck snap change $change_id in $instance ---"
            lxc --project "$LXD_PROJECT" exec "$ref" -- snap abort "$change_id" >/dev/null 2>&1 || true
        done < <(lxc --project "$LXD_PROJECT" exec "$ref" -- snap changes 2>/dev/null |
            awk '$2 == "Doing" {print $1}')

        if ((started)); then
            lxc --project "$LXD_PROJECT" stop "$ref" >/dev/null 2>&1 || true
        fi
    done < <(snapcraft_instances)
}

# Run snapcraft, retrying transient failures. Snapcraft reuses the LXD
# instance and snapd resumes partial snap downloads, so a retry continues
# instead of starting over. Tune it with the SNAPCRAFT_RETRIES and
# SNAPCRAFT_RETRY_DELAY environment variables.
run_snapcraft() {
    local attempt=1 log
    while true; do
        log="$(mktemp)"
        if snapcraft "$@" 2>&1 | tee "$log"; then
            rm -f "$log"
            return 0
        fi

        if grep -q "device already exists" "$log"; then
            cleanup_stale_devices
        elif grep -q "change in progress" "$log"; then
            abort_stuck_snap_changes
        fi
        rm -f "$log"

        if ((attempt >= SNAPCRAFT_RETRIES)); then
            echo "Error: snapcraft $* failed after $SNAPCRAFT_RETRIES attempt(s)." >&2
            return 1
        fi

        attempt=$((attempt + 1))
        echo "--- snapcraft failed; retrying ($attempt/$SNAPCRAFT_RETRIES) in ${SNAPCRAFT_RETRY_DELAY}s ---"
        sleep "$SNAPCRAFT_RETRY_DELAY"
    done
}

running_snap_pids() {
    pgrep -u "$(id -u)" -f "^/snap/${SNAP_NAME}/" 2>/dev/null || true
}

stop_running_snap() {
    local pids=()
    mapfile -t pids < <(running_snap_pids)
    if ((${#pids[@]} == 0)); then
        return 0
    fi

    WAS_RUNNING=1
    echo "--- Stopping running $SNAP_NAME (PID: ${pids[*]}) ---"
    kill -TERM "${pids[@]}" 2>/dev/null || true

    local _
    for _ in {1..50}; do
        mapfile -t pids < <(running_snap_pids)
        if ((${#pids[@]} == 0)); then
            return 0
        fi
        sleep 0.1
    done

    echo "Warning: $SNAP_NAME did not exit cleanly within 5s; forcing stop..." >&2
    kill -KILL "${pids[@]}" 2>/dev/null || true
    for _ in {1..10}; do
        mapfile -t pids < <(running_snap_pids)
        if ((${#pids[@]} == 0)); then
            return 0
        fi
        sleep 0.1
    done
}

relaunch_snap() {
    if (( ! WAS_RUNNING )); then
        echo "--- $SNAP_NAME was not running before rebuild; skipping relaunch ---"
        return 0
    fi
    if [[ -z "${DISPLAY:-}${WAYLAND_DISPLAY:-}" ]]; then
        echo "--- No graphical display detected; skipping relaunch ---"
        return 0
    fi

    echo "--- Relaunching $SNAP_NAME ---"
    if command -v setsid >/dev/null 2>&1; then
        setsid -f snap run "$SNAP_NAME" >/dev/null 2>&1 </dev/null
    else
        nohup snap run "$SNAP_NAME" >/dev/null 2>&1 </dev/null &
        disown || true
    fi
}

usage() {
    cat <<EOF
Usage: $(basename "$0") [--deps | --full | --help]

Clean, rebuild, and in-place install the Washi snap package locally using LXD.

Options:
  (none)       Clean only the 'washi' part (preserves Qt6 runtime deps) and pack
  --deps       Clean both 'runtime-deps' and 'washi' parts, then pack
  --full       Clean the entire LXD packing environment, then pack
  -h, --help   Show this help message and exit
EOF
}

if (($# > 1)); then
    echo "Error: expected at most one option, got $#." >&2
    usage >&2
    exit 2
fi

# Parse rebuild mode:
# --full  : clean the entire LXD packing environment from scratch
# --deps  : clean both runtime-deps (Qt6 runtime deps) and washi parts
# default : clean only the washi app part (reuses cached Qt6 runtime deps)
MODE="${1:-}"
case "$MODE" in
    ""|--deps|--full)
        ;;
    -h|--help)
        usage
        exit 0
        ;;
    *)
        echo "Error: unknown option '$MODE'" >&2
        usage >&2
        exit 2
        ;;
esac

echo "=== 0. Recovering from an interrupted previous build ==="
cleanup_stale_devices

case "$MODE" in
    --full)
        echo "=== 1. Cleaning entire LXD packing environment ==="
        run_snapcraft clean --use-lxd
        ;;
    --deps)
        echo "=== 1. Cleaning runtime-deps and washi parts ==="
        run_snapcraft clean runtime-deps washi --use-lxd
        ;;
    "")
        echo "=== 1. Cleaning only 'washi' part (preserving Qt6 runtime deps) ==="
        run_snapcraft clean washi --use-lxd
        ;;
esac

echo "=== 2. Packing fresh snap package with LXD ==="
run_snapcraft pack --use-lxd

echo "=== 3. Locating the newly built snap ==="
# Find the newest matching .snap in the repo root
SNAP_FILE=$(find . -maxdepth 1 -name "${SNAP_NAME}_*.snap" -printf "%T@ %p\n" | sort -n | tail -1 | cut -d' ' -f2-)

if [[ -z "${SNAP_FILE:-}" || ! -f "$SNAP_FILE" ]]; then
    echo "Error: No built package matching '${SNAP_NAME}_*.snap' found in $REPO_ROOT" >&2
    exit 1
fi

echo "=== 4. Installing the newly built snap ==="
sudo -v
stop_running_snap

echo "Installing $SNAP_FILE in-place with dangerous confinement flag..."
sudo snap install "$SNAP_FILE" --dangerous

relaunch_snap

echo "=== Rebuild and installation of $SNAP_NAME complete! ==="
