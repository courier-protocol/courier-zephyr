#!/bin/sh
# All checks of this repository. The workflow ci.yml calls the same script, one step per job.
# Needs Docker.
#
#   scripts/ci.sh [--steps "step..."] [west workspace]
#
#   refs      the references to other repositories: released versions, on main also commits of main.
#             Also the test of provision.py, which needs no container
#   twister   tests with a testcase.yaml, and builds of the samples for native_sim and nRF54L15
#   module    the tests that Twister does not contain
#   samples   the samples against the gateway and the server
#   boards    nRF54L15 images with their sizes. Not in the default, Twister builds the same images
#
# It uses a container of its own (courier-zephyr-ci) and removes it at the end. The cache volume
# stays. container.sh describes the workspace and the environment.
set -u
D=$(cd "$(dirname "$0")" && pwd)
steps="refs twister module samples"
if [ "${1:-}" = --steps ]; then
    steps=$2
    shift 2
fi
export COURIER_CONTAINER=${COURIER_CONTAINER:-courier-zephyr-ci}
S=/courier-ws/courier-zephyr/scripts
trap '"$D/container.sh" --remove' EXIT
run() { docker exec -e JOBS="${JOBS:-2}" "$COURIER_CONTAINER" "$S/$1" ${2:-}; }
failed=0
for step in $steps; do
    echo "--- $step"
    if [ "$step" != refs ]; then "$D/container.sh" "$@" || exit 1; fi
    case $step in
    refs) "$D/test-refs.sh" && python3 "$D/test-provision.py" && "$D/check-refs.sh" --auto ;;
    twister) run test-twister.sh ;;
    module) run test-module.sh "storage_shared extension power_cut stack" ;;
    samples) run test-samples.sh ;;
    boards) run build-boards.sh ;;
    *) echo "unknown step $step" >&2; false ;;
    esac || failed=1
done
[ $failed = 0 ] && echo "PASS $steps" || echo "FAIL"
exit $failed
