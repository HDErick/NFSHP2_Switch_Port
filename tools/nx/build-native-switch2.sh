#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/../.."
export DEVKITPRO=${DEVKITPRO:-/opt/devkitpro}
export PATH="$DEVKITPRO/devkitA64/bin:$DEVKITPRO/tools/bin:/usr/bin:$PATH"
: "${HP2_DRAKO3D_INCLUDE:?Set the external Drako3D include directory}"
: "${HP2_DRAKO3D_LIBRARY:?Set the external libdrako3d.a path}"
: "${HP2_UAM2RT_SDK:?Set the external uam2rt SDK prefix}"
build_dir=${HP2_NATIVE_BUILD_DIR:-build-nx/native-drako3d}
args=()
if [[ -n "${HP2_ICON_PYTHON:-}" ]]; then
    args+=("-DHP2_ICON_PYTHON=$HP2_ICON_PYTHON" "-DHP2_NATIVE_PYTHON=$HP2_ICON_PYTHON")
fi
cmake -S . -B "$build_dir" -G "Unix Makefiles" \
    -DCMAKE_TOOLCHAIN_FILE="$DEVKITPRO/libounce/cmake/Switch2.cmake" \
    -DCMAKE_BUILD_TYPE=Release -DHP2_SWITCH_RENDERER=native -DHP2_ENABLE_VULKAN=OFF \
    -DHP2_SWITCH_LTO=ON -DHP2_SWITCH_PGO=off -DHP2_SWITCH_DIAGNOSTICS="${HP2_SWITCH_DIAGNOSTICS:-OFF}" \
    -DHP2_DRAKO3D_INCLUDE="$HP2_DRAKO3D_INCLUDE" -DHP2_DRAKO3D_LIBRARY="$HP2_DRAKO3D_LIBRARY" \
    -DHP2_UAM2RT_SDK="$HP2_UAM2RT_SDK" "${args[@]}"
cmake --build "$build_dir" -j "${JOBS:-6}"
