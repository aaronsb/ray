# ADR-023: Layers of a generated world, and what its things carry

> Working draft from research. Nothing of it is built but a first climate, which nothing reads yet. No GPU was used for it. Tables of figures, sources and names are on a page of their own, [figures for generated worlds](../generated-world.md).

Status: Draft
Date: 2026-12-23
Deciders: @aaron
Related: [ADR-015](ADR-015-splat-levels-for-distant-copies.md), [ADR-017](ADR-017-land-in-tiles-around-the-camera.md), [ADR-018](ADR-018-a-planet-of-tiles.md), and on their own branches ADR-019 (places in nested frames), ADR-020 (scopes), ADR-021 (liquids), ADR-022 (one scheduler for what is kept where), ADR-024 (worlds classified from where one stands)
Reversibility: reversible while the seeds of today keep their picture. Costly once scenes carry specs of their own

## Context

The ground of the planet is one of eleven covers for each cell: soil, four forests, two meadows, a field, two rocks and snow. A rule picks it from height, slope and noise. Then trees come, and the ground does not change with them.

Real ground is mostly what lies on it. Under a fir lie needles, twigs and cones. Below a cliff lies broken rock. In front of a house there is mud, and in a medieval town there is trash. So the things in a world decide what its surfaces look like, and each should bring along what it carries in the real world. What grows at all depends on the climate.

Three words are used below. A **layer** is one step in making the world, such as the height or the trees. A **field** is a number for each cell of a tile, such as how moist the ground is. A **thing** is what gets placed: a tree, a house, a road, a lake.

### What stands in the way today

- **The rules name their things.** Nine kinds of trees and three small plants are lists in `rules.h`, and the code counts on their order.
- **There is no climate and no sea.** Today's heights hold [no ocean basins](../generated-world.md#a-sea), so a sea would only flood plains. A [second source of heights](../generated-world.md#landforms-from-plates) with continents exists on `explore/landforms`, and also takes a map from a file. Forest covers 64 % of the planet between the tropics and 72 % beyond the polar circles (6,000 places, seed 1). It is [the same where 17 mm of rain fall and where 380 do](../generated-world.md#climate), or even more. A graph of modules (ADR-027) would repair this first.
- **The shader guesses the material from the color.** `groundColor` calls a place soil if its color is close to one brown, and rock if it is gray. It strews the same broad leaves of 11 to 16 cm on all soil, also below firs.
- **Towns and lakes are special cases.** `town-land.inc` on `explore/town` lists 658 houses, 43 floors, 35 paved strips and a field that plants should keep out of (commit ae14b4e), and Ray does not read it. The lake on `explore/lake` has its own rule for gravel on its shore.
- **Far ground is grainy.** From cells of 16 m on, the color of a cell is the mean of eight random tries. Against 2,048 tries it is off by 4 to 15 of 255.

## Proposed decision

