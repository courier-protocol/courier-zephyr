#!/bin/bash
# Runs the tests with a testcase.yaml on native_sim, and builds every sample for native_sim and
# for the nRF54L15 DK, with Twister of Zephyr.
#
#   scripts/test-twister.sh [arguments of twister]
#
# Results: $COURIER_BUILD/twister.
set -eu
. "$(dirname "$0")/env.sh"
unset ZEPHYR_TOOLCHAIN_VARIANT
exec python3 "$ZEPHYR_BASE/scripts/twister" -T "$LIB_DIR/samples" -T "$LIB_DIR/tests" \
    -p "$SIM_BOARD" -p nrf54l15dk/nrf54l15/cpuapp --inline-logs --clobber-output \
    -j "${JOBS:-2}" --outdir "$COURIER_BUILD/twister" "$@"
