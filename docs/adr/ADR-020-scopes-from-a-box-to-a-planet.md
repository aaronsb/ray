# ADR-020: One engine from a box to a planet, made of scopes

> Working draft. No code moves before it is agreed. The measurements are from today's engine.

Status: Draft
Date: 2026-12-23
Deciders: @aaron
Related: [ADR-016](ADR-016-good-enough-now-exact-later.md), [ADR-018](ADR-018-a-planet-of-tiles.md)
Reversibility: the rules are reversible, the split into a library is costly to undo

## Context

Ray draws a Cornell box and a planet, but not a box on the planet. The engine should serve both ends and everything between them: a flat plane with a few parts that fall, a box with nothing around it, a tower room with a town and a valley outside its window. Going from one to the other should not be noticed.

Today one flag, `manyInstances`, decides for the whole scene. It is on for every scene with land. It then picks the tracing, the light and the air of every surface in the scene. With it on, `surfaces.glsl` gives each surface the light of a landscape, which knows leaves overhead but no roof.

## Proposed decision

1. **The unit is a scope.** A scope is a frame with optional parts: objects, materials, surroundings (air, gravity, wind, sun), a generator (land, weather), physics, and child scopes. A part that is absent costs no memory and no GPU time. A Cornell box is one small scope. A planet is a scope whose generator makes child scopes, its tiles, near the camera. The same scope can be placed many times.
2. **An opening joins two scopes.** A door, a window or an arch is a part of the edge of a scope through which light and sight pass. A meadow has no walls, so its opening is everything around it. A field, a courtyard, a cloister and a closed room are therefore one model with openings of different sizes, and not two modes.
3. **What a scope may cost follows from what it changes here.** For the eye that is the share of the picture it covers through the openings. For a surface it is the light it brings through them. Both are solid angles, and both fall off without a step. From the back of a room through its doorway to the open they grow from almost nothing to everything, so nothing has to switch.
4. **Sight and light through an opening are separate questions.** The eye needs the far valley sharp, but only inside the narrow cone of the window. The walls need it blurred, but from all sides. So splats outside the cone are left out, and the light that enters is kept as Gaussians on the opening. The room then has an area light, and does not ask the valley again for every surface.
5. **Those Gaussians work in both directions.** Seen from the valley at night, they are the lit window. A town of rooms can shine without loading one of them.
6. **The outside is renewed when it would be wrong by something visible,** a pixel of place or a small step in brightness, and not in every frame. For a picture of 1,000 lines over 45 degrees and a walking pace of 1.4 m/s, a thing 1 km away moves by one pixel in .6 seconds, and one 5 km away in 3 seconds. Turning the head needs no renewal, since splats keep their place in the world. The time this frees belongs to the scope the camera is in.
7. **What can be reached soon stays loaded, though coarse.** Leaving through the door must not show an empty valley. The detail kept depends on the time it takes to get there and not on whether it is in view.
8. **The code gets three layers.** *World* knows scopes, places and generators and nothing of graphics. *Residency* decides what is loaded, by point 3 and one budget for all of it. *Renderer* draws and lights what is there. The editor and the viewer use the library as any other program would.

## Evidence, 23 December 2026

A room of 8 x 8 x 4 m was put above the first valley, with two open windows to the east and one red wall. Radeon RX 7900 XTX, 1833 x 997, build of main 4e383cd. GPU times are single readings after about 11 seconds and vary by several milliseconds.

| View | GPU | Splats drawn | Plants in the ray tree |
| --- | ---: | ---: | ---: |
| The valley, no room | 14 ms | 2.9 million | 2,300 |
| From the back of the room through the windows | 22 to 27 ms | 1.4 million | 82,700 |
| In the room, facing a corner without a window | 19 to 26 ms | 0 | 80,800 |
| The same corner, without the planet, with a glass ball | 11 ms | - | - |

- The view out is right: valley, clouds and shadows stand in the window without a seam.
- The light inside is wrong. Walls are flat, corners are not darker, the red wall gives no color to the floor, and the floor has the blue of the open sky. Without the planet the same room has all of that except the sky.
- The cost is the wrong way round. Facing the corner, nothing of the valley is seen, and the frame still costs more than the open valley. No splats are drawn, which works as wanted, but the ray tree holds 35 times as many plants. Why a room does that is not known yet.
- The scene uses 5.6 GB of video memory, the room alone .4 to .5 GB.

## First experiments

The tower room is the test. Limits set beforehand:

1. **Light for each surface by its scope.** Walls inside use the light field for rooms, fed by the sky and the sun through the windows. The corner is darker than the middle of the wall, the red wall colors the floor, and the valley outside stays the same picture.
2. **Cost.** Facing the corner takes at most 2 ms more than the room without the planet.
3. **The walk out.** A camera goes from the back wall through a door into the open. No step in brightness between two frames beyond that of the same walk with everything loaded, and no missing trees outside the door.
4. **The box alone.** A Cornell box allocates no buffer and runs no pass that belongs to land, weather or air.
5. **The window from outside.** At night, a room with a lamp is seen from 500 m with only its Gaussians loaded.

Experiment 1 comes before the code is split, since it shows where the light has to be cut. The library follows in steps that only move code, with the same shaders to the byte and all suites passing.

## Open questions

- Who finds the openings? A scene can name them. Finding them in any mesh is hard, and a wrong one shows as light through a wall.
- A cloister is open on one side along its whole length. Is that one large opening, or many small ones?
- Mirrors and glass carry sight around corners. The share of the picture has to follow them, as in the open question on the width of a ray in ADR-015.
- Two rooms in a row pass light through two openings. How deep does the chain go before it is cut?

## Alternatives

- **Keep two modes and fade between them.** Quicker to build. Both would have to run during the fade, and a doorway is a place where people stay.
- **Trace everything everywhere.** One method, no openings. Much too slow for the light of a valley in a room today.
- **Light probes on a grid,** as many engines do. They leak through thin walls and need a grid for every size of space.
