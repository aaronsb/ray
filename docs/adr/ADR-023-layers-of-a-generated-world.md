# ADR-023: Layers of a generated world, and what its things carry

> Working draft from research. Nothing of it is built. No GPU was used for it: figures come from the code, from tiles made on the processor and from the sources named.

Status: Draft
Date: 2026-12-23
Deciders: @aaron
Related: [ADR-015](ADR-015-splat-levels-for-distant-copies.md), [ADR-017](ADR-017-land-in-tiles-around-the-camera.md), [ADR-018](ADR-018-a-planet-of-tiles.md), and on their own branches ADR-019 (places in nested frames), ADR-020 (scopes), ADR-021 (liquids), ADR-022 (one scheduler for what is kept where)
Reversibility: reversible while the seeds of today keep their picture. Costly once scenes carry specs of their own

## Context

The ground of the planet is one of eleven covers for each cell: soil, four forests, two meadows, a field, two rocks and snow. A rule picks it from height, slope and noise. Then trees come, and the ground knows nothing of them.

Real ground is mostly what lies on it. Under a fir lie needles, twigs and cones. Below a cliff lies broken rock. In front of a house there is mud, and in a medieval town there is trash. An asteroid is a heap of stones of all sizes, and an ice moon has blocks of ice. So the things in a world decide what its surfaces look like, and each thing should bring along what it usually carries in the real world.

Three words are used below. A **layer** is one step in making the world, such as the height or the trees. A **field** is a number for each cell of a tile, such as how moist the ground is. A **thing** is what gets placed: a tree, a house, a road, a lake.

### What stands in the way today

- **The rules know their things by name.** Nine kinds of trees and three small plants are lists in `rules.h`, and the code counts on their order.
- **The shader guesses the material from the color.** `groundColor` calls a place soil if its color is close to one brown, and rock if it is gray. So nothing gray can be anything but rock.
- **Every forest floor has the same leaves.** The shader strews broad leaves of 11 to 16 cm on all soil, also below firs.
- **A town has to ask.** `town-land.inc` on `explore/town` lists 658 houses, 43 floors, 35 paved strips and a field that plants should keep out of (commit ae14b4e). Yards are being added. Ray does not read the file.
- **A lake is built in by hand.** The branch `explore/lake` adds a level `shore` to the heights and an extra rule that puts gravel around it.
- **Far ground is grainy.** From cells of 16 m on, the color of a cell is the mean of eight random tries. Against 2,048 tries it is off by 4 to 15 of 255 per cell (root mean square on five levels, nine tiles each).

## Proposed decision

1. **A world is a fixed list of layers.** Each is a function of place and seed. It may read the layers before it, also beyond the edge of its tile, and never its own neighbor or a later layer.
2. **A layer says how far it looks.** That distance is its reach, and the cells it reads are no finer than an eighth of it. So it needs at most eight or so cells beyond each edge, whether it looks 10 m or 500 m far.
3. **A thing comes with a spec:** what it needs, what room it takes, what it keeps off, how it changes the ground, and what it sheds. The code of the layers reads specs and contains no name of a thing.
4. **Ground is a mix.** Each cell has up to four materials with their shares, in place of one cover.
5. **A body names its stuff,** such as silicate or ice, and how it breaks into pieces. An asteroid, an ice moon and a slope of broken rock run the same code with other numbers.
6. **Shed pieces are parts of the thing** where its model has them.
7. **The width of a pixel decides how a piece is drawn:** as a shape, as a texture, or as a color with a spread of slopes.

### The layers

| Layer | Reads | Gives |
| --- | --- | --- |
| 1. Body | The scene | Stuff, gravity, sea level, later the climate of a place |
| 2. Height | 1, and hollows and level places set by hand | Height, slope |
| 3. Water | 1, 2 | Level of lakes, moisture, where water runs |
| 4. Bare ground | 1 to 3 | Which stuff, depth of soil, how much broken rock and how coarse |
| 5. Ways and buildings | 1 to 4, and the scene | Roads, houses, what they level, wear and keep off |
| 6. Large plants | 1 to 5 | Trees, the leaves above a place |
| 7. What was shed | 4 to 6 | Amount of each kind of piece |
| 8. Small plants | 1 to 7 | Grass, ferns, bushes |
| 9. Mix | 3 to 8 | Shares of materials, mean color, spread of slopes |

