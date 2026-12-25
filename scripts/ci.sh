#!/bin/sh
# All checks of this repository: the command for continuous integration. Needs Docker.
#
#   scripts/ci.sh [west workspace]
#
# It uses a container of its own (courier-sdk-ci) and removes it at the end. The cache volume
# stays. container.sh describes the arguments and the environment.
set -u
D=$(cd "$(dirname "$0")" && pwd)
export COURIER_SDK_CONTAINER=${COURIER_SDK_CONTAINER:-courier-sdk-ci}
S=/courier-ws/courier-zephyr-sdk/scripts
trap '"$D/container.sh" --remove' EXIT
"$D/container.sh" "$@" || exit 1
failed=0
for step in test-module.sh test-samples.sh build-boards.sh; do
    echo "--- $step"
    docker exec "$COURIER_SDK_CONTAINER" "$S/$step" || failed=1
done
[ $failed = 0 ] && echo "PASS all" || echo "FAIL"
exit $failed
