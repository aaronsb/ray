# Does the curve help a local ray?

The short-grass control favoured a cubic for narrow blades and geometry
for broad petals. The single cubic missed 31 blade hits and added two. On petals it missed 1,907 and added 2,557. Splitting the same cubic
into four pieces barely changed the petal result. A closest point on a
centre line can be a poor proxy for crossing a wide sheet.

## Cost of testing one candidate

Each cell gives median **ns per ray and feature** followed by the fraction
of hit decisions that differed from a 512-segment triangle strip. There
are 32,768 probes per column. A second reference at 256 segments differed
on three blade probes and zero petal probes. See [all counts](trace-results.csv).

| Representation | Blade | Petal |
| --- | ---: | ---: |
| 4 strip segments | 18.0 / 27.01% | 16.9 / 12.42% |
| 16 strip segments | 67.4 / 14.34% | 59.6 / 0.09% |
| 4 ellipsoids | 15.7 / 35.79% | 14.3 / 25.70% |
| 16 ellipsoids | 53.8 / 25.05% | 53.7 / 16.80% |
| 1 cubic | 52.1 / 0.10% | 52.5 / 13.62% |
| 1 rational cubic | 71.5 / 0.12% | 71.7 / 13.62% |
| 4 cubic spans | 150.8 / 0.04% | 149.4 / 13.63% |
| 4 rational spans | 208.8 / 0.04% | 207.7 / 13.63% |

## Does this hold for taller blades?

The [metre-high run](trace-tall.csv) changed the answer. One cubic cost
52 ns and misclassified 1,206 of 32,768 targeted probes (3.68%). One
rational span misclassified 2,066 at 72 ns. Four spans brought each
down to seven disagreements at 150 and 208 ns. The two strip references
disagreed on 21 probes. The seven cases are within that uncertainty.
Keep subdivision adaptive to projected curvature in future work. Petals
were unchanged across plots.

## Reproduce

Generate `prairie.bin` with the [field exporter](field.md). Build
[trace.cpp](trace.cpp) with GLM headers. The recorded run used GCC 16.2.1
on one AMD Ryzen 9 9950X3D logical CPU under Linux.

```sh
c++ -std=c++20 -O3 -Wall -Wextra -pedantic tools/curves/trace.cpp -o trace
taskset -c 4 ./trace prairie.bin
taskset -c 4 ./trace tall.bin
```

The test selects 128 evenly spaced records of each kind in file order,
including the calibration blade. For each it chooses 16 staggered positions
along the resting curve. Each position gets probes at ±0.5, ±0.95, ±1.05
and ±1.3 half-widths, from two metres away. One direction is the local
normal. The other adds five parts side and 1.3 parts tangent to one part
normal before normalization. These targeted rays emphasize silhouettes
and grazing angles. Error rates depend on that distribution.

* The geometric test intersects two-sided triangles built from the same
  side vector projected off the tangent as in [blade.vert](blade.vert).
* Each ellipsoid follows a chord. Its standard deviations are 0.44 chord
  lengths, 0.8 midpoint half-widths and 0.04 half-widths. The ray must
  enter the 1.25σ contour of at least one ellipsoid. That contour puts
  the lateral boundary at one authored half-width.
* Curves use the same lateral threshold with a 5% thickness floor in
  quadrature. Project the centre line into the plane perpendicular to
  the ray, start from the chord and take two Gauss–Newton steps.
  Reject a foot outside the span. Evaluate width and side locally.
  Rational spans use the exact parameter map for powers of 1.65 and its
  derivative. The locus is unchanged. Finite solver steps can differ.

All methods scan precomputed parts in order and stop at the first hit.
Timing includes reading rays and writing hit flags. One pass warms the
data before nine timed passes. A feature is reused for 256 adjacent rays.
No field traversal, subdivision setup, shading, filtering or accumulated
opacity enters the timing. This CPU proxy measures a binary support test.
It cannot predict Vulkan frame cost, nearest-hit depth or scene visibility.
