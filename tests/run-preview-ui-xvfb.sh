#!/bin/sh
set -eu

if [ "$#" -ne 2 ]; then
    echo "usage: $0 /path/to/mac-overview /path/to/test-preview-composite-x11" >&2
    exit 2
fi
app=$1
probe=$2
for tool in Xvfb i3 i3-msg picom; do
    command -v "$tool" >/dev/null 2>&1 || {
        echo "missing preview UI qualification tool: $tool" >&2
        exit 77
    }
done
test -x "$app" || { echo "MacOverview executable missing: $app" >&2; exit 2; }
test -x "$probe" || { echo "preview probe missing: $probe" >&2; exit 2; }

tmp=$(mktemp -d "${TMPDIR:-/tmp}/mac-overview-preview-ui.XXXXXX")
mkdir -m 700 "$tmp/runtime"
xvfb_pid=
i3_pid=
picom_pid=
fixture_pid=
app_pid=
cleanup() {
    [ -z "$app_pid" ] || kill "$app_pid" 2>/dev/null || true
    [ -z "$fixture_pid" ] || kill "$fixture_pid" 2>/dev/null || true
    [ -z "$picom_pid" ] || kill "$picom_pid" 2>/dev/null || true
    [ -z "$i3_pid" ] || kill "$i3_pid" 2>/dev/null || true
    [ -z "$xvfb_pid" ] || kill "$xvfb_pid" 2>/dev/null || true
    [ -z "$app_pid" ] || wait "$app_pid" 2>/dev/null || true
    [ -z "$fixture_pid" ] || wait "$fixture_pid" 2>/dev/null || true
    [ -z "$picom_pid" ] || wait "$picom_pid" 2>/dev/null || true
    [ -z "$i3_pid" ] || wait "$i3_pid" 2>/dev/null || true
    [ -z "$xvfb_pid" ] || wait "$xvfb_pid" 2>/dev/null || true
    rm -rf "$tmp"
}
trap cleanup EXIT HUP INT TERM

printf 'font pango:monospace 8\nipc-socket %s/i3.sock\n' "$tmp" > "$tmp/i3.conf"
Xvfb -displayfd 3 -screen 0 1440x1800x24 -nolisten tcp -ac \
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
    [ "$tries" -lt 100 ] || { echo "synthetic client did not start" >&2; exit 1; }
    sleep 0.05
done
DISPLAY=$display XDG_RUNTIME_DIR="$tmp/runtime" picom \
    --backend xrender --config /dev/null --log-level=warn >"$tmp/picom.log" 2>&1 &
picom_pid=$!
tries=0
while ! DISPLAY=$display "$probe" compositor-ready; do
    kill -0 "$picom_pid" 2>/dev/null || { cat "$tmp/picom.log" >&2; exit 1; }
    tries=$((tries + 1))
    [ "$tries" -lt 100 ] || { echo "Picom did not start" >&2; exit 1; }
    sleep 0.05
done
DISPLAY=$display XDG_RUNTIME_DIR="$tmp/runtime" G_MESSAGES_DEBUG=all \
    GSK_RENDERER=cairo \
    env -u I3SOCK "$app" >"$tmp/app.log" 2>&1 &
app_pid=$!
tries=0
while ! grep -q 'preview capture stored for X11 window .* (.* live)' "$tmp/app.log"; do
    kill -0 "$app_pid" 2>/dev/null || { cat "$tmp/app.log" >&2; exit 1; }
    tries=$((tries + 1))
    [ "$tries" -lt 200 ] || {
        echo "MacOverview did not capture the visible synthetic window" >&2
        cat "$tmp/app.log" >&2
        exit 1
    }
    sleep 0.05
done
tries=0
while ! grep -q 'watching visible X11 window' "$tmp/app.log"; do
    kill -0 "$app_pid" 2>/dev/null || { cat "$tmp/app.log" >&2; exit 1; }
    tries=$((tries + 1))
    [ "$tries" -lt 100 ] || {
        echo "MacOverview did not watch the visible synthetic client" >&2
        cat "$tmp/app.log" >&2
        exit 1
    }
    sleep 0.05
