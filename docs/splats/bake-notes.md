# How well do reflections travel with a Gaussian?

**Export notes, 17 December 2026**

The [native PLY exporter](round-trip.md) now traces viewing directions at
each new glass or metal hit. This works with a single camera. Sweeping
around the subject adds surfaces that were hidden from the first view.
The same exporter serves the editor and the command line.

The clearest gain in this test is the broad transition from sky to ground
on the chrome sphere. The hardest remaining case is the reflection of
the checkerboard. Watch the angle of the checks on the blue cube. The
earlier export retains crisp checks from another viewpoint. The current
export loses their shape. Both disagree with the live reflection.

## One viewpoint outside the sweep

[![Live reference with crisp reflected checks on the cube and sphere](../media/splat-angle-live.png)](../media/splat-angle-live.png)

*Live Ray render of [basic.scene](../../scenes/showcase/basic.scene).*

| Earlier export | Current export |
| --- | --- |
| [![Earlier bake with checks at the wrong angle](../media/splat-angle-original.png)](../media/splat-angle-original.png) | [![Directional bake with softer reflections](../media/splat-angle-traced.png)](../media/splat-angle-traced.png) |
| Camera colors, degree one | Traced directions, degree three with extra samples |

Open either image at full size to inspect the metal. The pictures show
the PLY reloaded in Ray. The [public browser demo](https://splativerse.github.io/ray/#splats)
still uses the [original release](https://github.com/splativerse/ray/releases/tag/splat-basic-v1).
The new compressed capture was checked locally in the same viewer.

## What changed the error?

Each number is the mean absolute difference from a live render in RGB
channel values on a 0–255 scale. Lower is closer. Each of three camera
positions outside the sweep has equal weight.

| Color source and fit | Chrome sphere | Blue cube | Whole frame |
| --- | ---: | ---: | ---: |
| Earlier camera colors, degree one | 33.58 | 31.08 | **26.25** |
| Traced directions, degree one | 33.56 | 30.04 | 27.07 |
| Same directions, degree three | 27.28 | 28.94 | 26.84 |
| Degree three, adaptive sampling and stronger damping | **27.27** | **27.08** | 26.70 |

The two middle rows are experimental controls. They use the same initial
directions and damping of 0.00008. Increasing the harmonic degree helped
the sphere much more than changing the source of the samples alone.
The last row changes both sampling and damping, so the cube's gain there
cannot be attributed to either change alone. Whole-frame error increased
slightly from the earlier export. A blurred checker can score better than
a sharp one at the wrong angle. This metric alone cannot establish that
the scene looks better in motion.

## Reproduce the comparison

Run the [24-view sweep](round-trip.md#capture-the-back-and-the-sky) at
800 × 600 with 64 frames per view. The test used a Radeon RX 7900 XTX
with RADV. Use an explicit camera after the scene include or after the
`splat-set` line. All cameras look at `(target 0 1 0)`.

| Camera | Eye X | Eye Y | Eye Z |
| --- | ---: | ---: | ---: |
| Shown above | 8.516287 | 7.340936 | 14.534971 |
| Front | −2.069727 | 9.312025 | 15.831187 |
| Rear | −9.710662 | 11.311614 | −11.107369 |

Capture each live view after 64 frames and each PLY after five. For the
object columns, include pixels whose camera rays intersect a slightly
smaller sphere (center `-4 1 2`, radius 0.96) or box (center `0 0.9 3`,
half extent 0.86) to reduce silhouette effects. Average absolute RGB
differences over each region before averaging views.

The current bake wrote 1,612,979 surface samples and 131,072 sky samples.
Of 32,724,403 surface probes, 13,915,976 were blocked. The [fit](pipeline.md#fit-the-colors-a-viewer-will-show)
requested more directions for 116,617 collectors. A probe can trace
multiple paths and bounces. The raw file grew from 173 to 412.5 MiB.

## Where to resume

1. Orbit slowly around the blue cube. Compare a polished finish with a
   rougher one. Check whether the mottling follows the surface and whether
   the highlight moves continuously. Repeat on glass with a bright panel.
2. Separate angular sampling error from the degree-three limit. Hold the
   damping fixed, increase only the direction count on a small patch and
   compare against the same live cameras. If the checks still disappear,
   spending more rays on every Gaussian is unlikely to help.
3. Check both the native PLY and the compressed browser result before
   replacing the public example. Keep the release asset versioned and
   generated offline.

The [camera shader](../../shaders/ray.comp) measures radiance.
The [collector and solver](../../src/apps/ray/splat_sweep.h) choose
directions and fit coefficients. The [PLY writer](../../src/apps/ray/splat.cpp)
batches probes and preserves imported records. Run the compiled tests
with `ctest --test-dir build --output-on-failure` and the GPU round trip
with `python3 tests/splats.py` from a graphical session.
