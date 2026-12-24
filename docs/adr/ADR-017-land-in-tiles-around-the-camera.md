# ADR-017: Land that grows in tiles around the camera

> Working draft. It is on main and has been tried with one landscape.

Status: Draft
Date: 2026-12-23
Deciders: @aaron
Related: [ADR-015](ADR-015-splat-levels-for-distant-copies.md), [ADR-016](ADR-016-good-enough-now-exact-later.md)
Reversibility: reversible, scenes with a fixed list of plants still work

## Context

The first landscape was written to files once, with its detail around one spot. Ground was finest there, whole trees stood within 1.5 km, and each distant Gaussian was sized for a viewer in the valley. A camera that left the spot met coarse ground and green blobs. Writing all of it finely would need a file that grows with the area, and the renderer would have to load it.

## Proposed decision

1. **The world is a function.** Height, ground cover and plants follow from a seed and a place alone (`src/parametric/land`). Any tile can be made at any time, on any thread, and fits its neighbors without reading them.
2. **Detail is a quadtree around the live camera.** A tile splits into four when its cells or Gaussians would look too wide from here. Ground and forest have a quadtree each, since they need detail at different distances.
3. **A tile stays until all four that replace it are ready.** Threads make tiles and a few reach the GPU in each frame, so a fast camera sees coarser land for a moment and never a hole or a stall.
4. **Trees keep their places through all levels.** Whole models up to 700 m, about ten Gaussians merged from the same model up to 1.8 km, about four up to 3.3 km, then one Gaussian for each stand of trees. In the middle of the picture the last two distances are up to twice as far, see [ADR-015](ADR-015-splat-levels-for-distant-copies.md). All these distances are for a picture of 1,200 lines through a lens of 30 mm. A longer lens or more lines move them out in proportion, inside the view, since what counts is the angle of a pixel. When the buffer of tiles is full, those additions go first. If that is not enough, some tiles stay one level coarser. Whole trees are not in that buffer, so their distance stays.
5. **Slots have fixed sizes.** Every slot of ground owns a part of the vertex buffer and a hierarchy for rays, which is built again when a new tile moves in.
6. **Rays only meet plants they need:** those drawn as triangles, and those near enough to cast a shadow into the view. A scene with solids that could mirror the world keeps all plants within 700 m.
7. **Maps of shadow and canopy follow the camera.** Threads draw them anew every 250 m into a second buffer, and the GPU copies them over between frames.

## Evidence, 23 December 2026

Radeon RX 7900 XTX, 1833 x 997, splats on, a virtual display with 60 frames per second at most. Medians over all frames of one run each.

| Camera path | Time from frame to frame | GPU |
| --- | ---: | ---: |
| Tour of the valley, fixed list of 150,000 plants, as it was | 70 ms | 47 ms |
| The same, after freeing the processor from plants that stand still | 43 to 50 ms | 30 to 35 ms |
| The same tour in tiles | 29 ms | 20 ms |
| The same, with a specialized pipeline for each pass | 18 to 22 ms | 11 to 14 ms |
| 2 km out of the valley at 100 m/s, in tiles, with those pipelines | 18 ms, one in 20 above 31 ms | 10 ms |

The two landscapes are not the same picture: forest in tiles is as dense everywhere as it was in the valley. A tile takes 1 to 7 ms to make on one thread. All of the about 1,500 tiles of a first view take 3 s, and a window shows what it has after 0.6 s. Threads make the tile that looks largest from the camera first. The Gaussians of all tiles take 15 million places, or 0.8 GB. With the focus of ADR-015 it is up to 23 million after a turn all around, in a buffer of 24 million, or 1.3 GB.

One shader holds all passes, and the driver gives each ray the memory that the largest of them needs. A pipeline that serves one pass, in a scene of matte meshes in the sun, leaves out everything else. The pass for the camera's rays fell from 15 to 6.6 ms. Rooms with glass and mirrors gain nothing from it.

Moving the switch from whole trees to ten Gaussians from 1,000 to 600 m changes fewer than 1% of the pixels by more than 20 of 255 levels, in two views.

The heights agree with the Python version to 6e-12 m, and a test checks that neighbors share their edges bit by bit.

## Open questions

- Ground jumps when a tile changes its level, by 0.24 m on average between the two finest and more further out. Does it show, and should vertices slide instead?
- Trees beyond 1.8 km cast no shadow. Hills do, through the height that their shadow reaches in four grids around the camera.
- Walkers stand on the ground but walk through trees.
- Small plants only show up to 230 m.
- A planet needs places relative to the camera. [ADR-018](ADR-018-a-planet-of-tiles.md) describes one.