done
tries=0
while ! grep -q 'drew live GTK thumbnail for X11 window' "$tmp/app.log"; do
    kill -0 "$app_pid" 2>/dev/null || { cat "$tmp/app.log" >&2; exit 1; }
    tries=$((tries + 1))
    [ "$tries" -lt 100 ] || {
        echo "MacOverview did not draw the live preview into its GTK miniature" >&2
        cat "$tmp/app.log" >&2
        exit 1
    }
    sleep 0.05
done
window_id=$(cat "$tmp/window-id")
DISPLAY=$display "$probe" damage "$window_id"
tries=0
while [ "$(grep -c 'preview capture stored for X11 window' "$tmp/app.log" || true)" -lt 2 ]; do
    kill -0 "$app_pid" 2>/dev/null || { cat "$tmp/app.log" >&2; exit 1; }
    tries=$((tries + 1))
    [ "$tries" -lt 100 ] || {
        echo "MacOverview did not refresh the damaged visible preview" >&2
        cat "$tmp/app.log" >&2
        exit 1
    }
    sleep 0.05
done
captures=$(grep -c 'preview capture stored for X11 window' "$tmp/app.log" || true)
DISPLAY=$display "$probe" resize "$window_id"
tries=0
while [ "$(grep -c 'preview capture stored for X11 window' "$tmp/app.log" || true)" -le "$captures" ]; do
    kill -0 "$app_pid" 2>/dev/null || { cat "$tmp/app.log" >&2; exit 1; }
    tries=$((tries + 1))
    [ "$tries" -lt 100 ] || {
        echo "MacOverview did not refresh the resized visible preview" >&2
        cat "$tmp/app.log" >&2
        exit 1
    }
    sleep 0.05
done
stable=0
previous=$(grep -c 'preview capture requested for visible X11 window' "$tmp/app.log" || true)
tries=0
while [ "$stable" -lt 4 ]; do
    sleep 0.1
    current=$(grep -c 'preview capture requested for visible X11 window' "$tmp/app.log" || true)
    if [ "$current" -eq "$previous" ]; then
        stable=$((stable + 1))
    else
        stable=0
        previous=$current
    fi
    tries=$((tries + 1))
    [ "$tries" -lt 50 ] || {
        echo "MacOverview preview capture stream did not settle" >&2
        cat "$tmp/app.log" >&2
        exit 1
    }
done
move_result=$(DISPLAY=$display XDG_RUNTIME_DIR="$tmp/runtime" env -u I3SOCK \
    i3-msg '[title="^MacOverview$"] move container to workspace "mac-overview-preview-monitor"')
printf '%s' "$move_result" | grep -q '"success":true' || {
    echo "Could not move MacOverview to the preview monitor workspace" >&2
    printf '%s\n' "$move_result" >&2
    exit 1
}
workspace_result=$(DISPLAY=$display XDG_RUNTIME_DIR="$tmp/runtime" env -u I3SOCK \
    i3-msg 'workspace "mac-overview-preview-monitor"')
printf '%s' "$workspace_result" | grep -q '"success":true' || {
    echo "Could not show the preview monitor workspace" >&2
    printf '%s\n' "$workspace_result" >&2
    exit 1
}
tries=0
if [ "${MACOVERVIEW_EXPECT_CACHED_DRAW:-0}" = 1 ]; then
    while ! grep -q 'drew cached GTK thumbnail for X11 window' "$tmp/app.log"; do
        kill -0 "$app_pid" 2>/dev/null || { cat "$tmp/app.log" >&2; exit 1; }
        tries=$((tries + 1))
        [ "$tries" -lt 100 ] || {
            echo "MacOverview did not draw a cached thumbnail for the hidden workspace" >&2
            cat "$tmp/app.log" >&2
            exit 1
        }
        sleep 0.05
    done
else
    sleep 0.3
fi
stable=0
previous=$(grep -c 'preview capture stored for X11 window' "$tmp/app.log" || true)
tries=0
while [ "$stable" -lt 4 ]; do
    sleep 0.1
    current=$(grep -c 'preview capture stored for X11 window' "$tmp/app.log" || true)
    if [ "$current" -eq "$previous" ]; then
        stable=$((stable + 1))
    else
        stable=0
        previous=$current
    fi
    tries=$((tries + 1))
    [ "$tries" -lt 50 ] || {
        echo "MacOverview hidden preview capture stream did not settle" >&2
        cat "$tmp/app.log" >&2
        exit 1
    }
