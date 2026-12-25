# ADR-027: Worlds as graphs of seeded modules

> Working draft, nothing of it is built. To be read before any code.

Status: Draft
Date: 2026-12-25
Deciders: @aaron
Related: [ADR-018](ADR-018-a-planet-of-tiles.md), [ADR-023](ADR-023-layers-of-a-generated-world.md) (layers and fields), [ADR-024](ADR-024-kinds-of-planets-and-stars.md) (classes), [ADR-025](ADR-025-clouds-of-all-kinds.md) (weather)
Reversibility: easy until scenes state graphs of their own

## Context

Ray should be able to show planets of any kind. Today there is one, and most of what makes it stands in C++: the radius, the air, the tree line, nine kinds of trees, the shares of clouds. One seed drives nearly all of it, so another forest also means other mountains.

## Proposed decision

**A world is a graph.** Its nodes are modules, and its edges are the named fields of ADR-023. A class of planet is a graph with values, and today's planet is the first one. The graph belongs to our own generator, and the engine does not know it.

![Nine modules joined by named fields. Three are worked out once for the world, six for each tile, and changes come in as a difference](../figures/world-graph.svg)

### Nodes, edges and seeds

- **There are two kinds of node.** One is worked out once and coarsely for the whole body, as plates, sea level and fronts are today. The other answers for a tile from its place alone.
- **An edge has a name, a unit and a finest cell.** Climate reads heights of 25 km and never those of 2 m. The order follows from the edges, and a circle is an error when the scene loads.
- **A node's seed** is a hash of the world's seed and the node's name, unless the scene gives one. So a world is a cluster of seeds, all derived from one, and any of them can be replaced. A new seed for the plants leaves the mountains as they are.
- **Today's planet states every seed,** all of them 1, since its parts share one seed now. Two parts take none: the models of clouds are the same on every world, and the shapes of high clouds follow their place.

### Data and code

A class is data: the values of the body, substances and their amounts, the limits and materials of covers, the kinds of plants (or none) and what they need, the shares of clouds by weather. Code is how a module turns them into fields. Modules are chosen by name from a list, as landforms are today, and none contains the name of a planet.

### Levels, and changes by hand

Our noise is [wavelet noise](https://graphics.pixar.com/library/WaveletNoise/) already: each wavelength is a level, with random numbers of its own from seed, wavelength and layer. So a world does come apart into repeatable levels. But its heights are not their sum, since ridges are folded noise. A change is therefore stored **at a field and not in the noise**: the wanted field less what the seeds give. Two ways to store it:

- **A pyramid on the tiles.** Each level holds what finer cells add to a smooth surface through the coarser ones. It takes a third more room than its finest level. It needs little new code, since tiles are a quadtree already.
- **Wavelets on the sphere.** The same without the extra third. A tile then needs its neighbors, also over the edges of the cube, and that is much new code.

**We would start with the pyramid.** Only tiles that differ are stored: 67 MB for a valley of 10 x 10 km at 2 m, and 1 MB at 16 m. Wavelets can take its place later as packing. A change remembers the seeds and the version of its node, and Ray says so when they no longer fit.

**What neither can do:** find the seed for a given terrain. A real map stays a map, and the seeds only add what is finer than its cells.

### Phases: does a class follow from what is stable?

The thought: a class is a stable place on the [phase diagrams](https://en.wikipedia.org/wiki/Phase_diagram) of its substances. It was tried on the thirteen bodies in the code of ADR-024, with warmth, pressure and vapor at the ground and nothing else.

- **Right for six where something falls:** Io, Mars with its frost of carbon dioxide from 37 degrees, Saturn, Uranus, Neptune, and WASP-43 b by day and by night.
- **Right for three where nothing does,** which is easier: Venus, Jupiter at 1 bar, and the Moon, which has no substance to ask about.
- **Wrong for two.** It says no rain on Titan, and on the Earth none within 19 degrees of the equator. The air at the ground is not full. Rain forms higher up, where it is colder.
- **Not enough for two,** Ganymede and 24 Themis. Their ice is solid everywhere, and what shows depends on how much is lost in a billion years.

**It holds for one question, sharpens the second, and replaces neither of the others.**

- *What falls* is a question of phases, if the diagram is read along the column of air and not at the ground alone.
- *The swing* gets natural limits: which lines does it cross, and how often? Two of Köppen's limits are such lines, both at 0 °C. The others are needs of plants and amounts of rain.
- *Wet or dry* is a balance and no phase. It takes the amounts that fall and rise, and wind that carries them, as at Titan's poles.
- *Air and heat* say what holds a place at its warmth. Without them Uranus and Neptune are one class, and so are the Moon and Venus.

So the first question should become: **which phase does each substance have here, and which lines does it cross in a day or a year?** The other three stay.

### Windows

A module may bring **panels**. A panel is a name and a function: given a place, it returns rows of values, choices, and simple charts of points, lines and named areas. That is plain data, without Qt.

- **The editor has one dock that can draw any panel,** and lists all of them in its View menu.
- **The renderer hands over one thing,** the place of the camera. A thread of the editor asks the open panels, and never the thread that draws. A closed panel costs nothing, because nobody asks it.

The first would be the navigator: the class where you stand, its answers, and the diagram of water with the swing as a line.

## First trial

1. **Today's planet from a graph, equal to the last bit.** One test program makes both, from the graph and with the classes `Planet` and `Weather` as they are on main, and compares ground, plants and far forest of 200 tiles on all levels and faces, clouds, weather, and the picture of `worldmap`. It also times both in turns: a tile may take 1 % longer.
2. **A second class by values alone:** cold, dry, without plants. No line of a module changes.
3. **A new seed for the plants** changes no height, no cover of bare ground and no cloud.
4. **A hill of 1 km, raised by hand.** Tiles agree to the bit where they meet, coarse and fine ones show the same hill, and the forest follows it.

If the first fails, the cut between modules is wrong. The danger is speed, since layers share their work on a tile now. So a module is called once for a tile, with that work handed over.

## Open and left out

- **May a class change the engine's air?** Radius and air also stand in the shaders.
- **Snow makes a place colder.** That is a circle in the graph, so it stays out for now.
- **A list of planet types in code** would be quick for three, and wrong for the fourth.
