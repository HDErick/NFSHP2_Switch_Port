#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/../.."
export DEVKITPRO=${DEVKITPRO:-/opt/devkitpro}
export PATH="$DEVKITPRO/devkitA64/bin:$DEVKITPRO/tools/bin:/usr/bin:$PATH"
build_dir=${HP2_NATIVE_BUILD_DIR:-build-nx/native-deko3d}
args=()
if [[ -n "${HP2_ICON_PYTHON:-}" ]]; then
    args+=("-DHP2_ICON_PYTHON=$HP2_ICON_PYTHON" "-DHP2_NATIVE_PYTHON=$HP2_ICON_PYTHON")
fi
cmake -S . -B "$build_dir" -G "Unix Makefiles" \
    -DCMAKE_TOOLCHAIN_FILE="$DEVKITPRO/cmake/Switch.cmake" \
    -DCMAKE_BUILD_TYPE=Release -DHP2_SWITCH_RENDERER=native -DHP2_ENABLE_VULKAN=OFF \
    -DHP2_SWITCH_LTO=ON -DHP2_SWITCH_PGO="${HP2_SWITCH_PGO:-off}" -DHP2_SWITCH_DIAGNOSTICS=OFF \
    -DHP2_NATIVE_GPU_VALIDATION="${HP2_NATIVE_GPU_VALIDATION:-OFF}" \
    -DHP2_NATIVE_OMIT_SUN_SHADOW="${HP2_NATIVE_OMIT_SUN_SHADOW:-OFF}" \
    -DHP2_DEKO3D_FRAME_TEXTURE="${HP2_DEKO3D_FRAME_TEXTURE:-ON}" \
    -DHP2_SWITCH_PGO_TRAINING_TAG="${HP2_SWITCH_PGO_TRAINING_TAG:-}" "${args[@]}"
cmake --build "$build_dir" -j "${JOBS:-6}"
