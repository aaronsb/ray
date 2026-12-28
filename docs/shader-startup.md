# Shader preparation and the Vulkan pipeline cache

[Acceptance and open measurements](https://github.com/splativerse/splativerse/issues/22)

Ray reads the compiled SPIR-V files once on a worker after argument
parsing. The fingerprint and all Vulkan modules use the same immutable
bytes for the life of the process, including scene changes and device
recreation. This costs about 20 MiB of host memory for the current
shader set. The exact size depends on the build.
Once Vulkan selects a device, a second task can look up the corresponding
pipeline cache while Ray prepares the scene. The first pipeline batch waits
for the result. Ray continues to use the driver's own shader cache.

```mermaid
flowchart LR
    A[Start Ray] --> B[Read and fingerprint SPIR-V]
    A --> C[Select device]
    C --> D[Prepare scene]
    C --> E[Look up per-device cache]
    B --> E
    B -->|Retained bytes| F
    D --> F[Create visible pipelines]
    E --> F
    F --> G[Record first picture]
    G --> H[Save pipeline cache on a worker]
    G --> L[Present and continue rendering]
    H --> I{Terrain settled and room for optional work?}
    I -->|Yes| J[Prepare moving bodies when settled]
    I -->|No| K[Compile on demand]
```

Finish building before launch. A rebuild after startup cannot replace
one shader under a running renderer. This protects shared buffer layouts
when a scene first requests a shader partway through a session. Restart
Ray to pick up a new build. The snapshot cannot repair a directory that
already mixes builds when Ray starts. Missing or unreadable files and
invalid SPIR-V headers are reported if the renderer requests that module.
Ray stops with the file path instead of reading a replacement.

## Admission and release

Use the device-local budget and usage reported by Vulkan. Keep the larger
of 1 GiB or one quarter of the reported budget free of speculative work.
Optional work needs another 1 GiB of margin. These are scheduling thresholds.
The driver owns its internal allocations. Ray makes no reservation in VRAM.

| Reported budget with spare room | Foreground compute workers, up to | Optional workers, up to |
| --- | ---: | ---: |
| Unknown or at the reserve | 1 | 0 |
| Up to 4 GiB | 2 | 0 |
| Over 4 through 8 GiB | 4 | 1 |
| Over 8 through 16 GiB | 6 | 2 |
| Over 16 GiB | 8 | 2 |

CPU concurrency caps both columns. A renderer samples the foreground limit
on creation. It checks optional capacity every 30 frames. Only terrain views
prepare the moving body passes speculatively. An explicit request for
those passes can still trigger compilation in other views. A started
batch may finish. If the budget closes, Ray drops those pipelines and
modules once no body is present or pending and every frame slot that used
them has returned. It retains the recipe to rebuild on demand.

## Cache and diagnostics

Recording the first picture can create additional display pipelines.
Ray starts saving after recording those commands for each new renderer.
The write can overlap presentation. A later launch can reuse that work
even if a session terminates Ray without running normal teardown. A
normal teardown joins the writer. Moving-body compilation waits until the
first write finishes. Once all six pipelines succeed, Ray joins the workers,
releases the compiler modules and checkpoints the expanded cache once.
Evicting and rebuilding the same pipelines does not schedule another write.
Exiting before a write completes can leave the previous valid cache in place.

With the scheduling ceiling set to 4096 MiB, the live meadow test threw and
removed a ball, then a box. Both the Radeon RX 7900 XTX and GeForce RTX
4060 Ti ran two foreground workers and zero background workers. Each built
and released the six pipelines twice, even as the camera stood still.

| Device | Visible cache bytes | After moving bodies |
| --- | ---: | ---: |
| Radeon | 1,799,232 | 2,532,744 |
| GeForce | 43,821,801 | 47,628,125 |

The ceiling exercises scheduling policy on larger cards. Actual behaviour
under physical memory exhaustion remains untested.

Files live in the user's generic cache directory under `ray/pipelines-*.bin`.
The format from [draft 113](https://github.com/splativerse/ray/pull/113)
checks the full key and payload checksum. The key includes GPU vendor,
device, driver, Vulkan cache UUID, compiled shader names and bytes, and
a versioned digest of pipeline source files listed in CMake. Extend that
list or bump the contract version when moving pipeline definitions.
Writers lock the directory and merge a competing update using two private
Vulkan caches. This leaves the renderer free to create new pipelines.
An incomplete snapshot gets up to two retries. A merge failure leaves
the previous file intact. Successful writes replace the file atomically.
An unreadable file causes a cold start. Saving skips payloads over 256 MiB.

- Set `RAY_LOG_SHADERS=1` for standalone reports. In a session use
  `log console on shaders` or `log file startup debug shaders` before `go`.
- Set `RAY_SHADER_BUDGET_MIB=4096` to lower the scheduling ceiling. The
  physical device and its other allocations remain unchanged.
- Set `RAY_PIPELINE_CACHE=0` to bypass Ray's cache and fingerprint pass.
  The in-memory snapshot, worker limits and driver cache still apply.
- Set `RAY_LOG_DEVICE=1` to distinguish a retained device from a release.
  With shader logs enabled, `Shaders: cache retained on device` identifies
  a live cache carried between scenes in one direct viewer.
- Set `RAY_RETAIN_DEVICE=0` to force replacement windows on scene changes.
  Disk caching remains available. Compare with the same warmed caches,
  driver and camera positions. [The reload test](../tests/live_splats.py)
  checks both paths and samples the new picture after each change.

A restored byte count means Vulkan accepted an initial cache. Measure
first interactive frame and frame cost independently. Compare fresh and
warm driver directories separately using the [recorded switch
procedure](https://github.com/splativerse/splativerse/tree/main/programs#record-scene-changes).
A new scene can require different specializations, terrain and asset
preparation. [Direct viewer handoff](architecture.md#changing-the-scene-in-a-direct-view)
can preserve the live cache between scenes. Recreating a device always
starts with a new handle.

## Timing a startup

Run `RAY_LOG_SHADER_TIMING=1 ./build/ray --view --scene scenes/physics/pendant.scene`
or set the same environment variable for `./splat journey startup --cold`.
Look for `Shaders: timing` on stdout or in the session's shader events.
Repeat with the **same** Ray and driver cache directories and omit
`--cold` to measure reuse. Enabling the trace leaves cache keys unchanged.

All times are microseconds. `atUs` is the end time relative to entry into
Ray's main function. The launcher has a separate clock. Compare end times
to find the last worker blocking startup. Adding overlapping durations
can substantially overstate the wait.

| Event | What it measures |
| --- | --- |
| `catalog`, `cache-read` | Worker time to load the shader set and then read the cache file |
| `cache-wait` | Remaining wait for the lookup after the scene is ready |
| `cache-cold`, `cache-restored`, `cache-unavailable` | Vulkan cache creation, including any retry |
| `pipeline` | One compute job scheduled by `pipelineMaker`. The variant identifies its role. Pass −1 means no individual field pass. |
| `checkpoint` | Background cache save attempt |
| `submitted` | First real picture returned by Qt's `frameReady` on a valid, exposed window with matching dimensions |
| `presented` | First confirmed picture with native Wayland presentation feedback enabled |

Each pipeline reports `queueUs` from scheduling through compiler slot acquisition,
`setupUs` for local setup including any test delay, `compileUs` for the host
call to `vkCreateComputePipelines` and the numeric Vulkan `result` (0 on
success). The call can include driver cache lookup and internal waits.
Moving body jobs can run after the first picture. Graphics and auxiliary
pipelines created synchronously outside this worker pool have no pass row.

Qt owns queue presentation. `submitted` excludes held pictures, loading
notices and exports. It cannot confirm compositor or monitor timing.
On native Wayland configure with `-DRAY_WAYLAND_FEEDBACK=ON` and set
`RAY_LOG_PRESENTATION=1` at runtime for `presented`.
Ray adds the compositor's request-to-presentation interval to the request
time on Ray's clock. On X11 or without feedback, check the recorded desktop.

## Terrain pipelines

When the terrain owns the entire visible geometry, Ray can decide at
build time which paths are unreachable. CMake compiles the same
`ray.comp` into small modules for the existing display, air, splat,
distant and sea passes. It also builds the camera passes for gloss (2),
the lens pupil (6) and antialiasing (9). These join the primary rays (0).
A shared support module handles the remaining work, including light field
updates, post-processing and export. The moving-body variants still take
over their passes when the scene needs them.

Terrain with fixed shapes or placed meshes uses six mixed modules. One
primary module serves all three camera partitions. The classifier in
the support module assigns each image block to a partition according to
whether its rays or shadows can meet shapes, including reflective and
refractive geometry. Gloss, lens pupil and antialiasing have their own
pipelines. A separate pipeline for Gaussian export (13) keeps a second
copy of the camera tracer out of support. Sea and distant views reuse
the corresponding terrain modules. The number of modules stays fixed
as more shapes and materials are placed.

Ray checks eligibility for every renderer, including after scene changes.
Both families require the existing terrain split and a world tree.
The split accepts material overrides on instances and requires diffuse
triangles on meshes that use their own materials. Floors, lakes, emissive
or local lights, standalone dynamics and animation tracks keep the
original pipelines. `RAY_TERRAIN_PIPELINES=0` forces the original
path for comparison. `RAY_ONE_SHADER=1` also bypasses this optimization.

If an optional module is absent from the startup catalog or a driver
rejects it, Ray logs the failure and tries the original module. A failed
required camera or export pipeline cannot continue with the support shader alone.

The 13 plain modules added about 3.8 MiB to the in-memory catalog on
the development build. The six mixed modules added another 7.1 MiB.
Both families participate in the existing fingerprint.
Rebuilds that change these bytes or the pipeline ABI start with a fresh
Ray cache. The switch itself does not change the key. A cache primed on
one path may still need to compile the other path on first use.

For the visual comparison, `tests/land.py` renders both plain terrain
and the Cornell meadow through a finite pupil with both settings. The
check verifies pass creation, compares image blocks to tolerate small
differences in tile refinement, and exercises visible and occluded
probes in a meadow PLY export.

### Cold meadow measurement

One run per path on a Radeon RX 7900 XTX (RADV), with Vulkan validation,
private Xwayland, eight foreground workers and separate empty driver and
Ray caches. The front view in `test_mixed_pipelines` used 800 × 600 pixels,
aperture 0.01 and focus distance 14.

| Pipeline path | Longest compile | First submission | Mean GPU time over 151 frames |
| --- | ---: | ---: | ---: |
| Original with terrain modules disabled | 49.39 s | 59.41 s | 10.9 ms |
| Mixed, including separate appearance export | 8.61 s | 23.02 s | 9.8 ms |

The 99th percentile difference in 16 × 16 block averages was 1 on a
0–255 scale. These are single-run figures. Cold startup still exceeds
the 5–10 second target. The first submission uses Ray's clock. Measure
framebuffer availability separately in the application startup journey.

### Standalone geometry and PLY export

A view without land, a world tree or room projection uses the existing
`ray.spv` with specialization 22. The driver can discard terrain and tree
passes and a second copy of the camera tracer used only to measure
directional appearance for PLY export. The primary path still traces
geometry, materials, local lights and reflections. This changes no
descriptors or per-frame dispatches.

A live `export-ply` queues pass 13 once on the usual pipeline workers.
The next bake can reuse the pass, including after cancellation. A failed
module load or compilation refuses the export and leaves it retryable.
A direct `--splat-out` launch starts with the original combined shader.
Use `RAY_ONE_SHADER=1` for a combined reference view and
`RAY_LOG_SHADER_TIMING=1` to distinguish `standalone`, `appearance` and
`full` in the timing log.

A matched run against df7d4c6f used the Radeon RX 7900 XTX with RADV,
private Xwayland, separate empty Ray and driver caches, then one restart
per build with those caches retained. Each process ran
`--view --scene scenes/showcase/cornell.scene --frames 100 --screenshot OUTPUT.png`
at 800 × 600. Frame times below use the final 60 GPU samples.

| View | Cold driver compile | Cold submission | Warm submission | Cold GPU median / p95 | Warm GPU median / p95 |
| --- | ---: | ---: | ---: | ---: | ---: |
| Combined | 23.465 s | 23.696 s | 0.070 s | 2.95 / 3.15 ms | 2.75 / 3.15 ms |
| Standalone | 12.290 s | 12.549 s | 0.071 s | 2.85 / 3.39 ms | 2.81 / 3.06 ms |

Submission excludes compositor presentation. The cold result still exceeds
the 5–10 s target. Mean absolute RGB difference was 0.012 on a 0–255 scale,
similar to consecutive runs on the same build. In a separate live export
with validation enabled the first appearance pass took 12.306 s to compile.
The two files contained the same 28,368 Gaussian centres in different
orders. Fitted appearance coefficients varied, with mean absolute differences
of 0.00863 for the constant term and 0.000889 for the other harmonics.
