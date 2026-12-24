# ADR-020: One engine from a box to a planet, made of scopes

> Working draft. No code moves before it is agreed. The measurements are from today's engine.

Status: Draft
Date: 2026-12-23
Deciders: @aaron
Related: [ADR-016](ADR-016-good-enough-now-exact-later.md), [ADR-018](ADR-018-a-planet-of-tiles.md)
Reversibility: the rules are reversible, the split into a library is costly to undo

## Context

Ray draws a Cornell box and a planet, but not a box on the planet. The engine should serve both ends and everything between them: a flat plane with a few parts that fall, a box with nothing around it, a tower room with a town and a valley outside its window. Going from one to the other should not be noticed.

Today one flag, `manyInstances`, decides for the whole scene. It is on for every scene with land. It then picks the tracing, the light and the air of every surface in the scene. With it on, `surfaces.glsl` gives each surface the light of a landscape, which accounts for leaves overhead but not for a roof.

## Proposed decision

1. **The unit is a scope.** A scope is a frame with optional parts: objects, materials, surroundings (air, gravity, wind, sun), a generator (land, weather), physics, and child scopes. A part that is absent costs no memory and no GPU time. A Cornell box is one small scope. A planet is a scope whose generator makes child scopes, its tiles, near the camera. The same scope can be placed many times.
2. **An opening joins two scopes.** Other engines call it a [portal](https://en.wikipedia.org/wiki/Portal_rendering). A door, a window or an arch is a part of the edge of a scope through which light and sight pass. A meadow has no walls, so its opening is everything around it. A field, a courtyard, a cloister and a closed room are therefore one model with openings of different sizes, and not two modes.
3. **What a scope may cost follows from what it changes here.** For the eye that is the share of the picture it covers through the openings. For a surface it is the light it brings through them. Both are solid angles, and both fall off without a step. From the back of a room through its doorway to the open they grow from almost nothing to everything, so nothing has to switch.
4. **Sight and light through an opening are separate questions.** The eye needs the far valley sharp, but only inside the narrow cone of the window. The walls need it blurred, but from all sides. So splats outside the cone are left out, and the light that enters is kept as Gaussians on the opening. The room then has an area light, and its surfaces need no rays into the valley.
5. **Sight follows its path, also by way of a mirror.** What the camera can see is not what lies inside its cone. A flat mirror is an opening too: behind it stands the same world, turned over. The camera is mirrored at its plane and looks out through its frame, with the splats, the levels and the focus of any other view. The path of openings and mirrors then decides what is loaded and how finely. Curved mirrors have no single mirrored camera. Their rays get wider and need coarser Gaussians.
6. **The Gaussians on an opening work in both directions.** Seen from the valley at night, they are the lit window. A town of rooms can shine without loading one of them.
7. **The outside is renewed when it would be wrong by something visible,** a pixel of place or a small step in brightness, and not in every frame. For a picture of 1,000 lines over 45 degrees and a walking pace of 1.4 m/s, a thing 1 km away moves by one pixel in .6 seconds, and one 5 km away in 3 seconds. Turning the head needs no renewal, since splats keep their place in the world. The time this frees belongs to the scope the camera is in.
8. **What can be reached soon stays loaded, though coarse.** Leaving through the door must not show an empty valley. The detail kept depends on the time it takes to get there and not on whether it is in view.
9. **The code gets three layers.** *World* holds scopes, places and generators and does not depend on graphics. *Residency* decides what is loaded, by point 3 and one budget for all of it. *Renderer* draws and lights what is there. The editor and the viewer use the library as any other program would.

## What is Ray and what is not

At its core Ray is a scheduler for light under a fixed frame budget of about 16 ms. A scene always holds more work than that, so each frame does the work that lowers the visible error most: error on the screen, weighted by how uncertain the present estimate is. Results are cached and used again until something invalidates them. Rays, triangles and Gaussians are the means of drawing, chosen by cost.

Ray draws the reality it is given. It does not decide what that reality is. There are many ways to simulate erosion, water, weather or plants, and a better one than ours may come at any time. Then Ray draws that one instead, without a change to the renderer.

| Ray, the engine | A generator, outside of it |
| --- | --- |
| Draws ground at any distance, from a leaf to orbit | Says how high the ground is, and what it is made of |
| Draws a body of liquid with its waves, depth and mirror | Says where liquid stands, up to which level, and which one it is |
| Draws clouds and air, and carries light through them | Says which clouds stand where, and how the wind moves them |
| Draws a surface from its color, height and roughness | Brings the surface: limestone, bark, sand |
| Decides what gets time and memory here | Gives data for any place and size, with an estimate of its cost |

The land, the weather and the climate in this repository are such generators. They are simple on purpose: they exist so that the engine has something to draw while it is built, and they are meant to be replaced. They may use nothing that another generator could not use as well. When an idea needs a better simulation, the question for Ray is only whether it could draw the result.

Two tests check this separation. One is a generator of something that is no world, without ground, sun or up. The other is a height map of a real place from a file, made by tools that were not written for Ray. Both have to work through the same interface as our own land.

## Entities come in modules

What a world is made of comes in modules that can be loaded or left out. A new idea is a new module, and the engine does not change for it.

| Module | Brings | Reads, if a module publishes it |
| --- | --- | --- |
| Landforms | The shape of the ground: mountains, valleys, craters, dunes | How hard the rock is |
| Geology | What the ground is made of: rock, soil, ice, sand, and how it breaks | Shape of the ground |
| Liquids | Where liquid stands, which one and up to which level | Shape of the ground, rain |
| Gases and clouds | Air, haze, clouds, wind, rain | Shape of the ground, warmth |
| Vegetation | Plants and what they shed | Slope, soil, moisture, warmth, what is taken |
| Structures | Houses, roads, lamps | Shape of the ground, what is taken |
| Abstract things | Spheres, gems, teapots, solids cut from each other | Nothing |
| Physics | How things move, fall, bounce and rest | What is solid here, gravity, wind, liquids |

Landforms and geology are apart because the shape is what people will most want to replace, by a height map of a real place or by somebody's simulation of plates and erosion, while the rock and all that grows on it stay. Two modules may read from each other, as these two do. Then one of them first gives a coarse value that does not need the other.

Physics is a module of a second kind. The others say what is there, and physics says what happens to it. It reads what is solid near a body, at the size and speed of that body, from any module that publishes it: land, houses, trunks or a teapot. It publishes where things are now and what touched what, which other modules can use, such as wear on a path or rings on a lake. Without it the world stands still and everything else works. Bullet is one way to do it. Something simpler for leaves and hail, or a better solver, can take its place or work beside it.

1. **A module implements the engine's two queries** for its own things: what lies in this box down to this size, and what light is around it. It brings its models, surfaces and specs along.
2. **Modules do not refer to each other by name.** Vegetation needs the slope and the soil, clouds need the relief, a house needs level ground. So a module publishes fields (height, slope, soil, moisture, what is taken) and states which fields it reads. The order in which modules run follows from that. Vegetation without a geology module stands on anything that publishes a height, a teapot for example.
3. **A field that nobody publishes has a plain default,** so that every module works alone and can be tested alone.
4. **The engine sets the priorities.** A module estimates the cost of a result. How much of it is made, kept and drawn is decided for all modules by the same priority.
5. **Folders first, plugins later.** The first step is a folder and an interface for each module in this repository, built with Ray. Loading a module that was built elsewhere needs an interface of plain data that stays stable, and comes once three modules use it without trouble.

6. **A module lists its parameters,** each with a name, a unit, a range, a default and a line on what it means in the world: how thick a liquid is, how much of the sky is covered, what the trees are made of. The scene sets them, and the panel shows them as controls without code of its own. A world is then a short text file with modules and their settings, and other settings make another world: a planet of other materials with lakes of another liquid needs no new code. Settings about cost and quality belong to the engine and not to a module.

The primitive shapes are the simplest module and the first to move, since they need no fields at all. The land of today is several modules in one: landforms, geology, plants and weather are taken apart along the fields that they read from each other.

## What a clone should show

The test is not how the folders are called. It is whether somebody can clone Ray and write a program of their own with it. Today nobody can: about 17,000 of 23,500 lines of C++ lie in `src/apps/ray`, renderer, splats and moving land included, and 23 of the 40 files there need Qt. The rest shows when it was made and not what it is for. A scene of a planet, a test of a cube and the first look at a dragon stand side by side.

| Folder | Purpose | May use |
| --- | --- | --- |
| `include/ray` | The few classes that other programs use | Nothing below |
| `engine` | `world` (scopes, places, scene data), `schedule` (what is made, kept and drawn), `render` (Vulkan, with its shaders) | `include/ray` |
| `modules` | One folder for each: code, content, tests and a page | `include/ray`, and fields of other modules |
| `patterns` | One folder for each kind of application, see below | Modules and `include/ray` |
| `app` | Viewer, editor and terminal, with Qt | All of the above, as any other program would |
| `examples` | Programs of a page or less, built outside of the engine | `include/ray` |

The engine refers to no module, pattern or app by name. An example with a module of its own is built as a test, against an installed Ray and not against the source. If that fails, the folders do not separate anything.

**A pattern is a kind of application that works as it is.** It names the modules it needs, their defaults, how one moves in it, a first scene to open, and the views that the scheduler is tested with. To start something of their own, people copy the pattern that is nearest.

| Pattern | What it is | From today's scenes |
| --- | --- | --- |
| Universe | Worlds from a seed, from orbit to a leaf. One walks, flies and goes to addresses | planet, forest, town, lake, orbit |
| Room | A closed space where all light counts. One looks around | Cornell box, projection room, nave |
| Table | A few things to touch, with physics | Pendant, gumballs, gems, dragon |
| Capture | A Gaussian recording to look at, light or bake | Bicycle in the park |
| Void | No ground, no sun, no up | None yet: a lattice of lamps and mirrors |

Patterns can stand in each other, since each is a scope. The Cornell box in the meadow is a room in a universe, and a pendant in the nave would be a table in a room in a universe. This is where the scopes of this record prove themselves.

**Where it leads.** Once the way Ray works has settled, the folders can become three things that stand on their own: the library (`include/ray`, `engine` and the modules), example applications (`patterns` and `examples`), and one large application for worlds, which is made with the library like any other and has no name yet. Until then they stay in one repository, since a change to the engine still reaches all three at once. The time to cut has come when changes to the library no longer need changes in the other two.

**Order.** Nothing moves while branches are open that touch the same files. Then in steps that each leave everything working: scenes into patterns, which moves no code; the plain shapes as the first module; land taken apart into landforms, plants and weather; the renderer freed from Qt's window, which is the hard one; and last `include/ray` with the example. What only an old experiment needs goes to the history, with a line in its record that says where.

## One measure: the angle

Every priority above is an angle, seen from the place that is drawn or lit. Meters decide nothing by themselves.

| Question | Angle |
| --- | --- |
| How fine is a tile, a tree, a wave | Its smallest part against the angle of a pixel, with the lens and all mirrors on the way |
| How much may the other side of an opening cost | The solid angle of the opening |
| When is a thing out of date | When it has moved by the angle of a pixel |
| How much does a lamp or a lit wall add here | Its solid angle times its brightness, which is the inverse square law |
| How sharp is a shadow or a reflection | The angle of the source, or the spread of the slopes |
| How far ahead is something prepared | The angle it will have after the next moment of movement |

Today only part of the engine works like this. The level of a tree and the width of its Gaussians follow the angle of a pixel. The choice of tiles does not: `live_land.cpp` compares distance with the width of a tile, and whole trees end at 700 m, their coarse models at 1,800 m and grass at 230 m, whatever the lens.

## How many bounces

Light that has come through an opening is a source inside the room from then on. The Gaussians on the opening light the walls, the walls light each other, and no ray has to go back to the valley.

The number of bounces worth following can be worked out beforehand. At each bounce the walls keep the share `k = r (1 - A / S)`, with `r` the mean reflectance of the walls, `A` the area of the openings and `S` that of all walls. The rest goes into the stone or out again. After `n` bounces `k^n` of the light is left, and its sum over all bounces is `1 / (1 - k)`. So the light field can stop where the rest is too small to see, and add that rest as an even ambient light.

| Walls | `k` in the closed test room | Bounces until 10 % is left | Until 1 % is left |
| --- | ---: | ---: | ---: |
| Dark rock, .15 | .15 | 1 to 2 | 2 to 3 |
| The stone of the test, .57 | .56 | 4 | 8 |
| White, .90 | .89 | 20 | 39 |

The same sum says how bright the room has to be. The land outside sends back about a fifth of the light that falls on it. If all of the hole shows land, the walls of the test room get on average .5 % of the light outside, which is 7 to 8 stops darker. This assumes that light spreads evenly in the room, so it holds for the mean and not for the wall beside the hole.

## Scope, priority and schedule

The rules above say what matters. These say when work is done for it. Nothing is drawn only because it exists.

| Relation to the camera | Work | How often |
| --- | --- | --- |
| Behind something solid, no way through | None for the picture. Its state goes on: clouds, sun, lamps, bodies | Now and then |
| Not in view, but it lights the scope or casts a shadow into it | Its Gaussians on the opening, or its shadow | When the light has changed visibly |
| In view through an opening | Full detail inside the cone of the opening | When it would be wrong by a pixel, at once if nothing is there yet |
| About to come into view | The same, coarse first | Before it is needed, as far ahead as the movement can be foretold |
| In the scope of the camera | Everything | First in every frame |

- **Solid has to be certain.** A wall, a rock or a bulkhead hides what is behind it. Leaves and glass do not. In doubt a thing counts as visible.
- **Outside the view, only the light of a thing counts.** A slope behind the camera needs no trees, only the light that leaves it toward here. That is a few Gaussians with a color and a direction, and the walls of a room need no more.
- **Hidden is not absent.** A tree beside the window is out of sight and still throws its shadow on the floor. Sight, light and shadow therefore have a priority each, and a thing is dropped when all three are low.
- **A table caches the priorities for the place of the viewer.** Its key is a cell of space and the path of openings and mirrors. Its entries are what counted from there: a tree that covers part of the window, the sky behind it. Drawing fills it, since the GPU already records which splats ended up in the picture. A return to a place finds its entries in the cache.
- **A wrong priority shows as something coarse, never as a hole.** Everything reachable has a coarse form in memory.
- **There are three places to keep things.** Video memory has what is drawn now and next. System memory has what can be reached soon, and the light that was worked out for it. What a seed can make again may be dropped.

Parts of this exist: splats behind others are left out, the focus of detail leads a turn by .3 seconds, light is remembered per surface and for lamp places in system memory. Each has its own list and its own limits today. One scheduler with one budget replaces them.

Other engines show that the parts work. Quake stored for each place which others can be seen from it, its [potentially visible set](https://en.wikipedia.org/wiki/Potentially_visible_set). Unreal's Nanite tests first what the last frame showed, then the rest against its depth, and Lumen renews its stored light within a budget. Virtual textures load what the last frame requested. To our knowledge none of these orders light, sight and shadow by one measure from a room to a planet. That is the part to prove.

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
- The cost does not follow what is visible. Facing the corner, nothing of the valley is seen, and the frame still costs more than the open valley.
- Most of that is one switch. A land without shapes, lamps or glass gets a small shader of its own, in which all other code is left out. One shape anywhere gives every pixel the large one. The valley with a single stone of 1 m behind the camera takes 24 to 28 ms and without it 13 to 15 ms, and the camera pass alone goes from 7 to about 20 ms.
- The crowded ray tree is a second fault. Any shape counts as a mirror that may look anywhere, so all plants are kept. Trimming them from 80,800 to 3,200 saved 2 or 3 ms at most, which is within the spread of these readings.
- A second test closes the room but for a hole of 1.4 x 1.8 m, with a flat mirror outside at 45 degrees. From inside, the only sight of the valley is by way of the mirror. Trees up to about 700 m are right. The hills behind them are bare, since rays from a mirror meet triangles and no Gaussians, and the clouds are grainy. The room is evenly gray where it should be nearly dark. A frame takes 32 to 35 ms, against 15 to 16 ms for the same view without room and mirror.
- A long lens shows the limits in meters. The ridge at a focal length of 200 mm in place of 30 has trees of a few smooth blobs. The frame draws 36,000 Gaussians out of 2 million allowed and takes 10 ms, so the time for finer ones is there. A small window and a mirror far away have the same problem as this lens.
- The scene uses 5.6 GB of video memory, the room alone .4 to .5 GB.

### A small shape adds a small cost, tried on `explore/scopes`

Both shaders run over the picture. For each block of 16 x 16 pixels they make the same test, whether a ray through it can meet the box around a shape or the shadow of that box, and only one of them goes on. The valley with the stone behind the camera takes 14 to 17 ms, against 24 to 28 before and 13 to 15 without the stone. A tower, a slab and a mirror ball in view look the same as before. Five of six GPU suites passed at once. `light_field` failed in the full run with the extra frame of issue 17, in a scene without land, and passed alone.

Facing the corner in the room still takes 15 to 18 ms, since every pixel there meets a wall.

### Light by scope, tried on `explore/scopes`

Shapes in a landscape keep measured patches of light, as the walls of a room without land do. A measuring ray goes on by way of mirrors, brings back the light of land and sky, and adds the light stored for the wall it meets, so that all bounces count. The corners of the room are now dark, light falls off from the window, and the closed room with the mirror is nearly black.

| View | Without this light | With it | Walls tested first, and a shader for matte shapes |
| --- | ---: | ---: | ---: |
| In the room, looking out | 20 to 22 ms | 28 ms | 16 to 18 ms |
| The same without the glass ball | 20 to 22 ms | - | 11 ms |
| Facing the corner | 15 to 18 ms | 23 to 28 ms | 13 to 14 ms |
| The closed room, by way of the mirror | 32 to 35 ms | 30 to 33 ms | 21 to 23 ms |

- Most of the time went into the order of the tests. A ray searched all plants and only then tested the wall in front of it. That is the first row of the table above, occlusion: nothing is searched behind something solid.
- Facing the corner is within 1 ms of its limit of 13 ms.
- Not met: the walls of the closed room have .9 % of the light in the hole, and the sum above gives 1.5 %. It leaves out that the hole is .4 m deep, so a traced reference has to decide.
- Rays from mirrors still meet no Gaussians, so far hills in the mirror are bare.

### Tiles by angle, tried on `explore/scopes`

The ridge at 30 mm, then twice at 200 mm with a return to 30 mm in between. The angle counts from 1200 lines at 30 mm, so the ordinary view is unchanged. These figures come from a window of 800 x 600, not of the size used elsewhere in this record.

| View | GPU before | GPU now | Gaussians drawn before | Now |
| --- | ---: | ---: | ---: | ---: |
| 30 mm | 10 ms | 10 ms | 3.2 million | 3.2 million |
| 200 mm | 3.5 ms | 10 ms | 26,000 | 3.3 million |

- The long lens now shows branches where there were blobs, and takes as long as the ordinary view. The same number of pixels needs the same number of Gaussians.
- The first look through the long lens has most of the fine trees after .3 seconds and all tiles within a second. The second look has them all at .3 seconds, since nothing else needed their place.
- At 30 mm the choice of tiles is the same as before. The buffer keeps the fine ones, 21.5 instead of 17.7 million Gaussians of 24, until something else needs the room.
- Shadows on far ground are still as coarse as their map, which the long lens shows.

## First experiments

The tower room is the test. Limits set beforehand:

1. **A small shape adds a small cost.** Pixels are sorted by what they can meet, so that those of the valley keep the small shader. The valley with the stone behind the camera takes at most 1 ms more than without.
2. **The angle decides, also for tiles.** The ridge at 200 mm shows single branches where a camera as much closer with the normal lens would. At 30 mm the picture stays as it is, and so does the memory for tiles, since what lies outside a narrow view gives way.
3. **Light for each surface by its scope.** Walls inside use the light field for rooms, fed by the sky and the sun through the windows. The corner is darker than the middle of the wall, the red wall colors the floor, and the valley outside stays the same picture.
4. **Behind a wall.** Facing the corner takes at most 2 ms more than the room without the planet.
5. **The walk out.** A camera goes from the back wall through a door into the open. No step in brightness between two frames beyond that of the same walk with everything loaded, and no missing trees outside the door.
6. **The box alone.** A Cornell box allocates no buffer and runs no pass that belongs to land, weather or air.
7. **Through the mirror.** In the closed room with the mirror outside, the hills in the mirror carry their forest, and the picture in its frame matches that of the mirrored camera without a room. The walls are dark but for the light that comes in by the hole, and their mean brightness is within a fifth of the sum above, worked out with the light that a picture taken at the hole measures. The frame costs at most 3 ms more than facing a wall, since only a small part of the picture shows the valley.
8. **The window from outside.** At night, a room with a lamp is seen from 500 m with only its Gaussians loaded.

Experiments 1 to 4 come before the code is split, since they show where to cut. The library follows in steps that only move code, with the same shaders to the byte and all suites passing.

## Open questions

- Who finds the openings? A scene can name them. Finding them in any mesh is hard, and a wrong one shows as light through a wall.
- A cloister is open on one side along its whole length. Is that one large opening, or many small ones?
- Two mirrors that face each other make an endless path. The share of the picture that is left has to end it.
- Light by way of a mirror is a beam and not a soft glow. Gaussians on the opening have to keep directions well enough for a patch of sun on the wall, or that patch needs rays of its own.
- Two rooms in a row pass light through two openings. How deep does the chain go before it is cut?

## Alternatives

- **Keep two modes and fade between them.** Quicker to build. Both would have to run during the fade, and a doorway is a place where people stay.
- **Trace everything everywhere.** One method, no openings. Much too slow for the light of a valley in a room today.
- **Light probes on a grid,** as many engines do. They leak through thin walls and need a grid for every size of space.
