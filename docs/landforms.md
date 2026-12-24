# Continents and seas on a planet

[![A coast from 300 m up: grassland with single trees on the right, and on the left a sea that goes from pale green at the shore to dark blue](media/continents-coast.png)](media/continents-coast.png)

[continents.scene](../scenes/planet/continents.scene) opens a planet with continents, ocean floors and coasts. It starts in a valley on dry land.

```sh
./build/ray --view --scene scenes/planet/continents.scene
```

**K** goes to a coast at eye height, 1,700 km away, **O** to a height of 5,000 km, and **Home** back to the start. **F7** walks or flies, as on the [other planets](planet.md#controls).

## What a scene can say

```lisp
(planet (seed 1) (landforms plates (count 12) (seed 4)) (sea 0.71 water))
```

| Word | Range | Without it |
| --- | --- | --- |
| `seed` of the planet | Whole number from 0 to 1,000,000,000 | Required |
| `landforms` | `noise` or `plates` | `noise`, the land of the other scenes |
| `count` of plates | Whole number from 3 to 16 | The seed of the plates gives 9 to 14 |
| `seed` of plates | Whole number from 0 to 1,000,000,000 | The seed of the planet |
| `sea`, the share of the surface under water | 0 to 0.95 | 0.71 with `plates` and 0 with `noise` |

The last word of `sea` names the liquid. It may be left out and then means water, and for now no other liquid is accepted.

The 0.71 is the share of the Earth. For planets with plates it is a working assumption, set in `landformsKinds()` in [landforms.h](../src/parametric/land/landforms.h). A planet that sets only its seed keeps its ground, plants and clouds to the last bit.

A value out of range stops the scene with a message such as `Line 7: count of plates takes a whole number from 3 to 16, not 40`. If the line is in an included file, the message starts with the name of that file.

An [address](scene-controls.md#places-on-a-planet) names the planet with all that differs from the defaults, for example `3-plates-count12-sea0.6@43.7,-10.04,500`. So an address from one planet does not open on another with the same seed.

## Where the parts are

- **The source of landforms** answers one question: for a place, its height above the level of the coasts in meters, how mountainous it is, how worn, and how much fine detail it has, the last three from 0 to 1. [plates.cpp](../src/parametric/land/plates.cpp) is one source. The planet asks through the class `Landforms` and does not know what is behind it.
- **The planet** adds everything finer than a few kilometers, finds the level of the sea for the share, and finds the start. `planetOf()` makes it from the description in the scene.
- **The viewer** gets that description and asks for tiles. It contains no word about plates.

To add a source, add a line to `landformsKinds()` with its parameters and make it in `planetOf()`, which refuses a name that it does not know. The loader and [worldmap](../tools/worldmap/README.md) read names, parameters, ranges and the usual share of sea from that list.

The numbers in `plates.cpp` are of two kinds. The depths of floors, ridges and shelves and the height of continents follow means of the Earth roughly. The widths, and how high mountains and island arcs rise, were chosen by eye until the planets met the limits in [tests/landforms.cpp](../tests/landforms.cpp).

## The start

`Planet::home()` looks for the floor of a valley outside of the tropics and the polar circles, with a ridge near by. If there is none, it takes dry land about 200 m above the sea. A source can also name its own start. The fair weather of the sky moves to that place.

## The sea

The sea is a level surface at one height above the ball. Its color goes from pale green to dark blue with depth, by a factor of e for each 12 m. The colors were chosen by eye. There are no waves, no reflections and nothing to see below the surface, and the walker walks on it.

The surface is part of the tiles of ground. Where the ground lies below the sea, `Planet::surface()` lifts it to that level, and `Planet::ground()` still gives the ground itself.

## What it costs

Measured on 23 December 2026 on a Ryzen 9 with 32 threads and a Radeon RX 7900 XTX, 1833 × 997 pixels, while other programs kept the processor busy at a load of 7 to 14. Seed 1, two runs each in the order today's planet, plates, plates, today's planet. A figure is the median of six readings in one run. The heights are those above the start.

| GPU time of a frame, ms | Today's planet | With plates and sea |
| --- | ---: | ---: |
| 900 m | 9.9 and 10.0 | 10.7 and 10.1 |
| 20 km | 9.8 and 11.6 | 11.3 and 11.6 |
| 5,000 km, before coasts had finer tiles | 8.2 and 7.8 | 7.8 and 7.3 |
| The coast of the scene, at eye height | | 16.0 and 15.1 |

The two runs of one planet differ by up to 1.8 ms, more than the two planets do, so no difference shows. The coast has no counterpart on today's planet.

The start takes about 0.7 s longer. The plates, the level of the sea and the search for a start take 0.65 to 0.76 s together, and today's planet needs next to nothing for them. The ground of a tile takes 3.5 ms with plates and 3.8 ms without, on one thread.

### Coasts from orbit

The outline of a coast is the main thing one sees from orbit, and it needs finer tiles than the land beside it. A tile of 33 km or more that lies partly under water splits until its cells are at most 2 pixels wide. All other tiles split by their distance alone. GPU time of a frame on the same machine, two runs each, at a load of 4 to 10:

| Cells of a coast | Tiles at 5,000 km | GPU time at 5,000 km, ms | Tiles at 400 km | GPU time at 400 km, ms |
| --- | ---: | ---: | ---: | ---: |
| No rule of their own | 36 | 7.4 and 7.3 | 182 | 8.6 and 8.6 |
| Up to 4 pixels | 118 | 7.8 and 7.6 | 333 | 8.5 and 8.2 |
| Up to 2 pixels, the default | 320 | 8.2 and 8.1 | 725 | 8.7 and 8.4 |

`RAY_COAST_PIXELS` in the environment sets another width. Deciding between land and sea for each pixel would not help, because cells of 33 km hold no finer shape of the coast to decide by.

Where tiles of two sizes meet, the finer one shows ridges and drowned valleys that the coarser one leaves out, so a patch of land can look richer than what is around it. Tiles also differ in color along a shared edge, since each takes the mean color of its own cells. From orbit that can show as a faint straight line inside a continent. It is no gap.

## Climate

The rule in [climate.h](../src/parametric/land/climate.h) works out warmth and rain for the [map of climates](../tools/worldmap/README.md). Nothing in the viewer reads it, so forest grows at every latitude.

Judged by the share of arid land, the first version of the rule was too dry near the equator and too wet from 30 degrees on. These are two causes.

- **Near the equator the rain was too low,** 735 mm a year on land from 0 to 10 degrees where 1,859 mm are measured. That version knew only wind along a circle of latitude, so air dried out over land at every latitude alike.
- **From 30 degrees on the rain is not too high.** From 40 to 50 degrees it is 570 mm where 632 are measured. With the measured rain in its place, still only 11 % of that land comes out arid and not 43 %. What remains is warmth, because by the definition of Köppen cold land needs less rain. The rule gives London 2 degrees Celsius and Moscow -1, which is 6 to 9 degrees too cold. If all land were 6 degrees warmer, 30 % would be arid from 40 to 50 degrees and not 15 %. A measured map of warmth would settle how much of the rest it explains. The curve of warmth is unchanged.

The second version adds one mechanism, the vapor that the Hadley cells carry along the meridian, after [Siler, Roe and Armour 2018](https://doi.org/10.1175/JCLI-D-18-0081.1), equations 2 and 4 to 9, with their constants. The cells bring rain to a belt that ends 8.5 degrees from the equator on both sides, and take vapor away from there to about 30 degrees. No number was fitted to the map of climates.

### Comparison with the Earth

The rule gets the heights and coasts of the Earth from the ETOPO relief of NOAA, as means over a quarter of a degree, where land is all that lies above 0 m. The version of ETOPO was not noted. It then works out a climate and its class for each cell of half a degree. Two data sets stand for the measured Earth: the classes of [Beck and others 2018](https://doi.org/10.1038/sdata.2018.214), present day, half a degree, and the rain of the [Global Precipitation Climatology Project](https://psl.noaa.gov/data/gridded/data.gpcp.html), version 2.3, monthly means of 1991 to 2020 in cells of 2.5 degrees. Shares are of the area of the land that both the relief and Beck's map know. None of these files is in the repository. With the relief as a [map file](../tools/worldmap/README.md#a-map-from-another-tool), `worldmap sheet.png --heights earth.map` gives the shares of the second table to within half a point, since it looks at other cells.

Arid land in percent, both hemispheres together:

| Latitude, degrees | Measured | First version | With Hadley cells |
| --- | ---: | ---: | ---: |
| 0 to 10 | 10 | 62 | 21 |
| 10 to 20 | 45 | 75 | 88 |
| 20 to 30 | 68 | 80 | 88 |
| 30 to 40 | 53 | 41 | 44 |
| 40 to 50 | 43 | 15 | 15 |
| 50 to 60 | 7 | 2 | 2 |

| Share of the land, % | Tropical | Arid | Temperate | Cold | Polar | Same group as measured |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| [Peel and others 2007](https://hess.copernicus.org/articles/11/1633/2007/hess-11-1633-2007.pdf) | 19.0 | 30.2 | 13.4 | 24.6 | 12.8 | |
| First version | 5.8 | 39.9 | 8.9 | 24.3 | 21.2 | 57 % |
| With Hadley cells | 10.7 | 37.8 | 6.5 | 24.0 | 21.0 | 62 % |

### Known limit: land from 10 to 30 degrees is too dry

This error comes from the rain and not from the share of sea, since the comparison uses the heights and coasts of the Earth. On land from 10 to 20 degrees the rule gives 237 mm a year where 954 are measured, and 217 where 601 are measured from 20 to 30 degrees. With the measured rain in place of its own, the rule finds 31 and 57 % arid land where 45 and 68 are measured. So 11 to 14 points have other causes, among them the warmth, the seasons and the cells of 2.5 degrees of the measured rain.

The published cells are a mean of the year. On the Earth the wet belt moves toward the summer hemisphere. We tried that shift alone, by 6.25 degrees to each side, half of the way from 5.3° S to 7.2° N in [Donohoe and others 2013](https://dspace.mit.edu/handle/1721.1/85073). It lowers arid land from 88 to 84 % between 10 and 20 degrees and changes nothing from 20 to 30, so it is not in the code. What is still missing is probably the monsoon, wind from the sea that land draws in as it warms up in summer. The rule has no such wind.

The curve of warmth is steeper near the equator than the measured one, so the cells also come out too strong: 2,900 mm a year at the equator itself. The rule caps this at the rain over the sea.

On planets with plates the tropical share grows from 8 to 10 % of the land to 14 to 17 % (seeds 1 to 3, 71 % sea), and the arid share falls by 2 to 5 points. A planet without a sea keeps its climate, because the cells carry the vapor of seas.
