# One metre of prairie grass

[Ray #134](https://github.com/splativerse/ray/issues/134) · [Field and seeds](field.md) · [Local rays](trace.md) · [Measured views](evidence/tall.csv) · [Short grass and transfers](evidence/final.csv)

**Keep the cubic as a compact description of a blade. Defer a general
NURBS primitive in Ray.** Three rational spans matched eight ellipsoids
in time and image error. A thin strip with a Gaussian across it nearly
halved that time. Plain geometry cost even less on both GPUs. See the [Radeon comparison](#does-the-result-hold-on-radeon).

![Blade, blooms and stand. Columns show geometry, ellipsoids, a directly evaluated rational curve and a Gaussian strip.](evidence/prairie.jpg)

Each row uses the same field and camera. Numbers in the headings count
segments or ellipsoids per feature. Times include the shadow pass.
The stand spans roughly 12 m on each side. Its 98,712 features include
52,008 blades with a median height of 95 cm, three forms of seed head,
439 blooms and fallen material. The [Plantae reference](https://github.com/splativerse/studies/blob/738e4ae/plantae/src/model.js#L238-L290)
supplied the Prairie grass and Meadow blooms recipes. Native Life supplied
the tuft lineages and flowering shoots. We raised the grass in the
second field after measuring a median of 44 cm in the first.

## Where did the saved primitives go?

On Cube, a GeForce RTX 4060 Ti with NVIDIA 620.85.02 ran the isolated
OpenGL 4.5 harness through EGL. These are GPU timestamps for the stand
at 1920 × 1080. No Ray Vulkan pipeline, graph schema, default launcher
or save changed. A production frame also pays for traversal, scene
management, compositing and other effects.

| Representation | Quads per feature | Total ms | Light ms | View fragments, millions | RGB error |
| --- | ---: | ---: | ---: | ---: | ---: |
| Ribbon reference | 12 | 2.03 | 0.66 | 13.2 | 0 by definition |
| Ribbon | 6 | 1.67 | 0.42 | 12.9 | 16.23 |
| Ordinary Gaussian | 4 | 3.67 | 1.08 | 87.9 | 25.11 |
| Ordinary Gaussian | 8 | 3.99 | 1.28 | 93.5 | 19.99 |
| Rational sweep | 1 | 6.65 | 1.89 | 175.9 | 29.31 |
| Rational sweep | 3 | 3.94 | 1.31 | 65.4 | 19.87 |
| Cubic sweep | 3 | 3.88 | 1.26 | 65.4 | 19.85 |
| Gaussian strip | 6 | 2.11 | 0.47 | 30.5 | 20.03 |
| Gaussian strip with rational spacing | 6 | 2.11 | 0.47 | 30.0 | 19.26 |

The 4 ms budget admitted eight ellipsoids or three rational spans at
roughly 20 levels of RGB error. At that error the six-segment Gaussian
strip took 2.11 ms. Under a common 2.2 ms budget an eight-segment strip
reached 18.49 and an eight-segment plain ribbon reached 11.82. The
reference itself fit. Small differences between 3.88 and 3.94 ms are
weak grounds for an architectural decision.

The three-span version submitted 296,136 quads per pass against 789,696
for eight ellipsoids. Both fit one instanced draw per pass. Estimated
16 × 16 screen bin references fell from 3.48 million to 1.67 million.
A curve needs more arithmetic in each fragment. A single long bend also
puts empty space inside its bounds. Splitting it saved more time than
keeping the fewest possible definitions.

Each path reads the same 96-byte feature record (9,476,352 bytes per
field). Knots and the weight ratio are shared constants. Storing four
individual float weights would add 16 bytes. A hypothetical packed
ellipsoid with centre, symmetric covariance and RGB would cost 48 bytes,
or 384 bytes for eight. **This test never allocated that chain.**
Mode 1 builds ellipsoids from the animated controls in the vertex shader.
A cached, precompiled chain can have a different cost.

## Does the result hold on Radeon?

Yes for the tall stand. The Radeon RX 7900 XTX (Mesa 26.3.1, OpenGL
4.6) and the GeForce used identical field files, shaders and camera
inputs. These are median GPU milliseconds at 1920 × 1080, including
shadows. The first two columns use the same nine-sample protocol.
The last column pools seven shuffled rounds of nine on Radeon.

| Stand | RTX 4060 Ti | RX 7900 XTX | Radeon repeat |
| --- | ---: | ---: | ---: |
| Six ribbon segments | 1.67 | 0.55 | 0.57 |
| Six Gaussian strip segments | 2.11 | 0.92 | 1.01 |
| Three cubic spans | 3.88 | 1.99 | 2.03 |
| Three rational spans | 3.94 | 2.09 | 2.12 |
| Eight ellipsoids | 3.99 | 2.21 | 2.29 |

The strip used under half the time of the direct rational sweep on
both Radeon runs. The small differences between the two direct curves
are less convincing, especially at 960 × 540 where [round timings
varied](evidence/radeon-stand.csv). Driver, clocks and desktop activity
were uncontrolled. Use relative costs within each run.

A fixed distance for grouping would be misleading. At 95 px/m on
Radeon the four-segment ribbon took 0.36 ms and groups took 0.64 ms.
At 30 px/m both took about 0.28 ms. The [Radeon sweep](evidence/radeon.csv)
found no convincing grouping advantage in those 1080p samples. The
distant field still thickened abruptly. The 390 held views differed
by at most 0.093 in RGB error relative to each device's own reference.
All 2,316 recorded frames across the ten flight clips and two switching
clips matched their requested poses and timing rows.

## Where to change detail

The scale column uses projected pixels for a one-metre segment parallel
to the image plane at the aim point. A tilted blade covers fewer pixels.
These samples bracket useful ranges for this field and camera.

| Tall plot at 1080p | px/m | Four ribbon segments | Four splats | Two rational spans | Four strip segments | Groups |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Blade | 1,862 | 1.08 | 3.08 | 3.40 | 1.91 | |
| Flowers | 815 | 1.36 | 3.51 | 4.07 | 2.02 | |
| Stand | 487 | 1.57 | 3.67 | 4.28 | 2.04 | |
| Edge | 173 | 1.50 | 3.36 | 3.76 | 1.80 | 2.12 |
| Patch | 95 | 1.25 | 2.94 | 3.13 | 1.45 | 1.13 |
| Distant patch | 30 | 0.77 | 1.84 | 2.05 | 0.90 | 0.41 |

* **Close blades and flowers.** Preserve the geometry of cupped petals,
  broad leaves and narrow seed heads. A Gaussian softens the outline.
  One cubic worked well for many thin blades, but could miss the folded
  tip. [The local test](trace.md) found that one cubic misclassified
  3.68% of targeted tall-blade rays and 13.62% on petals.
* **Middle distance.** The strip preserved bends and reduced cost
  relative to the four ellipsoids. At 960 × 540 the stand took 0.95 ms
  for the strip and 2.14 ms for splats. No tested scale made direct
  rational evaluation the cheapest choice against ribbons. If a provider
  already has a curve, a renderer can choose subdivisions from projected
  bend and width without requiring a new scene primitive.
* **Distant cover.** The speed crossover between the four-piece ribbon
  and groups occurred between 95 and 173 px/m here. At 960 × 540 the
  groups were already faster at the first grouped sample, 86 px/m.
  The 4,981 groups saved work but thickened the stand, lost flower
  colour and closed gaps. At 30 px/m error rose from 7.40 for ribbons
  to 14.64 for groups. There is no demonstrated safe hard switch.
  Preserve projected cover and gaps in a future reduction trial.

![Same patch and distant view using a four-segment ribbon, Gaussian strip and grouped ellipsoids](evidence/cover.jpg)

## Shadows and motion

At a grazing sun the tall stand's occupied shadow texels overlapped
the reference by 89.5% for four ellipsoids, 91.9% for three rational
spans and 94.6% for four ribbon segments (intersection over union).
The [small-view rows](evidence/tall.csv) include this measurement. Both
camera sizes use the same 2048² light buffer. This is a silhouette test.
It does not prove accurate attenuation through several translucent layers.

The flight starts by a flower, climbs from root to tip, passes through
a gust, rises above the patch and returns. We inspected sampled frames
from both prairie heights at 960 × 540 and 1920 × 1080 and the forest
at 960 × 540. [Frame changes](evidence/tall-temporal.csv) measure the
absolute change of each decoded image's luma difference from the
simultaneous reference, averaged at 480 × 270. The 1080p tall run had
median changes of 14.44 for four splats, 11.86 for two cubic spans,
11.90 for two rational spans and 13.02 for four strip segments.
These numbers include motion, compression and coverage noise. They
cannot isolate flicker. Fine tips still break up. Seed heads and
flowers stay rigid in this study. Free tips move with a shared gust.

The diagnostic hard switch uses geometry through frame 34, strips
through 84 and aggregates from 85 to 107, then reverses. The sudden
change in density is visible on both legs. The selected poses and
frame numbers repeat exactly on return. The synthetic route replays
the gust backwards too. Each of 4,731 video frames matched one requested
pose and one GPU timing row across 27 clips. This checks the study's
own playback. There is no live observer telemetry in these runs.

## Transfer controls

![Straight, edge-on, bent and tapered features above a forest floor and a repeated rock rib](evidence/transfer.jpg)

The top row exposes the angular kink in a short strip and the extra
width near the turn. The isolated blade's direct curve has a smoother
tip. On the forest floor, individual strips left clearer trunks and
litter than ellipsoids. The repeated rib is visual detail over a fixed
ground receiver. A soft kernel blurred its crest and changed the apparent
contact. Preserve solid relief and collision in the terrain provider.
The rib has no authority over heights or walking contact.

## What was measured

* The [vertex](blade.vert) and [fragment](blade.frag) programs share
  positions, sun, width controls and root-dependent gusts. Mode 0 emits
  opaque triangle ribbons. Mode 1 projects a chord ellipsoid with
  standard deviations of 0.44 chord lengths and 0.8 projected half-widths.
  It uses Gaussian opacity with stochastic sample coverage. It omits
  Ray's live sorting and transmittance resolve.
* Modes 2 and 3 evaluate projected cubics per fragment with two
  Gauss–Newton updates from a chord estimate. Positive homogeneous
  weights 1, 1.65, 1.65², 1.65³ preserve the same curve under a changed
  parameter speed. The GPU evaluates clamped rational cubic spans.
  [CPU checks](checks.py) exercise nonuniform knots, decomposition,
  conservative bounds and arc-length normalization. This leaves arbitrary
  knot editing and GPU knot insertion outside the trial.
* Modes 4 and 5 rasterize a thin band along the sampled centre and
  interpolate a Gaussian across it. Mode 5 samples with rational
  spacing. The swept kernel approximates coverage. It does not integrate
  the full 3D density. Each projected direct span uses a single orientation,
  interpolated chord depth and midpoint lighting. Degenerate projections,
  near-plane culling, rapidly changing width and wide folds can cause
  holes or light leaks. The CPU support test covers positive depths and
  a finite 3σ radius. It does not validate the approximation at the eye.
* The [harness](bench.cpp) times the light and view including a flat
  receiver, four-sample camera resolve and single-sample stochastic
  shadow. The median total uses nine warmed samples per configuration.
  Instrumentation runs separately. View fragment counts come from GL
  pipeline statistics for the feature draw. Bin counts are estimates
  from clipped screen rectangles, excluding eye crossings.
* RGB error is root mean square per channel against 12 ribbon segments
  in 8-bit output space. It favours ribbons. The far view uses the
  central 36% of image width and 50% of height to reduce empty margins.
  Check [raw metrics](evidence/tall.csv) and the [short-grass
  control](evidence/final.csv) alongside the images.

## Reproduce

Use C++20, GLM, EGL and OpenGL 4.5 headers, FFmpeg with libx264 and
drawtext, Python with NumPy and Pillow, and DejaVu Sans. Use an empty
scratch directory on a GPU host with roughly 12 GB free. The benchmark
takes the first usable EGL device and prints its identity. Check it before
interpreting the results. No display or listener is required.
On a multi-GPU Linux host, inspect `ls -l /dev/dri/by-path` and export
`CURVES_RENDER_NODE` with the matching render node, for example
`/dev/dri/renderD128`. An unavailable requested node fails explicitly.
Run `python3 stand.py` inside the reproduced `tall` folder to repeat the
shuffled timing check.

1. Build the [field exporter](field.md) from the Ray checkout root.
   Build and run [the CPU ray probes](trace.md) there.
2. Run the following commands from the Ray root. Use a new output path.

```sh
cd tools/curves
python3 checks.py
sh reproduce.sh /tmp/curve-review
```

The output folders contain matched MP4s, flight and switch CSVs,
rendered views, input rows, per-trial timings and illustrated sheets.
Open `tall/hd/comparison.mp4`, `tall/switch1920/switch.mp4` and
`final/wood/comparison.mp4`. The comparison movie uses modes 0, 1, 3
and 4 with 12, 4, 2 and 4 parts. Mode 2 is available in `pass2.mp4`.
Use the full-resolution files for thin details. The label timings on
the sheets refer to settled views, separate from movie encoding.
