#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/../.."
compiler=${CXX:-g++}
output=${HP2_TEST_OUTPUT:-build-nx/host-tests}
mkdir -p "$output"
common=(-std=c++17 -O2 -ffp-contract=off -pthread -I.)
"$compiler" "${common[@]}" tools/tests/native_dk_policy.cpp -o "$output/native-dk-policy.exe"
"$output/native-dk-policy.exe"
"$compiler" "${common[@]}" tools/tests/car_shadow_math.cpp -o "$output/car-shadow-math.exe"
"$output/car-shadow-math.exe"
"$compiler" "${common[@]}" tools/tests/native_diagnostics.cpp -o "$output/native-diagnostics.exe"
"$output/native-diagnostics.exe"
"$compiler" "${common[@]}" tools/tests/async_worker.cpp -o "$output/async-worker.exe"
"$output/async-worker.exe"
"$compiler" "${common[@]}" -D__SWITCH__ tools/tests/async_worker.cpp -o "$output/async-worker-pthread.exe"
"$output/async-worker-pthread.exe"
"$compiler" "${common[@]}" tools/tests/scenery_runs.cpp -o "$output/scenery-runs.exe"
"$output/scenery-runs.exe"
# LTO also makes the focused harness independent of unused game owners on PE.
"$compiler" "${common[@]}" -flto=4 -ffunction-sections -fdata-sections \
    tools/tests/collision_helpers.cpp indep/src/voronoiclip.cpp \
    indep/src/polyhedra.cpp indep/src/contact.cpp bware/src/bMath.cpp \
    bware/src/bMatrix.cpp bware/src/bVector.cpp -Wl,--gc-sections \
    -o "$output/collision-helpers.exe"
"$output/collision-helpers.exe"
for platform in switch switch2; do
    for renderer in vulkan native; do
        definitions=(-D__SWITCH__)
        if [[ "$platform" == switch2 ]]; then definitions+=(-D__SWITCH2__); fi
        if [[ "$renderer" == native ]]; then definitions+=(-DHP2_ENABLE_DEKO3D); fi
        "$compiler" "${common[@]}" "${definitions[@]}" tools/tests/native_quality.cpp -o "$output/quality-$platform-$renderer.exe"
        "$output/quality-$platform-$renderer.exe"
    done
done
