#!/bin/bash
# Runs the tests of the module: storage port, Bluetooth port, C interface, loss of power,
# diagnostics, stack use on a Cortex-M33 in QEMU. docs/testing.md describes them.
#
#   scripts/test-module.sh [test...]          default: all, two at a time (JOBS)
#
# Logs: $COURIER_SDK_BUILD/<test>.log. Exit code 0 if every test passed.
set -u
. "$(dirname "$0")/env.sh"
T=$SDK_DIR/tests
OUT=$COURIER_SDK_BUILD

build() { # name board source [cmake args]
    local name=$1 board=$2 source=$3
    shift 3
    [ -f "$OUT/t_$name/build.ninja" ] ||
        cmake -GNinja -B "$OUT/t_$name" -S "$source" -DBOARD="$board" "$@" || return 1
    ninja -C "$OUT/t_$name"
}
native() { # name source-directory [cmake args]
    local name=$1 dir=$2
    shift 2
    build "$name" $SIM_BOARD "$T/$dir" "$@" && timeout 600 "$OUT/t_$name/zephyr/zephyr.exe" $FLASH
}
storage() { native storage storage; }
storage_nor() { native storage_nor storage -DEXTRA_CONF_FILE=nor.conf -DDTC_OVERLAY_FILE=nor.overlay; }
storage_settings() {
    native storage_settings storage -DEXTRA_CONF_FILE=settings.conf \
        -DEXTRA_DTC_OVERLAY_FILE=settings.overlay
}
# Courier and the settings subsystem on one partition: the build must refuse it.
storage_shared() {
    rm -rf "$OUT/t_storage_shared"
    ! build storage_shared $SIM_BOARD "$T/storage" -DEXTRA_CONF_FILE=settings.conf \
        >"$OUT/storage_shared.build.log" 2>&1 &&
        grep "use the same partition" "$OUT/storage_shared.build.log"
}
ble_port() { FLASH="" native ble_port ble_port; }
interface() { native interface interface; }
client() { native client client; }
power_cut() {
    build power_cut $SIM_BOARD "$T/power_cut" &&
        timeout 900 python3 "$T/power_cut/run.py" "$OUT/t_power_cut/zephyr/zephyr.exe"
}
diagnostics() { native diagnostics diagnostics; }
diagnostics_reset() {
    build diagnostics_reset $SIM_BOARD "$T/diagnostics_reset" &&
        timeout 900 python3 "$T/diagnostics_reset/run.py" \
            "$OUT/t_diagnostics_reset/zephyr/zephyr.exe"
}
diagnostics_trace() {
    ZEPHYR_TOOLCHAIN_VARIANT=zephyr build diagnostics_trace mps2/an521/cpu0 \
        "$T/diagnostics_trace" &&
        timeout 300 python3 "$T/diagnostics_trace/run.py" \
            "$OUT/t_diagnostics_trace/zephyr/zephyr.elf" \
            "$(sed -n 's/^CMAKE_OBJCOPY:.*=\(.*\)objcopy$/\1/p' \
                "$OUT/t_diagnostics_trace/CMakeCache.txt")"
}
stack() {
    (cd "$COURIER_CORE_DIR" && cargo build --locked -p courier-zephyr --example peer \
        --target-dir "$OUT/host") &&
        ZEPHYR_TOOLCHAIN_VARIANT=zephyr build stack mps2/an521/cpu0 "$T/stack" &&
        timeout 900 python3 "$T/stack/run.py" "$OUT/t_stack/zephyr/zephyr.elf" \
            "$OUT/host/debug/examples/peer"
}
one() {
    if "$1" >"$OUT/$1.log" 2>&1; then
        echo "PASS $1"
    else
        echo "FAIL $1 ($OUT/$1.log)"
        tail -5 "$OUT/$1.log"
        return 1
    fi
}
export ZEPHYR_TOOLCHAIN_VARIANT=host
export FLASH=-flash_in_ram
export T OUT SDK_DIR SIM_BOARD
export -f build native storage storage_nor storage_settings storage_shared ble_port interface \
    client power_cut diagnostics diagnostics_reset diagnostics_trace stack one
list=("$@")
[ $# -gt 0 ] || list=(storage storage_nor storage_settings storage_shared ble_port interface
    client power_cut diagnostics diagnostics_reset diagnostics_trace stack)
printf '%s\n' "${list[@]}" | xargs -P "${JOBS:-2}" -I{} bash -c 'one {}'
