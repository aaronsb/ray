# Two plots for the curve study

Build the standalone exporter with C++20 from the Ray checkout. Set
`LIFE` and `LATENTVERSE` to the two source trees. This example uses
sibling checkouts, [Life a40866a](https://github.com/splativerse/life/tree/a40866a)
and [Latentverse 25fa836](https://github.com/splativerse/latentverse/tree/25fa836).
If Life is already built with those libraries, skip the two CMake commands.

```sh
LIFE=../life
LATENTVERSE=../latentverse
cmake -S "$LIFE" -B "$LIFE/build" -DLATENTVERSE="$(realpath "$LATENTVERSE")"
cmake --build "$LIFE/build" --target life_community life_plantae
c++ -std=c++20 -O2 -I"$LIFE/include" -I"$LATENTVERSE" tools/curves/field.cpp \
    "$LIFE/build/liblife_community.a" "$LIFE/build/liblife_plantae.a" \
    "$LIFE/build/latentverse/libgraph.a" -o field
./field tall > tall.bin
./field prairie > prairie.bin
./field forest > forest.bin
./field prairie | cmp - prairie.bin
./field forest | cmp - forest.bin
```

Each process starts an MT19937 stream at seed 134. Standard error gives
the counts. The local repeat produced identical bytes for each pair.
Keep the compiler and math libraries fixed for byte comparisons.

| Plot | Records | Grass blades | Open blooms | Trunks | Litter |
| --- | ---: | ---: | ---: | ---: | ---: |
| Prairie | 98,712 | 52,008 | 439 | 0 | 6,300 |
| Forest | 72,820 | 20,442 | 0 | 24 | 19,000 |

## Two prairie heights

The **tall** run uses the same plant roots, flowers, draw sequence and
gaps as **prairie**. It scales blade heights by a bounded factor based on
the native tip height and lifts the stalks and heads by a factor of 1.55.
The calibration blade stays fixed. Each study directory calls its own
input `prairie.bin`. The 10th, 50th and 90th percentile crest heights,
sampled at 41 equal parameter values per blade, are 0.67, 0.95 and
1.25 m for tall and 0.29, 0.44 and 0.63 m for the control. The median
height across seed head elements rises from 0.78 to 1.21 m.

## What the exporter draws

Roots occupy roughly 12 × 12 m around (0, 0, −3), with Y up and the
soil at Y = 0. Tufts can spill over the boundary. The plot includes
two elliptical openings near (−2.35, −2.1) and (2.65, −4.3) in XZ.
Repeating the plot repeats the planting pattern and the openings.

* **Grass.** Life's tall, dense `tuftGeometry` supplies 19 lineages,
  fan locations, bearings, blade bends, widths and straw assignments.
  Each cubic passes through the four original section centres at equal
  parameter intervals after placement. The atlas **Prairie grass**
  recipe drives `express` for height and moisture with a local water
  adjustment. Stature is 1.1 m. Seed heads reach about a metre, with
  shorter foliage underneath. Club, open panicle and awned grain are
  study variants of the native spike. The study also changes taper,
  horizontal scale, ground contact and colour.
* **Flowers.** Native `grow` uses the atlas **Meadow blooms** controls.
  Seeds in a patch share the same remainder modulo five, retaining the
  native petal count and hue. Seed 1729 grows next to the first blade.
  Every retained shoot segment, blade and bud uses its native attachment.
  The exporter converts bent midribs and cupped petals to cubics,
  approximates width and twist, and represents pollen and stamens with
  short curves. Controls below ground are clipped to the soil.
* **Forest.** The same exporter lowers incident light and grass scale,
  adds woody nonflowering variants of the herb recipe, and scatters
  curled leaves and sticks around flared trunks and roots. Trunks and
  debris are authored for the study. There is no upper canopy.
* **Motion.** The last channel allows free grass and broad leaf tips
  to move. Connected shoots, seed heads, flowers and timber stay fixed
  because the study bends each record independently.

This is a fixed rendering comparison. Placement, lighting assumptions
and colours are illustrative. Life's establishment and competition
models are outside this experiment.

## Inspect the first blade

In both files record zero is the same hand-shaped calibration blade.
Its resting controls in metres are

```text
         x       y       z     half-width
P0   0.000   0.000   0.000       0.00900
P1  -0.085   0.405   0.018       0.01300
P2   0.055   1.020  -0.055       0.00800
P3   0.285   0.945   0.012       0.00015
```

Its crest reaches about 0.951 m. From (0, 0.15, 0.65) looking towards
−Z, two nearby leaf tips can overlap small parts of the lower prairie
blade around parameters 0.17 and 0.28. Use just the first 96 bytes for
an isolated silhouette. The side is +X and the tip excursion is 0.10 m.

## Read a record

Standard output is headerless. Each 96-byte record contains 24 little-endian
32-bit floats. The first four groups of four are cubic Bézier controls
in XYZ with half-width as the fourth coordinate. The fifth group holds
a unit vector across the sheet and the numeric kind. The last group
holds sRGB in [0, 1] and maximum lateral tip excursion in metres.

| Kind | 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| Part | Blade | Stalk | Seed | Petal | Broad leaf | Wood | Litter | Pollen |
