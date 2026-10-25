#!/bin/sh
# smartLoad - build the plugin and install it into X-Plane 12 (Linux).
#
#   scripts/install_linux.sh "/path/to/X-Plane 12" [--sdk /path/to/SDK]
#
# Builds in plugin/build, runs the unit tests and installs to
# <X-Plane 12>/Resources/plugins/smartLoad. Existing smartLoad.json
# (settings) in the plugin folder is kept.
set -eu

usage() {
    echo "usage: $0 \"/path/to/X-Plane 12\" [--sdk /path/to/SDK]" >&2
    exit 2
}

[ $# -ge 1 ] || usage
XPLANE=$1
shift
SDK_ARG=""
if [ $# -ge 2 ] && [ "$1" = "--sdk" ]; then
    SDK_ARG="-DXPSDK_DIR=$2"
elif [ $# -ne 0 ]; then
    usage
fi

if [ ! -d "$XPLANE/Resources/plugins" ]; then
    echo "error: '$XPLANE' does not look like an X-Plane folder" >&2
    exit 1
fi

ROOT=$(cd "$(dirname "$0")/.." && pwd)
# shellcheck disable=SC2086 # SDK_ARG is empty or one argument
cmake -S "$ROOT/plugin" -B "$ROOT/plugin/build" -DCMAKE_BUILD_TYPE=Release $SDK_ARG
cmake --build "$ROOT/plugin/build"
ctest --test-dir "$ROOT/plugin/build" --output-on-failure
# Unlink first: overwriting the file in place would crash a running
# X-Plane that has it loaded; the new build is used after a restart.
rm -f "$XPLANE/Resources/plugins/smartLoad/lin_x64/smartLoad.xpl"
cmake --install "$ROOT/plugin/build" --prefix "$XPLANE/Resources/plugins"

echo
echo "Installed: $XPLANE/Resources/plugins/smartLoad/lin_x64/smartLoad.xpl"
echo "Log file after start: $XPLANE/Resources/plugins/smartLoad/smartLoad.log"