The order is a choice, and it costs something. Trees cannot make soil that other trees then like, because soil comes first. [Cordonnier and others](https://cs.purdue.edu/homes/bbenes/papers/Cordonnier17ToG.pdf) (2017) simulate rock, sand, humus, plants and dead plants acting on each other over many years. That gives better landscapes, and no tile could be made alone.

### Across the border of a tile

Trees of the neighbor drop needles on this tile. There are three cases, by the size of a cell.

- **Fine cells.** The layer of shed pieces asks the layer of trees for all trees within its reach. Trees come from a tile layer of their own, so asking means making those trees and not the neighbor's ground, plants or mesh. They are kept, and the neighbor uses them too. A tree belongs to the cell in which it stands, and so does each piece, so none appears twice.
- **Cells about as wide as the reach.** Single trees no longer matter. The layer reads how many trees are expected there, with a few cells of margin, and spreads that.
- **Coarse cells.** Pieces stay within the cell. Amount and number of trees multiply.

How much this matters was counted on 289 tiles of 128 m around the start, which is partly open land with 50 trees a tile. Crowns of neighbors cover .3 % of the cells that no crown of the tile itself covers. With 12 m more around each crown it is 4.6 %, and a tile then needs 30 trees of its neighbors on average and 147 at most. In dense forest it will be more. The step that makes plants takes 2.5 ms a tile, beside 10.6 ms for the ground, on one thread of a busy machine. If a tile had to make those of all eight neighbors each time, that would be 20 ms. Kept trees avoid this, at the edge of what is loaded too, if trees get cells of 32 m with a seed each. A margin of 32 m then adds 125 % of the area in place of 800 %.

Broken rock below a cliff travels hundreds of meters. Rule 2 covers it: the supply of rock from above is worked out in cells of 32 m or more, with the same few cells of margin.

[LayerProcGen](https://runevision.github.io/LayerProcGen/md_ContextualGeneration.html) by Rune Skovbo Johansen is built on the same two ideas, layers that only read lower ones and a margin stated beforehand. It has run in a game world without end, which is good evidence that the idea holds. It has one size of cell for each layer and no view from orbit, so that part is ours to prove.

### The mean color from far away

- **Shares add up.** Four cells with half needles make one cell with half needles. So the mean color is the sum of share times color, and nobody has to look at pieces.
- **Overlap does not.** Pieces fall on each other. If their areas come to `a` square meters for each square meter, they hide the share `1 - exp(-a)`. The layer keeps `a`, which adds up, and works out the share last.
- **A border drawn by noise becomes a share.** Where a cell is too wide to show the noise, its spread is known. The share of ground above a limit is then one evaluation of the error function. The far forest already does this for the ages of trees (`leavesOf` in `rules.h`). It would replace the eight tries and their grain. More tries are the simple way out: each costs about .05 ms a tile, so 64 would add 3 ms and leave a third of the error.
- **Roughness survives as slopes.** Each material keeps a mean and a spread of its slopes for each width of a pixel, as ADR-021 does for waves. In a mix the spreads add by share, plus the differences between the means.

### What fields cost

| What | Bytes a tile | Kept where |
| --- | ---: | --- |
| One field of 64 x 64 cells at one byte | 4 KB, or 6.4 KB with eight cells of margin | System memory, until the mix is made |
| About eleven of them: moisture, soil, rock and its size, wear, kept off, shade, four kinds of pieces | 70 KB | The same |
| The mix: four materials and four shares at 65 x 65 corners | 34 KB | Video memory. 52 MB for all 1,536 slots |
| For comparison: vertices and triangles of a tile | 283 KB | Video memory |

The mix can replace the packed color in each vertex and the material in each triangle, which would then be free. Fields need no place in video memory. In the terms of ADR-022, tiles of layers are clean: they can be made again.

### The spec of a thing

An example for the oldest fir. The numbers for height, moisture and room are those of today's code. Those for litter are explained below.

```lisp
(thing douglas-fir-old
  (model "models/douglas-fir3.obj")
  (needs (height 560 375) (moisture 0.45 0.30) (slope 0 0.85))
  (room 6.1)
  (keeps-off (r 1.5) small-plants)
  (shades)
  (sheds needles (area 1.7) (years 3.8) (reach 17))
  (sheds cones (count 13) (years 15) (reach 8))
  (sheds twigs (part "twig") (area 0.2) (years 13) (reach 8)))

(thing house
  (needs (slope 0 0.1) (near road 3 15))
  (levels (margin 1))
  (keeps-off (r 1) plants)
  (sheds mud (wears 2.5) (toward road))
  (sheds trash (area 0.1) (years 2) (reach 8)))
```

- `needs` has the best value and how far from it a thing still thrives, or the lowest and highest value.
- `sheds` says how much a square meter of the thing gives in a year, how many years that lasts, and within which distance nine tenths of it lie. Amount times years is what lies there.
- Pieces travel in one of three ways: they fall around the thing, roll down the slope until it is too flat, or are carried along a way. More ways can come later.
- `shades` means that its leaves count in the field of shade. `levels` makes the ground even below it.
- `keeps-off` and `near` name groups, such as plants or roads. A thing says which groups it belongs to.

**Do such numbers exist?** For forests they do. Six plots in a Douglas fir forest of 450 years dropped 2,781 kg of needles, 807 kg of cones and 1,503 kg of twigs and branches on a hectare in a year ([Abee 1973](https://andrewsforest.oregonstate.edu/pubs/pdf/pub1661.pdf), table 8). In the same region, needles rot at a rate of .22 to .31 a year, cones at .05 to .08 and branches at .06 to .09 ([Fogel and Cromack 1977](https://andrewsforest.oregonstate.edu/pubs/pdf/pub524.pdf)). Dividing the fall by the rate gives about 1 kg of needles on a square meter. At 60 square centimeters a gram, which is a guess, that is six layers of needles, so no soil shows. A cone of 6 g gives 13 new cones on a square meter each year. In a forest of hemlock and broad-leaved trees, nine tenths of the leaves in a trap came from within 17.1 m ([Ferrari and Sugita 1996](https://doi.org/10.1139/x26-215), read as an abstract).

The two sides also fit: a fir in Ray has 6.5 square meters of leaves above each square meter, and loses 1.7 a year by these figures, so its needles would live about four years. For houses and streets nothing of the kind was looked for. Their numbers will be guesses that somebody has to look at.

**Parts of the model.** The fir models are made of bark and of flat sprays of needles. Sprays and dead twigs can therefore lie on the ground at no cost. They have no cones, so `plants.py` has to learn to make one, once for each kind of tree.

### Stuff that breaks

```lisp
(stuff scree (of silicate) (sizes 0.02 1) (index 2.5) (rest 34))
(stuff ice-blocks (of ice) (sizes 0.5 40) (index 5.1) (rest 34))
```

How many pieces are larger than a given size mostly follows a power of that size, and `index` is that power. The larger it is, the more the small pieces rule.

| Where | Index | Sizes |
| --- | ---: | --- |
| Asteroid Bennu | 2.5 | .2 to 100 m |
| Asteroid Dimorphos | 2.5 | above 2 m |
| Asteroid Ryugu | 2.65 | 5 to 160 m |
| Asteroid Itokawa | 3.05 | 5 to 50 m |
| Ice on Enceladus, near its cracks | 5.1 to 6.3 | above 88 to 150 m, up to 366 m |

The asteroids are from [Pajola and others 2024](https://pmc.ncbi.nlm.nih.gov/articles/PMC11289111), who collect the others too, and the ice from [Pajola and others 2021](https://mdpi.com/2218-1997/7/4/82). Some warnings come with them. The blocks of ice were counted from orbit, so the example above stretches their index to sizes nobody has counted. For small stones on asteroids another curve, that of Weibull, often fits better. Rocks at landing sites on Mars follow [an exponential of their size](https://ntrs.nasa.gov/citations/20030111177) and cover a share of the ground that is given beforehand. And the largest piece has to be set, because a power has no end. So a stuff names its sizes, its index and how much ground it covers, and may later name another curve.

Coarser pieces often lie further down a slope, since they roll further. A study of [four cones of broken rock](https://nhess.copernicus.org/articles/21/1159/2021/) (Wegner and others 2021) did not find this on all of them, and found that the kind of rock decides the size. So sorting is a number of the stuff that may be zero, and not a law.

### Pieces by the angle of a pixel

| A piece is | It is drawn as | It comes from |
| --- | --- | --- |
| Wider than about 8 pixels | A shape, placed as plants are today | The parts of the thing, or a few stones in many sizes and turns |
| Down to about 1 pixel | Height, color and roughness in a texture | Pictures of the same pieces, baked once for each mix |
| Smaller | A mean color and a spread of slopes | The mean of that texture |

The first limit can be worked out. Pieces of one size step, from one size to its double, that cover the share `c` of the ground and count as shapes down to 8 pixels, come to about `140,000 x c` around the camera at 1,500 pixels per unit of angle. That number is the same for pebbles and boulders, since small ones are more numerous and end sooner. With 5 % for each step it is 7,000 shapes a step and about 70,000 for ten steps, a sixth of them in view. With a limit of 2 pixels it would be sixteen times as many. Hills and trees hide a part of them.

### By hand

A scene changes the world in two places in the order, and the order inside the file decides between two changes.

- **Things** go into layer 5 with their specs, so the ground, the plants and the litter follow. `(place house (at 976 -954))` levels its floor and keeps trees out, which is what `town-land.inc` asks for.
- **Corrections** come last in the layer they name: `(without plants (at 12 -30) (r 5))`, or `(cover (box ...) paving)`.

A change names a place and never a number of a tree, since numbers change when a rule does. Places are kept in the frame of the body, and a tile looks up those that touch it and its margin.

### From eleven covers to this

Each step can be checked against the one before.

| Step | What changes | The picture |
| --- | --- | --- |
| 1 | The eleven covers become a table of materials. `coverAt` stays | The same to the bit |
| 2 | Trees and small plants move from `rules.h` into specs that are read from a file, with the same numbers in the same order | The same to the bit |
| 3 | A cell has four shares, and the first is 1 | The same to the bit |
| 4 | The shader reads the material and stops guessing it from the color | Within 1 of 255, but for places where it guessed wrong |
| 5 | Far cells work out shares in place of eight tries | Less grain, the same means |
| 6 | Limits between covers become soft, and moisture and soil become fields | Changes, to be looked at |
| 7 | Needles, leaves and stones replace the drawn leaves. The four forest covers go, since they are soil with trees above it | Changes, to be looked at |

Steps 1 to 5 need no new look and can stop at any point.

## What others do

- **[Horizon Zero Dawn](https://www.guerrilla-games.com/media/News/Files/GDC2017_VanMuijden_GPUBasedProceduralPlacementInHorizonZeroDawn.pdf)** (van Muijden 2017) places over 500 kinds of things from maps of the world, on the card, in about .25 ms. The maps take 4 MB for each square kilometer and hold height, erosion, water, distance to roads and objects, and what artists painted. An ecotope names the kinds and shares of a place. The maps are close to our fields. Its ecotope is a recipe for a place. A spec belongs to a thing, so that a new thing works everywhere without a change to any recipe.
- **[Far Cry 5](https://blog.playstation.com/2018/03/22/the-procedural-world-generation-of-far-cry-5/)** (2018) made water, cliffs and plants with tools that read each other's results, among them the moisture of the ground.
- **Cordonnier and others** (2017) have the richest layers, with dead plants that turn to humus, by simulation.

None of those that were found lets the placed thing say what it leaves on the ground around it. The search was short, so this proves little.

## First trial

Two places, on the processor first, then in Ray. Limits set beforehand:

**A fir.** 20 x 20 m around one fir of 52 m, with needles, twigs and cones, placed so that the border of two tiles runs through it.

1. The two tiles are made alone, in either order. All shares on their common edge agree to the bit, and no piece appears twice or is missing.
2. If the line of the fir is taken out of the data, needles, twigs and cones go as well. The code of the layers contains the name of no thing, which a test checks.
3. From 2, 30 and 300 m, blocks of 16 pixels differ by at most 2 of 255 on average between the way of drawing for that distance and the next finer one.
4. A tile takes at most 1 ms longer to make, and 34 KB more on the card. The frame takes at most 1 ms longer.
5. Next to a photograph of such a forest floor, the operator finds the right one of three floors: fir, maple and today's.

**A bare slope.** 30 x 30 m of broken rock at 34 degrees, full cover, index 2.5, pieces up to 1 m.

6. Counted again from the finished tile, the index is right within .1.
7. The same code makes a field of ice blocks by changing the stuff alone.
8. At most 20,000 stones in view are shapes, and the frame takes at most 2 ms longer than with the bare slope.

If the first two limits fail, the order of layers is wrong and the rest can wait. If the fifth fails, the numbers or the pieces are wrong, and the layers may still be right.

## Open questions

- **Which piece lies on top?** Shares by area hide cones below needles, though a cone sticks out for years. A rule by thickness may be needed. The trial will show it.
- **Is a stand a thing?** Needles under a dense forest come from the mean of many trees. The far view must agree with the near one there, and only the fir alone is tested.
- **How many materials does one place need?** Four fit in 8 bytes. A town street with paving, mud, straw, trash and puddles has five.
- **Neighbors with other materials.** Two corners of a cell may name different sets of four. The shader has to blend by name and not by position.
- **Who may read what?** Grass wants to know where trees shed, and trees where roads are. A thing that needs a later layer cannot be made this way.
- **Wind and time.** Snow, wet ground and leaves in autumn change the mix without changing the things. They could be one more layer after the mix.
- **Climate** is a number of layer 1 here and nothing more. Without it, the same forest grows everywhere.
- **What is a rule and what is a number?** Specs can grow into a language of their own. The limit proposed here is numbers, groups and three ways to travel.

## Alternatives

- **More covers.** A twelfth for needles and a thirteenth for mud. This is quick, and every pair of things that meet needs one more.
- **A recipe for each kind of place,** as ecotopes are. It is easy to steer by hand. A fir in a town would have no needles until somebody writes that recipe.
- **Let time run,** with erosion and growth. It gives the best places, and no tile can be made alone or from orbit.
- **Paint the maps.** Good for one valley, and not for a planet.
