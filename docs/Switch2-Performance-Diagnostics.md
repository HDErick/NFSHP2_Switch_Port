# Switch 2 performance diagnostic build

Install `build-nx/NFSHP2-Switch2.nro` into `sdmc:/switch/NFSHP2-Switch2/`.
The diagnostic build has `[diagnostics]` in its homebrew-menu title and retains
version 2.0, HDErick author metadata, the root icon and embedded controller glyphs.
Its log is `sdmc:/switch/NFSHP2-Switch2/Saves/NFSHP2_log.txt`.
The file is replaced at each boot, so copy it before starting another session.

In one session, race for 45-60 seconds at 120 FPS, then change to Uncapped and
race for another 45-60 seconds. Use the same track, cars and camera, including
a busy opponent/cop section. Exit normally so the asynchronous log drains.
Pausing/changing the cap creates a profile boundary in the native summaries.

## High-FPS profile

120 FPS and Uncapped use scenery LOD 1.0, vehicle LOD 1.75, the 35/50 near-detail
ranges, reduced opponent detail and mirror distance 0.5. Main distance stays
1.0 and rendering stays 1920x1080, following the established Switch 2 policy.
The diagnostic change also fixes a missed reflection reduction: high-FPS mode
now uses the Switch 1 round-robin camera schedule instead of the full-quality
multi-face schedule. `native.quality` records the actual values on every cap or
menu/driving transition. Other FPS settings retain the full Switch 2 profile.
The forest optimization build also uses 0.75x projected pixels for existing
billboard scenery LODs outside the protected near range, in reduced mode only.

## Records

| Record | What it measures |
|---|---|
| `native.window` | Accepted presentations, approximate FPS, interval mean/p50/p95/p99/peak, misses above the budget plus 5% tolerance, cap, gameplay/driving state, preparation replays and available CPU workers |
| `render.budget_window` | Full application CPU-work estimate, GPU scene time, intentional limiter waits and 120 FPS deadline misses, alongside the existing engine timings |
| `native.cpu` | Gather, CPU recording/submission, actual GPU-fence wait, acquisition, presentation call, geometry uploads, texture decode/upload, history preparation, mapped cache flush, readback work and draw planning |
| `native.gpu` | Completed GPU scene mean/p95/peak, presentation-copy GPU time, detailed sample count/truncation, and detailed versus unprobed frame GPU averages |
| `native.category` | Actual draw calls/elements plus sampled CPU recording and GPU time for scenery, solids, reflections, specular, sun shadows, road shadows, particles, world polygons, UI, fog, focus mask, depth-of-field, screen filters, environment remapping, setup, copies and depth readbacks |
| `native.target` | Draws and sampled GPU time for display 0, mirror 7, environment faces 8-13 and mapped environment 14 |
| `native.resources` | Peak draws/textures, resident/indexed work, uploads, texture validation, staging/allocations, cache flushes, copies, readbacks, scenery cache hits/misses/fallbacks and sampled tracked GPU allocation bytes |
| `native.binds` | Commands actually emitted for textures, shaders, viewport/scissor, depth/blend, constants, vertex and index bindings; cached repeats do not inflate these counters |
| `native.cpu_sample`, `native.gpu_sample` | Submission IDs and CPU/GPU costs for individual detailed samples, including shadows/reflections/postprocessing/copies |
| `render.phase_window`, `physics.detail_window` | World updates, AI thinking, driving, vehicle pre-step, participant advancement, collision solve, vehicle post-step, active car count, input, streaming/resource work and scenery capture |
| `render.chase_window` | World effects, interactions, feedback, particles, surface effects, police count/proximity, particle and emitter counts |
| `render.capture_detail`, `render.gather_detail`, `render.detail_window` | Scene capture and preparation, including scenery/cars, alpha/mirrors, effects/HUD, geometry validation, cold vertex jobs, resident indices and shadow capture/Gather costs |
| `audio.backend_window` | Main-thread decode polling, audio commands, mixing/output, voices/buffers and separate asynchronous decoder work/queue/peak wall times |
| `native.display` | Requested present interval and the actual refresh/VRR query result; failed queries are explicitly identified |
| `log.performance`, `native.diagnostics` | Background write wall time, dropped bytes, writer failures, formatting/enqueue cost, CPU tracing cost and sampling settings |
| `render.slow_frame` | Bounded detailed outliers above 110% of the selected frame budget, including world, sound, capture, GPU IDs, waits, renderer stages and diagnostic cost |

## Reading the results

120 FPS has an 8.333 ms budget. Uncapped uses that same budget as a diagnostic
reference; it does not gain a software cap. A long intentional limiter wait is
different from a long GPU-fence wait or presentation/acquisition wait.

GPU measurements come from real GPU timestamps read only after the submission's
fence. They carry their own completed frame ID: a CPU frame is normally reporting
the preceding GPU frame. GPU detail records are deduplicated and are not carried
across cap/driving boundaries. Timestamp time is elapsed GPU work, not a hardware
SM-utilization percentage. Presentation-copy GPU time excludes the display wait;
CPU acquire/present-call records expose compositor/refresh pacing separately.

Physics runs at its existing logical cadence, not once per 120 Hz presentation.
World and audio averages are normalized by accepted presentations; step counts
and worker totals make their actual work rate visible. Audio worker time includes
decode/file activity and overlaps the main thread; do not add it to main CPU time.
Texture decode/upload is inside Gather, history is inside draw planning, and
capture is inside CPU update: these nested fields must not be summed twice.
Solids include vehicles and other native solid models; reflections/specular and
the two vehicle-shadow paths have their own rendering categories.

Detailed CPU/GPU category probes sample one frame in 61 to avoid repeatedly
selecting the same PAL/120Hz phase. GPU categories are timed in contiguous runs,
with a fixed maximum of 512 segments. A truncated sample explicitly reports that
its breakdown is incomplete; its full-frame GPU measurement remains available.
Schema 2 adds independent begin/end timestamps for each render target. When
`target_times_complete=1`, `main_ms`, `mirror_ms`, `remap_ms` and `native.target`
remain complete even if `truncated=1` for the category breakdown. Category
zeros in truncated samples still cannot rule out expensive later effects.
`instanced_draws` and `scenery_instances` count hardware-instanced scenery draws
and the instances handled by those draws. Ordinary direct presentation should
remove the fullscreen color copy and reduce `presentation_copy_ms` to timestamp
overhead; history-dependent RT/LT effects retain the offscreen copy path.
Diagnostic-only categories do not prevent existing draw-batch merging.

Five-second summaries and capped outlier records go through a bounded,
low-priority asynchronous writer. Logging is not free. GPU timestamp probes can
serialize work, and ordinary timers/counters also have a cost. Compare the
detailed/unprobed GPU averages and the logging/CPU-trace costs before attributing
a small FPS difference to the game. Histogram quantiles have 0.125 ms bins; the
overflow bin uses the observed maximum rather than pretending the value is 64 ms.

## Rebuilding

Use the normal external SDK variables from [Native-GPU.md](Native-GPU.md), then:

```sh
HP2_NATIVE_BUILD_DIR=build-nx/native-drako3d-diagnostics \
HP2_SWITCH_DIAGNOSTICS=ON bash tools/nx/build-native-switch2.sh
```

The regular build script still defaults to diagnostics OFF. The preceding
logging-free Switch 2 NRO is retained under `build-nx/switch2-before-diagnostics/`
for comparison. No release is published by this build process.
