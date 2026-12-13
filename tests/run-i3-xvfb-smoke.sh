#!/bin/sh
set -eu

if [ "$#" -ne 1 ]; then
    echo "usage: $0 /path/to/mac-overview" >&2
    exit 2
fi

app=$1
for tool in Xvfb i3 i3-msg python3 timeout dbus-run-session; do
    command -v "$tool" >/dev/null 2>&1 || {
        echo "missing optional integration-test tool: $tool" >&2
        exit 77
    }
done
if [ "${MACOVERVIEW_PRIVATE_BUS:-}" != "1" ]; then
    exec dbus-run-session -- env MACOVERVIEW_PRIVATE_BUS=1 sh "$0" "$app"
fi
test -x "$app" || {
    echo "MacOverview executable is not executable: $app" >&2
    exit 2
}

tmp=$(mktemp -d "${TMPDIR:-/tmp}/mac-overview-i3-smoke.XXXXXX")
xvfb_pid=
i3_pid=
app_pid=
clipboard_pid=
cleanup() {
    [ -z "$clipboard_pid" ] || kill "$clipboard_pid" 2>/dev/null || true
    [ -z "$app_pid" ] || kill "$app_pid" 2>/dev/null || true
    [ -z "$i3_pid" ] || kill "$i3_pid" 2>/dev/null || true
    [ -z "$xvfb_pid" ] || kill "$xvfb_pid" 2>/dev/null || true
    [ -z "$clipboard_pid" ] || wait "$clipboard_pid" 2>/dev/null || true
    [ -z "$app_pid" ] || wait "$app_pid" 2>/dev/null || true
    [ -z "$i3_pid" ] || wait "$i3_pid" 2>/dev/null || true
    [ -z "$xvfb_pid" ] || wait "$xvfb_pid" 2>/dev/null || true
    rm -rf "$tmp"
}
trap cleanup EXIT HUP INT TERM

mkdir -m 700 "$tmp/runtime"
printf 'font pango:monospace 8\n' > "$tmp/i3.conf"
Xvfb -displayfd 3 -screen 0 1440x900x24 -nolisten tcp -ac \
    3>"$tmp/display" >"$tmp/xvfb.log" 2>&1 &
xvfb_pid=$!
tries=0
while [ ! -s "$tmp/display" ]; do
    kill -0 "$xvfb_pid" 2>/dev/null || {
        cat "$tmp/xvfb.log" >&2
        exit 1
    }
    tries=$((tries + 1))
    [ "$tries" -lt 100 ] || {
        echo "Xvfb did not publish a display number" >&2
        exit 1
    }
    sleep 0.05
done
display=":$(cat "$tmp/display")"

DISPLAY=$display XDG_RUNTIME_DIR="$tmp/runtime" env -u I3SOCK \
    i3 --shmlog-size=0 --config "$tmp/i3.conf" >"$tmp/i3.log" 2>&1 &
i3_pid=$!
tries=0
while ! DISPLAY=$display XDG_RUNTIME_DIR="$tmp/runtime" env -u I3SOCK \
    i3-msg -t get_workspaces >/dev/null 2>&1; do
    kill -0 "$i3_pid" 2>/dev/null || {
        cat "$tmp/i3.log" >&2
        exit 1
    }
    tries=$((tries + 1))
    [ "$tries" -lt 100 ] || {
        echo "i3 IPC did not become ready" >&2
        cat "$tmp/i3.log" >&2
        exit 1
    }
    sleep 0.05
done

env -u I3SOCK DISPLAY="$display" \
    XDG_RUNTIME_DIR="$tmp/runtime" GTK_A11Y=none GTK_USE_PORTAL=0 \
    GIO_USE_VFS=local GSK_RENDERER=cairo \
    timeout --signal=TERM --kill-after=2s 20s "$app" \
    >"$tmp/app.log" 2>&1 &
app_pid=$!
tries=0
while :; do
    if DISPLAY=$display XDG_RUNTIME_DIR="$tmp/runtime" env -u I3SOCK \
        i3-msg -t get_tree 2>/dev/null | python3 -c '
import json, sys
root = json.load(sys.stdin)
todo = [root]
found = False
while todo:
    node = todo.pop()
    props = node.get("window_properties") or {}
    if props.get("title") == "MacOverview":
        found = True
        break
    todo.extend(node.get("nodes", []))
    todo.extend(node.get("floating_nodes", []))
sys.exit(0 if found else 1)
'; then
        break
    fi
    kill -0 "$app_pid" 2>/dev/null || {
        cat "$tmp/app.log" >&2
        exit 1
    }
    tries=$((tries + 1))
    [ "$tries" -lt 100 ] || {
        echo "MacOverview window did not appear in the isolated i3 tree" >&2
        cat "$tmp/app.log" >&2
        exit 1
    }
    sleep 0.1
done

echo "controlled Xvfb+i3 application startup passed"
DISPLAY=$display XDG_RUNTIME_DIR="$tmp/runtime" GTK_A11Y=none \
    GTK_USE_PORTAL=0 GIO_USE_VFS=local GSK_RENDERER=cairo \
    "$app" --toggle
