# ADR-025: Clouds of all kinds, in sheets that follow the weather

> Working draft. Points 1 to 3 exist, with tests and maps, and nothing draws them yet. The rest is a plan. No GPU was used.

Status: Draft
Date: 2026-12-23
Deciders: @aaron
Related: [ADR-015](ADR-015-splat-levels-for-distant-copies.md), [ADR-018](ADR-018-a-planet-of-tiles.md), and on their own branches ADR-021 (liquids) and ADR-023 (layers of a generated world)
Reversibility: reversible, today's sky stays in the code and its clouds are the same to the last bit

## Context

The planet has one layer of cumulus and flat clouds everywhere. Real kinds differ in height and size, and come in company: cirrus announces a warm front, cumulus sits below the lid of a high.

`weather.cpp` already moves the air of the planet past jets, lows and highs, so it knows where cold air meets warm air.

## Proposed decision

1. **The front decides.** `kinds.cpp` finds the line where cold and warm air meet and gives each place its distance from it, the side, and whether warm or cold air is moving in there. That follows from the wind across the line. With latitude, lows, highs and tropical storms, this gives ten states of the weather, which blend into each other.

2. **A state has a list of kinds,** as shares of the sky, under the names of the [WMO](https://cloudatlas.wmo.int/en/cloud-classification-summary.html):

   | State | What it brings |
   | --- | --- |
   | High, and fair weather at the start | Few cumulus under a low lid, stratocumulus, thin cirrus |
   | Trades | Cumulus under the trade inversion, cirrus from elsewhere |
   | Tropics | Cumulonimbus, cirrus and cirrostratus from their anvils, altocumulus |
   | Polar | Altostratus, stratocumulus, stratus |
   | Warm front, from far to near | Cirrus, cirrostratus, altostratus, nimbostratus with stratus below |
   | Warm sector | Stratocumulus, altocumulus, some cumulus |
   | Cold front, about 200 km wide | Cumulonimbus, altostratus, cirrostratus |
   | Showers in the cold air behind it | Open cells of cumulus and stratocumulus |
   | Low | Nimbostratus and altostratus, wound up |
   | Tropical storm | Ring of cumulonimbus around an eye, arms, a shield of cirrostratus and cirrus |

3. **Three sheets and the towers through them.** Each sheet has noise of its own, and at one place it has one kind. The upper sheet is drawn out along the way its air has come, the middle one in part, and the lower one makes cells and patches. All sheets ask the same state, which is what couples them. Cumulus of a region shares one base and one lid. Nimbostratus and towers leave no room for heaps in the same place.

4. **Each sheet moves with its own wind,** by one more frame like that of ADR-018: about 1, 1.5 and 2.5 times the wind of the scene. The state moves with the lower sheet. Tiles of the others are made again when they have slid 20 km against it, after some 25 minutes.

5. **Models near, cells far, one Gaussian for what a pixel can show.**
   - *Veils* (cirrostratus, altostratus, nimbostratus, stratus): one wide flat Gaussian for each cell. Cells of the upper two sheets are twice as wide as those of the lower one and never below 1 km, since their noise ends at some kilometers.
   - *Cirrus*: eight models of a hook with a trail 5 to 20 km long, from a few hundred thin Gaussians.
   - *Altocumulus, cirrocumulus, stratocumulus*: patches of small rolls or cells. The atlas gives their width as seen from the ground: [1 to 5 degrees, below 1, and above 5](https://cloudatlas.wmo.int/en/clouds-genera-altocumulus.html).
   - *Cumulus*: the 19 models of today, scaled to end at the lid.
   - *Cumulonimbus*: three or four models 10 to 40 km wide with an anvil, placed from tiles of 33 km. Real anvils can reach [100 km by 300 km](https://www.eoas.ubc.ca/books/Practical_Meteorology/mse3/Ch14-Tstorms.pdf), and the cirrostratus of the sheet stands for the rest.

   Levels merge as in ADR-015. A near and a far level hide the same share of the sky, which the tests of today's sky already measure.

6. **Two cures for light,** found by reading `cloudLight`, not by pictures yet:
   - *Thin ice clouds come out too bright.* The loop adds light that bounced several times at full strength, however thin the cloud. Each further round gets a factor 1 - exp(-depth), with the depth of the whole cloud, which the map already holds. Ice also gets a phase function of its own.
   - *Thick clouds are too light below.* Light from the sky reaches full strength 900 m above the base, also with 8 km of cloud on top. It becomes 1 / (1 + .75 (1 - g) depth), the share that passes a thick layer without absorption, with the depth above from the same map.

   Neither needs another read of memory. `cloudsAlong`, which mirrors use, stops 2.6 km above the base and needs a second span. Halos are later work.

7. **The shadow map keeps its size and holds two layers.** A cell has four floats: depth, mean place, spread, and one that is nearly unused. One mean for a cumulus at 2 km and a cirrus at 9 km spreads the shade over the clear air between them. As eight half floats the same cell holds those three numbers for the lower sheet with the towers, and for the two sheets above. Rays of sunlight go through both at the same cell, so there is no second look-up. The upper sheets drift against the map until it is drawn anew, by up to 1.5 km. Their soft shadows should hide that.

8. **A scene can ask for weather by name:** `(planet (seed 1) (weather warm-front))`. The sky is turned around the ball until the best example of that state is above the start. `(weather today)` keeps the present sky.

## Where the numbers come from

| What | Value | Source |
| --- | --- | --- |
| Bases of high, middle and low clouds, km | Polar 3 to 8, 2 to 4, below 2. Temperate 5 to 13, 2 to 7, below 2. Tropical 6 to 18, 2 to 8, below 2 | [WMO](https://cloudatlas.wmo.int/en/some-useful-concepts-levels.html) |
| Top of the weather, km | 8, 11, 18 from pole to tropics | [Stull](https://www.eoas.ubc.ca/books/Practical_Meteorology/prmet102/Ch06-clouds-v102b.pdf), table 6-1 |
| Slope of a warm front | 1 in 150 here. Sources give 1 in 200 and 1 in 300 | [Wikipedia](https://en.wikipedia.org/wiki/Warm_front), [Stull](https://www.eoas.ubc.ca/books/Practical_Meteorology/mse3/Ch12-Fronts.pdf) |
| Lid over the trades, km | .5 to 2 above the sea | [AMS](https://glossary.ametsoc.org/wiki/Trade_inversion) |
| Open and closed cells, km | 10 to 100 | Stull, chapter 6 |
| Limits of optical depth | 3.6 between thin and medium, 23 to thick | [ISCCP](https://isccp.giss.nasa.gov/analysis/climanal7.html) |
| Share of each kind | See below | [Li and others 2015](https://doi.org/10.5194/acp-15-519-2015), tables 1 and 2 |
| Kinds by latitude | See the test | [Warren and others 1988](https://www.osti.gov/servlets/purl/5415329), figure 11 |

No source read gives the distances ahead of a warm front in km. They follow from the slope and the heights. Depths, and the shares in each state, are choices, set so that the sums fit.

## Evidence, 23 December 2026

`tests/kinds.cpp` takes 4 to 14 seconds. Thirteen planted faults, such as warm and cold fronts swapped, each failed the check meant for them.

- On all 30 straight paths into the cold air, nimbostratus, altostratus, cirrostratus and cirrus follow each other, with their middles 210, 560, 810 and 1,160 km from the front. 234 more met a second front and were left out.
- Shares of the sky, in percent, here and over land by satellite: high clouds 27 and 26, altostratus 12 and 14, altocumulus 11 and 13, stratus with stratocumulus 14 and 14, cumulus 9 and 7, nimbostratus 5 and 6, cumulonimbus 1 and 1. Over the ocean the satellites find 34 of stratus with stratocumulus.
- All clouds cover 60 %, against 50 % in today's sky.
- Far from the camera, usual skies take .93 times as many Gaussians as today, by a count on the processor. Near clouds do not exist yet.
- One place takes 1.3 to 1.7 times as long to work out as today, on a busy machine. The time for a tile is not known yet.

## Open questions

- **Land or sea?** The shares are those over land, because there is no sea yet. With one, wet places should get the lower sheets of the ocean.
- **May clouds cover 60 %?** That is nearer the Earth, and darker on the ground.
- **Does a tile take less than 1.5 times as long as today?** If not, it can ask for the state on a coarse grid.

## Alternatives set aside

- **Independent layers of noise,** one for each height. It mixes kinds that never meet.
- **A real simulation of the air.** Far more work before the first picture, for fronts that the flow already gives.
