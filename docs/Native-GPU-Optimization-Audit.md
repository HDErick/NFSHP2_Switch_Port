# Native renderer optimization audit

Reviewed on 2026-12-03. This records source inspection and local checks, not a
console benchmark. The user confirmed that the preceding native build renders
correctly. The optimization build still needs a comparable race on each console.

## Reference snapshots

Isolated, sparse checkouts are under `build-nx/reference-native/`. SDKs, driver
sources and reference checkouts are excluded from this project's commits.

| Project | Snapshot | Relevant source |
|---|---|---|
| Cemu-nx | `2979481dfd2e1933e453af8a6e8e6f1476538530` | [state cache](https://github.com/NaGaa95/Cemu-nx/blob/2979481dfd2e1933e453af8a6e8e6f1476538530/src/Cafe/HW/Latte/Renderer/Deko3D/DKStateCache.h), [draw preparation](https://github.com/NaGaa95/Cemu-nx/blob/2979481dfd2e1933e453af8a6e8e6f1476538530/src/Cafe/HW/Latte/Renderer/Deko3D/DKRendererDraw.cpp), command manager, stream buffers and resource cache |
| Renut ultimate | `5c8a41305a4adbde2fd84a0dcbcc178952f00871` | [command recording and barriers](https://github.com/ChanseyIsTheBest/renut_nx_ultimate_base/blob/5c8a41305a4adbde2fd84a0dcbcc178952f00871/app/thirdparty/plume/plume_deko3d_commands.cpp), [memory, targets and queue](https://github.com/ChanseyIsTheBest/renut_nx_ultimate_base/blob/5c8a41305a4adbde2fd84a0dcbcc178952f00871/app/thirdparty/plume/plume_deko3d.cpp), shader tools and optimization guide |
| BO2 NX | `14f551b6dea25e91211f813e753556dc40d70233` | [draw state](https://github.com/Wiiucoop/bo2-switch-port/blob/14f551b6dea25e91211f813e753556dc40d70233/nx/host/dk/dk_draw.cpp), memory/resources, shaders, native queue and presentation |
| Most Wanted NX | `900e8bdcb73467922da3cb66593d619640de115b` | [renderer design](https://github.com/StevensND/nfsmw-nx/blob/900e8bdcb73467922da3cb66593d619640de115b/docs/native-renderer.md), [native draw implementation](https://github.com/StevensND/nfsmw-nx/blob/900e8bdcb73467922da3cb66593d619640de115b/app/src/nfsmw_nativo_dibujos.cpp), performance history and upload/texture pools |

Most Wanted's native renderer uses Vulkan. Its CPU-side techniques can apply
here; its Vulkan extensions and pipeline cache do not belong in a Deko3D path.
The changes below are game-specific implementations of the relevant techniques,
not an imported emulator, D3D transport, or replacement GPU driver.

## Applied in this build

| Change | Why it fits this renderer | Correctness boundary |
|---|---|---|
| Cache texture handles, viewport, scissor, depth, blend, blend constant, vertex and index bindings | Previously submitted on every draw, even when identical | Padding-free scalar/array keys; reset every command list; explicit attachment clears invalidate the scissor entry |
| Reuse identical consecutive draw constants | Avoids a mapped write and two uniform bindings when all 128 parameter bytes match | Includes transform, shading index, material, clamp and showcase fields |
| CPU-cached streaming vertices, indices, shading data, constants and texture staging | Removes uncached CPU writes in preparation and draw recording | Coalesced dirty ranges flushed with the public SDK API before GPU submission; previous frame fenced before reuse |
| CPU-cached resident geometry uploads | Faster cold uploads using the existing geometry cache | Only rewritten entries are marked dirty; no changes to source validation or residency ownership |
| Nine specialized fragment variants plus generic fallback | Common textured/untextured draws no longer carry unrelated fog/focus/filter branches; alpha-free variants permit compiler depth optimizations | Same canonical equations; only material constants change; rare modes and showcase blending retain generic behavior |
| Rotate fully replaced auxiliary color/history images | Avoids copying a target that is about to be cleared anyway | Uses actual render-target dependency reachability. Partial environment-map updates retain their existing destination and use a separate snapshot when earlier draws need it |
| Alias unchanged auxiliary history | A read-only previous-frame target can sample its retained color without a copy | Only when that target will not render in this captured frame; retained replay keeps the same history choice |
| Reuse target packet lists during prepared replay | Avoids rebuilding vectors of batch pointers for the same owned preparation | Rebuild after every fresh Gather; clear before repopulating |
| Pool sun/depth-readback buffers | Removes repeated GPU allocation/free from steady-state sun visibility sampling | Reuse only after completion and CPU publication; destination ownership unchanged |
| Narrow descriptor-only invalidations | CPU descriptor changes need cache invalidation, not a fragment-stage stall | Texture/copy dependencies keep their own GPU ordering |
| Remove redundant frame-start full waits | The previous frame has already completed at the CPU fence | Keep a full barrier for new copy-engine uploads; retain image/shader data cache invalidations |
| Graphics-only queue | No native compute work is submitted by this renderer | ZCULL remains enabled; no compute shader path is silently disabled |

The fixed shader set is compiled offline for Switch 1 and at startup for Switch 2.
This adds startup compilation on Switch 2, not race-time shader misses. Switch 1
offline DKSH code sizes are 5376 bytes for the generic fragment shader, 1536-1792
for textured variants and 1024 for untextured variants. These sizes do not prove
an FPS gain; Switch 2 uses a different compiler and GPU.

## Already present

| Technique | Current implementation |
|---|---|
| Geometry deduplication and static uploads | Persistent scenery packets, resident vertex/index caches and immutable source validation |
| GPU transformation and lighting | Vertex shader consumes local geometry, transforms, material tables and lighting/reflection inputs |
| Draw batching | Shared Gather merges compatible native packets; source ordering retained |
| Descriptor/sampler reuse | Image slots recycled after the fence; immutable sampler recipes cached |
| Texture staging pool | Retained upload pages with periodic cold-load peak trimming |
| ZCULL | Public queue defaults already enabled it; graphics-only queue explicitly keeps it enabled |
| GPU-completion-driven ownership | Resources and readbacks retired after a real GPU fence |
| Late image acquisition | Scene commands submitted before acquiring the presentation image |
| Compiler optimization | Release/LTO builds; no fast-math changes to game or shader equations |
| Minimal logging | No frame-by-frame diagnostic disk I/O in the normal build |
| Presentation policies | Switch 1 mailbox gameplay plus software cap; Switch 2 highest available VI2 refresh/VRR, without legacy swap intervals |

## Further experiments and limits

| Candidate | Assessment |
|---|---|
| Lossless color compression | Promising for a measured bandwidth/GPU bottleneck. Requires correctly aligned image allocations and verification of sampling, copy-engine transfers and presentation on both GPUs; not enabled as a blind image flag |
| Depth compression | Needs explicit decompression before fog/sun sampling and readback. Reference ports document depth-related faults and artifacts; not coupled to this patch |
| Tiled cache | Requires flushing at every relevant transfer/readback boundary and measuring the actual workload; frequent history/fog copies can offset the gain |
| Multiple frames in flight | Could overlap Gather with GPU execution. Requires independent mutable uploads, command memory, descriptors, readbacks and retirement per slot; reusing the current shared resources would race |
| CPU-cached command memory | Renut's fast path inspects private command-buffer layout to flush only written spans. Avoid a private SDK/ABI dependency; full-block flushing must first be benchmarked against its cost |
| Push constants via inline commands | Public API available, but adds command words. Cached UBO slices are already in place; compare on console before replacing them |
| Data-only shader cache invalidation | Could avoid dropping the instruction cache each frame, but reference code uses raw/private GPU methods. Public SDK invalidation retained |
| Indirect/multi-draw/instancing | Needs a new transform/material table and compatible ordered groups. Geometry, per-car lighting, alpha/depth state and postprocessing cannot be blindly combined |
| GPU culling/compaction | Current shared scenery clipping already limits work to 512 strips. A new compute path needs its own buffers, synchronization and profiling; it would not remove simulation/scene-capture CPU work |
| Reorder opaque draws | May reduce state changes further. Requires proof that equal-depth overlays, reflections, alpha-tested scenery and feedback boundaries remain equivalent |
| Force early fragment tests | Unsafe for alpha-discard materials because it can write depth for discarded pixels. Specialized shaders allow compiler-controlled early tests without forcing them |
| Packed/half vertex attributes | Could reduce bandwidth, but colors/materials use values outside normalized-byte ranges. Needs a lossless layout or a separately accepted precision change |
| 16-bit indices | Resident vertex addresses exceed 65535; requires rebasing/splitting, not just changing the index type |
| Image suballocation | Useful for texture-loading allocation cost. Requires kind/alignment-aware heaps and fence retirement; current stable surfaces already persist across frames |
| Async shader compilation and saved shader packs | Reference ports need thousands of generated shaders. Ours has eleven fixed programs ready before drawing; introducing misses/skip-draws would add complexity without solving a current race-time compilation cost |
| PGO | Existing support can train the native renderer. Old Vulkan profiles are not evidence for new native submission; collect a new representative profile if CPU time remains dominant |
| Frame generation | Does not increase simulation or native frame rate and adds GPU work; separate product choice, not a CPU optimization |
| Reduce resolution, LOD, effects or reflection cadence | Changes image quality. Existing per-console settings preserved in this build |

## Validation

Both native targets compile with warnings treated as errors. The state/flush/
variant/history host tests exercise repeated and invalidated state, 100000 state
transitions, dirty-range coverage, every selector mode, and rotating/aliasing
history across skipped writes and retained replays. The offline shader variants
compile with uam; shader-equation/ABI checks compare both targets' generated GLSL.
Native binary checks cover metadata, icon/buttons, absence of Vulkan/NVK entry
points and preservation of the Switch 2 refresh request.

Console validation should compare the same race, cars, camera and FPS setting
against the preceding build. Check reflections, RT/LT, fog/sun occlusion, vehicle
shadows, menus and split screen. No FPS percentage is claimed from compilation,
host tests or another game's measurements.

## Vehicle flashing follow-up

A Switch 2 test reported reflection flashes at all FPS settings, with a slower
flash rate at 20 FPS. Inspection found that the native mapped environment target
was cleared per pass, even though its face/back-patch draws are partial updates.
The rotation optimization also assumed every destination could be discarded.
The existing Vulkan renderer retains this target's contents and guards remapping
with `EcstasyAdvanceEnvironmentImages`.

Both native backends now retain the map after initialization, use a separate
previous-image copy when both versions are needed, and use the shared update
policy to avoid re-blending on retained/render-only presentations without a new
camera capture. Other fully replaced auxiliary targets keep rotation. This is a
concrete correctness fix and a plausible cause of the observed flashing; console
confirmation is still needed. Shader variants and cached uploads are retained.
