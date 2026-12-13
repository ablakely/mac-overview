#!/bin/sh
set -eu

if [ "$#" -ne 1 ]; then
    echo "usage: $0 /path/to/test-preview-composite-x11" >&2
    exit 2
fi
probe=$1
for tool in Xvfb i3 i3-msg picom; do
    command -v "$tool" >/dev/null 2>&1 || {
        echo "missing optional Composite qualification tool: $tool" >&2
        exit 77
    }
done
test -x "$probe" || {
    echo "Composite test executable is not executable: $probe" >&2
    exit 2
}

tmp=$(mktemp -d "${TMPDIR:-/tmp}/mac-overview-composite.XXXXXX")
mkdir -m 700 "$tmp/runtime"
xvfb_pid=
i3_pid=
picom_pid=
fixture_pid=
cleanup() {
    [ -z "$fixture_pid" ] || kill "$fixture_pid" 2>/dev/null || true
    [ -z "$picom_pid" ] || kill "$picom_pid" 2>/dev/null || true
    [ -z "$i3_pid" ] || kill "$i3_pid" 2>/dev/null || true
    [ -z "$xvfb_pid" ] || kill "$xvfb_pid" 2>/dev/null || true
    [ -z "$fixture_pid" ] || wait "$fixture_pid" 2>/dev/null || true
    [ -z "$picom_pid" ] || wait "$picom_pid" 2>/dev/null || true
    [ -z "$i3_pid" ] || wait "$i3_pid" 2>/dev/null || true
    [ -z "$xvfb_pid" ] || wait "$xvfb_pid" 2>/dev/null || true
    rm -rf "$tmp"
}
trap cleanup EXIT HUP INT TERM

printf 'font pango:monospace 8\n' > "$tmp/i3.conf"
Xvfb -displayfd 3 -screen 0 2880x1800x24 -nolisten tcp -ac \
    3>"$tmp/display" >"$tmp/xvfb.log" 2>&1 &
xvfb_pid=$!
tries=0
while [ ! -s "$tmp/display" ]; do
    kill -0 "$xvfb_pid" 2>/dev/null || { cat "$tmp/xvfb.log" >&2; exit 1; }
    tries=$((tries + 1))
    [ "$tries" -lt 100 ] || { echo "Xvfb did not start" >&2; exit 1; }
    sleep 0.05
done
display=":$(cat "$tmp/display")"
DISPLAY=$display XDG_RUNTIME_DIR="$tmp/runtime" env -u I3SOCK \
    i3 --shmlog-size=0 --config "$tmp/i3.conf" >"$tmp/i3.log" 2>&1 &
i3_pid=$!
tries=0
while ! DISPLAY=$display XDG_RUNTIME_DIR="$tmp/runtime" env -u I3SOCK \
    i3-msg -t get_workspaces >/dev/null 2>&1; do
    kill -0 "$i3_pid" 2>/dev/null || { cat "$tmp/i3.log" >&2; exit 1; }
    tries=$((tries + 1))
    [ "$tries" -lt 100 ] || { echo "i3 IPC did not start" >&2; exit 1; }
    sleep 0.05
done
DISPLAY=$display XDG_RUNTIME_DIR="$tmp/runtime" env -u I3SOCK \
    i3-msg 'workspace "preview-source"' >/dev/null
DISPLAY=$display "$probe" fixture >"$tmp/window-id" 2>"$tmp/fixture.log" &
fixture_pid=$!
tries=0
while [ ! -s "$tmp/window-id" ]; do
    kill -0 "$fixture_pid" 2>/dev/null || { cat "$tmp/fixture.log" >&2; exit 1; }
    tries=$((tries + 1))
    [ "$tries" -lt 100 ] || { echo "synthetic X11 client did not start" >&2; exit 1; }
    sleep 0.05
done
window_id=$(cat "$tmp/window-id")
DISPLAY=$display "$probe" unredirected "$window_id"
DISPLAY=$display XDG_RUNTIME_DIR="$tmp/runtime" picom \
    --backend xrender --config /dev/null --log-level=warn >"$tmp/picom.log" 2>&1 &
picom_pid=$!
tries=0
while ! DISPLAY=$display "$probe" compositor-ready; do
    kill -0 "$picom_pid" 2>/dev/null || { cat "$tmp/picom.log" >&2; exit 1; }
    tries=$((tries + 1))
    [ "$tries" -lt 100 ] || { echo "Picom did not acquire the compositor selection" >&2; exit 1; }
    sleep 0.05
done
DISPLAY=$display "$probe" visible "$window_id"
DISPLAY=$display "$probe" damage "$window_id"
DISPLAY=$display XDG_RUNTIME_DIR="$tmp/runtime" env -u I3SOCK \
    i3-msg 'workspace "preview-target"' >/dev/null
sleep 0.2
DISPLAY=$display "$probe" hidden "$window_id"
echo "visible, hidden, and XDamage cases passed in private Xvfb+i3+Picom"
