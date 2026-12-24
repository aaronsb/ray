# ADR-025: Clouds of all kinds, in sheets that follow the weather

> Working draft. All but point 5 is built and tested on the processor. No picture from the graphics card has been judged yet, and no time measured.

Status: Draft
Date: 2026-12-23
Deciders: @aaron
Related: [ADR-015](ADR-015-splat-levels-for-distant-copies.md), [ADR-018](ADR-018-a-planet-of-tiles.md), and on their own branches ADR-020 (what is Ray and what is not) and ADR-023 (layers of a generated world)
Reversibility: reversible, today's sky stays in the code, the same to the last bit

## What a cloud is

A cloud is matter in suspension: small particles held in a carrier. Drops, ice, dust, smoke and ash are the same thing to Ray, and so is haze in a nave. Four things describe it, and all are data:

- **A substance,** a row of numbers: light scattered and absorbed for each unit of depth in three colors, a lobe forward and one back with their mix, and light of its own.
- **How much,** as an optical depth.
- **A shape and a motion,** such as a heap that rolls or a wide sheet.
- **A place,** which a generator decides, by rules that Ray never asks for.

No code or shader knows the name of a substance. Thin and thick are no kinds either: one function finds the light from the depth and the shape.

## Context

The planet has cumulus everywhere. Real kinds come in company: cirrus announces a warm front, cumulus sits below the lid of a high. `weather.cpp` already moves the air of the planet past jets, lows and highs, so it knows where cold air meets warm air.

## What a generator hands over

Which clouds stand where is the answer of a generator. Ours, points 1 to 5, is a simple stand-in with just enough weather for every kind of sky.

For any place and width of cell it hands over **a list of layers**, of any length. Each has a kind, which selects its shapes, the name of its substance, the share of the sky it covers, base and top in meters, an optical depth, and later its wind. The engine, points 6 to 8, asks for nothing else.

A gas giant is meant to use the same list, with haze for a bottom. Heights and depths of the Earth stand in one place in `kinds.cpp`; radius, spin and jets are still constants elsewhere.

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

4. **Storms are the output of a whole front** (`storms.cpp`). First the front, then lines along it, most of them 70 km ahead in the warm air, with gaps where lift or moisture is weak. Then the cells, 12 to 24 km apart, new ones at the end that faces the wind and old ones behind, since cold air that flows out of an old storm lifts the air beside it. Elsewhere there are loose groups, and clusters in the tropics. Dry lines, where only the moisture differs, are a second kind of border that lifts and are left out.

5. **Each sheet moves with its own wind,** by one more frame like that of ADR-018: about 1, 1.5 and 2.5 times the wind of the scene. The state moves with the lower sheet, and tiles of the others are made again when they have slid 20 km against it, after some 25 minutes.

6. **Shapes near, cells far, one Gaussian for what a pixel can show.** Clouds above the heaps have a quadtree of their own (`high_clouds.cpp`), which knows no weather and asks any source for its layers.
   - *Veils* (cirrostratus, altostratus, nimbostratus, stratus): one wide flat Gaussian for each cell of 1 km and more, since the noise of high sheets ends there.
   - *Cirrus*: tufts of 9 to 17 fibers that fall out of a small head and trail behind it, grown in tiles of 33 km. Wider tiles show flat cells.
   - *Altocumulus, cirrocumulus*: rolls and grains side by side, 340 and 210 m apart. They should look [1 to 5 degrees and below 1 degree wide](https://cloudatlas.wmo.int/en/clouds-genera-altocumulus.html).
   - *Cumulonimbus*: a tower, an anvil and rain on a shared bank of low cloud. The age gives height, anvil, rain, and how much has turned from drops with a hard edge to soft ice.
   - *Cumulus, stratocumulus*: the models of today, scaled to their layer.

   Near and far tiles hide the same share of the sky, which a test measures, also with a source that is no weather.

7. **One light for all** (`cloudLight`). Light goes through a few rounds of bounces, each time losing what the substance absorbs. Three rules follow from depth and shape:
   - *Thin:* later rounds count for as much as there is to bounce on, 1 - exp(-1.5 depth). Before, thin cloud was too bright.
   - *Wide, flat and thick:* light cannot leave at the sides, so the share that comes through is 1 / (1 + .75 (1 - g) depth). Before, rain clouds were lit from 900 m above their base on.
   - *A heap* keeps the rule it had.

   A scene adds a substance as `(material rust (type suspension) (scatter ..) (absorb ..) ..)`, with the names that liquids use. `weather-dust.scene` and `weather-smoke.scene` do so.

8. **The shadow map keeps its size and holds two layers.** A cell has three floats, depth, mean place and spread, and a fourth that was free. One mean for a cumulus and a cirrus would spread the shade over the clear air between them. So heaps and towers keep the three, and the sheets share the fourth: 10 bits for depth, 10 for height, 12 for spread. Both lie in the same cell, so there is no second look-up.

9. **A scene asks for weather by name,** `(planet (weather warm-front))`. The sky is turned until the best example is above the start, and `(weather today)`, or no name, keeps the present sky. `(cover .6)` sets how much of the planet clouds cover. Seven scenes look for faults of the renderer:

   | Name | View that is hard to draw |
   | --- | --- |
   | `fair` | A deck of cumulus from below, from above, and through one |
   | `warm-front` | The edge of the veil across a mirror, later a lake, and thin ice before the sun |
   | `overcast` | A dark base above bright ground |
   | `thunderstorm` | Towers lit by a low sun |
   | the same, `weather-storm-line.scene` | After sunset: tops glow, and their bank lies in the shadow of the Earth |
   | `storm` | The whole spiral from orbit, down to the eye |
   | `wisps` | High cirrus at sunset, lit from below |

Sources, and what was chosen by eye, are on [a page of figures](../cloud-figures.md).

## Limits

At 1920 x 1200 on the 7900 XTX: 2 ms more per frame than today in the worst sky, 15 % more Gaussians in the usual ones, no more video memory than today's buffers, and 1.5 times today's time for a tile. Heaps of water look as today, within noise.

## Evidence, 23 December 2026

Fourteen planted faults, such as warm and cold fronts swapped, each failed their check in `tests/kinds.cpp`.

- On all 27 straight paths into the cold air, nimbostratus, altostratus, cirrostratus and cirrus follow each other, about 210, 560, 810 and 1,160 km from the front. Another 236 met a second front and do not count.
- Shares of the sky, in percent, here and over land by satellite: high clouds 27 and 26, altostratus 12 and 14, altocumulus 11 and 13, stratus and stratocumulus 14 and 14, cumulus 9 and 7, nimbostratus 5 and 6, cumulonimbus 1 and 1.
- All clouds cover 60 %. ISCCP finds [66.7 %](https://isccp.giss.nasa.gov/analysis/climanal1.html), and today's sky has 50 %.
- Far from the camera, usual skies take as many Gaussians as today, by an estimate without near clouds.
- A tile of high clouds takes 1 to 3 ms, and 11 ms at the coarsest levels.

## Open questions

- **How much sea?** The rule takes the share of sea around a place, with factors from satellites. Nothing gives it one yet.
