#!/usr/bin/env bash
# Opt-in portal integration tests. Runs the test binary under a private session bus;
# the test starts tools/mock-portal.py per scenario. No real portal, no prompt.
set -euo pipefail

root=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
build_dir=${BUILD_DIR:-"$root/build"}
test_bin="$build_dir/tests/test_portal"

if [ ! -x "$test_bin" ]; then
    echo "portal-check: $test_bin not found; build first" >&2
    exit 1
fi

for tool in dbus-run-session python3; do
    if ! command -v "$tool" >/dev/null 2>&1; then
        echo "portal-check: missing '$tool'" >&2
        exit 1
    fi
done

exec dbus-run-session -- "$test_bin" "$@"
