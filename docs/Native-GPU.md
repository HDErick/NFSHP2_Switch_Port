# Native Deko3D and Drako3D test builds

The native backend submits GPU commands through Deko3D on Switch 1 and its
API-compatible Drako3D implementation on Switch 2. It shares CPU Gather,
resident geometry, texture decoding and the canonical lighting/material GLSL
with the Vulkan backend. The native build links no Vulkan loader or NVK driver.
Some shared CPU packet types retain their existing `Vk` names; the Khronos
headers describing those POD records do not introduce a runtime driver.

The existing Vulkan builds remain available. These native builds need console
validation before becoming the default. Compilation and static verification
cannot establish visual parity or a performance gain on the actual GPUs.

## Build

Use the same devkitPro dependencies, Python/Pillow, icon and PAL 1.00 game data
as the regular Switch builds.

Switch 1 additionally requires devkitPro's Deko3D library and `uam` tool:

```sh
bash tools/nx/build-native-switch1.sh
```

Output: `build-nx/native-deko3d/NFSHP2-Switch.nro`.

Switch 2 requires ounce-devkit/libounce and external Drako3D and uam2rt SDKs.
Use matching headers and libraries, including the fixes used by the BO2 port:

```sh
export HP2_DRAKO3D_INCLUDE=/path/to/drako3d/include
export HP2_DRAKO3D_LIBRARY=/path/to/lib/libdrako3d.a
export HP2_UAM2RT_SDK=/path/to/sdk/opt/devkitpro/portlibs/switch2
bash tools/nx/build-native-switch2.sh
```

Output: `build-nx/native-drako3d/NFSHP2-Switch2.nro`.

On Windows, `HP2_ICON_PYTHON` can select a host Python with Pillow; the scripts
also use it for native shader generation. `JOBS` selects build parallelism.
SDK headers, compiler libraries and drivers stay outside this repository.

## Run

Put the native NRO beside the existing PAL `ZDIR.BIN` and `ZZDATA.BIN`:

- Switch 1: `sdmc:/switch/NFSHP2-Switch/`
- Switch 2: `sdmc:/switch/NFSHP2-Switch2/`

Native builds now use the default NRO filenames; replace the existing NRO in
its game folder. Homebrew-menu titles still identify each test backend.
They use the same configuration, saves, controller glyphs and frame rate/quality
policies. Switch 1 remains 720p with fixed 0.3x scenery; Switch 2 remains 1080p
with the existing full/high-FPS quality choices. Gameplay caps are enforced
by the existing software limiter, including 60 FPS and Uncapped (no software
cap). Switch 1 uses swap interval 0 in gameplay; Switch 2 keeps VI2's highest
available refresh/VRR request and never sets a legacy swap interval. VI2 can
still limit visible presentation to the display's refresh rate.

The native vertex shader converts Vulkan's clip-space Y direction before
rasterization on both consoles. Render-target textures and readbacks retain
their top-to-bottom layout.

Vehicle visibility keeps the
corrected normal range, and scenery GPU clipping remains at 512 strips.

Switch 1 embeds offline-compiled DKSH vertex/fragment programs. Switch 2 embeds
their GLSL and compiles the fixed set with uam2rt during device startup,
using the libounce thread-pointer adaptation from BO2. There are eleven programs:
one vertex shader, nine common fragment variants, and a generic fragment fallback
for other materials and effects. There is no per-draw
pipeline compilation and no Vulkan pipeline-cache dependency.

The [native optimization audit](Native-GPU-Optimization-Audit.md) records the
four reference ports, the applied changes, and remaining experiments.
The [Switch 2 diagnostic guide](Switch2-Performance-Diagnostics.md) documents
the temporary CPU/GPU logging build and how to collect comparable race runs.

## Implementation and validation

The native implementation owns mapped GPU buffers, persistent geometry/index
uploads, cached image/sampler descriptors, pooled texture upload pages,
swapchain images, GPU fences and readbacks. It preserves source blend equations,
Z tests, mirrors, environment-map targets/history, fog depth sampling,
depth-of-field taps and scene-only RT/LT history boundaries. CPU frame reuse
submits fresh GPU work from owned preparation. Sun depth samples publish after
the GPU fence, without keeping borrowed gameplay objects alive.

Draw state and identical consecutive constants are cached within each command
list. Uploads use CPU-cached memory; every written range is explicitly flushed
before submission. GPU readbacks and descriptors remain uncached. Auxiliary
history uses image rotation for targets fully replaced by a render, and aliases
unchanged color when it will not render. The partially updated environment map
retains untouched regions and takes a separate snapshot when needed by earlier
draws. It updates once per camera capture/logical tick, including presentations
between ticks, and is not re-blended during retained replay. The display's
scene/HUD history remains a separate path.
Depth-readback allocations are reused only after their fence completes.

Startup/shader failures use the existing error reporting. Native driver errors
also append `NFSHP2_native_error.txt` beside the NRO; this is an error-only file,
not per-frame logging. Initial hardware checks should cover startup/language
selection, showroom, a race with opponents/cops, mirrors/reflections, RT/LT,
split screen, suspend/resume, and the supported frame-rate modes.

Reference: the native backends in
[Wiiucoop/bo2-switch-port, NX branch](https://github.com/Wiiucoop/bo2-switch-port/tree/NX),
especially `nx/host/dk`, its Drako3D header adapter and uam2rt thread-pointer
handling. The game-specific native submission code here is independent of
BO2's D3D11/guest transport.
