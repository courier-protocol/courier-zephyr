#!/bin/sh
# Builds the Courier device stack as a static library for one Rust target.
#
# CMakeLists.txt calls this script. It also runs alone, for a check without Zephyr:
#   scripts/build-rust-lib.sh <courier repository> <rust-target> <target-dir> [features]
#
# The build runs in the workspace of the courier repository. Cargo therefore applies the profile
# entries of the root Cargo.toml: lakers-shared is built without overflow checks, as
# ARCHITECTURE.md of that repository, Section 4.2, defect 7 requires.
#
# Environment for a cross build (cc-rs and bindgen conventions, <T> = target with '_'):
#   CC_<T>, AR_<T>, CFLAGS_<T>, BINDGEN_EXTRA_CLANG_ARGS_<T>
# Other variables:
#   COURIER_RUST_OPT   opt-level of the release profile: 3 (default), s or z
set -eu
ROOT=${1:?path to the courier repository}
TARGET=${2:?rust target}
OUT=${3:?target directory}
FEATURES=${4:-}
OPT=${COURIER_RUST_OPT:-3}
case "$OPT" in
    s | z) OPT="\"$OPT\"" ;;
esac
cd "$ROOT"
# panic = "abort": a panic calls the handler of the crate, which resets the device. No unwinding
# tables and no dependency on an unwinder.
exec cargo rustc --locked -p courier-zephyr --lib --crate-type staticlib --release \
    --target "$TARGET" --target-dir "$OUT" \
    --features "panic-handler $FEATURES" \
    --config 'profile.release.panic="abort"' \
    --config "profile.release.opt-level=$OPT" \
    --config 'profile.release.codegen-units=1' \
    --config 'profile.release.debug=1'
