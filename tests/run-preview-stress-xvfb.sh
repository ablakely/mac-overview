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
        echo "missing preview stress tool: $tool" >&2
        exit 77
    }
done
test -x "$app" && test -x "$probe" || {
    echo "MacOverview or synthetic preview probe is missing" >&2
    exit 2
}
tmp=$(mktemp -d "${TMPDIR:-/tmp}/mac-overview-preview-stress.XXXXXX")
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

printf 'font pango:monospace 8\nipc-socket %s/i3.sock\nfor_window [title="^MacOverview Synthetic Probe"] floating enable\n' "$tmp" > "$tmp/i3.conf"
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
    i3-msg 'workspace "preview-stress"' >/dev/null
DISPLAY=$display "$probe" fixture-many 8 >"$tmp/window-ids" \
    2>"$tmp/fixture.log" &
fixture_pid=$!
tries=0
while [ "$(wc -l < "$tmp/window-ids" 2>/dev/null || echo 0)" -lt 8 ]; do
    kill -0 "$fixture_pid" 2>/dev/null || { cat "$tmp/fixture.log" >&2; exit 1; }
    tries=$((tries + 1))
    [ "$tries" -lt 100 ] || { echo "synthetic clients did not start" >&2; exit 1; }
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
    GSK_RENDERER=cairo GTK_A11Y=none GTK_USE_PORTAL=0 GIO_USE_VFS=local \
    env -u I3SOCK "$app" >"$tmp/app.log" 2>&1 &
app_pid=$!
tries=0
while [ "$(grep -c 'preview capture stored for X11 window' "$tmp/app.log" || true)" -lt 8 ]; do
    kill -0 "$app_pid" 2>/dev/null || { cat "$tmp/app.log" >&2; exit 1; }
    tries=$((tries + 1))
    [ "$tries" -lt 300 ] || {
        echo "MacOverview did not drain the eight-window capture queue" >&2
        cat "$tmp/app.log" >&2
        exit 1
    }
    sleep 0.05
done
max_outstanding=$(sed -n 's/.*outstanding=\([0-9][0-9]*\).*/\1/p' "$tmp/app.log" |
    sort -n | tail -n 1)
[ -n "$max_outstanding" ] && [ "$max_outstanding" -le 4 ] || {
    echo "preview capture queue exceeded its four-job bound" >&2
    cat "$tmp/app.log" >&2
    exit 1
}

before=$(grep -c 'preview capture requested for visible X11 window' \
    "$tmp/app.log" || true)
before_results=$(grep -c 'preview capture result for X11 window' \
    "$tmp/app.log" || true)
round=0
while [ "$round" -lt 12 ]; do
    while IFS= read -r window_id; do
        DISPLAY=$display "$probe" repaint "$window_id"
    done < "$tmp/window-ids"
    round=$((round + 1))
done
tries=0
while [ "$(grep -c 'preview capture requested for visible X11 window' "$tmp/app.log" || true)" -le "$before" ]; do
    kill -0 "$app_pid" 2>/dev/null || { cat "$tmp/app.log" >&2; exit 1; }
    tries=$((tries + 1))
    [ "$tries" -lt 300 ] || {
        echo "MacOverview did not service the XDamage burst" >&2
        cat "$tmp/app.log" >&2
        exit 1
    }
    sleep 0.05
done
tries=0
while [ "$(grep -c 'preview capture result for X11 window' "$tmp/app.log" || true)" -le "$before_results" ]; do
    kill -0 "$app_pid" 2>/dev/null || { cat "$tmp/app.log" >&2; exit 1; }
    tries=$((tries + 1))
    [ "$tries" -lt 300 ] || {
        echo "MacOverview did not complete an XDamage-triggered capture" >&2
        cat "$tmp/app.log" >&2
        exit 1
    }
    sleep 0.05
done
stable=0
previous=$(grep -c 'preview capture result for X11 window' "$tmp/app.log" || true)
tries=0
while [ "$stable" -lt 5 ]; do
    sleep 0.1
    current=$(grep -c 'preview capture result for X11 window' "$tmp/app.log" || true)
    if [ "$current" -eq "$previous" ]; then
        stable=$((stable + 1))
    else
        stable=0
        previous=$current
    fi
    tries=$((tries + 1))
    [ "$tries" -lt 100 ] || {
        echo "MacOverview capture results did not settle after XDamage burst" >&2
        cat "$tmp/app.log" >&2
        exit 1
    }
done
max_outstanding=$(sed -n 's/.*outstanding=\([0-9][0-9]*\).*/\1/p' "$tmp/app.log" |
    sort -n | tail -n 1)
[ "$max_outstanding" -le 4 ] || {
    echo "preview capture queue exceeded its four-job bound during XDamage burst" >&2
    cat "$tmp/app.log" >&2
    exit 1
}
capture_stats=$(sed -n 's/.*preview capture result for X11 window [0-9][0-9]* duration-us=\([0-9][0-9]*\).*/\1/p' "$tmp/app.log" |
    awk '{sum += $1; if ($1 > max) max=$1; count++} END {if (count) printf "%d %.0f %d", count, sum/count, max}')
conversion_stats=$(sed -n 's/.*preview conversion result for X11 window [0-9][0-9]* duration-us=\([0-9][0-9]*\).*/\1/p' "$tmp/app.log" |
    awk '{sum += $1; if ($1 > max) max=$1; count++} END {if (count) printf "%d %.0f %d", count, sum/count, max}')
capture_geometry=$(sed -n 's/.*preview capture stored for X11 window [0-9][0-9]* (\([0-9][0-9]*x[0-9][0-9]*\), live).*/\1/p' "$tmp/app.log" |
    sort -u | paste -sd, -)
coalesced_events=$(sed -n 's/.*XDamage burst summary for X11 window [0-9][0-9]* coalesced=\([0-9][0-9]*\).*/\1/p' "$tmp/app.log" |
    awk '{sum += $1} END {print sum + 0}')
after_requests=$(grep -c 'preview capture requested for visible X11 window' "$tmp/app.log" || true)
after_results=$(grep -c 'preview capture result for X11 window' "$tmp/app.log" || true)
echo "eight visible clients at ${capture_geometry:-unknown geometry}; in-flight max=$max_outstanding; burst requests=$((after_requests - before)), completed=$((after_results - before_results)); capture count/mean-us/max-us=$capture_stats; conversion count/mean-us/max-us=$conversion_stats; in-flight XDamage coalesced=$coalesced_events"
