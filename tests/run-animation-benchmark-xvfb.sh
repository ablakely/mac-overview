#!/bin/sh
set -eu

if [ "${MACOVERVIEW_BENCH_INNER:-0}" != 1 ]; then
    command -v dbus-run-session >/dev/null 2>&1 || {
        echo "missing dbus-run-session" >&2
        exit 77
    }
    exec dbus-run-session -- env MACOVERVIEW_BENCH_INNER=1 "$0" "$@"
fi

if [ "$#" -lt 1 ] || [ "$#" -gt 2 ]; then
    echo "usage: MACOVERVIEW_BENCH_RENDERER=cairo|gl|vulkan $0 /path/to/mac-overview [--picom]" >&2
    exit 2
fi
app=$1
renderer=${MACOVERVIEW_BENCH_RENDERER:-cairo}
case "$renderer" in
    cairo|gl|vulkan) ;;
    *) echo "unsupported GTK renderer: $renderer" >&2; exit 2 ;;
esac
picom_enabled=0
if [ "$#" -eq 2 ]; then
    [ "$2" = --picom ] || { echo "unknown option: $2" >&2; exit 2; }
    picom_enabled=1
fi
for tool in Xvfb i3 i3-msg xsettingsd xdotool; do
    command -v "$tool" >/dev/null 2>&1 || {
        echo "missing benchmark tool: $tool" >&2
        exit 77
    }
done
if [ "$picom_enabled" -eq 1 ]; then
    command -v picom >/dev/null 2>&1 || {
        echo "missing picom" >&2
        exit 77
    }
fi
test -x "$app" || { echo "MacOverview executable missing: $app" >&2; exit 2; }

tmp=$(mktemp -d "${TMPDIR:-/tmp}/mac-overview-animation.XXXXXX")
mkdir -m 700 "$tmp/runtime"
xvfb_pid=
i3_pid=
picom_pid=
app_pid=
xsettingsd_pid=
cleanup() {
    [ -z "$app_pid" ] || kill "$app_pid" 2>/dev/null || true
    [ -z "$xsettingsd_pid" ] || kill "$xsettingsd_pid" 2>/dev/null || true
    [ -z "$picom_pid" ] || kill "$picom_pid" 2>/dev/null || true
    [ -z "$i3_pid" ] || kill "$i3_pid" 2>/dev/null || true
    [ -z "$xvfb_pid" ] || kill "$xvfb_pid" 2>/dev/null || true
    [ -z "$app_pid" ] || wait "$app_pid" 2>/dev/null || true
    [ -z "$xsettingsd_pid" ] || wait "$xsettingsd_pid" 2>/dev/null || true
    [ -z "$picom_pid" ] || wait "$picom_pid" 2>/dev/null || true
    [ -z "$i3_pid" ] || wait "$i3_pid" 2>/dev/null || true
    [ -z "$xvfb_pid" ] || wait "$xvfb_pid" 2>/dev/null || true
    rm -rf "$tmp"
}
trap cleanup EXIT HUP INT TERM

printf 'font pango:monospace 8\nipc-socket %s/i3.sock\n' "$tmp" > "$tmp/i3.conf"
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
if [ "$picom_enabled" -eq 1 ]; then
    DISPLAY=$display XDG_RUNTIME_DIR="$tmp/runtime" picom \
        --backend xrender --config /dev/null --log-level=warn \
        >"$tmp/picom.log" 2>&1 &
    picom_pid=$!
    sleep 0.2
fi
printf 'Gtk/EnableAnimations 1\n' > "$tmp/xsettingsd.conf"
DISPLAY=$display xsettingsd -c "$tmp/xsettingsd.conf" \
    >"$tmp/xsettingsd.log" 2>&1 &
xsettingsd_pid=$!
sleep 0.1
launch_ns=$(python3 -c 'import time; print(time.monotonic_ns())')
DISPLAY=$display XDG_RUNTIME_DIR="$tmp/runtime" GSK_RENDERER="$renderer" \
    GTK_A11Y=none GTK_USE_PORTAL=0 GIO_USE_VFS=local \
    MACOVERVIEW_FRAME_METRICS=1 env -u I3SOCK "$app" >"$tmp/app.log" 2>&1 &
app_pid=$!
tries=0
while ! DISPLAY=$display XDG_RUNTIME_DIR="$tmp/runtime" env -u I3SOCK \
    i3-msg -t get_tree 2>/dev/null | python3 -c '
