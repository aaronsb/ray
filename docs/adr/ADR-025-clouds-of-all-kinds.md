# ADR-025: Clouds of all kinds, in sheets that follow the weather

> Historical measurements. The [current contract](../scene-format.md#clouds-without-a-water-survey) moves weather generation to Atmos. Ray retains the projection and lighting work described here.
>
> Original draft. All but point 5 is built. The storm views cost more than the limit below, see Cost.

Status: Draft
Date: 2026-12-23
Deciders: @aaron
Related: [ADR-015](ADR-015-splat-levels-for-distant-copies.md), [ADR-018](ADR-018-a-planet-of-tiles.md), and on their own branches ADR-020 (what is Ray and what is not) and ADR-023 (layers of a generated world)
Reversibility: reversible, today's sky stays in the code. Its heaps are the same to the last bit, and its fields far away have edges in place of a grid

## What a cloud is

A cloud is matter in suspension: small particles held in a carrier. Drops, ice, dust, smoke and ash are the same thing to Ray. Four things describe it, and all are data:

- **A substance,** a row of numbers: light scattered and absorbed for each unit of depth in three colors, a lobe forward and one back with their mix, and light of its own.
- **How much,** as an optical depth.
- **A shape and a motion,** such as a puff that rolls or a wide sheet.
- **A place,** which a generator decides, by rules that Ray never asks for.

No code or shader contains the name of a substance that a scene adds. Thin and thick are no kinds either: one function finds the light from the depth and the shape.

## Context

The planet has cumulus everywhere. Real kinds occur together: cirrus announces a warm front. `weather.cpp` already moves the air of the planet past jets, lows and highs, so it knows where cold air meets warm air.

## What a generator hands over

Which clouds stand where is the output of a generator. Ours, points 1 to 5, is a simple placeholder with just enough weather for every kind of sky.

For any place and width of cell it hands over **a list of layers**, of any length. Each has a kind, which selects its shapes, the name of its substance, the share of the sky it covers, base and top in meters, an optical depth. It also gives the wind, and thunderstorms by place, height and age. The engine, points 6 to 8, reads nothing else.

A gas giant is meant to use the same list, with haze for a bottom. Radius, spin and jets are still constants.

## Proposed decision

1. **The front decides.** `kinds.cpp` finds the line where cold and warm air meet. Each place has a distance from it and a side, and the wind across the line tells whether warm or cold air is moving in. With latitude, lows, highs and tropical storms, this gives ten states of the weather, which blend into each other. Where a front changes its kind, the border in the air behind bends with the wind.

2. **A state has a list of kinds,** as shares of the sky, under the names of the [WMO](https://cloudatlas.wmo.int/en/cloud-classification-summary.html):

   | State | What it brings |
   | --- | --- |
   | High, also at the start | Few cumulus under a low inversion, stratocumulus, thin cirrus |
   | Trades | Cumulus under the trade inversion, cirrus from elsewhere |
   | Tropics | Cumulonimbus, cirrus and cirrostratus from their anvils, altocumulus |
   | Polar | Altostratus, stratocumulus, stratus |
   | Warm front, from far to near | Cirrus, cirrostratus, altostratus, nimbostratus with stratus below |
   | Warm sector | Stratocumulus, altocumulus, some cumulus |
   | Cold front | Cumulonimbus, altostratus, cirrostratus |
   | Showers in the cold air behind it | Open cells of cumulus and stratocumulus |
   | Low | Nimbostratus and altostratus, wound up |
   | Tropical storm | Cumulonimbus around an eye and in arms, a shield of cirrostratus and cirrus |

3. **Three sheets.** Each sheet has noise of its own, and at one place it has one kind. The upper one is drawn out along the way its air has come, the lower one makes cells and patches. All read the same state, which couples them. Cumulus of a region shares one base and one top, at the inversion. Nimbostratus leaves no room for cumulus.

4. **Storms are the output of a whole front** (`storms.cpp`). First the front, then lines along it, most of them 70 km ahead in the warm air, with gaps where lift or moisture is weak. Then the cells, 12 to 24 km apart, new ones at the end that faces the wind and old ones behind, since cold air that flows out of an old storm lifts the air beside it. Elsewhere there are loose groups, and clusters in the tropics. Dry lines, where only the moisture differs, are a second border that lifts, left out so far.

5. **All sheets move with one wind,** that of the scene, as today. A wind for each is left out, see below.

6. **Shapes near, cells far, one Gaussian for what a pixel can show.** All clouds but low cumulus have a quadtree of their own (`high_clouds.cpp`), which reads layers, wind and storms from any source. It uses the types and the cloud models of `weather.h`, and asks nothing about fronts or states.
   - *Veils* (cirrostratus, altostratus, nimbostratus, stratus): one wide flat Gaussian for each cell of 1 km and more, since the noise of high sheets ends there.
   - *Cirrus*: tufts of 9 to 16 fibers that fall out of a small head and trail behind it, grown in tiles of 33 km. Wider tiles show flat cells.
   - *Altocumulus, cirrocumulus*: rolls and grains side by side, 260 and 180 m apart. They should look [1 to 5 degrees and below 1 degree wide](https://cloudatlas.wmo.int/en/clouds-genera-altocumulus.html).
   - *Cumulonimbus*: composed of ten to twenty large parts. Ellipsoids on one base give the outline, joined by one distance function, a smooth union. Its surface carries bubbles of some 800 m, these carry smaller ones, down to 150 m, and to 60 m in the storms within 20 km. Each sits on a larger one, and what lies inside of others is left out. `scene/compose.h` holds this alone and knows nothing of storms.

     A storm shows four things: a leading edge with low young towers and a shelf where the warm air goes in, a lower ragged layer with light rain behind, an anvil that leaves downwind only as a fan of streaks, and a dome 1.3 km above it. The towers measure 2.2 to 2.8 times their height along the row and 1.4 to 1.6 across. The age gives height, anvil, rain, and how much has turned from drops with a hard edge to soft ice.
   - *Cumulus, stratocumulus*: the models of today, scaled to their layer.

   - *Low clouds from afar*: one Gaussian for each cell. In a broken sky it is a small dense piece at a place of its own in the cell, near neighbors with more cloud, that hides as much as the wide pale one would. In the middle of each cell they would show as a grid from orbit.

   Near and far tiles hide the same share of the sky, which a test measures, also with a source that is no weather.

   A Gaussian is drawn as a flat ellipse, whose shape is right at its middle. For a wide sheet overhead the middle lies outside the picture, so there the shape is taken at the nearest edge in view (`flatten.glsl`). This holds for all Gaussians, and `tests/wide_splats.py` compares it with the true share along each ray.

   A pixel is dropped where a Gaussian hides less than 1/255 of it. For a depth t in the middle that is sqrt(2 ln(255 t)) widths out: 3.3 at depth 1, 3.9 at depth 7, and 4.2 from depth 26 on. The drawn area of dense clouds therefore ends there, today's cumulus included, and no longer at 3.34 widths, where depth 7 would break off in a step of 2.6 %.

   A tile holds at most 100,000 Gaussians. It is copied within one frame and needs a gap in the buffer as large as itself. The fullest held 285,000, with five storms in 16 km, and such a copy took 3.0 to 3.7 ms in system memory, where the budget of a frame for tiles is 3 ms. At 100,000 it is about 1.2 ms. Storms share the room of their tile, the smallest bubbles thin out first, and those that stay widen to cover as much. The low bank below a family does not make up for what it loses. With 120 of the 420 Gaussians for each heap it hides 15 % less from above, but 97 % of the banks at 16 km and 80 % at 33 km keep all.

7. **One light for all** (`cloudLight`). Light goes through a few rounds of bounces, each time losing what the substance absorbs. Three rules follow from depth and shape:
   - *Thin:* later rounds count for as much as there is to bounce on, 1 - exp(-1.5 depth).
   - *A thick sheet:* light cannot leave at the sides, so the share that comes through is 1 / (1 + .75 (1 - g) depth).
   - *Cumulus and towers* keep the rule they had. Deep inside, the depth toward the sun is that of a coarse level of the shadow map, since light that has bounced for long comes from all around. Looked up at one point for each piece, it made a storm look like bright and dark balls.

   A scene adds a substance as `(substance rust (scatter ..) (absorb ..) ..)`, with the names that liquids use. `weather-dust.scene` and `weather-smoke.scene` do so.

8. **The shadow map keeps its size and holds two layers.** A cell has three floats, depth, mean place and spread, and a fourth that was free. One mean for a cumulus and a cirrus would spread the shade over the clear air between them. So cumulus and towers keep the three, and the sheets share the fourth: 10 bits for depth, 10 for height, 12 for spread. Both lie in the same cell, so there is no second look-up. A coarse level of the heaps, 256 cells wide, takes 1 MB.

9. **A scene asks for weather by name,** `(planet (weather warm-front))`. The sky is turned until the best example is above the start, and `(weather today)`, or no name, keeps the present sky. `(cover 0.6)` sets how much of the planet clouds cover. Seven scenes look for faults of the renderer:

   | Name | View that is hard to draw |
   | --- | --- |
   | `fair` | A deck of cumulus from below, from above, and through one |
   | `warm-front` | The edge of the veil across a mirror, later a lake, and thin ice before the sun |
   | `overcast` | A dark base above bright ground |
   | `thunderstorm` | Towers under their anvils in a low sun |
   | `thunderstorm`, in `weather-storm-line.scene` | The same line from behind at sunset |
   | `storm` | Towers of a tropical storm below its shield |
   | `wisps` | High cirrus at sunset, lit from below |

Sources, and what was chosen by eye, are on [a page of figures](../cloud-figures.md).

## Limits

At 1920 x 1200 on the 7900 XTX: 2 ms more per frame than today in the worst sky, 15 % more Gaussians in the usual ones, no more video memory than today's buffers, and 1.5 times today's time for a tile. Cumulus looks as today, within noise.

## Cost, 24 December 2026

Radeon RX 7900 XTX, 1833 x 997 pixels, Gaussians fixed at .60 pixels, two runs of each sky in turns with one camera, median frame time on the card.

| View | New sky | `today` | More, as measured | More, at one clock | Gaussians |
| --- | --- | --- | --- | --- | --- |
| Tropical storm | 10.3 ms | 8.3 ms | 1.9 | 4.5 | 2.00 M, 40 % more |
| `storm-front` | 9.3 ms | 7.1 ms | 2.2 to 2.3 | 2.0 to 2.2 | 1.20 M, 58 % more |
| Near a line of storms | 7.9 ms | 6.6 ms | 1.3 | .9 to 1.0 | .71 M, 31 % more |
| `fair` | 10.9 ms | 10.1 ms | .5 to .8 | 1.0 to 1.5 | 2.58 M, 18 % more |

The card runs faster when it has more to do, some 1,800 MHz in place of 1,450, which hides part of the cost of the tropical storm. The column for one clock scales by the pass that lights the air, whose work hardly depends on the clouds, so it is an estimate.

The limit of 2 ms does not hold for the tropical storm and for `storm-front`. All of the difference is in the draw, and most of that is cloud nobody sees: in the tropical storm a pixel gets some 170 to 220 layers, and about 45 would do. Drawing from front to back and skipping closed pixels is work of its own.

An attempt to let clouds hide what lies behind them by the depth of the last frame, as forest does, was measured and is not part of this. It saves .7 to 1.2 ms at the storm front, but costs .7 ms in today's sky, and in a fast turn dark holes open where a cloud uncovers something. The last frame knows what was closed from where the camera stood then. When it turns by three degrees within a frame, an outline moves by some 65 pixels, and what comes out behind it was not drawn, since it was hidden a frame ago.

Memory on the card stays the same, 5,220 MiB in both skies.

## Evidence, 24 December 2026

Fourteen injected faults, such as warm and cold fronts swapped, each failed their check in `tests/kinds.cpp`.

- In the middle latitudes 98 % of the storms stand within 250 km of a front or in a group of three.
- On all 21 straight paths into the cold air, nimbostratus, altostratus, cirrostratus and cirrus follow each other, about 220, 530, 800 and 1,110 km from the front.
- Of the fronts to the east of a low, 68 % are warm in the north and 81 % in the south, and of those toward the equator and the west 31 and 13 %. An earlier form of this check passed for a sky mirrored from east to west, since its own compass was mirrored too. The test now compares its east with the way the planet turns.
- The share of the sky of each kind lies within 25 % of what satellites find over land, and over sea when all is sea.
- All clouds cover 60 %, against [66.7 %](https://isccp.giss.nasa.gov/analysis/climanal1.html) on Earth and 50 % in today's sky.
- Worker threads make the tiles, no frame waits for them. On a busy machine a tile with storms takes 75 to 100 ms at 16 km, 28 at 33 km, 10 at 66 km and 2 at 131 km. It holds 53,000 to 57,000 Gaussians on average at 16 km, 38,000 to 39,000 at 33 km and 11,000 to 12,000 at 66 km.
- The sky without a name has the same single clouds, covers and models as before, which a checksum holds with GCC and Clang.

## Left out for now

Known limits of what is built. All but the last show in pictures.

- **The wall around the eye.** The eye of a tropical storm is a hole in the shield with single towers around it, where a real one has a closed ring.
- **Rain that one sees fall.** Curtains below a storm are drawn, but nothing falls and nothing gets wet.
- **Weather that travels.** Lows and fronts stand still in the sky, which drifts as a whole. Each sheet would need its own wind.
- **Rain on high ground.** Where rain or a low sheet reaches the ground, stripes show, most likely since each wide Gaussian is cut off at the depth of its middle.
- **Storms at the edge of the shadow map.** The map of the clouds' shadows reaches 50 km to each side of the light. Low sun and a storm beyond that make a tower as bright as its anvil. With 80 km it is dark, as it should be, but a wider map has coarser cells.
- **Very close up** the bubbles of a storm are large and soft.
- **Further kinds:** the species of the WMO, fog as a kind, dry lines, the broad rain behind a line of storms.

## Open questions

- **How much sea?** The rule takes its share around a place, but nothing gives it one yet. The same goes for the dew point, which would set the base of cumulus.
