# How Ray draws a frame

At 60 pictures per second there are 16.7 milliseconds for each. In that time Ray moves the camera, decides what is worth drawing, traces rays, draws up to two million soft dots while you move, works out how light reaches all of it and hands the picture to the screen. This page follows one frame from start to end. Two more pages go deeper:

- [How light gathers](how-light-gathers.md) explains where the light on a wall, a leaf or a floor comes from and how it is cached.
- [How a land grows](how-land-grows.md) explains tiles, levels of detail, the focus and a planet whose origin shifts with the camera.

You can look at most of this in the running program. [One switch](#look-inside-yourself) paints what the renderer decided over the picture. What is only on a branch so far has [a section of its own](#work-in-progress).

The diagrams share five colors. Blue is the processor and its memory. Teal is the graphics card and its memory. Ocher is light and its caches. Red is a queued ray. Violet is a splat.

## Two ways to put a thing on the screen

Ray **traces** what is large on the screen. For each pixel it sends a ray from the camera and finds the first thing that the ray meets: a triangle of a mesh, or a **shape**, which is a ball, a box or another solid that is computed exactly and not made of triangles. The edges come out exact, and glass and mirrors work, because the ray can go on from there.

This fails for a tree far away. Its leaves are smaller than a pixel, so a ray hits or misses a leaf by chance, and the tree flickers. There Ray draws **splats**: soft, see-through ellipsoids whose thickness falls off along a bell curve, a Gaussian. One splat stands for one leaf or for thousands, and it covers its pixels smoothly.

A **land** is a landscape that Ray makes from a few numbers, such as the planet. These pages call every other scene a **room**. A room uses rays alone. A land uses both, and both end up in the same picture, sorted by **depth**, which is how far away a thing is along the view. Splats of another kind, from a photographed scene, are described in the [rendering pipeline](splats/pipeline.md).

## One frame from start to end

![The processor moves things, places tiles, picks levels and writes commands. The graphics card then works through ten steps, from ray trees to the smoothed picture.](media/how-frame.svg)

The processor prepares a frame and the graphics card draws it. The processor writes all work into one list of commands, in [recordComputeCommands](../src/apps/ray/ray_renderer.cpp), and submits it. It does not wait for the result. While the card draws this frame, the processor can already prepare the next one.

Between two steps on the card stands a barrier. It makes sure that what the first step writes is there before the second one reads it. Two words come up in all steps. A **cache** keeps what was worked out, such as the light on a patch of wall, so that later frames can use it again. A **queue** is a list of work that one step writes and a later step does. The [next section](#look-up-estimate-queue-refresh) explains both. The steps of a land are these, under the names that [`--stats`](scene-controls.md#the-terminal) prints with their times:

| Step | What happens | What it writes | What it needs first |
| --- | --- | --- | --- |
| `trees` | Ray trees are built for new ground and for the plants that rays need. A ray tree has nothing to do with plants: it is a hierarchy of boxes in which the hardware quickly finds what a ray meets. The list of lamps goes up | Ray trees, lamps | The choice of tiles and levels |
| `field` | Patches of bounce light are measured where the last frame needed them | [Patches](how-light-gathers.md#bounce-light-in-patches) | The queue of the last frame |
| `air` | The shade of the clouds is added up along lines from the eye, for [shafts of light](planet.md#sky-and-clouds). With it, the light in the air is worked out for blocks of 8 × 8 pixels. Another pass notes [which shader draws which block](#three-shaders-share-one-picture) | Air, list of blocks | |
| `camera` | One ray for each pixel finds ground, plants close by and shapes, and lights them | Picture, depth, queries for the next `field` | Trees, patches, air |
| `find` | Groups of splats that are out of view or hidden drop out | List of groups | Depth of this frame, and of the splats in the last one |
| `light` | Each splat that is left gets its place, its size and its light | Splats, queue of sun rays | List of groups, map of shadows |
| `sunrays` | The queued rays of all splats are sent together. On a land with lamps, the rays that pixels have queued go out earlier, between `camera` and `find`, and the time of `sunrays` is the sum of both | [Cache of sun rays](how-light-gathers.md#sunlight-on-a-splat) for the next frame | The queue of this frame |
| `draw` | Splats are sorted by distance and drawn from far to near, or [from near to far](#splats-from-near-to-far) where many are hidden. The card drops those behind a traced surface before it shades them | Splat picture | Splats, depth |
| `resolve` | The splat picture is laid over the traced one. Each pixel notes how far one can see into it. Once no splat is left in view, these depths are cleared | Picture, depth of splats | Both pictures |
| `smooth` | Edges are smoothed. While the camera rests, pictures that are a part of a pixel apart add up | Final picture | The last smoothed picture |

A triangle that covers the screen then shows the final picture. A room goes a shorter way. It has no splats, no land and no air. Instead it has these steps:

| Step | What happens |
| --- | --- |
| Before `field` | If sunlight or a projector, a lamp that throws a narrow beam, meets glass, a [caustics pass](how-light-gathers.md#caustics) runs. It counts as part of `field` |
| `shadows` | Small cells find out [which lamps they see](how-light-gathers.md#shadows-of-many-lamps) |
| `edges` | At rest, up to 32,768 pixels per frame get one more ray, where the picture has edges. With an open lens, this step blurs what is out of focus |

A few counts are read back: how much light work was queued, for patches, rough metal, edges and shadow cells, and how many splats and groups of splats were in view. The processor gets them a frame or more later. It uses the counts of splats to choose their width and the others to decide whether a still picture needs more frames. When nothing is left to improve, Ray stops drawing.

### Splats from near to far

In a storm more than 200 splats can lie over one pixel, and only the first ones show. Where that is so, Ray draws the splats of a land from near to far, in 16 batches. Between two batches it marks the pixels that let less than 0.2 % of the light pass, and the card then drops what lies behind them before it shades it. Pixels in front of the sun's disc stay open, since even a thousandth of its light is bright. The marks cost time as well, about as much as two dozen layers. So Ray counts the shaded pixels of both ways now and then, and draws batches only where they save more than that. On a Radeon RX 7900 XTX the drawing of a storm took 3.4 ms in place of 5.8, and that of a storm front 3.3 in place of 4.1. [splat_batches.h](../src/apps/ray/splat_batches.h) holds the rule. `RAY_SPLAT_BATCHES=1` keeps to the single draw, and `RAY_SPLAT_BATCHES=16` always draws batches. Only cards that round half floats toward zero do this. Ray asks for that with a single pixel when it starts. A Radeon RX 7900 XTX gains by the batches. A GeForce RTX 4060 Ti rounds to the nearest and was slower with them, so such cards keep to the single draw.

From near to far, each splat adds less than the one before. A half float loses such a small amount beside a large sum, and thin sheets of cloud came out up to 7 of 255 too dark. So the sum does not begin at 0. It begins as far below 0 as the color of the last frame is above it, and goes to 0 as the pixel closes. The steps of a half float then shrink as fast as what is added. In the end the color of the last frame is added again. Where the last frame differs, as at an edge in motion, the sum is less exact for that frame: by up to 4 of 255 at outlines while the view turns by 3 degrees a frame. After a jump, with another lens and from 4 degrees a frame on, the frame is drawn in one go. [blend_order.cpp](../tests/blend_order.cpp) calculates both ways.

Two ways to draw can only be compared at a fixed exposure, `exposure 0 off`. The automatic exposure follows the finished picture and hides a difference in brightness.

### When a frame is late

The next frame normally starts when the screen has taken the last one. If the card needs 17 ms, it has just missed that moment and rests until 33 ms. In that rest it also lowers its clock. When a quarter of the last 32 frames came late, Ray therefore starts one more frame before the screen asks for it. On 23 December 2026, on a Radeon RX 7900 XTX at 1833 × 997, that brought the [tour from the forest to orbit](../scenes/planet/tour.scene) from 30 to 33 ms between frames down to 17 to 19 ms. The decision record [ADR-018](adr/ADR-018-a-planet-of-tiles.md) has the details.

## Look up, estimate, queue, refresh

Most of the light and visibility that a frame needs was already found a frame ago. Does this leaf see the sun? Which lamps reach this piece of floor? Such a query takes a ray, and the ray costs the same each time. So nearly all light in Ray follows one rule, which comes from the decision record [ADR-016](adr/ADR-016-good-enough-now-exact-later.md).

![A query is first looked up in the cache, then estimated, then put in a queue with a fixed length. A pass traces the queue and stores the results. Cached results are traced again now and then.](media/how-loop.svg)

1. **Look up.** If the cache has a result that still holds, use it.
2. **Estimate.** If not, take a cheap estimate: a coarse map, a neighbor or an older result.
3. **Queue.** Put the query in a queue. A pass sends the rays of the whole queue and stores what they find.
4. **Refresh.** Trace again now and then. New results are checked often, old ones rarely.

The queue matters as much as the cache. Ray hands work to the graphics card in groups of 256 pixels or splats. The card runs them in bundles of 32 or 64 that go through the program in step, and each bundle waits for its slowest member. If two or three of them send a ray, that costs nearly as much as if all did. With a queue, every one in a bundle has a ray to send. Patches of bounce light send 32 rays each, so eight of them share a group. ADR-016 measured this on the first landscape, on a Radeon RX 7900 XTX at 1833 × 997. That version is older than the planet, so only the comparison counts:

| Sunlight of the splats | Time on the card for a frame |
| --- | ---: |
| No rays at all, as the limit | 48 ms |
| A ray for each splat in each frame | 90 ms |
| Cached, repeated for single splats at random | 85 ms |
| Cached, repeated for whole groups | 68 ms |
| Cached, estimated and queued | 54 to 56 ms |

Each queue has a fixed length, its budget. What does not fit is dropped and comes up again in a later frame. So a sudden turn of the camera costs quality for a moment and not time.

| Work | Budget for one frame | Where |
| --- | --- | --- |
| Bounce light of a patch | 768 patches with 32 rays each | [cache.glsl](../shaders/includes/field/cache.glsl) |
| Reflection in rough metal | 2,048 patches with 16 rays each | [gloss.glsl](../shaders/includes/field/gloss.glsl) |
| Bounce light of moving lamps, off by default | 1,024 patches with 64 rays each | [memory.glsl](../shaders/includes/field/memory.glsl) |
| Sun, seen from splats | 524,288 rays | [levels.glsl](../shaders/includes/field/levels.glsl) |
| Lamps of a land, seen from pixels | 524,288 rays | [lamps.glsl](../shaders/includes/field/lamps.glsl) |
| One more ray for a pixel on an edge | 32,768 pixels | [lens.glsl](../shaders/includes/field/lens.glsl) |
| Splats drawn | 2 million in motion, up to 4 million at rest | [splat.cpp](../src/apps/ray/splat.cpp) |
| Placing finished tiles | 3 ms on the processor | [live_land.cpp](../src/apps/ray/live_land.cpp) |

Not every query goes through a queue. A pixel on the ground sends its own ray to the sun during the `camera` step. There one random number is drawn for each block of 16 × 16 pixels and not for each pixel, so again whole groups send rays together.

A picture for a file may take its time. With `--screenshot`, a land waits for all its tiles, and a room traces every lamp for every pixel.

## Three shaders share one picture

A shader is a program that runs on the card once for each pixel. The one behind most steps, [ray.comp](../shaders/ray.comp), contains the code for glass, mirrors, lamps, solids that are cut out of each other, textures, plants, air and clouds. That is a burden even where none of it is in view. The driver sets aside memory for each ray by the longest way through the program, and that makes even its simplest step slow.

Vulkan has a remedy, the specialization constant. It is a number that is filled in when the program is prepared and not while it runs. If the constant says that there is no glass, the driver removes all code for glass. Ray makes three programs for the camera step from one source this way.

![A picture in blocks. Most see only land and go to the small shader. Blocks on a wall or a shadow go to the matte one, blocks on a glass ball to the whole one. Bars show their sizes.](media/how-blocks.svg)

The small one draws land without shapes. The matte one also knows the shadows of shapes, and shapes that are matte, which means without gloss, mirror or glass, and the whole one knows everything. The small one counts 17,064 lines of SPIR-V, the language between source and driver, against 39,161 for the whole one. These numbers are for the camera step of commit c6279cb, with all constants filled in by `spirv-opt`.

At first one stone anywhere in a scene brought back the whole shader for every pixel. Now the `air` step works out for each block of 16 × 16 pixels what its rays could meet: a shape, only the shadow of one, or neither. All three programs run over the picture, and each skips the blocks that belong to the others. A land without any shape or mesh of its own needs no blocks. There the small program draws everything.

Ray makes the small programs for a land without a floor, glowing shapes, point lights or spotlights. A room gets one too if it has at least 32 meshes, all of them matte, and no shapes, physics, caustics or any of those lights. The lamps of a land are none of these, so the small one draws the whole [town](how-light-gathers.md#a-town-of-lamps).

| The box in the meadow | Who draws what |
| --- | --- |
| [![A box with one red and one green wall on a yellow meadow, with a glass ball, a mirror ball and a gem inside](media/how-box.jpg)](media/how-box.jpg) | [![The same view in green, with an orange band around the box and red blocks on the glass inside](media/how-box-blocks.jpg)](media/how-box-blocks.jpg) |

The small shader draws the green part, the matte one the orange and the whole one the red. The orange band is wider than the shadow on the grass. The test uses a box around each shape and takes its shadow as a beam that goes on through the ground. That makes the test quick, and its result is never too small.

Before the blocks, a stone behind the camera took the valley from 14 to 26 ms, although nobody saw it (commit adea87b). This is what the small shaders saved at commit a8b73d4, and `RAY_ONE_SHADER=1` lets you compare on your card:

<!-- times:shaders -->

| View | With small shaders | The whole one everywhere |
| --- | ---: | ---: |
| The box in the meadow, from afar | 15.5 to 15.8 ms (load 12, 24) | 26.0 to 29.9 ms (load 12, 25) |
| The planet, without any shape | 10.2 to 10.4 ms (load 12, 22) | 19.4 to 22.3 ms (load 13, 26) |

*Measured with [explainer.py](../tools/explainer/README.md): AMD Radeon RX 7900 XTX (RADV NAVI31), Mesa 26.3.1-arch1.3, 1833 × 997, commit a8b73d4, 2026-12-24, load 12 to 26 on 32 threads. 2 rounds each, and a cell with two numbers has the least and the most.*

<!-- /times -->

With one shader, the second view also draws fewer splats, because the budget at rest stops growing once a frame takes 15 ms. The gain is therefore larger than it looks.

## Memory, and a short way into it

A graphics card has fast memory of its own. Between it and the processor lies a bus, PCI Express, which is much slower than either memory. So where a thing is kept, and how it crosses the bus, decides much of the time of a frame.

![System memory on the left, graphics memory on the right. Tiles and maps are written straight across the bus, lists and lamp states are copied, small changes travel inside the commands, and counts come back.](media/how-memory.svg)

The usual way has two steps. The processor writes into a buffer, a reserved piece of memory, on its own side of the bus, and the card copies it over. Such a buffer is called a staging buffer. It needs memory twice, and the copy has to find its place among the other work of the card.

There is a shorter way. A card shows a part of its memory to the processor through a window, the base address register or **BAR**. For a long time this window was 256 MB wide. With **resizable BAR** it spans the whole memory of the card. The processor can then write there as if it were its own. Vulkan offers such memory with three memory property flags: `DEVICE_LOCAL`, so it lies on the card, `HOST_VISIBLE`, so the processor can reach it, and `HOST_COHERENT`, so nobody has to flush a cache. Ray uses it for these:

| What | Size | How it is used |
| --- | ---: | --- |
| Splats of models and of all tiles | 24 million of 56 bytes for tiles, 1.3 GB | The buffer is divided into pages of 256 splats, and a finished tile is written straight into any free ones. When room gets short, the tiles that have been out of use longest give their pages back, but only once no frame that the card still works on can read them. See [tile_pages.h](../src/apps/ray/tile_pages.h) |
| Maps of shadows, leaves, hills and clouds | 128 MiB for the shadows of plants alone | Threads draw a new map and write it into a spare buffer on the card. When it is done, the card copies it over the old one. See `refreshMaps` |
| Photographed scenes | 144 bytes for each splat | Written once when the scene loads. See `createDirectBuffer` |

The third one has numbers. Before 22 December 2026 the splats of such a scene lay in system memory, and the card fetched them over the bus in each frame:

| Orbiting a photographed scene | In system memory | On the card |
| --- | ---: | ---: |
| 1 million splats | 15.6 ms | 6.4 ms |
| 3 million splats | 40.0 ms | 9.4 ms |

Radeon RX 7900 XTX, PCI Express 4.0 with 16 lanes, 800 × 600, from [pull request 14](https://github.com/aaronsb/ray/pull/14), commit bbaafbb. What the direct way saves for tiles against a staging copy has not been measured.

This way has limits of its own. Writing one long run is fast, so a tile is finished in system memory and then goes over in one piece. Reading back is very slow, so Ray only writes and keeps its own copy of what it still needs.

Other things take other ways:

- **A staging copy** brings textures in at the start, with their mip levels and compressed as BC7 or BC4, and, in each frame, the list of plants with their levels. The [light memory](how-light-gathers.md#lamps-that-move) of moving lamps goes back and forth between both memories this way.
- **Inside the commands** travel small things that change often: the camera, the lamps and the places of things that moved. Vulkan allows up to 64 KiB for one such update, and Ray strings several together.
- **Corners and triangles** of meshes are in memory that the processor can write and that need not lie on the card. On the card used here this is system memory. The hardware does not need them to search, because its ray trees hold what it takes. Ray looks them up for the triangles that a ray has met.
- **What the card makes itself** never leaves it: patches, cells, sun rays, depth and all pictures. Only a few counts come back.

A photographed scene falls back to system memory on a computer without resizable BAR. A land does not. It asks for one buffer of more than 1.3 GB in that memory, and if the card has none, Ray stops with a message.

## What it costs

The tables on these pages come from one script, and the line below each says from which commit, card and day they are. All are from commit a8b73d4. Since then, main has gained clouds of all kinds, coasts, more patches of light in a frame and mip levels, so times today can differ. They count milliseconds on the graphics card for one frame unless they say otherwise. The load is the number of threads that wanted to run on the processor, one number for each round. The computer had other work to do, and a busier round was sometimes slower, up to 25 %, and sometimes faster, up to 13 %. So a smaller difference between two rows says little. Compare within a table, since Ray changes from day to day.

### Time for each step

The steps are those of the faster round. What is missing to the whole, up to a millisecond, belongs to the smaller steps. The pendant swings, so its times differ most.

<!-- times:steps -->

| Scene | Load | Whole frame | `field` | `camera` | `find` and `light` | `sunrays` | `draw` and `resolve` |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| [cornell](../scenes/showcase/cornell.scene) | 14, 17 | 10.4 to 12.5 | 0.3 | 10.0 |  |  |  |
| [radiosity](../scenes/showcase/radiosity.scene) | 12, 18 | 10.6 to 11.8 | 0 | 10.4 |  |  |  |
| [pendant](../scenes/physics/pendant.scene) | 12, 23 | 27.8 | 5.8 | 21.2 |  |  |  |
| [lamps](examples/lamps.scene) | 10, 23 | 11.0 to 11.7 | 0.1 | 10.7 |  |  |  |
| [forest](../scenes/planet/forest.scene) | 10, 24 | 15.9 to 16.8 | 0 | 11.1 | 0.9 | 0.4 | 3.2 |
| [planet](../scenes/planet/planet.scene) | 12, 22 | 10.2 to 10.4 | 0 | 4.5 | 0.9 | 0 | 4.4 |
| [ridge](../scenes/planet/ridge.scene) | 11, 22 | 12.2 to 15.3 | 0 | 5.4 | 0.8 | 0.2 | 5.6 |
| [noon](../scenes/planet/noon.scene) | 26, 30 | 11.5 to 12.2 | 0 | 4.4 | 0.7 | 0 | 6.0 |
| [orbit](../scenes/planet/orbit.scene) | 5, 23 | 9.6 to 9.7 | 0 | 6.2 | 1.1 | 0 | 1.9 |
| [town](../scenes/planet/town.scene) | 7, 22 | 25.7 to 27.1 | 0 | 14.2 | 8.2 | 0.5 | 2.5 |
| [cornell-meadow](../scenes/planet/cornell-meadow.scene) | 8, 24 | 13.9 to 16.0 | 1.0 | 11.9 | 0.2 | 0 | 0.2 |

*Measured with [explainer.py](../tools/explainer/README.md): AMD Radeon RX 7900 XTX (RADV NAVI31), Mesa 26.3.1-arch1.3, 1833 × 997, commit a8b73d4, 2026-12-24, load 5 to 30 on 32 threads. 2 rounds each, and a cell with two numbers has the least and the most.*

<!-- /times -->

### How much is in a frame

The rays are those that splats and pixels queue in one frame, once the view has settled.

<!-- times:amounts -->

| Scene | Splats drawn | Plants drawn as splats | Plants in the ray tree | Tiles of ground, forest, sky | Rays on the list | Graphics memory |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| [forest](../scenes/planet/forest.scene) | 2.3 million | 20,054 | 6,803 | 801 / 1,927 / 934 | 38,828 | 5.1 GiB |
| [planet](../scenes/planet/planet.scene) | 3.1 million | 5,969 | 0 | 804 / 1,919 / 941 | 0 | 5.1 GiB |
| [ridge](../scenes/planet/ridge.scene) | 3.1 million | 5,385 | 2,327 | 806 / 1,926 / 941 | 316 | 5.1 GiB |
| [noon](../scenes/planet/noon.scene) | 3.3 million | 0 | 0 | 529 / 1,387 / 791 | 0 | 5.1 GiB |
| [orbit](../scenes/planet/orbit.scene) | 0.7 million | 0 | 0 | 231 / 639 / 948 | 0 | 5.1 GiB |
| [town](../scenes/planet/town.scene) | 1.6 million | 3,148 | 12,835 | 795 / 1,885 / 941 | 56,671 | 5.1 GiB |
| [cornell-meadow](../scenes/planet/cornell-meadow.scene) | 465 | 17,744 | 52,913 | 820 / 1,898 / 936 | 0 | 5.2 GiB |

*Measured with [explainer.py](../tools/explainer/README.md): AMD Radeon RX 7900 XTX (RADV NAVI31), Mesa 26.3.1-arch1.3, 1833 × 997, commit a8b73d4, 2026-12-24, load 5 to 30 on 32 threads. 2 rounds each, and a cell with two numbers has the least and the most.*

<!-- /times -->

What a frame draws is kept small. Each splat in view takes 32 bytes on its way to the screen. Before commit 983cd05 it took 128, and the view from the ridge needed 5,584 MiB instead of 5,218 and 12.3 ms instead of 11.7, on the same kind of card.

Some numbers follow from the code and hold on any card. The 35 models of plants have 1.9 million triangles together, and the largest, a hemlock, has 167,000. A tile of 128 m holds up to 800 trees, and up to 320 such tiles have a place at the same time. At most 1,536 tiles of ground have a place on the card, with 8,704 triangles each. All land of the planet follows from a few numbers in the scene, so none of it is on disk.

### In motion

A camera that moves needs new tiles, trees and rays in every frame. The tour goes from the forest to 400 km and back in a minute.

<!-- times:tour -->

| [tour](../scenes/planet/tour.scene), one minute (load 14, 31) | Median | Slower in 1 of 20 |
| --- | ---: | ---: |
| On the card | 10.3 to 10.6 ms | 20.7 to 24.9 ms |
| From frame to frame | 17.4 to 17.5 ms | 31.6 to 40.1 ms |

*Measured with [explainer.py](../tools/explainer/README.md): AMD Radeon RX 7900 XTX (RADV NAVI31), Mesa 26.3.1-arch1.3, 1833 × 997, commit a8b73d4, 2026-12-24, load 14 to 31 on 32 threads. 2 rounds each, and a cell with two numbers has the least and the most.*

<!-- /times -->

[ADR-018](adr/ADR-018-a-planet-of-tiles.md) has more paths, from before the lamps, the focus and the blocks.

## What it cannot do yet

- **Rays meet no splats.** A mirror shows trees up to about 700 m and bare hills behind them.
- **Small steps show.** A tree or a tile changes its level at once, without a fade.
- **Estimates are sometimes wrong for a moment.** A shadow that comes into view starts as an estimate and sharpens over some frames. Bounce light trails a lamp that moves.
- **The caches have a fixed size.** When more patches or cells are in view than have a place, some show ambient light or are traced again and again.
- **Thin things slip through.** A shadow narrower than a cell, or a caustic that no ray of the grid hits, can be missing.
- **A wall does not cull the land behind it yet.** Leaving out what is hidden behind something solid is called occlusion culling. Ray does it for splats and not for tiles, so from a room without a window it still chooses and places the tiles of the whole valley.
- **A scene with shapes of its own does not travel.** The [origin](how-land-grows.md#an-origin-that-shifts) stays at the start, and far away numbers get coarse.
- **It needs much from the card.** Ray queries in hardware are required, and a land also needs more than 1.3 GB through a resizable BAR. All times here are from one model of card. Others are not tested.

The [limits of the planet](planet.md#limits) and the [feature matrix](feature-matrix.md) list the rest.

## Work in progress

What stands here is on a branch and not on `main`. Everything else on these pages describes `main`.

### Corners and triangles on the card

Rays look up the corners of the triangles they meet, and today they do so over the bus. On `explore/lake` corners and triangles lie on the card, and the processor writes them there through the BAR. At the shore of a lake a frame went from 19.9 ms to between 17.4 and 18.1 (commit 6dee70e, 23 December 2026, Radeon RX 7900 XTX, 1833 × 997).

### Waves without grain

The surface of a lake, also on `explore/lake`, is full of waves smaller than a pixel. If one ray by chance stands for all of them, it meets a dark hill in one pixel and the bright sky in the next. The first version had strong [grain that stands still](how-light-gathers.md#why-the-grain-stands-still), and a look-up of the mean is taking its place.

### How long can an update wait?

If work can wait, one has to know for how long. A useful measure is the pixel. A thing beside your way seems to move against what is behind it. As long as an old result for it is wrong by less than a pixel, nobody can see that it is old.

The time follows from three numbers: the distance, the angle of a pixel and your speed. For a walker, each 1.7 km of distance adds a second.

![Two rising lines over the distance. For a walker, all beyond 29 m may wait longer than a frame. For a flight at 150 m/s that starts at 3.1 km.](media/how-late.svg)

A walker at 1.4 m/s leaves 0.6 seconds for a thing 1 km away and nearly 3 seconds at 5 km. In flight at 150 m/s it is 5 and 27 ms, so distance adds hardly any time there. A longer lens shortens the time as well: with 200 mm in place of 30 it is 6.7 times less.

This has limits:

- What moves by itself brings its own speed. The shadow of a cloud that drifts at 9 m/s, 1 km away, has 90 ms.
- When the camera turns, new things are due as they come into view. When it jumps, everything is due at once.
- A cause has to come before its effect. If a far lamp could wait, the wall next to you that it lights must not change first.

This is part of a draft for one scheduler that decides what is kept in which memory, ADR-022 on `explore/streaming`. No code uses the number yet. Today the [focus](how-land-grows.md#the-focus) and the size on the screen decide what comes first.

## Look inside yourself

Set `RAY_SHOW` to one of these names when you start Ray. The colors replace the picture, and only its brightness stays. The last two names only press **F8** or **F9** at the start, and the same key switches the view off again. [show.h](../src/apps/ray/show.h) has the full legend.

```sh
RAY_SHOW=detail ./build/ray --view --scene scenes/planet/ridge.scene
```

| Name | Where | What it paints | Colors |
| --- | --- | --- | --- |
| `blocks` | Land. A room is all red | Which shader drew each block | Green: small. Orange: matte. Red: whole |
| `detail` | Land | What stands for a plant | White: triangles. Green to orange: its splats, ever more merged. Red: about ten splats. Magenta: about four. Violet to blue: one for a stand of trees |
| `tiles` | Land | How wide the tile is that a thing belongs to | Green 128 m, yellow 256 m, orange 512 m, red 1 km, magenta 2 km, violet 4 km, blue 8 km, then again from green |
| `rays` | Land | How many rays to the sun are cached for a place | Red: none. Orange: 1 to 3. Yellow: 4 to 11. Green: 12 to 15. White: one more in this frame. Blue: a map is used instead |
| `shadows` | Room with a glowing ball or a point light. Panels are not counted | How much of the light has a known shadow | Green: all. Red: this pixel sends rays |
| `depth` | Land | How far one can see into the splats | Green: 4 m, through red and violet to blue: 16 km. White: up to the sky |
| `focus` | Land | The share of detail | Yellow: all. Blue: half. A red cross shows where the focus of the tiles is |
| `patches` | Both | The state of the patches of bounce light, as **F8** | Blue: none. Amber: refining. Green: settled. Pink: out of samples |
| `bounce` | Both | Bounce light alone, six times as bright, as **F9** | |

The view is a specialization constant too, so it takes no time in the ordinary picture. **F6** draws the meshes of a room as splats, and [`--stats`](scene-controls.md#the-terminal) prints the numbers of this page while you fly.

## Where to find it in the code

| Part | Files |
| --- | --- |
| Order of a frame | `recordComputeCommands` in [ray_renderer.cpp](../src/apps/ray/ray_renderer.cpp) |
| All steps of the camera and the light | [ray.comp](../shaders/ray.comp) and [shaders/includes/field](../shaders/includes/field) |
| Tiles, threads, origin shift | [live_land.cpp](../src/apps/ray/live_land.cpp), [land_frame.h](../src/apps/ray/land_frame.h) |
| Merging and picking splats | [splat_levels.h](../src/apps/ray/splat_levels.h), `LevelPass` in [splat.cpp](../src/apps/ray/splat.cpp) |
| Focus | [focus.h](../src/apps/ray/focus.h) |
| Ray tree and maps of light | [world_tree.cpp](../src/apps/ray/world_tree.cpp) |

[Architecture](architecture.md) describes the program around the renderer, from the editor to the tests, and the layout of its buffers.
