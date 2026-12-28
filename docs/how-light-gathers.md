# How light gathers

A wall is lit by the lamp, by the floor that the lamp shines on, by the sky in the window and by a bright spot that a glass throws on it. Each of these arrives in its own way, and Ray keeps each in a cache that fits it. This page goes through them. It continues [How Ray draws a frame](how-it-works.md), which explains the rule behind all of them: [look up, estimate, queue, refresh](how-it-works.md#look-up-estimate-queue-refresh).

| Light | Where the result is cached | Estimate until then |
| --- | --- | --- |
| Bounced off walls and floors | [Patches](#bounce-light-in-patches) of 0.24 units on the surface | Ambient light, the same from all sides |
| Of lamps in a room, whether they are hidden | [Shadow cells](#shadows-of-many-lamps), 8 to 16 pixels wide | Nothing, the pixel sends rays itself |
| Bounced, of lamps that move | [States](#lamps-that-move), one for each place of a lamp | The states of places nearby |
| Of the sun, on splats | [A word for each splat](#sunlight-on-a-splat) | A map of the shadows of plants |
| Of the sun, on ground, trunks and walls | [A word for each cell](#sunlight-on-the-ground) as wide as a pixel | A cell two or four times as wide, and the same map |
| Of lamps on a land | [A word for each cell and lamp](#a-town-of-lamps) | Half of the light, or the share of a wider cell |
| Bent and focused by glass | [A grid of tiny cells](#caustics) in space | Nothing |

## Bounce light in patches

Put a white block next to a red wall, and its side turns pink. The light has bounced off the wall. To know how much, one has to look from the block in all directions, which takes many rays. But the result hardly changes from one pixel to the next. So Ray measures it at a few places and shares it.

Such a place is a **patch**. It stands for a cell of 0.24 units on one surface. A unit is the length that the scene counts in, and on a land it is a meter. A patch stores its position, the way it faces, the mean of the light that arrived so far and how much the measurements differ. There is room for 262,144 of them.

1. A pixel looks up the patches around the point it sees, 25 on a flat face and up to 27 elsewhere. It blends them, near ones more than far ones, along a Gaussian. Patches that belong to another surface or face another way do not count.
2. If its own patch is missing or still uncertain, the pixel puts it in a queue. Many pixels share a patch, and only the first one of a frame queues it.
3. At the start of the next frame, up to 768 patches from the queue are measured. Each sends 32 rays into the half of space above it and works out the light where they land.

Who gets the 768 places is the task of the scheduler. There are four queues, by priority. Visible holes come first. Then come patches that are uncertain, large on the screen or quickly moving through it. The third queue holds slow refinements, the last one patches that were only seen by way of glass or a mirror. A patch is done when its error is small enough, after 6 to 32 rounds. Then it costs no more rays, and a room at rest needs none.

| After 5 frames | After 250 frames | After 600 frames |
| --- | --- | --- |
| [![A room in amber with blue gaps](media/how-patches-5.png)](media/how-patches-5.png) | [![The room in amber, pink around the panel at the top, with the first green on the floor and the low block](media/how-patches-250.png)](media/how-patches-250.png) | [![The room with a pink ceiling and green floor and blocks](media/how-patches-600.png)](media/how-patches-600.png) |

Blue has no patch yet, amber is still being refined and green is settled. Pink has used up its rounds. That happens near the bright panel on the ceiling, where a few rays that meet a bright spot make the measurements differ most.

[![The same room with pink and green light on white blocks](media/how-bounce-600.jpg)](media/how-bounce-600.jpg)

*What the patches hold after 600 frames: the bounce light alone, six times as bright as in the picture. Both blocks are white. Their color comes from the red wall on the left and the green one on the right.*

In a room Ray follows one bounce. Shapes on a land go further, because there a measuring ray also collects the light stored for the wall it meets. Patches pass light to each other this way, and over many rounds all bounces add up.

The [light field guide](light-field.md#how-the-next-batch-is-chosen) has the formulas and the reasons, also for [rough metal](light-field.md#rough-metal-collectors), which keeps patches of its own that also store a direction. [Rays and splats](rays-and-splats.md) introduces patches with drawings.

## Shadows of many lamps

What a lamp does to a wall is easy to work out from its distance and direction. Only one part needs a ray: whether something stands in between. With ten lamps that is ten rays for each pixel, or many more in the soft edge of a shadow.

Ray cuts space into small cubes, **shadow cells**, that are 8 to 16 pixels wide at any distance. Before a frame is drawn, each cell in view sends one ray to every lamp, from a point that a pixel has just looked at. It notes which lamps it saw and which it missed. Then it merges its results with those of its neighbors.

- If all of them saw a lamp, the pixels in the cell are lit by it, without a ray.
- If none did, they are in its shadow, also without a ray.
- If they disagree, an edge is near. Only then do pixels send rays, up to 16, which all lamps with mixed results share.

After 64 tests a cell only looks again every 16 frames, until a lamp or a shape moves.

| Ten lamps among columns | Where cells suffice |
| --- | --- |
| [![A room with ten small lamps, four columns and a block](media/how-lamps.jpg)](media/how-lamps.jpg) | [![The same room in green with red spots at the feet of the columns](media/how-lamps-shadows.jpg)](media/how-lamps-shadows.jpg) |

In green areas all shadows come from the cells. Red and brown spots, mostly at the feet of the columns, are the edges of shadows where pixels send rays of their own.

The cells save more than half of the frame here:

<!-- times:lamps -->

| Ten lamps | With cells | All traced |
| --- | ---: | ---: |
| [lamps.scene](examples/lamps.scene) | 11.0 to 11.7 ms (load 10, 23) | 24.1 to 25.3 ms (load 7, 22) |

*Measured with [explainer.py](../tools/explainer/README.md): AMD Radeon RX 7900 XTX (RADV NAVI31), Mesa 26.3.1-arch1.3, 1833 × 997, commit a8b73d4, 2026-12-24, load 7 to 23 on 32 threads. 2 rounds each, and a cell with two numbers has the least and the most.*

<!-- /times -->

The [guide](light-field.md#shadows-of-many-lamps) lists the exact limits. There are cells for the first 32 lamps, and the scene of the picture is [lamps.scene](examples/lamps.scene).

## Lamps that move

When a lamp moves, all patches are out of date at once, and at 768 per frame they need a while to catch up. An experiment, switched on with **F5**, turns this around. It does not store how bright a patch is. It stores how bright the patch would be if a white lamp of strength 1 stood at a certain place.

That stays true whatever the lamps do, because light transport is linear. The bounce light of three lamps is the sum of the bounce light of each, times its color and strength. So Ray keeps a **state** for each place where a lamp has been, about every half unit. For a lamp in between it blends up to four states.

A state needs 2 MiB. The 128 that are near the lamps stay on the card, and up to 1,024 fit into system memory. When a lamp heads for a place that it has passed before, the state is [copied back](how-it-works.md#memory-and-a-short-way-into-it) ahead of time. [ADR-014](adr/ADR-014-remember-light-by-lamp-position.md) has the first measurements. The experiment works for glowing spheres in scenes without physics.

## Sunlight on a splat

A splat far away can stand for a thousand leaves. How much sun it gets is a share between 0 and 1: some of its leaves are lit and others lie in the shadow of the tree in front.

![A splat looks up its cached rays. Their share is mixed with an estimate from a map. A query goes into a queue, and one pass sends all rays of the queue and caches the results for the next frame.](media/how-splat-light.svg)

The cache for that is one large table on the card with 16,777,216 places. Four places that follow each other form a set. A splat may use any place of its set, and when all four are taken, it replaces one that has been out of use for a while, or else the one with the fewest rays. The caches of processors are built like this. It is called a four-way set-associative cache. A place holds a single word of 32 bits:

| Bits | Meaning |
| ---: | --- |
| 20 | Tag: which splat it belongs to. A number worked out from the position of the splat and the direction of the sun |
| 4 | When it was last used, in steps of 128 frames |
| 4 | How many rays were sent, up to 15 |
| 4 | How many of them reached the sun |

The splat divides the last two numbers and has its share. Each ray starts at another point of the splat and aims at another point of the sun's disk. That gives a shadow a soft edge that gets wider with the distance to the tree that casts it.

A new splat has sent no ray yet. It starts with an estimate. The first source is a map of 4,096 × 4,096 cells, seen from the sun, that holds how much leaf each ray of light has crossed and where. The second is a wider cell of space around the splat, which all splats in it fill together, and which still has rays when a turn of the camera brings up other splats of the same tree. With each ray of its own the weight of the estimate falls, and from the fourth ray on it is zero.

New rays follow the same idea. A splat without a ray queues one at once. One with a few rays does so in every eighth frame on average, and from 12 rays on in every 128th. When 15 rays are reached, the oldest lose weight, so a slow change still gets through. The [step `sunrays`](how-it-works.md#one-frame-from-start-to-end) sends up to 524,288 of these rays per frame.

Beyond 250 m a splat sends no rays and takes its share from the map, which costs nothing more. The map is coarser than rays. In a test on 24 December 2026, without the light of the sky, trees traced as triangles came out 9 to 28 % brighter in green on average with the map than with rays at every distance, depending on the view and the sun. Such trees go over to the map between 120 and 280 m.

| In the second frame | After some seconds |
| --- | --- |
| [![A meadow in white and red between blue forests](media/how-land-rays-1.jpg)](media/how-land-rays-1.jpg) | [![The same meadow in green between blue forests](media/how-land-rays-60.jpg)](media/how-land-rays-60.jpg) |

The color tells how many rays are cached for a place. White places send one right now, red ones have none yet, and green ones have 12 or more. Blue is the reach of the map. Bare ground beyond a kilometer is green again, because there rays look for the edges of the shadows of hills. No tree gets in their way, so they are cheap.

A cached result can become wrong. If a tile of trees arrives late, rays from before went past them. Then older results of leaves and lamps count as four rays at most, and new ones soon outweigh them. Places on the ground and on shapes start over without the old ones, at most every 16 frames, because bare ground has about four rays by then and all of them are lit. If a mesh moves, or the [origin shifts](how-land-grows.md#an-origin-that-shifts), the whole table starts over. Dropping cached results or giving them less weight is called invalidation. And because four bits of time run around after 2,048 frames, each frame goes through a part of the table and drops what nobody used for long.

## Sunlight on the ground

Ground, trunks and walls are traced, so they have no splat to store it for them. The pixel computes a key instead: the cell of space that its point lies in, about as wide as a pixel, together with the surface and the side it faces. This key has a place in the same table. The camera can move, and the cell keeps its rays.

Here a pixel sends its rays itself. A cell with fewer than four rays gets one in each frame, or in every fourth if a cell two or four times as wide already has enough. Later it is one in 8 and then one in 64. One random number decides for a whole block of pixels, so that neighbors on the card work together.

On a smooth wall so few rays would show as speckles. So where a shape gets sun in part, at the edge of a shadow, the pixel sends 12 more rays, spread over the disk of the sun, and takes their share. No cache keeps it, so the pixel sends them again in the next frame.

| In the second frame | After 60 frames |
| --- | --- |
| [![The floor of a forest with curved bands of white and red](media/how-forest-rays-2.jpg)](media/how-forest-rays-2.jpg) | [![The same floor in yellow with some green](media/how-forest-rays-60.jpg)](media/how-forest-rays-60.jpg) |

On the left almost every cell sends its first rays. The bands show how pixels fall into the cells. On the right most have between 4 and 11 rays, in yellow. The trunks are gray, since the side in view is turned away from the sun and needs no ray.

Further away maps take over step by step, between 120 and 280 m for the shadows of plants. A second map holds the height that the shadows of hills reach, in four grids of 256 × 256 cells, the widest of which spans about 200 km. Threads draw both anew when the camera has moved by 250 m or the sun by a third of a degree. A third map holds how much cloud lies toward the sun, in one layer for heaps and storms and one for the sheets above. It reaches at least 50 km and lasts longer. [A planet](planet.md#light) describes what this looks like.

The sky lights the land from all sides. A map of 512 × 512 cells tells how much leaf is above a point, and the light of the sky fades through it.

## A town of lamps

[A town at night](../scenes/planet/town.scene) has 1,856 lamps. Testing each of them for each pixel would take far too long, and most are too far away to matter. Ray sorts them into a tree. Lamps close together form a group, and groups form larger ones. Seen from a place, a group counts as a single lamp unless somebody could notice the difference there. What could be noticed is measured against the light that the place has anyway, so a lamp counts for less in a bright street.

The same number decides about shadows. A lamp that adds much to a place gets a shadow as fine as a pixel, and rays often check it. A faint lamp gets a coarse one. The results go into the same table as those for the sun, with the lamp in the key.

The ground below a lamp shines as well. A thread follows the light from one piece of ground to the next and adds soft lamps where it lands. On 23 December 2026, on a Radeon RX 7900 XTX, a village of 114 lamps took 61 ms with each lamp taken alone and 18 ms with groups. The town took 24 ms at 2.5 GHz (commit 6e98e98).

## Caustics

Glass does not only let light through. It focuses it, into the bright spot below a lens or the sparks around a gem. These are **caustics**. A ray from the camera almost never finds them, because from the floor only one narrow path leads through the glass to the lamp. So Ray turns around and follows the light.

1. **Send.** A grid of light rays, 384 × 384 unless the scene says otherwise, starts at the sun or a projector. For the sun it is aimed at the glass alone. Each ray bends at every surface until it lands on something matte.
2. **Spread.** Four neighbors in the grid still belong together when they land. If the glass has pushed them together, their light falls on a small area, which is bright. If it has pulled them apart, it is dim. Ray spreads the light of each square of the grid over the place where its corners land.
3. **Collect.** The light goes into tiny cells in space, four million of them in a table. Many rays add to the same cell at once.
4. **Repeat.** Under the sun, each frame sends the grid again, toward another point of its disk and slightly shifted. After 128 rounds the picture is done. A projector gets by with one round, until something moves.
5. **Gather.** A pixel on the floor adds up the cells around it and divides by the number of rounds.

Glass made of triangles, such as a dragon, has its own grid. There the rays go to the corners of its triangles, and [more rays go inside](dragon.md#why-the-floor-can-also-lose-detail) where the corners disagree.

[![The light below a yellow glass ball three times, first as rows of red and green dots, then as finer ones, then smooth](media/how-caustics.jpg)](media/how-caustics.jpg)

*The light below a glass ball after 1, 8 and 128 rounds. The dots are single squares of the grid. Red and green lie apart because glass bends each color a little differently, and with more rounds they mix to yellow.*

White light splits into colors in glass, because each color bends a little differently. Then red, green and blue go their own ways. The projector of the [pendant](../scenes/physics/pendant.scene) sends 13 bands of color.

If only one moving thing changes, most paths stay the same. Under a projector that is small enough, Ray stores for each path which parts of the scene it went through, and only paths that the thing has touched are traced again. Gaps between paths are closed by a search [back from the wall to the lamp](light-field.md#can-the-wall-see-the-lamp).

On a land, caustics fall on shapes and on meshes that the scene brings itself. Ground and plants do not receive them.

## Why the grain stands still

Some light arrives from many directions at once. Which way does light leave a rough metal? Which point of a wide lamp should a ray aim at? The way out is chance: draw random numbers, follow one ray, and let the mean of many such samples come close to the right result. This is called Monte Carlo sampling. A picture made from few samples has **grain**.

Most renderers that trace paths draw new random numbers in every frame and blend the frames, or run a filter over them. In a room Ray does not. There the random numbers of the camera step start from the place of the pixel and from nothing else, in `initRNG` of [random.glsl](../shaders/includes/random.glsl). So a still view gets the same numbers in every frame, and the grain does not move.

![Above, three frames with different grain and their blend, which is nearly even. Below, three frames with the same grain and beside them an even picture from a stored mean.](media/how-grain.svg)

*A drawing, not a picture from Ray.*

What this gains is a steady picture. Nothing crawls and nothing trails behind a moving thing. A fault also stays in view until it is fixed, where a blend would hide it. What it costs is that this grain never averages out, however long you wait.

A land differs in two ways. While the view rests, Ray shifts the camera by a part of a pixel in each frame, and the step `smooth` blends about 16 of these pictures. That is there for smooth edges, and it evens out grain as well. And at the edge of a shadow on a shape, the [12 rays](#sunlight-on-the-ground) of a pixel take another pattern in each frame, although no cache keeps their result. So while the camera moves, the grain of such an edge changes from frame to frame.

So random sampling has to go wherever its noise shows, and a direct look-up of the mean takes its place. That is what most of this page is about:

| Question | With random samples | The mean that replaces them |
| --- | --- | --- |
| Which leaf does this ray meet, far away? | Hit or miss, so the forest flickers in motion | [A splat](how-land-grows.md#from-a-leaf-to-a-forest) that stands for all of them |
| Does this leaf see the sun? | Lit or dark | [A share](#sunlight-on-a-splat) from cached rays, or from a map |
| What does rough metal reflect? | One direction for each pixel | [Patches](light-field.md#rough-metal-collectors) that store a mean for each direction |

| One direction for each pixel | The stored mean |
| --- | --- |
| [![Speckles cover four metal shapes](media/rough-metal-before.png)](media/rough-metal-before.png) | [![The same shapes with even, soft reflections](media/rough-metal.png)](media/rough-metal.png) |

The caches themselves do draw new random numbers each time, because they add up the samples. The rule is therefore: **random numbers may change where a mean is stored, and stay the same where none is.** On a land, the shadow edges above are an exception.

A place where a mean is still missing is the [surface of a lake](how-it-works.md#waves-without-grain).

## Sky illumination at a surface

The light field within a medium includes a contribution reflected directly
from the ground. At a surface that contribution can arrive from the sky only
after scattering. The atmosphere buffer therefore carries a separate row
of 32 RGB samples for diffuse sky light at the bottom of the column.
The scattering calculation retains the ground contribution in the volume
and weights it by another scattering event for the surface. In a vacuum,
the incident beam is unattenuated and this diffuse row is zero. A purely
absorbing band can attenuate the beam without adding skylight.

The terrain report's `zenith` object samples the tables sent to the GPU.
It records direct transmission and a diffuse light estimate at 640, 550
and 440 nm with a unit light overhead. The diffuse estimate uses the
table's one-metre reference height and fixed ground reflectance of 0.1.
It is a diagnostic ratio. Actual irradiance depends on the light's
direction and power. Direct reflections, local occlusion and the night
light floor remain separate. A finite source still produces a penumbra.

Run the `air_day` test for vacuum, a trace column, pure absorption and
selective scattering. The application journeys `expedition` and
`atmosphere` check the tables in rendered scenes.
