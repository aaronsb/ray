# ADR-019: Places in nested frames

> Working draft. A place on a planet has an address, `goto` brings the camera there, and the display shows where it is. The frames above a planet are only a plan.

Status: Draft
Date: 2026-12-23
Deciders: @aaron
Related: [ADR-018](ADR-018-a-planet-of-tiles.md)
Reversibility: reversible now, expensive once saved places and scenes use the addresses

## Context

Ray has one planet, and a place on it is a number of meters from its center. A scene says where its camera is in the frame of the start, which gives numbers such as `-1436688.7 -3268855.7 -5379993.2` for a hill at noon. Nobody can read that, type it or pass it on. Before addresses the program did not show where the camera was either, so a strange spot was hard to find again.

Later there may be more bodies: a moon, other planets, other stars. A double holds 53 bits. Counted in meters, that is a tenth of a millimeter across the orbit of the Earth, 2 mm across the solar system, and more than 100 km across a galaxy. Another unit does not help, since the number of digits stays the same. So no single set of coordinates serves for everything, and what counts as standing still depends on the body one stands on.

## Proposed decision

1. **A place is a frame and three doubles, in meters.** Frames form a tree. Each has a parent, and a position and a turn in that parent which may depend on time. A place never exists without its frame.

| Frame | Origin | Axes | Steps between numbers |
| --- | --- | --- | --- |
| Galaxy | its center | fixed | 130 km far out, which is nothing between stars |
| System | the common center of mass | fixed against the stars | 1 mm at Neptune |
| Body | its center | turn with the body, y toward the north pole | 1 nanometer on the ground of the Earth |
| Scene | at height 0 below the camera, or near it | east, up, south | 1 mm at 10 km, since these are floats |

2. **Only the scene frame reaches the GPU.** Everything else is worked out in doubles and handed over relative to it. Today's `LandFrame` is this frame, and it already follows the camera. Its parent is the body.
   The scene frame is nothing but the origin for drawing. The camera has its place and its turn in the frame of the body: three doubles and a quaternion in doubles. When the scene frame follows the camera, neither of them changes, so the picture cannot turn. The shaders get the top of the picture handed over and do not take it from the y of the scene.
3. **Two places are compared in their nearest common ancestor frame.** To see a moon from a planet, both go up to the system and are subtracted there. Nothing goes further up than it has to, so the precision near the ground never depends on the size of the galaxy.
4. **The camera belongs to the smallest body whose reach it is in,** and changes over with some slack, so that it does not switch back and forth. Its speed is converted as well. On the ground it turns with the body, and far away it does not.
5. **One clock.** Turning bodies and orbits are functions of the time and not of the frames drawn, so a time is part of a place that is meant to look the same again.
6. **Names lead to seeds.** A body is a path from the root, such as `galaxy/system/planet/moon`. A made body has a number at each step, and its seed is a hash of its parent's seed and that number. So a path alone brings back the same body, and no list of bodies has to be stored. A step can also have a given name.
7. **An address is one line of text:** the path, then `@` and latitude, longitude, height, heading and pitch.

```text
1@43.6907387,-10.0435876,500.00,7.60,-5.66
```

- `1` is the path. A single planet from a scene has its seed as its path.
- Latitude and longitude are in degrees, positive to the north and east. Seven decimals are about one centimeter on a planet like the Earth.
- Height is in meters above the ball, not above the ground, so that an address does not change when the ground gets finer. The display shows both.
- Heading is clockwise from north, pitch is up from the horizon, both in degrees. They may be left out.
- More fields can follow as `;name=value`, first of all `;time=`. A reader ignores fields it does not know, and refuses an address when such a field is marked as necessary with `!`.

## Up depends on the height

A camera that knows only its azimuth and elevation has a pole straight below it, and that is where one looks to see the whole planet from space. The mouse stops there or spins the view, and each new scene frame gives the same view another roll. So what counts as up changes with the height above the ball:

| Height | Horizon | Mouse | Keys |
| --- | --- | --- | --- |
| below 100 km | level against the ground below the eye | around the vertical, with a stop at 86 degrees | right along the ground, up away from it |
| above 1,000 km | none, the camera is free | around the axes of the picture, with no stop | along the axes of the picture |

In between, one goes over into the other with the logarithm of the height. Both heights are guesses until somebody has flown with them. A camera that comes down leaning levels itself, and only while it moves or turns: by about 33 degrees a second at most while it moves, and faster while the mouse turns it. One that rests keeps every bit, or a still picture would never settle.

An address has no roll, so a view from one is level. Where it looks straight up or down, its heading is that of the top of the picture.

**A known limit:** the walker, which moves the camera in flight as well, counts in floats of the scene frame. At a height of 5,000 km two such numbers lie half a meter apart, and at 60,000 km four meters. The camera adds up the steps in doubles, so nothing drifts, but slow motion that far out goes in steps of that size. Nobody can see that against a planet. It will show once something small is close by out there, such as a station or a moon to land on.

## What exists and what is missing

| Part | State |
| --- | --- |
| Body and scene frame | `Planet` and `LandFrame`, for one body |
| Place and turn of the camera in the frame of the body | `RayCamera` |
| Address, a command to go there, and a display of where one is | `Place` and `Spot`, `goto` and `copy-address`. Pictures carry the address |
| The body turns, and the sun is a place and not a direction | Missing. A scene gives the direction of its sun |
| Tiles, clouds, air and light memory store which body they belong to | Missing. Radius and air are constants |
| A second body in the sky, first as a lit ball | Missing |
| System and galaxy | Missing |

A useful order from here: a planet that turns under a sun with a place, then a moon. The moon is the first real test, since it needs two bodies, their common frame and the change from one to the other.

## Consequences

- Every spot can be shown, copied, sent and visited again. Pictures can carry their address.
- Scenes can place things by address instead of by numbers in the frame of the start.
- Code has to say which frame a vector belongs to. A type for each frame lets the compiler find mistakes.
- Addresses last only as long as the rules that make the land. When these change, the same address shows other ground. A version of the rules belongs in the path before addresses are shared widely.

## Alternatives

- **One frame with bigger numbers,** 128 bits or two doubles. It holds a galaxy down to a millimeter. But every calculation costs more, and it still says nothing about turning bodies, since a place on the ground would change its numbers all the time.
- **An origin shift alone,** which moves the origin along with the camera, without a tree. That is how Ray draws, and it suffices for that. It gives no place a lasting name.
- **Numbers of tiles as an address.** They are exact and short for a machine. People know latitude and longitude, and a tile says nothing about where one looks.
- **Units that shrink with each level,** so that a float would do. This saves memory that places do not need.

## Open questions

- Which reach decides that the camera belongs to a body: its gravity, or how large it looks?
- Is height above the ball enough for bodies that are not round?
- Does the light memory survive a change of body, or start anew?
