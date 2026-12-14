#!/bin/sh
set -eu

if [ "$#" -ne 1 ]; then
    echo "usage: $0 /path/to/mac-overview" >&2
    exit 2
fi

app=$1
for tool in Xvfb i3 i3-msg python3 timeout dbus-run-session cc pkg-config; do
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
fixture_pid=
clipboard_pid=
cleanup() {
    [ -z "$clipboard_pid" ] || kill "$clipboard_pid" 2>/dev/null || true
    [ -z "$app_pid" ] || kill "$app_pid" 2>/dev/null || true
    [ -z "$fixture_pid" ] || kill "$fixture_pid" 2>/dev/null || true
    [ -z "$i3_pid" ] || kill "$i3_pid" 2>/dev/null || true
    [ -z "$xvfb_pid" ] || kill "$xvfb_pid" 2>/dev/null || true
    [ -z "$clipboard_pid" ] || wait "$clipboard_pid" 2>/dev/null || true
    [ -z "$app_pid" ] || wait "$app_pid" 2>/dev/null || true
    [ -z "$fixture_pid" ] || wait "$fixture_pid" 2>/dev/null || true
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

if [ "${MACOVERVIEW_TEST_PRESENTATION:-overlay}" = "classic" ]; then
    app_presentation=--classic
    expected_floating=false
else
    app_presentation=--overlay
    expected_floating=true
fi
export MACOVERVIEW_EXPECT_FLOATING="$expected_floating"
env -u I3SOCK DISPLAY="$display" \
    XDG_RUNTIME_DIR="$tmp/runtime" GTK_A11Y=none GTK_USE_PORTAL=0 \
    GIO_USE_VFS=local GSK_RENDERER=cairo MACOVERVIEW_UI_DIAGNOSTICS=1 \
    MACOVERVIEW_EXPECT_FLOATING="$expected_floating" \
    timeout --signal=TERM --kill-after=2s 20s "$app" "$app_presentation" \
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
tries=0
while ! DISPLAY=$display XDG_RUNTIME_DIR="$tmp/runtime" env -u I3SOCK \
    i3-msg -t get_tree 2>/dev/null | python3 -c '
import json, sys
import os
root = json.load(sys.stdin)
todo = [(root, False)]
while todo:
    node, floating = todo.pop()
    floating = floating or node.get("type") == "floating_con"
    props = node.get("window_properties") or {}
    if props.get("title") == "MacOverview":
        expected = os.environ.get("MACOVERVIEW_EXPECT_FLOATING") == "true"
        sys.exit(0 if floating == expected else 1)
    todo.extend((child, floating) for child in node.get("nodes", []))
    todo.extend((child, True) for child in node.get("floating_nodes", []))
sys.exit(1)
'; do
    kill -0 "$app_pid" 2>/dev/null || {
        cat "$tmp/app.log" >&2
        exit 1
    }
    tries=$((tries + 1))
    [ "$tries" -lt 100 ] || {
        echo "MacOverview did not become a floating i3 container" >&2
        cat "$tmp/app.log" >&2
        exit 1
    }
    sleep 0.05
done
if [ "$expected_floating" = true ]; then
    echo "MacOverview floating presentation passed"
else
    echo "MacOverview classic tiled presentation passed"
fi
cc tests/x11-fixture-window.c -o "$tmp/focus-fixture" \
    $(pkg-config --cflags --libs x11)
DISPLAY=$display "$tmp/focus-fixture" >"$tmp/focus.log" 2>&1 &
fixture_pid=$!
tries=0
while ! DISPLAY=$display XDG_RUNTIME_DIR="$tmp/runtime" env -u I3SOCK \
    i3-msg -t get_tree 2>/dev/null | python3 -c '
import json, sys
root = json.load(sys.stdin)
todo = [root]
while todo:
    node = todo.pop()
    props = node.get("window_properties") or {}
    if props.get("title") == "MacOverview focus fixture":
        sys.exit(0)
    todo.extend(node.get("nodes", []))
    todo.extend(node.get("floating_nodes", []))
sys.exit(1)
'; do
    kill -0 "$fixture_pid" 2>/dev/null || {
        cat "$tmp/focus.log" >&2
        exit 1
    }
    tries=$((tries + 1))
    [ "$tries" -lt 100 ] || {
        echo "synthetic focus fixture did not appear in i3" >&2
        exit 1
    }
    sleep 0.05
done
self_con_id=$(DISPLAY=$display XDG_RUNTIME_DIR="$tmp/runtime" env -u I3SOCK \
    i3-msg -t get_tree | python3 -c '
import json, sys
todo = [json.load(sys.stdin)]
while todo:
    node = todo.pop()
    props = node.get("window_properties") or {}
    if props.get("title") == "MacOverview":
        print(node["id"])
        sys.exit(0)
    todo.extend(node.get("nodes", []))
    todo.extend(node.get("floating_nodes", []))
sys.exit(1)
')
[ -n "$self_con_id" ] || {
    echo "could not find MacOverview con_id for focus fixture" >&2
    exit 1
}
fixture_con_id=$(DISPLAY=$display XDG_RUNTIME_DIR="$tmp/runtime" env -u I3SOCK \
    i3-msg -t get_tree | python3 -c '
import json, sys
todo = [json.load(sys.stdin)]
while todo:
    node = todo.pop()
    props = node.get("window_properties") or {}
    if props.get("title") == "MacOverview focus fixture":
        print(node["id"])
        sys.exit(0)
    todo.extend(node.get("nodes", []))
    todo.extend(node.get("floating_nodes", []))
sys.exit(1)
')
DISPLAY=$display XDG_RUNTIME_DIR="$tmp/runtime" env -u I3SOCK \
    i3-msg "[con_id=\"$fixture_con_id\"] focus" >/dev/null
sleep 0.1
DISPLAY=$display XDG_RUNTIME_DIR="$tmp/runtime" env -u I3SOCK \
    i3-msg "[con_id=\"$self_con_id\"] focus" | python3 -c '
import json, sys
reply = json.load(sys.stdin)
sys.exit(0 if reply and reply[0].get("success") else 1)
' || {
    echo "i3 rejected focus-only test command" >&2
    exit 1
}
tries=0
while ! grep -q 'workspace reconciliation=incremental rows=preserved' \
    "$tmp/app.log"; do
    tries=$((tries + 1))
    [ "$tries" -lt 40 ] || {
        echo "i3 focus-only snapshot did not preserve workspace rows" >&2
        cat "$tmp/app.log" >&2
        exit 1
    }
    sleep 0.05
done
echo "focus-only i3 update preserved workspace rows"
workspace_row_id=$(grep 'workspace row name="1" ' "$tmp/app.log" | tail -n 1 |
    sed -n 's/.* row=\([^ ]*\)$/\1/p')
[ -n "$workspace_row_id" ] || {
    echo "could not record the initial workspace row identity" >&2
    cat "$tmp/app.log" >&2
    exit 1
}
DISPLAY=$display XDG_RUNTIME_DIR="$tmp/runtime" env -u I3SOCK \
    i3-msg 'workspace macoverview-reconcile-fixture' >/dev/null
tries=0
while ! grep -q 'workspace reconciliation=keyed preserved=[1-9]' \
    "$tmp/app.log"; do
    tries=$((tries + 1))
    [ "$tries" -lt 50 ] || {
        echo "new workspace did not use keyed reconciliation" >&2
        cat "$tmp/app.log" >&2
        exit 1
    }
    sleep 0.05
done
if ! grep -q "workspace row name=\"1\" action=preserved row=$workspace_row_id" \
    "$tmp/app.log"; then
    echo "unaffected workspace row identity was not retained" >&2
    cat "$tmp/app.log" >&2
    exit 1
fi
DISPLAY=$display XDG_RUNTIME_DIR="$tmp/runtime" env -u I3SOCK \
    i3-msg 'workspace 1' >/dev/null
echo "adding a workspace retained the unrelated row widget identity"
selected_before=$(grep -c 'workspace row-selected name=' "$tmp/app.log" || true)
reconciled_before=$(grep -Ec \
    'workspace reconciliation=(incremental|keyed)' "$tmp/app.log" || true)
DISPLAY=$display XDG_RUNTIME_DIR="$tmp/runtime" env -u I3SOCK \
    i3-msg 'workspace macoverview-reconcile-fixture' >/dev/null
tries=0
while [ "$(grep -Ec 'workspace reconciliation=(incremental|keyed)' \
        "$tmp/app.log" || true)" -le "$reconciled_before" ]; do
    tries=$((tries + 1))
    [ "$tries" -lt 50 ] || {
        echo "focus change to fixture workspace was not reconciled" >&2
        cat "$tmp/app.log" >&2
        exit 1
    }
    sleep 0.05
done
reconciled_before=$(grep -Ec \
    'workspace reconciliation=(incremental|keyed)' "$tmp/app.log" || true)
DISPLAY=$display XDG_RUNTIME_DIR="$tmp/runtime" env -u I3SOCK \
    i3-msg 'workspace 1' >/dev/null
tries=0
while [ "$(grep -Ec 'workspace reconciliation=(incremental|keyed)' \
        "$tmp/app.log" || true)" -le "$reconciled_before" ]; do
    tries=$((tries + 1))
    [ "$tries" -lt 50 ] || {
        echo "focus return to MacOverview was not reconciled" >&2
        cat "$tmp/app.log" >&2
        exit 1
    }
    sleep 0.05
done
selected_after=$(grep -c 'workspace row-selected name=' "$tmp/app.log" || true)
[ "$selected_before" = "$selected_after" ] || {
    echo "i3 focus snapshots emitted a user row-selection callback" >&2
    cat "$tmp/app.log" >&2
    exit 1
}
echo "focus-only i3 snapshots did not send focus commands back to i3"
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
