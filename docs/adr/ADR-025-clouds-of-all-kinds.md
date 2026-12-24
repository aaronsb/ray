# ADR-025: Clouds of all kinds, in sheets that follow the weather

> Working draft. Points 1 to 3 exist, with tests and maps, and nothing draws them yet. The rest is a plan. No GPU was used.

Status: Draft
Date: 2026-12-23
Deciders: @aaron
Related: [ADR-015](ADR-015-splat-levels-for-distant-copies.md), [ADR-018](ADR-018-a-planet-of-tiles.md), and on their own branches ADR-020 (what is Ray and what is not) and ADR-023 (layers of a generated world)
Reversibility: reversible, today's sky stays in the code, the same to the last bit

## Context

The planet has cumulus everywhere. Real kinds come in company: cirrus announces a warm front, cumulus sits below the lid of a high.

`weather.cpp` already moves the air of the planet past jets, lows and highs, so it knows where cold air meets warm air.

## What a generator hands over

Ray draws the clouds it is given. Which clouds stand where is the answer of a generator, and ours, points 1 to 4, is a simple stand-in with just enough weather for every kind of sky.

For any place and width of cell it hands over **a list of layers**, of any length. Each has a kind, which selects its models, the share of the sky it covers, base and top in meters, an optical depth, and later its wind and what it is made of: color and how it scatters. The engine, points 5 to 7, asks for nothing else.

A gas giant is meant to use the same list, with haze for a bottom. Heights and depths of the Earth stand in one place in `kinds.cpp`, while radius, spin and jets are still constants elsewhere.

## Proposed decision

1. **The front decides.** `kinds.cpp` finds the line where cold and warm air meet. Each place has a distance from it and a side, and the wind across the line tells whether warm or cold air is moving in. With latitude, lows, highs and tropical storms, this gives ten states of the weather, which blend into each other. Where a front changes its kind, the border in the air behind bends with the wind.

