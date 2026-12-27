#!/bin/bash
# Builds a sample for native_sim and the programs of the courier repository that the simulation
# uses: courier-setup, courier-server, courier-gateway.
#
#   scripts/build-demo.sh <sample>
#
# Logs: $COURIER_BUILD/*.build.log
set -eu
. "$(dirname "$0")/env.sh"
HOST=$COURIER_BUILD/host
step() { # name command...
    local log=$COURIER_BUILD/$1.build.log
    shift
    "$@" >"$log" 2>&1 || {
        tail -30 "$log" >&2
        echo "FAIL build ($log)" >&2
        exit 1
    }
}
cd "$COURIER_CORE_DIR"
# The image of Zephyr sets this variable to the 32-bit libraries. The programs are 64-bit ones.
unset PKG_CONFIG_PATH
step host cargo build --locked -p courier-demo --target-dir "$HOST"
step "$1" "$LIB_DIR/scripts/build-sample.sh" "$1" native_sim
