# ADR-018: A planet of the Earth's size, made of tiles

> Working draft. It is on main and has been tried with one seed.

Status: Draft
Date: 2026-12-23
Deciders: @aaron
Related: [ADR-015](ADR-015-splat-levels-for-distant-copies.md), [ADR-016](ADR-016-good-enough-now-exact-later.md), [ADR-017](ADR-017-land-in-tiles-around-the-camera.md)
Reversibility: reversible, `(land (seed 1))` still grows the flat land

## Context

The land of ADR-017 is a square of 131 km that bends like the Earth but ends. Its tiles, levels and maps do not depend on the shape of the world. Two things do: a float is only good to half a meter at 6,371 km from the center, and up is another direction at every place.

## Proposed decision

1. **Six quadtrees cover the ball,** one for each face of a cube, with 17 levels from 128 m to a whole face (`src/parametric/land/planet.h`). Equal steps on a face are equal angles, so tiles of a level differ in width by 40% at most. Neighbors share their points to the last bit, also across faces.
2. **A tile is made around its own middle.** Its points, plants and Gaussians are floats relative to an origin in doubles, in the axes of the planet. One instance transform puts the tile into the scene. Nothing in a tile depends on where the camera is.
3. **The scene follows the camera** in steps, by an [origin shift](https://en.wikipedia.org/wiki/Floating_origin). The origin of the scene lies at height 0 below some place, with y up there. When the camera is 20 km away, or a quarter of its height, the scene moves: all transforms, the camera and the sun are written in the new axes. The maps of light for the new place are drawn first and arrive in the same frame, so the picture stays, except for the shade of single leaves, whose noise counts from the origin of the scene. The grain of the ground and the layers and cracks of rock come from noise in three dimensions along the axes of the planet, which also keeps them from smearing on steep slopes.
4. **Weather is a third quadtree** (`src/parametric/land/weather.h`). Within 50 km, clouds are instances of 24 models made of Gaussians. Further out, a tile holds a flat Gaussian for each of its 64 x 64 cells. The wind turns the whole sky around the ball, and the puffs of a cloud roll and change their thickness on the way.
5. **Light follows the place on the ball.** The sine of the sun's height, the color of its light and the light of the sky come from the tables of the air at that place, which gives day, dusk and night without further rules.
6. **What lies below the horizon is left out,** by the angle between the camera and a tile, with room for mountains of 9 km.

## Evidence, 23 December 2026

Radeon RX 7900 XTX, 1833 x 997, a virtual display with 60 frames per second at most. Medians over all frames of one run each, with other work on the processor.

| Camera path | Time from frame to frame | GPU |
| --- | ---: | ---: |
| From 900 m to 400 km in 20 seconds | 18 ms, one in 20 above 32 ms | 9.7 ms |
| 150 m/s below the clouds | 17 ms, one in 20 above 31 ms | 11 ms |
| 140 m/s over the valley at the start, on the eroded land that came last | 20 ms, one in 20 above 31 ms | 13 ms |
| The tour of `planet.scene`, from below the trees to space | 28 ms | 12 ms, one in 20 above 27 ms |
| Resting at 400 km | 17 ms | 7 ms |
| Resting at 12,000 km | 17 ms | 6 ms |

Moving the scene takes 0.2 to 1.2 ms. The same view of land 26 km from the start, with the scene moved and not moved, shows the same ground. A window shows its first picture 3.2 seconds after launch, with full detail near the camera and coarse land behind it, and the rest is there about 2.5 seconds later. A picture for a file waits for all tiles.

A graphics card that rests between frames lowers its clock, from 2.5 to 1.5 GHz here, so times in milliseconds only compare at the same clock. When a quarter of the frames come late, the renderer starts one more before the screen asks for it. On a Wayland desktop without fifo-v1, a window that is hidden at that moment may stand still until it shows again; KWin has the protocol. The tour then runs at 17 to 19 ms from frame to frame, against 30 to 33 before, and the forest floor at 21 to 28 against 26 to 33.

Distances of a planet broke three things that had worked for the flat land: rays ended at 1,000 km, the key that sorts Gaussians at 185 km, and the half floats of the depth image at 65 km. The last one hid and showed stands of trees in turn, as dark specks before the horizon.

## Open questions

- A scene with solids, meshes, a floor, point lights or spotlights of its own keeps its first place, because they cannot turn with it. Scenes that only use `lamp` do move. Far from the start, up is then no longer up.
- There are no seas, no rivers and no climates. The same forest grows everywhere.
- Water, cities or anything placed by hand would need addresses on the ball.
- Clouds do not form or fade as a whole.
- The map of cloud shadows covers 50 km, or twice the height of the camera. Beyond it, clouds cast no shadow on each other.
