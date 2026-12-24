# Native Deko3D and Drako3D renderers

The native backend submits GPU commands through Deko3D on Switch 1 and its
API-compatible Drako3D implementation on Switch 2. It shares CPU Gather,
resident geometry, texture decoding and the canonical lighting/material GLSL
with the Vulkan backend. The native build links no Vulkan loader or NVK driver.
Some shared CPU packet types retain their existing `Vk` names; the Khronos
headers describing those POD records do not introduce a runtime driver.

Version 2.0 release builds use Deko3D on Switch 1 and Drako3D on Switch 2.
The downloadable Switch 1 NRO is PGO optimized; the source build scripts default
to PGO off unless compatible local profiles are supplied. The legacy Vulkan
backend remains optional. The investigation/comparison options below are for
developers and are disabled in ordinary releases.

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

### Fresh Switch 1 PGO training

Build the current Deko3D renderer with instrumentation, keeping frame diagnostics
off and the ordinary NRO separate:

```sh
HP2_NATIVE_BUILD_DIR=build-nx/native-deko3d-pgo-train \
HP2_SWITCH_PGO_TRAINING_TAG=native-sunfade-20261221 \
HP2_SWITCH_PGO=generate bash tools/nx/build-native-switch1.sh
```

Install that folder's `NFSHP2-Switch.nro` in `sdmc:/switch/NFSHP2-Switch/`.
The homebrew title includes `[PGO training]`. Use full application mode and the
usual PAL 1.00 game data. Race for 10-15 minutes at the normal FPS setting,
including the forest track, opponents/cops, another track, and RT/LT effects.
Brief menu and loading transitions are useful too. Instrumentation and profile
checkpoints add overhead; do not benchmark this NRO against the normal build.

Profiles are saved at startup, every 20 seconds, on loss of focus, and on clean
exit under `sdmc:/switch/NFSHP2-Switch/Saves/pgo/`. A training tag adds its own
subdirectory; the current collection above uses `pgo/native-sunfade-20261221/`
inside Saves, preserving earlier profiles. Before copying them, press HOME,
return to the game, and then exit normally. `pgo.saved` records the most recently
completed `.stream`, renderer and compiler, even with diagnostics disabled.
`pgo.error` records a failed checkpoint if the directory is writable. Completed
`.stream` files are published by rename; ignore unfinished `.tmp` files.

Copy the training folder into the ignored local `pgo/native/` directory, keeping
older Vulkan streams separate. Select only the highest checkpoint per launch;
checkpoints within one launch contain overlapping cumulative counts. Use the
same renderer source and compiler for the optimized build. A new profile-use
directory starts without any old profiles:

```sh
mkdir -p build-nx/native-deko3d-pgo-fresh
(cd build-nx/native-deko3d-pgo-fresh && \
  aarch64-none-elf-gcov-tool merge-stream /path/to/latest-native-session.stream)
HP2_NATIVE_BUILD_DIR=build-nx/native-deko3d-pgo-fresh \
HP2_SWITCH_PGO=use bash tools/nx/build-native-switch1.sh
```

