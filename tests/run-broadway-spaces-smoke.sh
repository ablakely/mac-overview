#!/bin/sh
set -eu

root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
app=${1:-$root/build/mac-overview}
scratch="$root/build/broadway-spaces-smoke"
runtime="$scratch/runtime"
socket="$scratch/i3.sock"
bus="$runtime/session-bus"
mkdir -p "$runtime" "$scratch/bin"
chmod 700 "$runtime"
rm -f "$socket" "$bus" "$scratch/app.log" "$scratch/bus.log" \
      "$scratch/broadway.log" "$scratch/i3.log"

cat >"$scratch/bin/i3" <<'EOF'
#!/bin/sh
printf '%s\n' "$MACOVERVIEW_FAKE_I3SOCK"
EOF
chmod 700 "$scratch/bin/i3"

mock_pid=
broadway_pid=
bus_pid=
cleanup()
{
    for pid in "$mock_pid" "$broadway_pid" "$bus_pid"; do
        if [ -n "$pid" ]; then
            kill "$pid" 2>/dev/null || true
            wait "$pid" 2>/dev/null || true
        fi
    done
    rm -f "$socket" "$bus"
}
trap cleanup EXIT HUP INT TERM

python3 "$root/tests/fake_i3_spaces_server.py" "$socket" \
    >"$scratch/i3.log" 2>&1 &
mock_pid=$!
XDG_RUNTIME_DIR="$runtime" gtk4-broadwayd --address=127.0.0.1 :50 \
    >"$scratch/broadway.log" 2>&1 &
broadway_pid=$!
dbus-daemon --session --nofork --address="unix:path=$bus" \
    >"$scratch/bus.log" 2>&1 &
bus_pid=$!

for attempt in $(seq 1 100); do
    [ -S "$socket" ] && [ -S "$bus" ] && break
    sleep 0.05
done
if [ ! -S "$socket" ] || [ ! -S "$bus" ]; then
    cat "$scratch/i3.log" "$scratch/broadway.log" "$scratch/bus.log"
    echo "private Broadway/i3/D-Bus fixture did not become ready" >&2
    exit 1
fi

set +e
timeout --signal=TERM --kill-after=1s 5s env \
    GDK_BACKEND=broadway BROADWAY_DISPLAY=:50 DISPLAY="$scratch/no-x-display" \
    DBUS_SESSION_BUS_ADDRESS="unix:path=$bus" XDG_RUNTIME_DIR="$runtime" \
    MACOVERVIEW_FAKE_I3SOCK="$socket" I3SOCK="$socket" \
    MACOVERVIEW_UI_DIAGNOSTICS=1 GTK_USE_PORTAL=0 GIO_USE_VFS=local \
    PATH="$scratch/bin:/usr/bin:/bin" "$app" --classic \
    >"$scratch/app.log" 2>&1
status=$?
set -e
if [ "$status" -ne 124 ]; then
    cat "$scratch/app.log"
    echo "MacOverview exited before the bounded Broadway smoke completed ($status)" >&2
    exit 1
fi

grep -Fq 'outputs=2 output-panels-created=2 buttons=3 buttons-created=3' \
    "$scratch/app.log" || {
        cat "$scratch/app.log"
        echo "initial two-output Spaces snapshot was not rendered" >&2
        exit 1
    }
grep -Fq 'outputs=2 output-panels-created=0 buttons=3 buttons-created=0 buttons-retained=3' \
    "$scratch/app.log" || {
        cat "$scratch/app.log"
        echo "focus update rebuilt a Spaces group or button" >&2
        exit 1
    }
echo "Broadway Spaces smoke passed: two outputs, three buttons, focus refresh retains widgets."
