#!/bin/bash
# Builds every sample for the nRF54L15 DK. Prints the sizes of the linker.
#
#   scripts/build-boards.sh
set -u
. "$(dirname "$0")/env.sh"
OUT=$COURIER_BUILD
failed=0
for s in hello telemetry command; do
    name=$s-nrf54l15
    log=$OUT/$name.build.log
    rm -rf "${OUT:?}/$name"
    if BUILD=$OUT/$name "$LIB_DIR/scripts/build-sample.sh" "$s" nrf54l15 >"$log" 2>&1; then
        echo "PASS $name"
        awk '$1 == "FLASH:" { f = $2 }
            $1 == "RAM:" { printf "  flash %6d bytes, RAM %6d bytes\n", f, $2 }' "$log"
    else
        echo "FAIL $name ($log)"
        failed=1
    fi
done
exit $failed
