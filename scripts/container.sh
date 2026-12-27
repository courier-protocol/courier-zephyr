#!/bin/sh
# Starts the build container: Linux, Rust toolchain, Zephyr SDK for ARM, virtual Bluetooth
# controllers. native_sim needs Linux, so macOS needs the container for the simulation.
#
#   scripts/container.sh [west workspace]     start, or keep the running one
#   scripts/container.sh --remove             remove the container, the cache stays
#
# The west workspace is the directory that contains zephyr/. Default: the parent directory of
# this repository. The repositories and the workspace are mounted read-only.
#
# Environment:
#   COURIER_CORE_DIR        courier repository, default ../courier
#   COURIER_CONTAINER       name of the container, default courier-zephyr
#   COURIER_MODULES         more repositories for /courier-ws, separated by spaces: a module on
#                           top of this library uses it
#   COURIER_CACHE           volume for toolchains and builds, default courier-cache. An absolute
#                           path uses a directory
#   COURIER_MEMORY          limit for the memory, default 3g
set -eu
LIB_DIR=$(cd "$(dirname "$0")/.." && pwd)
NAME=${COURIER_CONTAINER:-courier-zephyr}
CACHE=${COURIER_CACHE:-courier-cache}
IMAGE=${COURIER_ZEPHYR_IMAGE:-zephyrprojectrtos/ci-base:v0.30.0@sha256:1c72c27fcff9ebe955d72ee3872d196f15cafe19578e90cf3a99672240126334}
RUST=${COURIER_RUST_VERSION:-1.100.1}
ZSDK=${COURIER_ZEPHYR_SDK:-1.0.1}
if [ "${1:-}" = "--remove" ]; then
    docker rm -f "$NAME" >/dev/null 2>&1 || true
    exit 0
fi
WS=$(cd "${1:-$LIB_DIR/..}" && pwd)
CORE=$(cd "${COURIER_CORE_DIR:-$LIB_DIR/../courier}" 2>/dev/null && pwd) || {
    echo "The courier repository is not beside this one. Set COURIER_CORE_DIR." >&2
    exit 2
}
[ -f "$CORE/crates/courier-zephyr/Cargo.toml" ] || {
    echo "$CORE does not contain the Rust core (crates/courier-zephyr)." >&2
    exit 2
}
[ -f "$WS/zephyr/VERSION" ] || {
    echo "$WS is no west workspace: it has no zephyr/. Pass the path as the argument." >&2
    exit 2
}
# The file /ready marks a complete setup.
if docker exec "$NAME" test -f /ready 2>/dev/null; then
    exit 0
fi
docker rm -f "$NAME" >/dev/null 2>&1 || true
case $CACHE in
/*) mkdir -p "$CACHE" ;;
*) docker volume create "$CACHE" >/dev/null ;;
esac
echo "Starting the container $NAME. The first start loads the toolchains and takes some minutes."
set --
for m in ${COURIER_MODULES:-}; do
    m=$(cd "$m" && pwd)
    set -- "$@" -v "$m:/courier-ws/$(basename "$m"):ro"
done
# Git refuses a repository of another user without safe.directory. west then cannot read the
# manifest. On Linux the user in the container is not the owner of the workspace.
# NET_ADMIN: one test takes the network address of the container away for a moment.
docker run -d --init --name "$NAME" --memory "${COURIER_MEMORY:-3g}" --cap-add NET_ADMIN \
    -v "$LIB_DIR":/courier-ws/courier-zephyr:ro -v "$CORE":/courier-ws/courier:ro \
    -v "$WS":/zephyrproject:ro -v "$CACHE":/cache "$@" \
    -e RUSTUP_HOME=/cache/rustup -e CARGO_HOME=/cache/cargo \
    -e ZEPHYR_BASE=/zephyrproject/zephyr \
    -e GIT_CONFIG_COUNT=1 -e GIT_CONFIG_KEY_0=safe.directory -e "GIT_CONFIG_VALUE_0=*" \
    -e ZEPHYR_SDK_INSTALL_DIR=/cache/sdk/zephyr-sdk-"$ZSDK" \
    "$IMAGE" sleep 86400 >/dev/null
docker exec "$NAME" sh -c 'test -f /courier-ws/courier-zephyr/west.yml &&
    test -d /courier-ws/courier/crates && test -f /zephyrproject/zephyr/VERSION' || {
    echo "The container cannot read the directories. Docker shares only some directories with" >&2
    echo "containers, on macOS usually the home directory. Move the workspace there." >&2
    docker rm -f "$NAME" >/dev/null
    exit 1
}
docker exec -e RUST="$RUST" -e ZSDK="$ZSDK" "$NAME" sh -c '
    set -e
    apt-get update -qq
    DEBIAN_FRONTEND=noninteractive apt-get install -y -qq --no-install-recommends \
        curl ca-certificates xz-utils iproute2 qemu-system-arm >/dev/null
    if [ ! -x /cache/cargo/bin/cargo ]; then
        curl -sSf https://sh.rustup.rs | sh -s -- -y --no-modify-path --profile minimal \
            --default-toolchain "$RUST" >/dev/null 2>&1
    fi
    /cache/cargo/bin/rustup -q target add thumbv8m.main-none-eabihf thumbv8m.main-none-eabi \
        2>/dev/null
    [ -x /cache/venv/bin/python ] || python3 -m venv /cache/venv
    /cache/venv/bin/pip -q install -r /courier-ws/courier-zephyr/scripts/sim/requirements.txt
    if [ ! -d /cache/sdk/zephyr-sdk-"$ZSDK"/gnu/arm-zephyr-eabi ]; then
        mkdir -p /cache/sdk && cd /cache/sdk
        A=$(uname -m)
        U=https://github.com/zephyrproject-rtos/sdk-ng/releases/download/v"$ZSDK"
        curl -sSfL "$U/sha256.sum" -o sums
        for F in zephyr-sdk-"$ZSDK"_linux-${A}_minimal.tar.xz \
                 toolchain_gnu_linux-${A}_arm-zephyr-eabi.tar.xz; do
            curl -sSfLO "$U/$F"
            grep " $F\$" sums | sha256sum -c - >/dev/null
        done
        tar xf zephyr-sdk-"$ZSDK"_linux-${A}_minimal.tar.xz
        mkdir -p zephyr-sdk-"$ZSDK"/gnu
        tar xf toolchain_gnu_linux-${A}_arm-zephyr-eabi.tar.xz -C zephyr-sdk-"$ZSDK"/gnu
        rm -f ./*.tar.xz
    fi
    touch /ready'