sleep 0.05
DISPLAY=$display XDG_RUNTIME_DIR="$tmp/runtime" GTK_A11Y=none \
    GTK_USE_PORTAL=0 GIO_USE_VFS=local GSK_RENDERER=cairo \
    "$app" --toggle
sleep 0.25
if ! DISPLAY=$display XDG_RUNTIME_DIR="$tmp/runtime" env -u I3SOCK \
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
'; then
    echo "repeated --toggle did not cancel the close transition" >&2
    cat "$tmp/app.log" >&2
    exit 1
fi
DISPLAY=$display XDG_RUNTIME_DIR="$tmp/runtime" GTK_A11Y=none \
    GTK_USE_PORTAL=0 GIO_USE_VFS=local GSK_RENDERER=cairo \
    "$app" --toggle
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
        echo "--toggle did not dismiss MacOverview" >&2
        cat "$tmp/app.log" >&2
        exit 1
    }
    sleep 0.1
done
echo "Touchégg --toggle dismissal passed in isolated Xvfb+i3"
DISPLAY=$display XDG_RUNTIME_DIR="$tmp/runtime" GTK_A11Y=none \
    GTK_USE_PORTAL=0 GIO_USE_VFS=local GSK_RENDERER=cairo \
    timeout --signal=TERM --kill-after=2s 20s "$app" \
    >>"$tmp/app.log" 2>&1 &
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
    [ "$tries" -lt 100 ] || {
        echo "MacOverview did not reopen after toggle" >&2
        cat "$tmp/app.log" >&2
        exit 1
    }
    sleep 0.1
done
echo "MacOverview re-open passed in isolated Xvfb+i3"
if command -v xdotool >/dev/null 2>&1; then
    if command -v xclip >/dev/null 2>&1; then
        python3 -c 'print("x" * 4097, end="")' > "$tmp/oversized-workspace"
        DISPLAY=$display xclip -selection clipboard -i "$tmp/oversized-workspace" \
            >/dev/null 2>&1 &
        clipboard_pid=$!
        window_id=$(DISPLAY=$display XDG_RUNTIME_DIR="$tmp/runtime" \
            env -u I3SOCK i3-msg -t get_tree | python3 -c '
import json, sys
root = json.load(sys.stdin)
todo = [root]
while todo:
    node = todo.pop()
    if (node.get("window_properties") or {}).get("title") == "MacOverview":
        print(node["window"])
        break
    todo.extend(node.get("nodes", []))
    todo.extend(node.get("floating_nodes", []))
')
        DISPLAY=$display xdotool mousemove --window "$window_id" 220 165 click 1 \
            key ctrl+a key ctrl+v
        sleep 0.2
        DISPLAY=$display xdotool key Tab Return
        sleep 0.2
        if ! DISPLAY=$display XDG_RUNTIME_DIR="$tmp/runtime" env -u I3SOCK \
            i3-msg -t get_tree 2>/dev/null | python3 -c '
import json, sys
root = json.load(sys.stdin)
todo = [root]
found = False
while todo:
    node = todo.pop()
    if (node.get("window_properties") or {}).get("title") == "MacOverview":
        found = True
        break
    todo.extend(node.get("nodes", []))
    todo.extend(node.get("floating_nodes", []))
sys.exit(0 if found else 1)
'; then
            echo "oversized workspace rejection closed MacOverview" >&2
            cat "$tmp/app.log" >&2
            exit 1
        fi
        kill "$clipboard_pid" 2>/dev/null || true
        wait "$clipboard_pid" 2>/dev/null || true
        clipboard_pid=
        echo "oversized workspace rejection left MacOverview open"
    else
        echo "xclip unavailable; skipped oversized-command rejection input check"
    fi
    DISPLAY=$display XDG_RUNTIME_DIR="$tmp/runtime" env -u I3SOCK \
        xdotool key --clearmodifiers Escape
    tries=0
    while DISPLAY=$display XDG_RUNTIME_DIR="$tmp/runtime" env -u I3SOCK \
        i3-msg -t get_tree 2>/dev/null | python3 -c '
import json, sys
root = json.load(sys.stdin)
todo = [root]
found = False
while todo:
    node = todo.pop()
    props = node.get("window_properties") or {}
    if props.get("title") == "MacOverview":
        found = True
        break
    todo.extend(node.get("nodes", []))
    todo.extend(node.get("floating_nodes", []))
sys.exit(0 if found else 1)
'; do
        tries=$((tries + 1))
        [ "$tries" -lt 50 ] || {
            echo "Escape did not dismiss MacOverview" >&2
            cat "$tmp/app.log" >&2
            exit 1
        }
        sleep 0.1
    done
    echo "Escape dismissal passed in isolated Xvfb+i3"
else
    echo "xdotool unavailable; skipped Escape input check"
fi
if [ -s "$tmp/app.log" ]; then cat "$tmp/app.log"; fi
