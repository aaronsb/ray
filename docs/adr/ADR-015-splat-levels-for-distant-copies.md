# ADR-015: Splat levels for distant copies

> Working draft. It is on main. Scenes on a land or a planet use it from the start. In other scenes with many meshes the command `["splat-levels",true]` switches it on.

Status: Draft
Date: 2026-12-22
Deciders: @aaron
Related: [ADR-013](ADR-013-offline-gaussian-render.md), [ADR-014](ADR-014-remember-light-by-lamp-position.md)
Reversibility: reversible, tracing all triangles stays as the fallback

## Context

A landscape holds many copies of a few plants. Up close their triangles matter. Far away a leaf is smaller than a pixel, and one ray per pixel hits or misses it by chance, so the forest sparkles and shimmers.

## Proposed decision

1. **One hardware tree over all instances** replaces the loop over instances. It is on for scenes with 32 or more meshes, without physics or caustics.
2. **Levels per mesh.** Level 0 has a Gaussian per flat piece, such as a leaf. Each further level merges groups of four and keeps their area, place, spread and main direction. Opacity follows from the leaf area and the size on screen.
3. **Pick by size on screen.** An instance is drawn as triangles until its leaves shrink to about a pixel, then as the finest level that fits a budget. Far instances are hidden from camera rays only. They still cast shadows and show in reflections.
4. **Draw only what shows.** Groups of 64 splats are tested against the traced depth and against how deep the splats of the last frame let one see.
5. **Put more detail in the middle of the view.** This is the idea of [fixed foveated rendering](https://docs.unity.com/en-us/engine/current/manual/xr/graphics/foveated-rendering/introduction), with the level of detail in place of the resolution. The code calls it the focus. When the budget does not reach for everything, splats may be twice as wide in the corners of the picture as in its middle, along a Gaussian. Tiles of forest in the middle show single trees from up to twice as far away. This focus leads a turn by about 0.3 seconds, and tiles in it are made first.
6. **Take more time at rest.** The budget is 2 million splats in a moving view. Once the camera has been still for 15 frames it grows bit by bit, up to 4 million, as long as a frame takes the GPU less than 15 ms. The buffers for sorting and drawing take about 600 MB for that, twice as much as for 2 million. Since 2026-12-25 the time on the GPU decides in a moving view too, and an eye that stays gives detail up above 18 ms, see [splat_room.h](../../src/apps/ray/splat_room.h). Limits of 28 and 32 ms for an eye that stays were tried on that day and taken back. In the forest scene (Radeon 7900 XTX, 2280 x 1167, two starts each) 14 frames asked for more than 4 million splats while tiles arrived, against 2 with 15 and 18 ms and none on main. In one start small turns changed the width of the splats by 45 %. The pictures at rest looked the same.

## Evidence, 22 December 2026

The first version of `tools/landscape/generate.py` wrote a valley 1,000 units long with 50,000 trees of 25,000 triangles, 1.25 billion in all, from four models. Four models with all levels take 3.6 MB as splats. Window 1833 x 997, Radeon RX 7900 XTX. The reference has 16 rays per pixel.

| | Tracing, one ray per pixel | Triangles and splats |
| --- | ---: | ---: |
| Mean error per pixel, whole picture | 6.4 | 4.8 |
| Mean error, upper half, mostly far trees | 5.1 | 2.7 |
| Mean error of blocks of 16 pixels | 0.50 | 0.64 |
| Shimmer between two close views, whole picture | 9.2 | 6.8 |
| Shimmer, upper half | 6.8 | 3.1 |
| GPU time | 17 to 21 ms | 32 to 38 ms |
| GPU time without shadow rays for splats | | 23 ms |

Shimmer is the change between two frames beyond what the reference changes. Errors are on a scale of 0 to 255. Times are short runs with about 15% spread, and the clock of the card was not recorded.

- The merged levels keep color and light. Mean colors match the reference within 0.4 of 255.
- Splats look too soft. Making them narrower and more opaque did not lower the error. A forest needs many see-through layers per pixel, so halving the width needs about four times as many.
- A shadow ray for each of about 1.3 million splats costs 13 ms, the largest single part.
- The hardware traces all triangles so fast that splats do not save time yet. They shimmer less and have a lower error in the distance.

### A forest of real species

The generator now grows eight species of western North America at real sizes, with dead trees, bushes, ferns and grass: 35 models. The trunk's diameter sets the size of a tree. Crown width follows equations fitted to measured trees (Bechtold, 2004), and foliage covers a realistic leaf area per area of ground. Species stand by height, moisture and sun. The table compares one view of 50,000 trees and 50,000 smaller plants, 4.2 billion triangles, at moment 8.

| | Tracing, one ray per pixel | Triangles and splats |
| --- | ---: | ---: |
| Mean error per pixel, whole picture | 5.9 | 4.9 to 5.1 |
| Mean error, upper half, mostly far trees | 4.8 | 3.2 to 3.5 |
| Mean error of blocks of 16 pixels | 0.48 | 0.78 to 0.94 |
| GPU time, edge smoothing on, two fresh runs each | 36 ms | 62 to 63 ms |
| GPU time, edge smoothing off, one session | 35 to 46 ms | 43 to 44 ms |

The clock of the card was not recorded for these times either.

- 35 models with all levels take 67 MB as splats and half a second to build. Many species are cheap, because memory grows with the number of models and not with the number of plants.
- Splats do not save time with real trees either. Both ways take almost twice as long as in the first valley.
- Blocks of 16 pixels show that splats shift the mean color a little more than before.
- Merging groups by place alone rounds off long shapes. Bark of a Douglas fir starts at 44 by 2 cm and is 55 by 17 cm two levels on, since pieces of neighboring limbs join. Merging along limbs and by direction should keep them thin.

### Light of a landscape

- A map of 512 x 512 cells holds the leaf area over the ground and its height. The light of the sky fades through the leaves above a point, for traced surfaces and splats alike.
- The sky's light is blue from above and warm from the ground. Shadows of trees block all of the sun, where rooms keep 30%.
- Leaves pass on part of the sunlight that falls on their far side. Haze fades distant trees.
- The measurements above are from before these changes. Afterwards, fresh runs take 39 to 47 ms traced and 64 to 66 ms with splats, for the same view.
- A group of splats is now cut in the direction that leaves the thinnest halves. That lowers the error of the upper half by 2 to 5%. Levels of all models build in parallel, in a quarter of a second.
- Mirrors trace the triangles, also where the camera sees splats. A chrome sphere of 100 m shows the valley, its trees and its own shadow correctly, with some grain.

### Ground to the horizon

- `tools/landscape/terrain.py` gives the height at any place from the seed alone. It sums bands of detail from 65 km down to 4 m. Each band is noise minus what a coarser grid can show of it, so far ground can leave out bands that are too small to see. One place computed alone and among thousands of others differs by less than a billionth of a meter.
- Nine square rings of 320 x 320 cells, each twice as coarse as the last, reach 82 km to each side with 1.4 million triangles. The ground bends down as on Earth, by 8 m at 10 km and 785 m at 100 km.
- Haze thins out with height, takes blue light away first, and fades to the color of the sky behind it.
- The view with mountains 50 to 80 km away takes 38 ms traced and 65 ms with splats, about as long as the valley alone.
- The rings are fixed around the valley. A camera that travels needs rings that follow it. A planet needs tiles on the six sides of a cube around it, and positions measured from the camera.

## Toward world scale

Published systems agree on four steps from near to far. Ray has the first two.

| Distance | What draws the plants | Who does it |
| --- | --- | --- |
| Near | Triangles | All |
| Middle | One simplified copy per plant. Here: splat levels | Voxels in Nanite, masked cards in NVIDIA's forest, merged leaves in BroadLeaf |
| Far | Whole groves as one object | NVIDIA joins the large plants of a cell into one mesh |
| Horizon | The ground itself, with height and shading of the canopy | NVIDIA stamps small plants into the terrain, Bruneton and Neyret shade distant forest on it |

1. **Merge past the tree.** The same merge by four can go on across neighboring trees, to a grove, a hillside and finally the terrain's own color. The number of splats then follows the picture and not the number of trees.
2. **Compute what stands where.** Horizon Zero Dawn places all vegetation from about 4 MB of maps per square kilometer, on the GPU, in about 0.25 ms per frame. The same place always gets the same plant. Ray reads 9 MB of text per square kilometer instead.
3. **Sway with cages.** AMD bends a coarse cage around each plant and moves the ray instead of the triangles, so the ray tracing structure stays as it is. It needs only plain ray tracing.
4. **Leave out what the hardware lacks.** NVIDIA's forest needs cluster structures, a partitioned top level and opacity micromaps. The driver used here (RADV, Mesa 26.3.1, on an RX 7900 XTX) lists none of them, nor work graphs.

## Open questions

- Can groups of splats share sunlight between frames, as the shadow cache does for lamps, or read it from a coarse map of the canopy?
- Fade between levels and between triangles and splats. Trees now switch at slightly different distances, which hides the line but not the switch.
- Real needles. A spray of needles is one flat piece, which shows up close. Shared twigs would keep the memory small.
- Bounce light between trees and slopes. Light patches of 0.24 units cannot fill a landscape, so it is only estimated.
- The ground is a fixed mesh. Built on the graphics card around the camera, the same bands could give it detail at any scale.
- One rule for detail and for the number of rays, without special cases for mirrors: follow how wide a pixel's ray is, through every bounce. It widens with distance, a bulging mirror spreads it by twice its width over the radius, and a hollow one narrows it up to the focus and spreads it beyond. Where the ray is wider than a leaf it could meet merged geometry, and where what it covers varies much the scheduler would send more rays. For a mirror ball of 50 m radius seen from 400 m, a pixel covers about 5 m of forest 500 m behind the camera, and about 0.3 m seen from 2 m. A deep hollow mirror with many bounces is the hardest test. Not built yet. Igehy, "Tracing Ray Differentials", 1999, describes the width of rays, not read again for this record.
- Grass and litter need placing around the camera instead of a list in the scene.

## Related work

Checked on 22 December 2026. Each entry says what was read.

- **Loubet and Neyret, 2017, [Hybrid Mesh-volume LoDs for All-scale Pre-filtering of Complex 3D Assets](https://diglib.eg.org/handle/10.1111/cgf13138).** Meshes for what is larger than a pixel, a volume of small flakes for what is smaller. The nearest relative.
- **Bako and others, [Deep Appearance Prefiltering](https://arxiv.org/pdf/2211.05932).** Reports that the hybrid above can blur too much.
- **Epic Games, [Nanite Foliage](https://dev.epicgames.com/documentation/en-us/unreal-engine/nanite-foliage).** Triangles up close, voxels of about one pixel far away.
- **[FilterGS](https://arxiv.org/html/2603.23891v1), 2026.** Finds that walking the detail tree takes most of the time in large splat scenes, and filters in parallel.
- **Van Antwerpen and others, 2026, [Real-time Path Tracing of Massive Dynamic Foliage](https://doi.org/10.1145/3820021),** with NVIDIA's [forest demo](https://github.com/NVIDIA-RTX/Whitepapers/tree/main/blogs_demos/forest_blog). 60 million plants of 29 models on 25 square kilometers, 6 GB, above 60 frames per second on an RTX 4090 at 2560 x 1440. Read: abstract and most of the demo's article.
- **Gruen, 2026, Ray Tracing Massive Amounts of Animated Geometry.** 25,000 swaying plants on an RX 9070 XT at more than 60 frames per second. Read: [a news article](https://www.jonpeddie.com/news/amd-nvidia-rework-foliage-rendering/) only.
- **Kuth and others, 2025, [Real-Time GPU Tree Generation](https://gpuopen.com/download/Real-Time_GPU_Tree_Generation.pdf).** Grows 1,200 trees anew each frame in 3.1 ms on an RX 7900 XTX, by rasterization and with work graphs in Direct3D 12. Read: most of the paper.
- **Van Muijden, 2017, [GPU-based Procedural Placement in Horizon Zero Dawn](https://www.guerrilla-games.com/media/News/Files/GDC2017_VanMuijden_GPUBasedProceduralPlacementInHorizonZeroDawn.pdf).** Read: the slides.
- **Bruneton and Neyret, 2012, [Real-time Realistic Rendering and Lighting of Forests](https://diglib.eg.org/handle/10.1111/v31i2pp373-382).** Read: abstract and appendix.
- **Hu, 2023, [BroadLeaf](https://80.lv/articles/broadleaf-developing-a-real-time-solution-for-rendering-trees/).** Merges leaves by place and orientation. Read: an interview, through a summary.
- **Cook and DeRose, 2005, Wavelet Noise.** The idea of noise minus its coarse part. Not read again for this record.
- **Bechtold, 2004, [Largest-Crown-Width Prediction Models for 53 Species in the Western United States](https://research.fs.usda.gov/treesearch/7732).** The source of the crown widths. Read: equations and coefficients.
