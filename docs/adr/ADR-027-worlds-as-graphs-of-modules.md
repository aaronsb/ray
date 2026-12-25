# ADR-027: Worlds as graphs of seeded modules

> Working draft. Nothing of the graph is built, and it is to be read before any code. One window is tried on a branch.

Status: Draft
Date: 2026-12-25
Deciders: @aaron
Related: [ADR-018](ADR-018-a-planet-of-tiles.md), [ADR-023](ADR-023-layers-of-a-generated-world.md) (layers and fields, a draft as well), [ADR-024](ADR-024-kinds-of-planets-and-stars.md) (classes), [ADR-025](ADR-025-clouds-of-all-kinds.md) (weather)
Reversibility: easy until scenes state graphs of their own

## Context

Ray should be able to show planets of any kind. Today there is one kind, and most of what makes it stands in C++: the radius, the air, the tree line, nine kinds of trees, the shares of clouds. One seed drives nearly all of it, so another forest also means other mountains.

## Proposed decision

**A world is a graph.** Its nodes are modules, and its edges are the named fields of ADR-023. A class of planet is a graph with values, and today's planet is the first one. The graph belongs to our own generator, and the engine does not know it.

![Nine modules joined by named fields. Above them stands the star system, which is later work](../figures/world-graph.svg)

### Nodes, edges and seeds

- **There are two kinds of node.** One is worked out once and coarsely for the whole body, as plates, sea level and fronts are today. The other answers for a tile from its place alone, and the first may ask it at coarse places. Weather is both: fronts once, clouds for each tile.
- **An edge has a name, a unit and a finest cell.** Climate reads heights of 25 km and never those of 2 m. The order follows from the edges, and a circle is an error when the scene loads. So height is two fields: buildings stand on the natural one and hand on the finished one.
- **A node's seed** is a hash of the world's seed and the node's name, unless the scene gives one. So a world is a cluster of seeds, all derived from one, and any can be replaced. A new seed for the plants leaves the mountains alone.
- **Today's planet states every seed,** all of them 1, since its parts share one now. The models of clouds take none, and the shapes of high clouds follow their place.

### Data and code

A class is data: the values of the body, substances and their amounts, limits and materials of covers, the kinds of plants (or none) and their needs, the shares of clouds by weather. Code turns them into fields. Modules are chosen by name from a list, as landforms are today, and none contains the name of a planet.

### Levels, and changes by hand

Our noise comes in bands, one for each wavelength, with random numbers of their own. The finer ones are close to [wavelet noise](https://graphics.pixar.com/library/WaveletNoise/). So a world does come apart into repeatable levels. But its heights are not their sum, since ridges are folded noise, and most bands cannot be worked backward from a height. A change is therefore stored **at a field and not in the noise**: the wanted field less what the seeds give.

**We would start with a pyramid on the tiles.** Each level holds what finer cells add to the coarser ones. The tiles are a quadtree already, so it is the least new code. It takes a third more room than its finest level: with two bytes for a height, 67 MB for a valley of 10 x 10 km at 2 m, and 1 MB at 16 m. Wavelets on the sphere save that third. Both need cells from beyond the edge of a tile, so a tile stores a margin. A change remembers the seeds and version of its node, to tell when they no longer fit.

**Neither can find the seed for a given terrain.** A real map stays a map, and seeds add what is finer than its cells.

### Classes speak of matter

The operator's direction of 25 December: a standpoint class is about phases of matter, and Köppen's classes lie inside it, where water falls and can be liquid. His limits carry the needs of plants. So plants are a module that asks, and a world without life leaves it out. Today [they do not ask](../generated-world.md#climate).

[ADR-024](ADR-024-kinds-of-planets-and-stars.md#the-four-questions) has the changed questions and a trial on thirteen bodies. Phases say what falls and which lines a place crosses. Rain against light is a balance. Air and the source of heat hold a place at its warmth.

### Above the body: the star system (later)

Also the operator's direction: the star system drives which matter there is and, by chance, where it lies. That narrows the possible standpoints. Its node takes the star of ADR-024 and a seed, and hands each body its distance, light and substances. ADR-019 carries the places. A body can still state its values, as today's planet does.

Around the young Sun water froze from about three times the Earth's distance outward, by [most estimates](https://en.wikipedia.org/wiki/Frost_line_(astrophysics)#Location), and that line moves. Carbon dioxide and monoxide froze farther out, at [about 47 and 20 K](https://arxiv.org/abs/1110.5567). Whether air stays goes with [the speed needed to escape and the light received](https://arxiv.org/abs/1702.03386), for causes still open. These are odds and no bans: Titan has thick air, and the heavier Ganymede next to none.

The pattern repeats upwards. A galaxy hands down its night sky and its share of heavy elements, and stars with more of them have [more kinds of planets](https://arxiv.org/abs/1712.04042), while small rocky ones are about as common at any share. In the thin disk of ours the share [falls outward](https://arxiv.org/abs/2307.13887). It [hardly depends on age](https://arxiv.org/abs/1401.4437) up to 8 billion years, but scatters widely, which a seed would draw. A group of galaxies hands down mostly [their kind](https://ned.ipac.caltech.edu/level5/March13/Blanton/Blanton2.html). A level is added when it changes the picture or the odds below it. The test: draw many systems, and see whether bodies like the thirteen come out in plausible places and shares.

### Windows

A module may bring a **panel**: a function that returns rows of values and a simple chart for a place, as plain data. One dock of the editor would draw any of them, and never on the thread that draws the picture. The first is the navigator, tried on `feat/standpoint-navigator`: the class where you stand, and Köppen's below it.

## First trial

1. **Today's planet from a graph, equal to the last bit.** One program makes it both ways, from the graph and with `Planet` and `Weather` of main, and compares ground, plants and far forest of 200 tiles on all levels and faces, clouds, weather and the picture of `worldmap`. A tile may take 1 % longer, as the median of five rounds in turns, in processor time of the thread. The modules must be compiled in `ray_land`, or rounding differs.
2. **A second class by values alone:** cold, dry, without plants. No line of a module changes.
3. **A new seed for the plants** changes no height, no cover of bare ground and no cloud.
4. **A hill of 1 km, raised by hand.** Tiles agree to the bit where they meet, coarse and fine ones show the same hill, and the forest follows it.

If the first fails, the cut is wrong. The danger is speed, since layers share work on a tile now.

## Open and left out

- **May a class change the engine's air?** Radius and air also stand in the shaders.
- **Not in the drawing yet:** snow makes a place colder, which is a circle, and clouds stay above ridges.
