# ADR-028: A view of the system, from the planet outward

> Working draft. Nothing of it is built but a sketch of the figures.

Status: Draft
Date: 2026-12-25
Deciders: @aaron
Related: [ADR-019](ADR-019-places-in-nested-frames.md) (places in nested frames), [ADR-024](ADR-024-kinds-of-planets-and-stars.md) (classes and stars), [ADR-027](ADR-027-worlds-as-graphs-of-modules.md) (one graph for scenes and worlds), [ADR-029](ADR-029-pages-from-outside.md) (pages from outside)
Reversibility: easy, since nothing that is made reads it

## Context

The operator wants to go outward from where one stands: the planet with its climate, the planet with its moons, the star system, a part of the galaxy, the galaxy. Each level sums up the one inside it, in live line figures with a small picture. They become the face of `./play`: one enters a world there and returns.

## Proposed decision

### What a level is

**A level is a gravity well, where there is one:** the space in which a body holds others against the pull of what lies outside. The view starts at whatever is loaded. A scene alone, such as a Cornell box, is a level of its own, with its extent, lights and things, and `out` leads on only where something lies outside. So the levels are a chain that may end anywhere. They are a view and no nodes of the graph.

| Level | Its edge | Example |
| --- | --- | --- |
| Planet | Its ground and air. No well is needed | 6,371 km |
| Planet and satellites | [Hill radius](https://en.wikipedia.org/wiki/Hill_sphere) against the star, `a (m / 3M)^(1/3)`. Moons that turn with the planet stay [out to about half of it](https://arxiv.org/abs/0806.2882) | Earth: 1.5 million km |
| Star system | Jacobi radius, from how the galaxy turns there: [1.7 pc for two suns](https://arxiv.org/abs/0907.2952), so 1.35 pc for one | 278,000 au |
| Region | **None.** It is a window on the galaxy | 40 pc |
| Galaxy | Its well in its group | Milky Way |

A region is to the galaxy what a tile is to the planet: the galaxy answers for a place how many stars are there, and the seed draws them. Near the Sun [339 systems lie within 10 pc](https://arxiv.org/abs/2104.14972), so wells overlap, and a place belongs to the star that pulls it most. A star cluster is bound, and a level where there is one.

### What a level hands outward

**A name, its mass, its radius, the light it gives off, the number of its members, and one line of words.** What a scene does not state is shown as not stated. A level may add a few values of its own, such as the shares of its classes. Mass and light are sums up to the star system, and a galaxy states them.

- **Inward go values, limits and odds, outward goes a summary.** Whoever makes a moon must know the planet's mass and its well, so both go inward, and the summary only repeats the mass. No module that makes something may read a summary, so the two directions form no circle.
- **The well is not in the summary.** The next level out has mass and distance, and a copy could get out of date.
- **The planet states its mass** as a value of the body: 5.97e24 kg, that of the Earth. It follows from the radius and the 9.81 m/s² of the climate and the physics.

### The figures

- **Described once, painted twice.** A figure is plain data with named colors. One painter makes the light page of a paper, with serif type, the other a dark star chart from whole pixels, with the font of the stats plate. It follows the system's setting, or the words `page light`, `page dark` and `page system`.
- **Four layers go on and off** with `chart rule`, `chart marks`, `chart grid` and `chart well`: a rule with a round length, marks with labels, a grid, and the edges of wells. Labels never cover each other. The least important go first, and one keeps its place until it is clearly too tight. When its object moves, only its line follows for a while, and numbers change four times a second.
- **On a screen with a scale of 2** letters double and lines stay one pixel wide. Circles have their center on a whole pixel, and dashes are for what stands still, or both flicker.
- **Small pictures of planets come from a kept map** of ground, clouds and air. On 8 threads of the processor it takes .1 to .3 s once, then .02 s for a view of 128 pixels. Ray's renderer took 8 to 46 s and 5.6 GB for one, on the integrated graphics. The price is a second copy of the light, with a test.
- **Moons and planets move by a clock of the view,** whose rate one can set. Ray's sky stands still.
- **What `panel.h` on `feat/standpoint-navigator` lacks:** tables, named axes, several drawings, marks that lead somewhere, layers, and a picture. The marks could later lie over Ray's live picture.

![The planet and its satellites as the light page and as the dark star chart](../media/system-view-satellites.png)

### The loop of play

Figures, choice, loading, picture, and out again to the same figure. What can be clicked can be typed at the prompt in the terminal. `scene` and `goto` stay as in Ray. New are `in`, `out`, `clock`, `chart` and `page`.

![The loop: figures, choice, loading, picture, and out again](../media/system-view-loop.png)

| Stays in the script | Moves into Ray |
| --- | --- |
| What needs git or a compiler: fetch, the folder of each branch, build | The list of scenes of its own version, the figures, the choice |
| Starting another version. The script waits for Ray, which it does not do today, and Ray leaves its wish in a file that the script names | Loading: the figure stays and shows tiles, trees and shaders as they arrive, until the first picture is there |

- **`./play` without a name opens the figures.** Today it lists the scenes of all branches and ends. That list moves to `./play --list`.
- **The figure can only live while Ray loads if loading leaves the window's thread.** Today reading the scene and making the device block it for 9 to 12 s with a planet, and the first frame for 2 to 3 more, on the integrated graphics. The fifth step has to take all three away from it.
- **`out` keeps the world loaded,** about 5 GB on the card for a planet. It must not hide Ray's own window: showing it again ended Ray in two of two trials on Wayland.

**The way there** is one window with three pages: figures, loading, and the picture. Seven small pull requests lead there: a word for every command, commands out of `main.cpp`, a window that stays, docks on demand, loading on a thread, the figures, and `./play` without a name. The third decides, so it is tried first.

## First step

The figures of the planet and of its satellites in both painters, without small pictures and without the graphics card: the summary of today's planet, and one moon that the scene states. The shares of its classes take 2 to 3 s for 4,000 places, so they are kept.

**Tests that can fail:**

1. Earth and Moon together have 1.0123 Earth masses. The planet's row in the next level equals its summary.
2. With Earth, Sun and Moon the well is 1.496 million km within 1 %, and the Moon lies at .26 of it. A moon at .8 is reported as one that may not stay.
3. Twice the mass gives a well 1.26 times as wide. Another seed gives the same well and another row.
4. With a wrong value put into the summary on purpose, all tiles stay the same to the bit.
5. A circle and an orbit that turn by .1 degrees a frame bring at most one pixel in 1,000 back within .2 s.

## Open questions

- Is the large picture as fast in a window that stays?
- How is `out` built, if Ray's window must not be hidden? The trial of the third step answers this.
- Does Esc lead out? Today it ends walking, and otherwise closes Ray.