Repeat the merge for other launches' latest streams before configuring. The
optimized NRO has no training counters or frame diagnostics. Regular builds
still default to PGO off. See [the PGO notes](SWITCH.md#switch-lto-and-pgo-experiment)
for the existing hybrid PGO/LTO policy.

If the trainer hits a native GPU failure, a Switch 1 validation variant can use
the externally installed `libdeko3dd` without frame diagnostics:

```sh
cmake -S . -B build-nx/native-deko3d-pgo-train -DHP2_NATIVE_GPU_VALIDATION=ON
cmake --build build-nx/native-deko3d-pgo-train -j6
```

Its title includes `[GPU check]`. Deko3D API validation and its success-coded
GPU warning messages are written to `NFSHP2_native_error.txt` beside the NRO.
This captures page-fault, method-error and timeout details which release Deko3D
does not report. Validation is off by default for normal builds. The report
also records live GPU allocation ranges, tiled-image aliases, their resource roles and
the most recently freed ranges, once per run. This can distinguish an out-of-range
shader/buffer read from a reference to released memory without per-frame logging.
After an error,
copy this file along with the crash dump before starting another long training
session; a generic queue-acquisition abort only identifies a prior GPU failure.
The build script explicitly defaults GPU validation and the omitted-sun-shadow
comparison to OFF, even when reusing a previously diagnostic CMake directory.

Frame-table metadata is loaded as integer words; actual float payloads retain
their original bit patterns. Shading, material, instance and glyph lookups check
their storage-buffer extents before indirect reads. Valid records preserve the
existing lighting calculations and layout. The validation trainer also rejects
invalid CPU record offsets, material headers and glyph indices before upload,
writing `CPU frame-table validation` into the error file. A stable console run
and visual checks are still needed to validate a fault-repair candidate.

The Switch 1 crash-investigation candidate uses `HP2_DEKO3D_FRAME_TEXTURE=ON`:
the same frame table is viewed as `RGBA32_Uint` buffer-texture data, with exact
uint loads in the vertex shader and bit reinterpretation for fragment floats.
Lighting, reflections, instancing, glyphs and palette calculations remain on
the GPU with their existing equations. Vertex texture binding 0 and fragment
binding 3 are reserved for this table; ordinary fragment textures retain 0..2.
The descriptor is updated only after retiring the previous frame and the image
and descriptor caches are invalidated before drawing. This tests an alternative
to the Maxwell storage-buffer read path; it is not a confirmed crash fix.
Switch 2 and Vulkan retain their storage-buffer implementation. Setting the
option OFF restores the original Switch 1 path for comparison.

The GPU validation variant also brackets draws and image copies with serialized
GPU timestamp checkpoints. On a queue fault it dumps the last reported markers
and nearby draw state (target, effect, geometry ranges, table offsets and image
addresses). Records stay in RAM until an error. The barriers deliberately slow
this investigation build: use it only to reproduce a crash, and discard its PGO
training streams. Production builds contain no checkpoint allocation or barriers.
Diagnostic command lists are submitted and fenced every 64 markers to keep the
extra Full barriers from filling a single GPFIFO kickoff. The error report takes
one snapshot of the marker timestamps and includes submitted/completed prefixes;
a submission refusal can leave previously submitted GPU commands still running.
Both normal and validation builds check the queue again after a fence wait:
the driver can release semaphore waiters as part of handling a queue failure.
The first native-error line in each run includes the compile date/time and GPU
validation flag, so appended reports can be distinguished from older test runs.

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
list. Warm CPU Gather overlaps the preceding GPU submission; texture retirement,
replacement, command-buffer reuse and mapped GPU writes still retire its fence.
Frame-local immutable lighting and single-strip index lookups avoid repeated
preparation across passes. Compatible packets separated only by other cameras
can merge after stable per-target grouping. Adjacent opaque scenery draws using
the same exact geometry and state use hardware instancing, with independent
matrix, projected Q, clip mapping and shading records for every instance.

Ordinary frames render directly into the acquired swapchain image in one queue
submission, omitting the final fullscreen color copy. Display-history effects
retain the offscreen path; transitioning from direct rendering first preserves
the last image. The RT/LT scene-only snapshot stays separate from HUD history.

Uploads use CPU-cached memory; sorted dirty ranges merge across gaps of at most
4 KiB and are explicitly flushed before submission. Sparse resident updates no
longer flush one span covering distant untouched slots. GPU readbacks and
descriptors remain uncached. Auxiliary
history uses image rotation for targets fully replaced by a render, and aliases
unchanged color when it will not render. The partially updated environment map
retains untouched regions and takes a separate snapshot when needed by earlier
draws. It updates once per camera capture/logical tick, including presentations
between ticks, and is not re-blended during retained replay. The display's
scene/HUD history remains a separate path.
Depth-readback allocations are reused only after their fence completes.
The sun-shadow feather expands along the normals already returned by its hull
terrain samples, preserving its ground clearance on slopes and banked roads.
Normal smoothing follows the hull's existing weights. There are no additional
terrain queries, and the contact shadow, opacity, texture and XY footprint are
unchanged by that geometry adjustment. It did not resolve the reported outlines.
The sun-pass-only comparison subsequently removed the outlines, identifying the
car sun-shadow pass as their source.

Switch 1 now interpolates black vertex colours with the PAL gradient's centre
and inner-edge opacity levels, fading to exactly zero at the expanded outer
edge. The sun-shadow draw uses the existing untextured shader, standard source
alpha blending and no depth writes. This replaces gradient-texture sampling for
this pass while retaining its hull, feather width, sun-intensity/LOD opacity and
terrain projection. Zero-opacity sun shadows are skipped. Contact shadows,
Switch 2, Vulkan and the stable buffer-texture frame-data path are unchanged.
The alpha-boundary and geometry tests pass. The user confirmed that this
Switch 1 change removed the outlines; fresh native PGO training now includes it.
To identify the source of a persistent outline, the optional comparison flag
`HP2_NATIVE_OMIT_SUN_SHADOW=ON` skips only `renderCarSunShadow`; the road/contact
shadow and other ground effects remain enabled. Its NRO is named
`NFSHP2-Switch-Shadow-Test.nro` (or the Switch 2 equivalent), with `[no sun shadow]`
in the application title. The flag defaults OFF and does not enable frame logs,
PGO, GPU checkpoints, or shader changes. An outline disappearing in this build
identifies the omitted pass; it does not by itself identify its rendering defect.
Image replacement keeps the old image and its descriptor slot alive through
the current frame's completion fence. Resized upload/uniform buffers are also
retained and any outstanding CPU writes are published before submission. Waiting
for the preceding frame alone does not protect references in commands already
recorded for the current frame. Completed frames reclaim these retired resources;
normal builds add no per-draw waits or diagnostic checkpoints.

The reduced scene profile (all Switch 1 modes and Switch 2 120 FPS/Uncapped)
selects billboard-capable scenery LODs using 0.75x projected pixels outside the
existing protected near range. It uses only existing authored meshes, falls
back to the original selection when no suitable coarse mesh exists, and does
not change scenery admission, vehicle visibility, collisions or draw distance.
Billboard-capable scenery includes camera-facing vegetation but is not a
verified tree-only asset classification. Full Switch 2 quality is unchanged.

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

The native backends omit the additional destination-alpha specular pass for
material `Road` (`0x001c3745`). Hardware comparison confirmed that omitting
this pass removes the bright rectangular patches at puddles. Tunnel road
materials, including `RD_SHLDRDRK_TUNNEL2` and `W_ROADTUNNELB`, share this material
and receive the same omission. Authored base/mask draws, ordinary scene lighting,
vehicle highlights and environment reflections remain enabled. This deliberately
removes the problematic road highlight instead of claiming to correct its
underlying alpha equation. The old texture-specific puddle comparison option
has been removed; both native release builds always apply this policy.