2. **A state has a list of kinds,** as shares of the sky, under the names of the [WMO](https://cloudatlas.wmo.int/en/cloud-classification-summary.html):

   | State | What it brings |
   | --- | --- |
   | High, also at the start | Few cumulus under a low lid, stratocumulus, thin cirrus |
   | Trades | Cumulus under the trade inversion, cirrus from elsewhere |
   | Tropics | Cumulonimbus, cirrus and cirrostratus from their anvils, altocumulus |
   | Polar | Altostratus, stratocumulus, stratus |
   | Warm front, from far to near | Cirrus, cirrostratus, altostratus, nimbostratus with stratus below |
   | Warm sector | Stratocumulus, altocumulus, some cumulus |
   | Cold front | Cumulonimbus, altostratus, cirrostratus |
   | Showers in the cold air behind it | Open cells of cumulus and stratocumulus |
   | Low | Nimbostratus and altostratus, wound up |
   | Tropical storm | Cumulonimbus around an eye and in arms, a shield of cirrostratus and cirrus |

3. **Three sheets and the towers through them.** Each sheet has noise of its own, and at one place it has one kind. The upper one is drawn out along the way its air has come, the lower one makes cells and patches. All ask the same state, which couples them. Independent noise would mix kinds that never meet. Cumulus of a region shares one base and one lid. Nimbostratus and towers leave no room for heaps.

4. **Each sheet moves with its own wind,** by one more frame like that of ADR-018: about 1, 1.5 and 2.5 times the wind of the scene. The state moves with the lower sheet, and tiles of the others are made again when they have slid 20 km against it, after some 25 minutes.

5. **Models near, cells far, one Gaussian for what a pixel can show.**
   - *Veils* (cirrostratus, altostratus, nimbostratus, stratus): one wide flat Gaussian for each cell. In the upper two sheets a cell is twice as wide, and never below 1 km, since their noise ends there.
   - *Cirrus*: eight models of a hook with a trail 5 to 20 km long, from a few hundred thin Gaussians.
   - *Altocumulus, cirrocumulus, stratocumulus*: patches of small rolls or cells, which look [1 to 5 degrees, below 1, and above 5 wide](https://cloudatlas.wmo.int/en/clouds-genera-altocumulus.html).
   - *Cumulus*: the 19 models of today, scaled to end at the lid.
   - *Cumulonimbus*: three or four models 10 to 40 km wide with an anvil, placed from tiles of 33 km. The sheet of cirrostratus stands for longer anvils.

   Levels merge as in ADR-015, and each hides the same share of the sky.

6. **Two cures for light,** found by reading `cloudLight`, not by pictures yet:
   - *Thin ice clouds come out too bright.* The loop adds light that bounced several times, however thin the cloud. Each further round gets a factor 1 - exp(-depth), with the depth from the map. Ice also gets a phase function of its own.
   - *Thick clouds are too light below.* Light from the sky reaches full strength 900 m above the base, also below 8 km of cloud. It becomes 1 / (1 + .75 (1 - g) depth), the share that passes a thick layer, with the depth above from the same map.

   `cloudsAlong`, which mirrors use, stops 2.6 km above the base and needs a second span. Halos are later work.

7. **The shadow map keeps its size and holds two layers.** A cell has four floats: depth, mean place, spread, and one that is nearly unused. One mean for a cumulus at 2 km and a cirrus at 9 km spreads the shade over the clear air between them. As eight half floats, a cell holds the three numbers twice: for all low layers with the towers, and for all high ones. A ray of sunlight crosses both in the same cell, so there is no second look-up. High layers drift against the map by up to 1.5 km until it is drawn anew.

8. **A scene asks for weather by name,** `(planet (seed 1) (weather warm-front))`. The sky is turned until the best example is above the start, and `(weather today)` keeps the present sky. Six scenes look for faults of the renderer:

   | Name | View that is hard to draw |
   | --- | --- |
   | `fair` | A deck of cumulus from just below and just above, and a flight through one |
   | `warm-front` | The edge of the veil across a mirror, later a lake, and thin ice before the sun |
   | `overcast` | A dark base above bright ground |
   | `thunderstorm` | A tower lit from the side at sunset |
   | `storm` | The whole spiral from orbit, down to the eye |
   | `wisps` | High cirrus at sunset, lit from below |

## Where the numbers come from

| What | Value | Source |
| --- | --- | --- |
| Bases of high and middle clouds, km | Polar 3 to 8 and 2 to 4, temperate 5 to 13 and 2 to 7, tropical 6 to 18 and 2 to 8 | [WMO](https://cloudatlas.wmo.int/en/some-useful-concepts-levels.html) |
| Top of the weather, km | 8 at the poles, 18 in the tropics | [Stull](https://www.eoas.ubc.ca/books/Practical_Meteorology/prmet102/Ch06-clouds-v102b.pdf), table 6-1 |
| Slope of a warm front | 1 in 150 here, 1 in 200 and 1 in 300 in sources | [Wikipedia](https://en.wikipedia.org/wiki/Warm_front), [Stull](https://www.eoas.ubc.ca/books/Practical_Meteorology/mse3/Ch12-Fronts.pdf) |
| Optical depth | Thin below 3.6, thick above 23 | [ISCCP](https://isccp.giss.nasa.gov/analysis/climanal7.html) |
| Share of each kind | See below | [Li and others 2015](https://doi.org/10.5194/acp-15-519-2015), tables 1 and 2 |
| Kinds by latitude, from ships | In the test | [Warren and others 1988](https://www.osti.gov/servlets/purl/5415329), figure 11 |

**Chosen by eye:** the optical depth of each kind, the width of a cold front, the distances ahead of a warm front, and the shares in each state, set so that the sums fit.

## Evidence, 23 December 2026

Fourteen planted faults, such as warm and cold fronts swapped, each failed their check in `tests/kinds.cpp`.

- On all 27 straight paths into the cold air, nimbostratus, altostratus, cirrostratus and cirrus follow each other, about 210, 560, 810 and 1,160 km from the front. Another 236 met a second front and do not count.
- Shares of the sky, in percent, here and over land by satellite: high clouds 27 and 26, altostratus 12 and 14, altocumulus 11 and 13, stratus and stratocumulus 14 and 14, cumulus 9 and 7, nimbostratus 5 and 6, cumulonimbus 1 and 1.
- By latitude the test compares with ships on the ocean, September to November, read off a figure by eye. Two gaps stay on purpose. Stratus and stratocumulus at 60 degrees south cover 15 % against 62, since they are clouds of the sea (satellites: 14 over land, 34 over ocean). High clouds at the equator cover 45 % against 12, since ships only see what lower clouds leave open. Satellites find cirrus up to [70 % of the time](https://espo.nasa.gov/oib/node/16300) near the tropics, between 100 and 180 degrees east.
- All clouds cover 60 %. ISCCP finds [66.7 %](https://isccp.giss.nasa.gov/analysis/climanal1.html), and today's sky has 50 %.
- Far from the camera, usual skies take as many Gaussians as today, by an estimate, near clouds not counted.
- One place takes 1.3 to 1.7 times as long as today. The time for a tile is not known yet.

## Open questions

- **Land or sea?** With a sea, wet places should get the low clouds of the ocean.
- **Is a tile too slow?** It could ask for the state on a coarse grid.