import json, sys
root = json.load(sys.stdin)
todo = [root]
while todo:
    node = todo.pop()
    if (node.get("window_properties") or {}).get("title") == "MacOverview":
        sys.exit(0)
    todo.extend(node.get("nodes", []))
    todo.extend(node.get("floating_nodes", []))
sys.exit(1)
'; do
    kill -0 "$app_pid" 2>/dev/null || { cat "$tmp/app.log" >&2; exit 1; }
    tries=$((tries + 1))
    [ "$tries" -lt 100 ] || { echo "MacOverview did not map its startup window" >&2; exit 1; }
    sleep 0.05
done
mapped_ns=$(python3 -c 'import time; print(time.monotonic_ns())')
tries=0
while ! grep -q 'animation-frame-metrics transition=entry' "$tmp/app.log"; do
    kill -0 "$app_pid" 2>/dev/null || { cat "$tmp/app.log" >&2; exit 1; }
    tries=$((tries + 1))
    [ "$tries" -lt 150 ] || {
        echo "entry animation metrics were not emitted" >&2
        cat "$tmp/app.log" >&2
        exit 1
    }
    sleep 0.05
done
entry_ns=$(python3 -c 'import time; print(time.monotonic_ns())')
python3 - "$launch_ns" "$mapped_ns" "$entry_ns" <<'PY'
import sys
launch, mapped, entry = map(int, sys.argv[1:])
print(f"startup-metrics window-map-ms={(mapped-launch)/1_000_000:.1f} entry-complete-ms={(entry-launch)/1_000_000:.1f}")
PY
python3 - "$app_pid" <<'PY'
import os, re, sys, time
pid = sys.argv[1]
def sample():
    stat = open(f"/proc/{pid}/stat", encoding="ascii").read()
    fields = stat[stat.rfind(")") + 2:].split()
    cpu_ticks = int(fields[11]) + int(fields[12])
    status = open(f"/proc/{pid}/status", encoding="ascii").read()
    rss = re.search(r"^VmRSS:\s+(\d+)\s+kB$", status, re.M)
    if not rss:
        raise SystemExit("MacOverview VmRSS is unavailable")
    return cpu_ticks, int(rss.group(1))
start = time.monotonic()
cpu0, rss0 = sample()
time.sleep(2.0)
cpu1, rss1 = sample()
elapsed = time.monotonic() - start
ticks_per_second = os.sysconf("SC_CLK_TCK")
cpu_percent = (cpu1 - cpu0) * 100.0 / ticks_per_second / elapsed
resolution = 100.0 / ticks_per_second / elapsed
print(f"idle-process-metrics seconds={elapsed:.2f} cpu-percent={cpu_percent:.2f} cpu-resolution-percent={resolution:.2f} rss-kib-start={rss0} rss-kib-end={rss1}")
PY
DISPLAY=$display XDG_RUNTIME_DIR="$tmp/runtime" env -u I3SOCK "$app" --toggle
sleep 0.05
DISPLAY=$display XDG_RUNTIME_DIR="$tmp/runtime" env -u I3SOCK "$app" --toggle
tries=0
while [ "$(grep -c 'animation-frame-metrics transition=entry' "$tmp/app.log" || true)" -lt 2 ]; do
    kill -0 "$app_pid" 2>/dev/null || { cat "$tmp/app.log" >&2; exit 1; }
    tries=$((tries + 1))
    [ "$tries" -lt 150 ] || {
        echo "reversed close transition did not complete an entry animation" >&2
        cat "$tmp/app.log" >&2
        exit 1
    }
    sleep 0.05
done
if grep -q 'animation-frame-metrics transition=exit' "$tmp/app.log"; then
    echo "cancelled close transition was reported as a completed exit" >&2
    cat "$tmp/app.log" >&2
    exit 1
fi
overview_window=$(DISPLAY=$display xdotool search --onlyvisible --name '^MacOverview$' | head -n 1)
[ -n "$overview_window" ] || { echo "MacOverview X11 window was not found" >&2; exit 1; }
DISPLAY=$display xdotool windowactivate --sync "$overview_window" key Escape
tries=0
while ! grep -q 'animation-frame-metrics transition=exit' "$tmp/app.log"; do
    kill -0 "$app_pid" 2>/dev/null || { cat "$tmp/app.log" >&2; exit 1; }
    tries=$((tries + 1))
    [ "$tries" -lt 150 ] || {
        echo "exit animation metrics were not emitted" >&2
        cat "$tmp/app.log" >&2
        exit 1
    }
    sleep 0.05
