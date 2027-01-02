# How a land grows

[A planet as big as the Earth](planet.md) has forests, mountains and clouds, and no file says where any of them are. They follow from a few numbers in the scene: the seed, and [landforms, a sea](landforms.md) and [weather](scene-format.md#lights-and-receivers) if it names them. While you fly, Ray works out what is near, roughly sketches what is far and throws away what lies behind you. This page explains how. It continues [How Ray draws a frame](how-it-works.md).

## Tiles that split

The height of the ground at a place follows from these numbers and the place alone, and so do its color and its trees. Any piece of land can therefore be made at any time, without knowing the pieces beside it.

The pieces are square **tiles**. The largest is a sixth of the planet. A tile can split into four, 16 times over, down to 128 m. Each has 64 × 64 cells, so the ground has cells of 2 m at best and of 130 km at worst.

In each frame Ray walks through this tree from the top and checks for each tile whether it would look too coarse from here. Ground splits when the camera is closer than 2.2 times the width of the tile. So detail falls off evenly in all directions, and a tile looks about as large on the screen wherever it is. There are two exceptions. Seen from high up, coasts split earlier, down to cells about 2 pixels wide, because a shoreline shows its corners before the ground does. And a long lens asks for finer tiles inside its view.

Ground, forest and low clouds have a tree each, since they need detail at different distances. High clouds and storms have a fourth, in scenes that name their weather.

| The ridge from the valley | Its tiles |
| --- | --- |
| [![Forest around a meadow, with mountains behind it](media/planet-ridge.png)](media/planet-ridge.png) | [![The same view as a checkerboard that gets coarser with distance, green in front, then yellow, red and magenta](media/how-land-tiles.jpg)](media/how-land-tiles.jpg) |

Green tiles are 128 m wide, yellow 256 m, orange 512 m, red 1 km and magenta 2 km. A tree has the color of its tile of forest, which can differ from the color of the ground below it. This view leaves out the clouds, or they would hide the land from high up.

[![The planet from space as a checkerboard of orange, red, yellow and magenta squares](media/how-orbit-tiles.jpg)](media/how-orbit-tiles.jpg)

*From a height of 180 km the smallest tiles are far wider. The colors repeat after seven steps: here yellow is 33 km, orange 66 km, red 131 km and magenta 262 km. Forest has finer tiles than the ground below it, so orange also shows beyond red.*

### Making them in time

In the first landscape, which was flat, a tile took 1 to 7 ms to make on one thread, and all of the about 1,500 tiles of a first view took 3 s ([ADR-017](adr/ADR-017-land-in-tiles-around-the-camera.md)). That is far more than a frame has, and one step of the camera can ask for many tiles. So the frame does not make tiles. It puts them in a queue, and threads work through it, three for every four that the processor can run at once, and 24 at most. They take first what fills most of the view.

Finished tiles then wait for the frame to put them in place. It spends up to 3 ms on that. The splats of a tile [go straight onto the card](how-it-works.md#memory-and-a-short-way-into-it). Ground also needs a structure that rays can search, which the card builds in the same frame.

**A tile stays until all four that replace it are there.** A fast camera sees coarse land for a moment and never a hole. A tile that is out of use keeps its place on the card until another needs it, and a copy in system memory for longer still, so a look back costs little or nothing. [Which tiles stay](architecture.md#which-tiles-stay) has the rules.

A view needs hundreds of tiles of ground and up to 2,000 of forest at once, as [this table](how-it-works.md#how-much-is-in-a-frame) shows. A window opens with what is there after 0.6 seconds and refines the rest.

## From a leaf to a forest

![What stands for a tree: triangles, its own splats, about ten splats, about four, one for a stand of trees, and at last the color of the ground.](media/how-detail.svg)

Up close a tree is a mesh with every leaf. The largest model has 167,000 triangles. When its leaves shrink to about the width of a pixel, splats take over.

Ray makes them once for each of the 35 models. At first each flat piece, such as a leaf, becomes one splat. Then groups of four merge into one, again and again, up to a few that stand for the whole tree. [splat_levels.h](../src/apps/ray/splat_levels.h) sees to it that a merged splat keeps the area of its leaves, their place, how far they spread and the main direction they face. That keeps the color of the leaves. The light is less exact: compared with the leaves of a fir and an aspen, without shadows, merged levels send back sunlight that is 1.4 to 4.4 % off on average, and light of the sky that is up to 34 % off in blue. (Calculated on the processor on 24 December 2026.) The groups are cut so that they come out thin where they can, or the limbs of a tree would merge into one round splat.

From 700 m on, a tree is no longer an object of its own. The tile of forest holds about ten splats for each of its trees, and from 1.8 km on about four. From 3.3 km on, one splat stands for all trees on a cell of the ground, which is 16 m wide or more. Tiles from 131 km in width carry the forest only in the color of the ground. In a tile of forest the few splats of a tree face any way. In place of a direction they keep how dense the forest is around them and how high they reach in it, and their light follows from that.

All these distances are for a picture of 1,200 lines through a lens of 30 mm. What counts is the angle of a pixel. A lens of 200 mm brings things closer, so trees keep their detail further out, but only inside the narrow view.

[![White trees in front, then green, yellow and orange ones, red forest behind a meadow and magenta slopes in the distance](media/how-land-detail.jpg)](media/how-land-detail.jpg)

*What stands for each tree on the ridge. White: triangles. Green over yellow to orange: the splats of a model, ever more merged. Red: about ten splats. Magenta: about four. Violet: one for a stand of trees, only on the hill at the left edge. The ground is gray.*

### Surveying an unvisited hillside

With a planted stream, Ray asks the provider for 64 sample plots per
visible tile at levels 2 through 9. It sends terrain measurements from
beneath the sea surface so a flattened water vertex cannot become a
root. The reply supplies scales and mesh references. At level 2 Ray
samples individual crowns. Farther away, it combines their area, height
distribution and material across the sloping footprint into Gaussians.
This estimates canopy cover on first approach without fetching every
128 m page. Individual identities and exact clearings resolve nearby.

Ray also requests optional `coverV1` on coarse pages. A provider can
supply the occupied fraction of each plot, a representative height in
metres, an effective one-sided area per occupied square metre and a
small model from the active palette. Level 1 reuses the four cached child
surveys. Levels 2 through 9 use one survey each. A nonempty dry plot
contributes one slope-aligned Gaussian before merging. Its material is
sampled by area from the model sketch with a stable tile seed. Lighting
bins account for plot width. This estimates unresolved cover and shade,
without placing individual stems or resolving sub-plot gaps. Providers
that omit the layer retain the existing canopy path.

Where adjacent occupied fractions differ, Ray scales their largest
difference by optical area and the pixel width of a plot. Above 24
contrast-weighted pixels it can request finer pages in the current
or predicted view. Available space limits this extra distance to 65%
of the normal range, or 20% when each child needs four regional pages.
The current page stays visible while the children load. This changes
which summaries arrive, leaving individual placement decisions alone.

Set `RAY_COVER_REFINE=0` before launch for the previous distances.
With `RAY_LOG_FRAMES=1`, `cover-pages` counts surveyed ground pages in
the selected cut and `cover-pieces` counts their contributions before
merging. Neither is a plant count or a count of final GPU splats.

When a level-one page contains just the surveyed ground layer and its
children are ready, the camera can draw both. Each fine instance gives
up projected area over the last 40 percent of the detail range. Each
survey Gaussian gains area over the same interval at its own centre.
This avoids a sharp square cut at the nearest corner. The children
still own shadows and picking. Frame logs count overlapping fine
instances in `sheet-mixed` and fully suppressed ones in `sheet-replaced`.
Mixed tree pages keep their previous transition.

A terrain-following Gaussian retains its slope when tested against the
depth buffer. Two filtered bands of colour variation use the local
scene coordinates reconstructed from its covariance. The bands add
contrast without additional instances or samples of a material atlas.
They can shift when the viewer changes its local frame.

A single splat can give a narrow tree the colour of its trunk all the
way to the tip. Ray checks each prototype's material sketches once per
surveyed tile. If the vertical standard deviation exceeds eight times
the lateral one, it groups sketches on either side of the mean height.
Both groups must hold over 5% of the area and their centres must be at
least the square root of their combined variances apart.

At level 2 each qualifying root gets two splats. Each takes its group's
share of area, mean height, spread and largest material. Coarser levels
keep one splat per occupied footprint and sample the two materials in
proportion to their areas, using the existing root selection draw.
This leaves later placements and root counts unchanged. A small crown
can still be less than a pixel wide. The test uses the mesh alone and
does not infer species, growth or site suitability.

`terrain.surfaceStream` reports cumulative `canopySurveys` and
`canopyFailures`. For a detailed resident page, `groups` counts accepted
placements by provider labels. Each crowded small-instance layer reserves
up to a quarter of its capacity for rare models, then fills by stable ID
rank. Rigid shapes without a trunk keep their mesh material when the
same stream also supplies plants.

See [joining terrain tiles](terrain-seams.md) for the boundary treatment.

### Which level for which tree

The processor goes through all trees in view and picks a level for each in every frame. The rule is the same for all: a splat may be so many pixels wide and no wider. The only question is how many.

At best a splat is 0.6 pixels wide. If that makes too many, the width grows until they fit. The budget lies between 2 and 4 million, and the time on the card decides. A frame that takes less than 80 % of a refresh of the screen lets it grow bit by bit, and one above 92 % makes it shrink. While the camera stays in one place, also while it turns, a frame may take 15 ms, so a turn keeps all detail. Splats also wait with getting finer until 60 frames after a turn, because tiles come and go in it.

Each tree and cloud keeps its level until the width that suits it has changed by 15 %. Otherwise the focus, which moves along with the view, would switch some of them with every small turn.

To know what fits, the processor has to know how many of the splats are hidden, and only the card can tell that. So the card reports how many it drew. The processor takes that share for its next estimate.

### Only what shows

In a dense forest most splats are behind others. Drawing them would cost time and change nothing. So the splats are tested in groups of 64 before anything else happens to them.

The test compares depths. The picture is divided into blocks of 8 × 8 pixels, and each block notes how far one can see through its most open pixel. That takes in both what the camera rays have just met and the splats of the last frame. A group further away than that, in all of nine blocks across it, is left out.

Last frame's splats are a little out of date when the camera moves. The test therefore allows some slack, and a group that was left out by mistake comes back in one of the next frames.

| Below the trees | How far each block lets one see |
| --- | --- |
| [![Trunks and branches of a forest with spots of sunlight](media/planet-forest.png)](media/planet-forest.png) | [![The same view in blocks from green on near trunks over orange to white gaps](media/how-forest-depth.png)](media/how-forest-depth.png) |

Green is 4 m and blue 16 km. White blocks are open up to the sky. All splats behind a green trunk or an orange crown are left out. From above it helps little: the gaps between the crowns let one see down to the ground nearly everywhere.

This is what the test and the edges of the picture leave over:

<!-- times:groups -->

| Scene | Groups tested | Groups left | Share |
| --- | ---: | ---: | ---: |
| [forest](../scenes/planet/forest.scene) | 239,638 | 86,687 | 36 % |
| [planet](../scenes/planet/planet.scene) | 111,241 | 80,963 | 73 % |
| [ridge](../scenes/planet/ridge.scene) | 119,084 | 78,972 | 66 % |

*Measured with [explainer.py](../tools/explainer/README.md): AMD Radeon RX 7900 XTX (RADV NAVI31), Mesa 26.3.1-arch1.3, 1833 × 997, commit a8b73d4, 2026-12-24, load 10 to 24 on 32 threads. 2 rounds each, and a cell with two numbers has the least and the most.*

<!-- /times -->

## The focus

When there is not enough detail for the whole picture, Ray reduces detail in the corners first and keeps the middle, where you most likely look.

![A bell curve over the picture, 1 in the middle and one half in the corners. It steers the width of splats, the reach of single trees and the order in which tiles are made.](media/how-focus.svg)

[focus.h](../src/apps/ray/focus.h) describes the share of detail as a Gaussian over the picture, 1 in the middle and 0.5 in the corners. There is no border anywhere, so no line shows. Three choices follow it.

- **Width of splats.** When not all of them fit, a splat may be 1 divided by the share times as wide, so twice as wide in a corner. When everything fits, the whole picture is as fine as it gets.
- **Reach of single trees.** In the middle, the ten and the four splats of a tree last up to twice as far as in the corners.
- **Order of tiles.** The threads make first what lies in the focus.

This is called fixed foveated rendering, after the fovea, the small spot in the eye that sees sharply. It is fixed because nothing follows the eye, so Ray assumes that you look at the middle. Usually the resolution falls toward the edges. In Ray the level of detail does.

Tiles need a moment to get ready. So the focus that chooses them runs ahead in a turn. It follows from how fast the view has turned and leads by about 0.3 seconds, though never by more than 20 degrees. What comes into view is often there already.

[![A valley, yellow in the middle and blue in the corners, with white rings and a red cross left of the middle](media/how-focus-turn.jpg)](media/how-focus-turn.jpg)

*A turn to the left at 45 degrees per second. Yellow is full detail and blue is half, with a ring at each tenth. The red cross marks the focus of the tiles, which is already further to the left.*

If the buffer for the splats of tiles gets full, this extra reach shrinks first. If that is not enough, some tiles stay coarse. Whole trees reach less far when places for tiles run out, but never less than 200 m. Finer coasts give way before all of this when places for ground run short.

The focus is not there to save time. Both ways draw as many splats as the budget allows. With the focus more tiles of forest are in use, because single trees reach further out in the middle, so the same budget goes to where you look.

<!-- times:turn -->

| In a turn of 30 degrees per second | On the card | Splats drawn | Tiles of forest |
| --- | ---: | ---: | ---: |
| With the focus | 11.1 to 11.2 ms (load 14, 26) | 1.6 million | 2,064 |
| The same detail everywhere | 10.4 to 10.8 ms (load 16, 31) | 1.6 million | 1,448 |

*Measured with [explainer.py](../tools/explainer/README.md): AMD Radeon RX 7900 XTX (RADV NAVI31), Mesa 26.3.1-arch1.3, 1833 × 997, commit a8b73d4, 2026-12-24, load 14 to 31 on 32 threads. 2 rounds each, and a cell with two numbers has the least and the most.*

<!-- /times -->

## Rays on a land

Rays search a tree over all things in the scene, and the card builds it anew when something in it changes. It holds the ground in view and the plants near the camera that are drawn as triangles or can cast a shadow into the view. Others are left out. Plants that are drawn as splats stay in it as far as their shadow counts, but carry a mark, so that rays from the camera pass through them.

A mirror may look anywhere, so a scene with metal or glass keeps all plants up to 700 m in the tree. Splats are never in it. That is why a mirror shows no forest beyond that distance.

Where splats already cover a pixel, the ray from the camera stops behind them. It does not look for what nobody can see.

### Detail at walking height

On streamed planted ground the provider supplies fine soil and organic
mat fractions. Ray interpolates the same samples for the mean colour
and for small clods and blades of straw. Both fade into the underlying
terrain from 24 to 48 metres. Baking the mean into the terrain used to
leave a lighter border around each 128-metre region, visible from the air.
Aerial terrain now keeps its original palette as local pages come and go.

The closest terrain mesh has metre-scale cells. For smaller features the
[ground shader](../shaders/includes/field/landscape.glsl) varies the color
and the normal used for lighting. Its samples stay in planet coordinates
when the camera moves. Two grain layers with spacings of 15.6 and 7.8 mm
fade as the projected width of a pixel grows from 15% to 60% of their
spacing. The estimate includes the angle at which the ray meets the ground.

A small slope can turn a surface away from a low sun. Adding many large
slopes to the same point once made lit ground look full of dark holes.
Ray now weights the smooth noise and the tilt of the blocks together.
For six independent noise bands and four random tilts, the estimated
root mean square slope along one axis is about 0.09 before the effect of
layering and fine grain. This is a visual estimate. The color of the
ground still controls how much of the block texture is present.

Near a joint the tilt fades and the joint widens with the pixel footprint.
Its contrast falls as its width grows. These details affect shading only.
The walker and shadow rays use the same geometry as before.

## Air and clouds

The air dims what is behind it and adds light of its own. To add that up for each pixel would take many steps. The light in the air changes slowly from pixel to pixel, though. So Ray follows one ray for each block of 8 × 8 pixels, stores the sum at 16 distances, and every pixel and splat reads between them. Above 15 km the air is a thin layer far below, and there each pixel follows its own ray.

Clouds are splats too. The [cloud field](scene-format.md#clouds-without-a-water-survey)
supplies layers, wind and any linked storms. Standalone names select bundled
Atmos snapshots. Without a weather request, Ray leaves the sky clear of
generated clouds. It projects nearby banks from 24 models of up to 9,000
splats each. Distant tiles blend the area those models hide into the
coverage supplied by the field. A map seen from the sun tells how much cloud the light has crossed, in one layer for heaps and storms and one for the sheets above. It gives the clouds their shape, the land their shadows and the air its shafts of light. [Sky and clouds](planet.md#sky-and-clouds) shows the result.

## An origin that shifts

A graphics card counts with numbers of 32 bits, which have about seven digits. That is fine for a room. Measured from the center of the Earth, 6,371 km away, seven digits leave steps of half a meter, and everything would shake.

Ray never gives such a number to the card. On the processor, the origin of the scene and the middle of each tile are numbers of 64 bits, which are good to far less than a millimeter there. A tile holds all it has relative to its own middle, and the origin of the scene is never far from the camera. Only the small differences go to the card.

When the camera is 20 km from the origin, or a quarter of its height if that is more, the origin moves. This is called an **origin shift**. The new origin lies below the camera, and up points up again there, since that is another direction at each place of a ball. In the same frame the ground, the plants, the clouds, the camera and the sun get their numbers in the new axes, and new maps of light arrive. The [cache of sun rays](how-light-gathers.md#sunlight-on-a-splat) starts over, because its keys come from positions in the old axes. The picture stays as it is, except that shadows close by start from an estimate again and the shade of single leaves changes. This took 0.2 to 1.2 ms on 23 December 2026, after [ADR-018](adr/ADR-018-a-planet-of-tiles.md).

A scene with shapes, a floor, meshes, point lights or spotlights of its own stays where it is, because a shape cannot turn with it yet.
