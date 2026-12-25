# shellcheck shell=bash disable=SC2034
# Common settings of the scripts in this directory. Source it. It works in the container of
# container.sh and on a Linux computer with the same tools.
LIB_DIR=$(cd "$(dirname "$0")/.." && pwd)
export COURIER_CORE_DIR=${COURIER_CORE_DIR:-$(cd "$LIB_DIR/../courier" && pwd)}
export ZEPHYR_BASE=${ZEPHYR_BASE:?path to zephyr/}
export PATH=${CARGO_HOME:-$HOME/.cargo}/bin:$PATH
# Builds and logs. In the container: in the cache volume.
if [ -z "${COURIER_BUILD:-}" ]; then
    if [ -d /cache ]; then COURIER_BUILD=/cache/build; else COURIER_BUILD=$LIB_DIR/build; fi
fi
export COURIER_BUILD
PYTHON=${COURIER_PYTHON:-$([ -x /cache/venv/bin/python ] && echo /cache/venv/bin/python || echo python3)}
SIM_BOARD=native_sim/native/64
mkdir -p "$COURIER_BUILD"