done
exit_metrics=$(grep 'animation-frame-metrics transition=exit' "$tmp/app.log" | tail -n 1)
input_paint_us=$(printf '%s\n' "$exit_metrics" | sed -n 's/.*input-to-after-paint-us=\([0-9][0-9]*\).*/\1/p')
if [ -z "$input_paint_us" ] || [ "$input_paint_us" -eq 0 ]; then
    echo "Escape input did not reach an after-paint callback" >&2
    cat "$tmp/app.log" >&2
    exit 1
fi
printf 'renderer=%s display=%sx%s picom=%s\n' "$renderer" 2880 1800 \
    "$([ "$picom_enabled" -eq 1 ] && echo enabled || echo disabled)"
grep 'animation-frame-metrics' "$tmp/app.log"
kill "$app_pid" 2>/dev/null || true
wait "$app_pid" 2>/dev/null || true
app_pid=
kill "$xsettingsd_pid" 2>/dev/null || true
wait "$xsettingsd_pid" 2>/dev/null || true
xsettingsd_pid=
printf 'Gtk/EnableAnimations 0\n' > "$tmp/xsettingsd.conf"
DISPLAY=$display xsettingsd -c "$tmp/xsettingsd.conf" \
    >"$tmp/xsettingsd-reduced.log" 2>&1 &
xsettingsd_pid=$!
sleep 0.1
DISPLAY=$display XDG_RUNTIME_DIR="$tmp/runtime" GSK_RENDERER="$renderer" \
    GTK_A11Y=none GTK_USE_PORTAL=0 GIO_USE_VFS=local \
    MACOVERVIEW_FRAME_METRICS=1 env -u I3SOCK "$app" >"$tmp/reduced.log" 2>&1 &
app_pid=$!
tries=0
while ! DISPLAY=$display XDG_RUNTIME_DIR="$tmp/runtime" env -u I3SOCK \
    i3-msg -t get_tree 2>/dev/null | python3 -c '
import json, sys
root = json.load(sys.stdin)
todo = [root]
while todo:
    node = todo.pop()
    if (node.get("window_properties") or {}).get("title") == "MacOverview":
        sys.exit(0)
    todo.extend(node.get("nodes", []))
    todo.extend(node.get("floating_nodes", []))
sys.exit(1)
'; do
    kill -0 "$app_pid" 2>/dev/null || { cat "$tmp/reduced.log" >&2; exit 1; }
    tries=$((tries + 1))
    [ "$tries" -lt 100 ] || { echo "reduced-motion app did not appear" >&2; exit 1; }
    sleep 0.05
done
sleep 0.25
if grep -q 'animation-frame-metrics transition=entry' "$tmp/reduced.log"; then
    echo "reduced-motion setting still started an entry animation" >&2
    cat "$tmp/reduced.log" >&2
    exit 1
fi
DISPLAY=$display XDG_RUNTIME_DIR="$tmp/runtime" env -u I3SOCK "$app" --toggle
tries=0
while DISPLAY=$display XDG_RUNTIME_DIR="$tmp/runtime" env -u I3SOCK \
    i3-msg -t get_tree 2>/dev/null | python3 -c '
import json, sys
root = json.load(sys.stdin)
todo = [root]
while todo:
    node = todo.pop()
    if (node.get("window_properties") or {}).get("title") == "MacOverview":
        sys.exit(0)
    todo.extend(node.get("nodes", []))
    todo.extend(node.get("floating_nodes", []))
sys.exit(1)
'; do
    tries=$((tries + 1))
    [ "$tries" -lt 50 ] || {
        echo "reduced-motion close was not immediate" >&2
        cat "$tmp/reduced.log" >&2
        exit 1
    }
    sleep 0.02
done
if grep -q 'animation-frame-metrics transition=' "$tmp/reduced.log"; then
    echo "reduced-motion path emitted animation metrics" >&2
    cat "$tmp/reduced.log" >&2
    exit 1
fi
echo "transition reversal and reduced-motion checks passed"
echo "Synthetic 2880x1800 measurements only; no physical Retina/GPU qualification."
