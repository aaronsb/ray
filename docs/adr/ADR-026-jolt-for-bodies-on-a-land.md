# ADR-026: Jolt for bodies on a land

> Working draft with measurements. Balls, boxes and teapots on a land are simulated by Jolt Physics in one world with positions in doubles. Scenes with the `physics` form stay with Bullet.

Status: Draft
Date: 2026-12-24
Deciders: @aaron
Related: [ADR-018](ADR-018-a-planet-of-tiles.md), [ADR-019](ADR-019-places-in-nested-frames.md)
Reversibility: reversible, since only `fall.cpp` and `jolt_contact.*` include the engine

## Context

A body can fall anywhere on a planet of 6,371 km radius. [fall.h](../../src/apps/ray/fall.h) hides the physics engine: it asks an interface for the solid surfaces near a body, and gives back positions and contacts.

The first version used Bullet, which Ray already had. Bullet, as distributions build it, stores positions in 32-bit floats. So bodies were divided into simulations up to 1.4 km wide, each with an origin of its own. Two bodies in different simulations could not collide. Omar showed this with two balls that approach at 15 m/s each: started 698 m apart they collided, started 702 m apart they passed through each other. To fix it, simulations would have to be joined before bodies meet.

## Decision

1. **Bodies on a land use Jolt Physics 5.7.0, with positions in doubles.** All of them share one simulation. Its origin is where the first body was dropped, because Jolt's broad phase, the search for pairs that may touch, still uses floats.
2. **The interface stays.** `Fall` and `Solids` did not change, apart from an optional surface number for each triangle and a limit for threads. No header outside of the module mentions Jolt.
3. **Friction and restitution are products of both bodies,** as with Bullet. Jolt alone takes the larger restitution, and a ball would leave soft ground at full speed. Omar wrote these callbacks.
4. **Ray corrects contacts at the border of ground pieces.** The ground comes in meshes of 32 m. Jolt smooths edges within a mesh and not between two. Ray marks the outer edges of each mesh and gives contacts with them the normal of the triangle.
5. **Rolling resistance is Ray's own:** 0.06 of the load. The load follows from the change of velocity in a step, so it does not depend on the engine.
6. **One thread is the default.** Up to eight can be set.
7. **Scenes with the `physics` form stay with Bullet.** Moving them is a separate step, and would change their motion.

## Measurements

A step is 1/120 s. The first table is Omar's benchmark with balls on level ground, on one core of a Ryzen 9 9950X3D while other work ran, at a load of 35 to 43 on 32 threads. Each value is the median of three runs.

| Bodies | Bullet, µs | Jolt, µs |
| --- | ---: | ---: |
| 128 awake on the ground | 116 | 54 |
| 1,000 awake on the ground | 1,170 | 445 |
| 4,096 awake on the ground | 4,965 | 1,839 |
| 1 awake among 128 | 10.3 | 12.7 |
| 1 awake among 4,096 | 398 | 47 |
| 1 awake among 100,000 | 20,064 | 85 |

- **One slower case:** with 1 awake body among 128, a step takes 2.4 µs longer than with Bullet. That is accepted, since a frame has 16,700 µs.
- **Doubles:** 4,096 awake bodies take 4 to 6 % longer than with a build in floats. With 128 there is no difference beyond the noise. Load 47.
- **Threads:** eight took 1,307 µs for 4,096 bodies, on a machine without free cores. This says little about a quiet one.
- **On the planet:** 100 bodies dropped in a heap take 0.06 to 0.13 ms of a frame at 60 frames per second on average. 99 % of the frames stay below 0.42 ms, and the longest took 1.0 ms, at a load of 9. Threads make the collision shapes of the ground, which take 0.3 ms for a piece.

| Check | Bullet | Jolt |
| --- | --- | --- |
| Two balls started 698, 702 and 1,400 m apart | only 698 m collide | all collide, also at 6,371 km from the origin |
| Speed after 5.5 s on slopes of 0.1, 0.2 and 0.4, against the calculation | up to 1.2 % off | up to 0.4 % off |
| A ball at up to 15 m/s over the border of two pieces | hops by up to 31 cm | hops by up to 5 mm, and 1.1 m without item 4 |

All eight scenes in `scenes/physics` give the same poses to the bit as before, over 20 s with all their actions called.

## The build

CMake downloads Jolt 5.7.0 once, checks its SHA-256 and builds it as a static library. A clean build of the viewer took 123 s instead of 103 s with 8 jobs, and the program grows by 1.9 MB. `JOLT_SOURCE` names a folder with the same sources for a build without a network. If the download fails and the folder is not set, CMake stops with the address that it could not reach.

A Jolt that is installed on the system is not used. Whether it has doubles is fixed when it is built, and one with floats would bring the first problem back. Jolt has the MIT license, whose text is in [LICENSES](../../LICENSES/JoltPhysics.txt).

## Consequences

- Bodies meet wherever they are, and the code for several simulations is gone.
- Ray links two physics engines. Bullet still runs the `physics` scenes and the walker. It can go when both have moved to Jolt, for which there is no date.
- Item 4 depends on a hook of Jolt, `SetSimCollideBodyVsBody`. A new version of Jolt has to pass [tests/fall.cpp](../../tests/fall.cpp), which rolls balls and boxes over borders and drops teapots on them.
- The same program gives the same result with one thread and with four. Other compilers or processors may differ, since Jolt's option for that is off.

Limits that the engine does not change:

- Trunks are solid, branches and leaves are not.
- Bodies pass through the walker, and through solids and meshes that a scene brings itself.
- There is room for 128 bodies.

## Alternatives

- **Bullet with simulations that join.** It keeps one engine, and is more code for a problem that doubles do not have. With one body awake among many it is also much slower.
- **Bullet built with doubles.** It would solve the range too. Ray would have to build its own Bullet, and the `physics` scenes would have to change with it or use a second copy.
- **Jolt in floats with one simulation for each region.** It saves the 4 to 6 % and brings back the first problem.
