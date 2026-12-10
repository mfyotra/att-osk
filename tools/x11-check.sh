#!/usr/bin/env bash
# Opt-in X11 integration checks. Starts a private, authenticated Xvfb display, then runs
# tests/test_x11 against the real X11/XTEST backend.
#
# Safety:
#   - never touches the caller's DISPLAY (:0/:1) or Xauthority
#   - TCP is disabled and access requires a per-run cookie
#   - the server and temporary files are removed on exit
set -euo pipefail

root=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
build_dir=${BUILD_DIR:-"$root/build"}
test_bin="$build_dir/tests/test_x11"

if [ ! -x "$test_bin" ]; then
    echo "x11-check: $test_bin not found; build first (cmake -S . -B build && cmake --build build)" >&2
    exit 1
fi

for tool in Xvfb xauth mcookie xdpyinfo; do
    if ! command -v "$tool" >/dev/null 2>&1; then
        echo "x11-check: missing '$tool' (install xorg-server-xvfb and xorg-xauth)" >&2
        exit 1
    fi
done

tmp_base=${TMPDIR:-/tmp/opencode}
[ -d "$tmp_base" ] || tmp_base=/tmp
umask 0077
work=$(mktemp -d "$tmp_base/att-osk-x11.XXXXXX")
work=$(cd "$work" && pwd -P)

display=
for n in $(seq 90 110); do
    if [ ! -e "/tmp/.X11-unix/X$n" ] && [ ! -e "/tmp/.X$n-lock" ]; then
        display=$n
        break
    fi
done
if [ -z "$display" ]; then
    echo "x11-check: no free display number in 90..110" >&2
    exit 1
fi

auth="$work/Xauthority"
touch "$auth"
chmod 600 "$auth"
xauth -f "$auth" add ":$display" . "$(mcookie)"

Xvfb ":$display" -auth "$auth" -nolisten tcp -screen 0 1280x1024x24 >"$work/xvfb.log" 2>&1 &
xvfb_pid=$!

cleanup() {
    kill "$xvfb_pid" 2>/dev/null || true
    wait "$xvfb_pid" 2>/dev/null || true
    rm -rf "$work"
}
trap cleanup EXIT INT TERM

for _ in $(seq 1 100); do
    [ -S "/tmp/.X11-unix/X$display" ] && break
    sleep 0.05
done
if [ ! -S "/tmp/.X11-unix/X$display" ]; then
    echo "x11-check: Xvfb failed to start" >&2
    cat "$work/xvfb.log" >&2
    exit 1
fi

# The server must not accept an unauthenticated local client.
if DISPLAY=":$display" XAUTHORITY=/dev/null xdpyinfo >/dev/null 2>&1; then
    echo "x11-check: Xvfb accepted a client without the run cookie" >&2
    exit 1
fi

# No TCP listener for this display (6000 + display number).
if command -v ss >/dev/null 2>&1 && ss -lnt 2>/dev/null | grep -q ":$((6000 + display)) "; then
    echo "x11-check: Xvfb opened a TCP listener" >&2
    exit 1
fi

export DISPLAY=":$display"
export XAUTHORITY="$auth"
export QT_QPA_PLATFORM=xcb
unset WAYLAND_DISPLAY XDG_SESSION_TYPE
unset XDG_CONFIG_HOME

echo "x11-check: display=:$display auth=$auth"
"$test_bin" "$@"
