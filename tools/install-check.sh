#!/usr/bin/env bash
# Opt-in install-path check: configure with a temporary prefix, install, then run the
# installed binary from an unrelated working directory. Proves the baked-in data path,
# not the build-tree fallback, is used.
set -euo pipefail

root=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
tmp_base=${TMPDIR:-/tmp/opencode}
[ -d "$tmp_base" ] || tmp_base=/tmp
work=$(mktemp -d "$tmp_base/att-osk-install.XXXXXX")
trap 'rm -rf "$work"' EXIT INT TERM

prefix="$work/prefix"
build="$work/build"
rundir="$work/rundir"
mkdir -p "$rundir" "$work/config"

cmake -S "$root" -B "$build" -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_INSTALL_PREFIX="$prefix" >/dev/null
cmake --build "$build" --target att-osk -j4 >/dev/null
cmake --install "$build" >/dev/null

expected="$prefix/share/att-osk/layouts/classic-tkl.json"
if [ ! -f "$expected" ]; then
    echo "install-check: layout not installed at $expected" >&2
    exit 1
fi

output=$(cd "$rundir" && \
    XDG_CONFIG_HOME="$work/config" QT_QPA_PLATFORM=offscreen \
    "$prefix/bin/att-osk" --check-layout)

echo "$output"
case "$output" in
    *"layout=$expected"*) ;;
    *)
        echo "install-check: installed binary did not use the installed layout" >&2
        exit 1
        ;;
esac
case "$output" in
    *"keys=87"*) ;;
    *)
        echo "install-check: unexpected key count" >&2
        exit 1
        ;;
esac

echo "install-check: ok"