done
stored_captures=$(grep -c 'preview capture stored for X11 window' "$tmp/app.log" || true)
captures=$(grep -c 'preview capture requested for visible X11 window' "$tmp/app.log" || true)
DISPLAY=$display "$probe" repaint "$window_id"
sleep 0.2
hidden_captures=$(grep -c 'preview capture requested for visible X11 window' \
    "$tmp/app.log" || true)
[ "$hidden_captures" -eq "$captures" ] || {
    echo "MacOverview requested a capture while the source workspace was hidden" >&2
    cat "$tmp/app.log" >&2
    exit 1
}
DISPLAY=$display XDG_RUNTIME_DIR="$tmp/runtime" env -u I3SOCK \
    i3-msg 'workspace "preview-source"' >/dev/null
tries=0
while [ "$(grep -c 'preview capture stored for X11 window' "$tmp/app.log" || true)" -le "$stored_captures" ]; do
    kill -0 "$app_pid" 2>/dev/null || { cat "$tmp/app.log" >&2; exit 1; }
    tries=$((tries + 1))
    [ "$tries" -lt 100 ] || {
        echo "MacOverview did not refresh the source when its workspace became visible" >&2
        cat "$tmp/app.log" >&2
        exit 1
    }
    sleep 0.05
done
DISPLAY=$display XDG_RUNTIME_DIR="$tmp/runtime" env -u I3SOCK \
    i3-msg 'workspace "mac-overview-preview-monitor"' >/dev/null
tries=0
while ! grep -q 'drew live GTK thumbnail for X11 window' "$tmp/app.log"; do
    kill -0 "$app_pid" 2>/dev/null || { cat "$tmp/app.log" >&2; exit 1; }
    tries=$((tries + 1))
    [ "$tries" -lt 100 ] || {
        echo "MacOverview did not draw the refreshed live thumbnail" >&2
        cat "$tmp/app.log" >&2
        exit 1
    }
    sleep 0.05
done
captures=$(grep -c 'preview capture stored for X11 window' "$tmp/app.log" || true)
kill "$i3_pid"
wait "$i3_pid" 2>/dev/null || true
i3_pid=
DISPLAY=$display XDG_RUNTIME_DIR="$tmp/runtime" env -u I3SOCK \
    i3 --shmlog-size=0 --config "$tmp/i3.conf" >"$tmp/i3-restart.log" 2>&1 &
i3_pid=$!
tries=0
while ! DISPLAY=$display XDG_RUNTIME_DIR="$tmp/runtime" env -u I3SOCK \
    i3-msg -t get_workspaces >/dev/null 2>&1; do
    kill -0 "$i3_pid" 2>/dev/null || { cat "$tmp/i3-restart.log" >&2; exit 1; }
    tries=$((tries + 1))
    [ "$tries" -lt 100 ] || { echo "i3 IPC did not recover after restart" >&2; exit 1; }
    sleep 0.05
done
tries=0
while ! grep -q 'invalidated cached previews at the i3 reconnect boundary' "$tmp/app.log"; do
    kill -0 "$app_pid" 2>/dev/null || { cat "$tmp/app.log" >&2; exit 1; }
    tries=$((tries + 1))
    [ "$tries" -lt 100 ] || {
        echo "MacOverview did not invalidate previews at the i3 reconnect boundary" >&2
        cat "$tmp/app.log" >&2
        exit 1
    }
    sleep 0.05
done
tries=0
while [ "$(grep -c 'preview capture stored for X11 window' "$tmp/app.log" || true)" -le "$captures" ]; do
    kill -0 "$app_pid" 2>/dev/null || { cat "$tmp/app.log" >&2; exit 1; }
    tries=$((tries + 1))
    [ "$tries" -lt 150 ] || {
        echo "MacOverview did not recapture previews after i3 restart" >&2
        cat "$tmp/app.log" >&2
        exit 1
    }
    sleep 0.05
done
grep -E 'preview completion for X11 window|preview capture stored for X11 window|drew (live|cached) GTK thumbnail' \
    "$tmp/app.log"
echo "MacOverview captured and queued a live visible preview in private Xvfb+i3+Picom"
