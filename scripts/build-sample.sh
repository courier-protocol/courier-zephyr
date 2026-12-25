#!/bin/bash
# Builds one sample in a build directory of its own.
#
#   scripts/build-sample.sh <sample> native_sim|nrf54l15 [cmake arguments]
#
# Output: $COURIER_BUILD/<sample>-<board>.
set -eu
. "$(dirname "$0")/env.sh"
sample=${1:?sample}
board=${2:?native_sim or nrf54l15}
shift 2
dir=${BUILD:-$COURIER_BUILD/$sample-$board}
case $board in
native_sim)
    export ZEPHYR_TOOLCHAIN_VARIANT=host
    target=$SIM_BOARD
    ;;
nrf54l15)
    export ZEPHYR_TOOLCHAIN_VARIANT=zephyr
    target=nrf54l15dk/nrf54l15/cpuapp
    ;;
*)
    echo "unknown board $board" >&2
    exit 2
    ;;
esac
cmake -GNinja -B "$dir" -S "$LIB_DIR/samples/$sample" -DBOARD=$target "$@"
ninja -C "$dir"