Ray draws the reality it is given and does not decide what that reality is (ADR-020, "What is Ray and what is not"). Everything in this record belongs to **our own generator**, which is a placeholder: simple on purpose, there so that the engine has something to draw, and meant to be replaced as a whole or layer by layer. It may use nothing that another generator could not use as well, and none of it appears in [what the engine sees](#what-the-engine-sees).

1. **Our world is a list of layers.** Each is a function of place and seed, or a file. It publishes fields and says which ones it reads, and the order follows from that. It may read the layers before it, also beyond the edge of its tile, and never its own neighbor or a later layer.
2. **A layer states its reach,** the distance within which it reads other layers. The cells it reads are no finer than an eighth of it. So it needs about eight cells beyond each edge, whether the reach is 10 m or 500 m.
3. **Climate is an early field.** It holds warmth and rain, and it chooses what grows. Our formulas for it stay simple. On the real heights of the Earth they miss three of five groups of climates by [8 to 13 points](../generated-world.md#climate), so a good climate comes from another tool.
4. **A thing comes with a spec:** what it needs, what room it takes, what it keeps off, how it changes the ground, and what it sheds. The code of the layers reads specs and contains no name of a thing.
5. **Ground is a mix.** Each cell has up to four materials with their shares, in place of one cover.
6. **A body names its substance**, such as silicate or ice, and how it breaks. An asteroid, an ice moon and a slope of broken rock run the same code with other numbers.
7. **Shed pieces are parts of the thing** where its model has them. The width of a pixel decides whether a piece is a shape, a texture, or a color with a spread of slopes.
8. **Names come from science where it has them.** They are labels on values and never the values themselves. The [table of names](../generated-world.md#names) lists nine fields and their systems.

### The layers

| Layer | Reads | Gives |
| --- | --- | --- |
| 1. Body | The scene | Substance, gravity, light, air, turning |
| 2. Height | 1, and level places set by hand | Height, slope |
| 3. Climate | 1, 2 | Warmth and its swing over the year, rain and its season |
| 4. Water | 1 to 3 | Level of lakes, moisture |
| 5. Bare ground | 1 to 4 | Which substance, depth of soil, how much broken rock and how coarse |
| 6. Ways and buildings | 1 to 5, and the scene | Roads, houses, what they level, wear and keep off |
| 7. Large plants | 1 to 6 | Trees, the leaves above a place |
| 8. What was shed | 5 to 7 | Amount of each kind of piece |
| 9. Small plants | 1 to 8 | Grass, ferns, bushes |
| 10. Mix | 4 to 9 | Shares of materials, mean color, spread of slopes |

Each layer is part of a module of ADR-020: height is landforms, bare ground is geology, layers 7 to 9 are vegetation. The order has a limit: trees cannot make soil on which other trees then grow. A simulation over many years can do that ([Cordonnier and others 2017](https://cs.purdue.edu/homes/bbenes/papers/Cordonnier17ToG.pdf)), but then no tile can be made alone.

### What another tool can bring

Any field can come from somewhere else: from other code, or from a file made by a tool that was not written for Ray. The layers after it read it in the same way.

| Field | What is handed over | If nobody brings it |
| --- | --- | --- |
| Height | Meters above the zero level of the body | Flat ground at zero |
| Water | The level of the surface in meters, and the name of the liquid | None |
| Climate | Warmth and rain for each of twelve months, or the four numbers below | One mild climate everywhere |
| Cover | Shares of up to four materials, by name | Bare ground of one material |

The last column is the plain default of ADR-020. Our own layers are one source among others and are used only where the scene names them.

- **A file is a grid with its place.** It states the frame, the corner, the width of a cell, the unit and the value that means "not known".
- **It can be sampled at any size,** as a layer in code can. For wider cells it gives the mean, and for finer ones a smooth surface between its values. It also says how fine its own cells are, so that another layer may add detail below that size, if the scene wants it.
- **Data from outside takes precedence over our own.** A cover from a file replaces the mix of layer 10, and nothing is strewn over it unless the scene asks. Slope is always worked out from the height, so the two cannot disagree.
- **Where the file ends or has no value,** the next source that the scene names is used, or else the default. The author of the world has to hide the seam. The engine only has to show no hole.

### What the engine sees

The engine sends any generator the same query: what lies in this box, down to this size? A box has a frame, a place in doubles and three edges. The result is plain data, a list of pieces. Each has a key, a box, its form (triangles, Gaussians, copies of a shared model, texture pages), materials as numbers, its size in bytes, an estimate of the time to make it, the key of its coarser version, and the keys of its finer parts. A second query returns the light around the box: its sources with place or direction, color and size, the light from beyond the pieces, and what fills the space between, such as air. The generator also names the keys that have changed.

**The first test is a generator of something that is no world,** an endless lattice of glass and lamps, with no ground, no sun and no up. It needs none of the ten layers, and no specs, litter or climate. A lattice splits into eight parts and land into four, so finer parts are a list of keys and no quadtree. The up direction is optional data of the world, for walking and for land.

Light from beyond has to be part of the result, because of [Olbers' paradox](https://math.ucr.edu/home/baez/physics/Relativity/GR/olbers.html): with endless lamps, every line of sight ends on one, so the whole sky is as bright as the surface of a lamp. Added up as points that hide nothing, as Ray adds its lamps, their light has no limit at all. There are three ways out:

| Way | What it costs |
| --- | --- |
| Something between the lamps takes light away | One falling exponential for each ray, and a haze in the picture. Far lamps get dim and not only small |
| A bound on the distance | Next to nothing. Lamps at the bound appear and vanish as the camera moves, so they need a fade, which is the first way with another curve |
| Lamps that thin out faster than one over the distance | Nothing for each ray. The lattice gets a middle and is no longer the same everywhere |

Ray would take the first, absorption. It also bounds what has to be loaded: beyond five times the length in which light falls to a third, less than 1 % is left. With lamps of .1 m radius every 4 m and a length of 100 m, the sky has 5 % of the brightness of a lamp. About 8 million lamps lie within that bound, so they have to be merged with distance, as lamps are today. The generator states the length and the light from beyond, and the engine needs no rule of its own.

**The second test is a real place from a file:** a map of heights, made by tools that were not written for Ray, without a seed and with an edge. It has to pass through the same two queries as our own land. This tests what the lattice cannot, that the ground of somebody else gets water, plants and light as ours does.

Today the engine fails both. `LiveLand` is a part of the renderer, `m_land` appears in 30 lines of `ray_renderer.cpp` and 19 of `splat.cpp`, and seven shader files depend on land or its air.

### Across the border of a tile

Trees of the neighbor drop needles on this tile. There are three cases, by the size of a cell.

- **Fine cells.** The layer of shed pieces reads all trees within its reach from the layer of trees. That makes those trees, and not the neighbor's ground, plants or mesh. They are kept, and the neighbor uses them too. A tree and a piece belong to the cell in which they stand or lie, so none appears twice.
- **Cells about as wide as the reach.** The layer reads how many trees are expected there, with a few cells of margin, and spreads that.
- **Coarse cells.** Pieces stay within the cell. Amount and number of trees multiply.

In 289 tiles around the start, 4.6 % of the cells lie within 12 m of a neighbor's crown and of none of their own. In dense forest it will be more. Making the plants of all eight neighbors each time would take 20 ms beside the 13 ms of a tile. If trees get cells of 32 m with a seed each, a margin of 32 m adds 125 % of the area and not 800 %.

[LayerProcGen](https://runevision.github.io/LayerProcGen/md_ContextualGeneration.html) by Rune Skovbo Johansen rests on the same two ideas, without a view from orbit.

### The mean color from far away

- **Shares add up.** The mean color is the sum of share times color, and nobody has to look at pieces.
- **Overlap does not.** If the areas of fallen pieces come to `a` square meters on each square meter, they hide the share `1 - exp(-a)`. The layer keeps `a`, which adds up, and works out the share last.
- **A border drawn by noise becomes a share.** Where a cell is too wide to show the noise, its spread is known, and the share above a limit is one evaluation of the error function. This would replace the eight tries.
- **Roughness survives as a spread of slopes** for each width of a pixel, as ADR-021 does for waves.

### What fields cost

About eleven fields of one byte take 70 KB a tile in system memory until the mix is made. The mix takes 34 KB a tile in video memory, 52 MB for all 1,536 slots. In the terms of ADR-022, tiles of layers are clean.

### Climate

Four numbers for each place, the mean warmth of a year, its swing, the rain and its season, decide by how well each kind fits what grows there, and [the page of figures](../generated-world.md#climate) has the reasons, the two grasses that test it, a check against the Earth and what it means for bodies without plants or air.

### The spec of a thing

The numbers for height, moisture and room are those of today's code.

```lisp
(thing douglas-fir-old
  (model "models/douglas-fir3.obj")
  (needs (height 560 375) (moisture 0.45 0.30) (slope 0 0.85))
  (room 6.1)
  (keeps-off (r 1.5) small-plants)
  (sheds needles (area 1.7) (years 3.8) (reach 17))
  (sheds cones (count 13) (years 15) (reach 8))
  (leaf-style needles) (bark-style furrowed))

(thing reed-patch
  (needs (above-liquid -0.5 0.5) (flooded 0.8 0.3))
  (patch (r 6) (shoots reed 60)))

(thing house
  (needs (slope 0 0.1) (near road 3 15))
  (levels (margin 1))
  (keeps-off (r 1) plants)
  (sheds mud (wears 2.5) (toward road)))
```

- `needs` has the best value and how far from it a thing still thrives, or for slope and distance the lowest and highest.
- `sheds` says how much a square meter of the thing gives in a year, how many years that lasts, and within which distance nine tenths of it lie.
- Pieces travel in one of three ways: they fall around the thing, roll down the slope until it is too flat, or are carried along a way.
- `keeps-off` and `near` name groups, such as plants or roads. A thing says which groups it belongs to.
- **Three reaches stay apart:** the clearance around the trunk (`keeps-off`), the shade of the crown, and the reach of what is shed. The model gives its crown's radius by height, its base and its leaf area. A low crown shades the grass beyond the trunk and does not shut it out. Light below it is a field, which changes with the leaves of the season.
- **By a shore,** `above-liquid` is the height over the level of the liquid near by, negative below it, and `flooded` is the share of time that a plant stands in it. Neither is the distance to the shore.
- **A patch is a thing of its own,** with a radius and a number of shoots for each square meter. Its seed comes from the cell of its middle, so both sides of a tile border find the same shoots.
- **Every model states the style of its leaves and its bark.** On main the shader guesses the leaf from the proportions of a triangle, which `explore/vegetation` ends for ferns and grass. To the engine a style is a number of a material, as color is.

These points on reaches, shores, patches and styles come from Omar, who works on the vegetation. The figures for reeds are guesses.

For forests such numbers [are published](../generated-world.md#what-a-forest-sheds). Those for houses and streets will be guesses that somebody has to look at. The fir models have sprays of needles that can lie on the ground at no cost. They have no cones, so `plants.py` has to learn to make one.

### A thing, its substance and its finish

A gem of diamond, a lake of water and a cloud of ice are described in the same way. Three questions stay apart:

| Question | Example | Examples of what it states |
| --- | --- | --- |
| What is the thing? | Gem, lake, wall, cloud | Shape and size, and how it moves |
| What is it made of? | Diamond, water, limestone, ice | Index of refraction, dispersion, absorption, scattering, density. A metal has a complex index. |
| How is its surface? | Polished, rough, wet, worn | Roughness, relief, films |

- **Solid, liquid and gas are phases of one substance.** Water, ice and vapor share a name and differ in some numbers. The phase decides how a thing moves, and the light follows the same rules in all three.
- **Turbidity is scattering in the substance,** not a finish. A cloudy diamond scatters inside, a scratched one at its surface, and the two look different.
- **Lakes, clouds and ground name substances already.** On main, a `material` still holds substance and finish together, and its `type` says how the light is worked out. That should follow from the numbers: a substance that lets light in is traced through, and one that scatters much is not. Scenes with `material` keep working.

The same substance takes part in a scene in three ways, and each one is defined by something else:

| Form | Who defines its shape | From what | Water | Limestone |
| --- | --- | --- | --- | --- |
| Closed shape | The scene | Shapes and meshes, which stay as they are | A ball of water, which looks like a ball of glass with the same numbers | A block, a statue |
| Loose or flowing body | The physics module | Its amount, gravity and what holds it. Shape is a result | Water in a glass, a wave in a tray | Gravel poured on a heap, with its angle of rest |
| Surface of a world | The modules for landforms, climate and water | A field over the body: height of the ground, level of a liquid | Sea, lake, river | Cliff, scree, beach |

These are different scopes and different modules. They share the table of substances and nothing else, and the engine gets the same from each: where a surface is, and which substance lies on either side of it. A form may pass to another, as when a wave of a sea fills a glass, and then the amount has to stay the same.

The thing chooses the form, and the substance limits it: water at rest holds no slope, sand holds one up to its angle of rest, granite holds a wall. Physics applies in the second form, and in the first as a rigid body.

**A sea is a basin that is full.** Ground below a level is not enough, since a hollow without a way to the sea stays dry or has a level of its own, as the Caspian and the Dead Sea do. For the ground of a whole body the basins follow from filling hollows up to the lowest point of their rim (depression filling, for example Priority-Flood by Barnes, Lehman and Mulla, 2014). The sea is the basin in which the others drain. Lakes stand at their rim where rain and rivers bring more than evaporates, and below it elsewhere, which the climate decides. A coarse pass over the whole body finds basins and levels once, and tiles refine the shore.

Open: which numbers a substance must have and which are derived, where a mixture such as muddy water stands, and whether one name may cover all phases or each has its own.

### Substances that break

```lisp
(substance scree (of silicate) (sizes 0.02 1) (index 2.5) (rest 34))
(substance ice-blocks (of ice) (sizes 0.5 40) (index 5.1) (rest 34))
```

How many pieces are larger than a given size mostly follows a power of that size, and `index` is the exponent. On four asteroids it is 2.5 to 3.05, and for blocks of ice on Enceladus 5.1 to 6.3 ([sizes and sources](../generated-world.md#sizes-of-fragments)).

Pieces wider than about 8 pixels are shapes, placed as plants are today. Those down to 1 pixel are height, color and roughness in a baked texture. Smaller ones are a mean color and a spread of slopes. With the limit at 8 pixels, pieces from one size to its double that cover the share `c` of the ground come to about `140,000 x c` shapes around the camera, for pebbles as for boulders. At 5 % for each step that is 7,000 a step, a sixth of them in view.

### By hand

- **Things** go into layer 6 with their specs, so the ground, the plants and the litter follow. `(place house (at 976 -954))` levels its floor and keeps trees out, which is what `town-land.inc` asks for.
- **Corrections** come last in the layer they name: `(without plants (at 12 -30) (r 5))`, or `(cover (box ...) paving)`.

A change names a place and never a number of a tree, since numbers change when a rule does. Places are kept in the frame of the body.

### From eleven covers to this

| Step | What changes | The picture |
| --- | --- | --- |
| 1 | The eleven covers become a table of materials. `coverAt` stays | The same to the bit |
| 2 | Trees and small plants move from `rules.h` into specs in a file, with the same numbers in the same order | The same to the bit |
| 3 | A cell has four shares, and the first is 1 | The same to the bit |
| 4 | The shader reads the material and stops guessing it | Within 1 of 255, but for places where it guessed wrong |
| 5 | Far cells work out shares in place of eight tries | Less grain, the same means |
| 6 | Climate, moisture and soil become fields, and limits between covers soft. Climate decides on plants only once the planet has a sea: without one the valley of the start is close to a desert, and its forest would go | Changes, to be looked at |
| 7 | Needles, leaves and stones replace the drawn leaves. The four forest covers go, since they are soil with trees above it | Changes, to be looked at |

## First trial

On the processor first, then in Ray. Limits set beforehand:

**A fir.** 20 x 20 m around one fir of 52 m, with the border of two tiles running through it.

1. The two tiles are made alone, in either order. Shares on their common edge agree to the bit, and no piece appears twice or is missing.
2. Without the line of the fir in the data, needles and cones go as well. A test checks that the code of the layers contains the name of no thing.
3. From 2, 30 and 300 m, blocks of 16 pixels differ by at most 2 of 255 on average between the way of drawing for that distance and the next finer one.
4. A tile takes at most 1 ms longer to make and 34 KB more on the card, and the frame takes at most 1 ms longer.
5. Beside a photograph of such a forest floor, the operator finds the right one of three: fir, maple and today's.

**A bare slope.** 30 x 30 m of broken rock at 34 degrees, index 2.5, pieces up to 1 m.

6. Counted again from the finished tile, the index is right within .1.
7. The same code makes a field of ice blocks by changing the substance alone, with at most 20,000 shapes in view.

**Two grasses,** as numbers, but for limit 10.

8. With the values of the two stations, the right grass has at least 90 % of the ground. On a line between them the shares change without a step.
9. The second grass is added without a change to the code.
10. Two plants whose blades have the same proportions and different styles look different.

**The lattice,** as a list of pieces without a picture.

11. It answers both queries through the same interface as the land. No word for land, plants, climate or planets stands in that interface, which a test checks.

**A real place,** a map of heights of at least 10 x 10 km from a file, free to use and kept out of the repository.

12. It is drawn without a change to the engine, and no word for a file or its format stands in the engine's two queries. At the middle of its cells the ground is within 1 cm of the file.
13. With the heights alone, our later layers put plants on it. When a map of water or of cover is added as a second file, it replaces ours, and no code changes.
14. At its edge there is no hole, and two tiles that meet there agree on every height.

If limits 1, 2 or 9 fail, the order of layers or the form of the spec is wrong and the rest can wait. If limit 11 or 12 fails, the engine still depends on our own generator.

## Open questions

- **Which piece lies on top?** Shares by area hide cones below needles, though a cone sticks out for years.
- **How many materials does one place need?** Four fit in 8 bytes. A town street with paving, mud, straw, trash and puddles has five.
- **Neighbors with other materials.** Two corners of a cell may name different sets of four, so the shader has to blend by name.
- **Where does fire come from?** From dry seasons, wind and what burns, or as a number set by hand at first.
- **What is a rule and what is a number?** Specs can grow into a language of their own. The limit proposed here is numbers, groups and three ways to travel.

- **Which formats of files?** The record fixes what a file has to state and not how. One plain grid is enough for the trial, and a converter outside of Ray can make it from the usual ones. A first form is on `explore/climate`, in `tools/worldmap/README.md`: a few lines of text, then floats. It holds height, the share of sea, the four numbers of the climate, or classes from a table. Twelve months, cover, and the level and name of a liquid are still missing, and only the tool that draws maps reads it.

## Alternatives

- **More covers.** Quick, and every pair of things that meet needs one more.
- **A recipe for each kind of place,** as the ecotopes of [Horizon Zero Dawn](https://www.guerrilla-games.com/media/News/Files/GDC2017_VanMuijden_GPUBasedProceduralPlacementInHorizonZeroDawn.pdf) (van Muijden 2017) are. Easy to steer by hand. A fir in a town would have no needles until somebody writes that recipe.
- **A class of climate as the field itself.** Borders would be lines, and other worlds would have no class.
- **A better simulation as part of Ray,** with erosion, growth or a real model of the air. It would give better places, and tie the renderer to one idea of a world. Such tools, and maps painted by hand, come in as fields instead.
