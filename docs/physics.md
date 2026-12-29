# Physics and moving scenes

![Dropped stones inside the red and green case](media/gem-drop.png)

Open [Gem Drop](../scenes/physics/gem-drop.scene) and press **Space**.
Pick a stone, pause, position it and resume. The appearance comes from the
[material](materials.md). Bullet handles the motion. The [photon pass](light-field.md#where-the-sparks-come-from)
updates projected light when the stones move.

## Start a simulation

```lisp
(physics on (gravity 0 -9.81 0))
(bounds (box (min -2 -2 -2) (max 2 2 2)))
(material ruby (type glass) (rgb 0.95 0.25 0.28) (ior 1.7))
(body stone (shape emerald) (material ruby))
(emitter chute (bodies stone) (at 0 1.5 0) (count 4) (interval 0.5))
(action drop (emit chute))
(control "Drop stones" (call drop))
(on start (call drop))
(on (key space) (call drop))
```

The emitter schedules four instances. A body declaration alone defines a
recipe. Add a visible floor or case separately. Use `(physics off)` in
static scenes to catch accidental simulation forms. Physics-only forms can
also activate the simulation implicitly.

## Physical scale

`(physics on (meters-per-unit 0.025))` makes each scene unit 2.5 cm.
The default is one meter per unit. Gravity is in m/s². Positions, lengths
and linear velocities use scene units and seconds. Bullet converts gravity
to scene units and takes smaller integration steps at small scales. Timers
still advance at 120 ticks per second. Physics settings can be split across
includes as long as each property is declared once.

| Scene | Meters per unit | Physical dimensions |
| --- | ---: | --- |
| Gem Drop | 0.025 | 10 cm case, stones up to about 2 cm |
| Gumballs, indoors and outdoors | 0.04 | 2.64 cm balls, 14.2 cm from spawn center to floor |
| Collision and Pattern Lab | 0.1 | 40 cm case |
| Pendant and Pendant Tour | 0.3 | 1.8 m exhibit, 64.5 cm suspension |

The tabletop examples share [case-scale.inc](../scenes/lib/case-scale.inc).
Outdoors the width sets the scale of the drop zone and adds no walls.
Launch velocities, spins and toss impulses scale with the inverse square
root of size to preserve their paths relative to the case.

In [Gem Drop](../scenes/physics/gem-drop.scene), change **case-width-cm**
in Developer controls and apply to restart. The default 10 cm case gives
roughly 2 cm stones. Set it to 400 to reproduce the original scale.
The camera framing and the interval between drops stay the same.

[Dragon Drop](../scenes/physics/dragon-drop.scene) uses the same
[case and projector](../scenes/lib/gem-case.inc) with a single amber dragon.
Press **Space** to clear the case and release it again. The **size**
control defaults to 4.5 and ranges from 0.5 to 4.8. It feeds the body’s
`(scale $size)`, which multiplies both the displayed dimensions and the
Bullet collision shape. In the scene language, omitting `scale` gives
a factor of 1, and explicit values can range from 0.1 through 10.
Bodies of different sizes share one render mesh. The dragon collides
using its convex hull, so gaps between its legs are solid to Bullet.

## Manipulating bodies

**Developer controls → Physics target** lists the bodies in creation order.
Select one there or left-click its collision shape. The selected body has
a cyan rim. Drag to pull it through the scene at a constant camera depth.
While paused, dragging moves the body directly. Releasing the mouse releases
the grab. **Set position** uses world coordinates within the scene boundaries. **Apply impulse**
adds momentum along the given world axes to a dynamic body. A fixed body
can be repositioned but ignores impulses. Clear and Restart release any grab.

Middle-drag or left-drag empty space to orbit. Shift+middle-drag pans across
the screen. Right-drag moves along the XZ plane. Ctrl+right-drag moves along
Y. Scroll to zoom. See [pattern-lab.scene](../scenes/materials/pattern-lab.scene).


The [indoor case](../scenes/lib/physics.inc) includes
[gravity and body recipes](../scenes/lib/world.inc).
See [collision.scene](../scenes/physics/collision.scene) for two
independent emitters triggered by a timer. Bullet simulates the bodies and
Vulkan renders every scene. Physics scenes support static CSG scenery,
materials, background, fill lights, sun and an optional floor.
The teapot and dragon use convex hulls for collision. In physics scenes,
use body recipes for meshes. The loader rejects static OBJ, patch and
instance declarations alongside the simulation.

There are no implicit walls or ground. CSG shapes are visual only.
A single `(bounds (box (min -2 -2 -2) (max 2 2 2)))` adds six invisible
collision planes. To join spaces, put several boxes in one declaration or
repeat `bounds`. Their union is the allowed space. Bodies can cross a shared
opening if they fit. Gaps stay solid and disconnected rooms remain separate.

```lisp
(physics on)
(bounds (box (at -2 0 0) (size 4 4 4))
        (box (at  2 0 0) (size 4 2 2)))
```

Here a room connects to a narrower passage. For physics boxes, `at` is the
center, `size` gives full dimensions and `half` gives half extents.
The same spellings and `min` plus `max` work for box colliders and splat
fallbacks. Containment is optional and independent of the contact cache.

Use
`(floor (y -2) terrace (collision on))` for a visible infinite colliding
floor, as in [gumballs-outdoors.scene](../scenes/physics/gumballs-outdoors.scene).
Floor collision defaults to off. Set position and dragging account for the
size and orientation of the collision shape.

For a finite invisible support use
`(collider (box (at 0 -1 0) (half 2 0.1 0.3)))` in a physics scene.
Each box collider adds one static, axis-aligned Bullet box. Leave gaps by
placing several boxes. An optional material, as in
`(collider (box (at 0 -1 0) (half 2 0.1 0.3)) seat)`, also includes the
box in photon queries. Declare the material first. Camera rays, including
their reflections and shadow queries, never see these boxes.

For an irregular support use `(collider (surface "surface.rsm"))`.
A physics scene can load one static indexed triangle mesh in world
coordinates. Add `(photons on)` inside the collider after the surface to
let the same mesh receive caustics. It stays invisible to camera rays.
A [splat set](scene-format.md#gaussian-splat-sets) in a physics scene
can generate approximate supports directly from capture data. The optional
cache registers a more detailed mesh inside its crop. The full mesh stays
resident for light transport. Outside the crop, inferred faces support
collisions only. Holes and false contacts are possible in sparse areas.

Ray follows up to 300 ms of predicted motion in 25 ms segments. It
prepares fine patches within 75 ms of a possible contact. Unexpected
queries build that detail immediately. Sleeping bodies keep their supports
ready. A 128-page clock cache recycles cold detail and expires unused
patches after about half a second of simulated time. The cap applies to
contact pages. The source index, mesh and GPU allocations are separate.
See the [illustrated explanation](splats/pipeline.md#how-a-falling-object-finds-support).

When even the smallest body in the scene is large, Bullet clusters nearby
surface vertices once at load time and simplifies large convex hulls.
This trades fine contact detail for lower cost. The collision geometry
stays fixed when a body crosses a tile boundary. In the [park scenes](splats/park.md),
press **G** to see active faces in gold and any registered surface in teal.

In both dispensers, choose **shape → teapot** to pour only teapots.
The opening mixed batch also includes one as its eighth object. Ray turns
the original Z-up patch model upright for physics. Both dispensers and both
pendants use the [same dragon smoothing](../scenes/lib/dragon.inc).

## Recipes, palettes and events

- `(physics (gravity 0 -9.81 0) (bands 3))` sets world gravity and the
  number of photon bands (an integer from 3 to 13). Declare IOR and spread on each glass
  material, for example `(material lens-glass (type glass) (ior 1.52) (dispersion 0.008))`.
  The legacy physics property `(dispersion n)` overrides all glass spreads (0–0.06).
  Optional properties include `(metal-percent 75)` for mixed materials and `(caustics on)`.
- `(projector (x -0.65) (pattern solid))` accepts solid, grid or stripes.
  `(view close)` selects the close camera. The default is wide.
- `(body lens (shape sphere) (material glass) (friction 0.72) (restitution 0.27))`
  defines a reusable body. Supported shapes are sphere, rod, cone, round-brilliant,
  emerald, princess, step-cut, prism, hexagonal-rose, icosahedron, octahedron, teapot, dragon
  and mixed. Use a named scene material or the built-ins glass, steel, gold, copper and mixed.
- `(palette stones (family crystals))` draws uniformly from all named
  scene materials in that family, including generated variants, in declaration
  order. `(palette gems (pick diamond ruby fire-opal))` draws from an explicit
  list across families. Both use the scene seed and ignore `metal-percent`.
  Empty pools and mixing selection methods in one palette are errors.
  In either dispenser choose **material → gems** and **Apply and restart scene**.
- `(palette lottery (glass glass amber) (metal steel gold))` creates a named
  pool for `(material lottery)` on a body. Both groups require at least one
  material. Each successful drop advances the same metal percentage counter
  as `mixed` and picks a random finish within the chosen group. The finish
  stays on the body as it moves. Restart replays the sequence from the last
  `(seed n)` in the scene. Clear resets the percentage counter and continues
  the random sequence. See [dispenser.inc](../scenes/lib/dispenser.inc).
- `(emitter name (bodies a b))` cycles through named recipes. Optional properties
  are `(at x y z)`, `(velocity x y z)`, `(spin x y z)` in radians per second,
  `(start seconds)`, `(interval seconds)`, `(count n)` and `(fixed on)`.
  The default emits once. A fixed emitter places a single immovable object.
  The spawn point must lie inside any declared bounds. A blocked emitter waits for clearance.
  All emitters share the 48-object limit.
- Actions run commands in order. `(emit name)` schedules a new emitter,
  `(call name)` runs another action, and `(clear)` empties the box and cancels
  timers and queued drops. Cyclic calls are rejected. Use `start` or
  `(key space)` for startup and keyboard events. Keys can also be lowercase
  letters or digits. Click the viewer to return focus from a form control.

## Instance buffers and clocks

A buffer groups live instances by body recipe. Several body recipes can
share a buffer. The limit applies across direct spawns, batches and repeating
emitters. Choose an integer capacity from 1 through 48. The world still holds
at most 48 bodies in total. An emitter stops when its next recipe's buffer
fills. Clear empties all buffers. In both gumballs scenes, change
`max-instances` and use **Bounce all** to try a group impulse.

```lisp
(physics on)
(buffer drops (capacity 12))
(body ball (shape sphere) (material glass) (buffer drops))
(emitter chute (bodies ball) (count 6) (interval 0.6))
(on (time 0.5) (emit chute))
(on (delay ball 1.2) (impulse 0 3 0))
(on (tick 600) (for-each drops (impulse 0 5 0)))
```

- `time` fires once at a timestamp in seconds since startup or Restart.
  `after` remains an alias.
- `delay` starts a separate timer for each successful spawn of the named
  body recipe. Here each ball gets its own upward impulse 1.2 seconds
  after leaving the chute. A blocked drop starts no timer.
- `tick` repeats every positive integer number of simulation steps.
  At 120 Hz, 600 steps is five seconds. The first event fires after 600
  steps. Here it visits the current members of `drops` in creation order.

Seconds are rounded up to the next simulation step. Pause freezes the
clock. Clear cancels pending events, including repeating ticks. Restart
resets the clock and schedules scene events again. The supported per-body
operation for `for-each` and direct `delay` effects is `impulse`. Fixed bodies
ignore impulses. All three triggers can also run ordinary action commands.

## Swinging pendant

[pendant.scene](../scenes/physics/pendant.scene) uses a diamond with IOR 2.417.
Left-drag the diamond and let go to add energy. Pause first to position the
diamond along its arc. Restart replays the seeded launch. The default view
starts with a gentle sway. Both presets use the [same exhibit](../scenes/lib/pendant.inc).

| Scene | Launch | Twist | Camera |
| --- | ---: | ---: | --- |
| [Pendant](../scenes/physics/pendant.scene) | 0.12 | 0.07 | Fixed close view |
| [Pendant tour](../scenes/physics/pendant-tour.scene) | 2.85 | 1.1 | 18-second loop with a wider swing |

The exhibit multiplies both controls by `1 / sqrt(meters-per-unit)`
before passing them to the simulation. The [gallery loop](gallery.md#the-pendant-loop)
uses a separate capture preset.

In either scene press **Ctrl+D**, choose **dragon** under **cut**, then
select **Apply and restart scene**. The dragon hangs upright from its back
at twice the standard body size. It uses amber glass with IOR 1.46. The
faceted cuts keep their diamond material and the three colored gems stay in place.
Choose **teapot** for a double-size silver pot suspended by its lid.
[See the silver pendant](media/silver.png) or [the dragon comparison](dragon.md#a-dragon-on-the-chain) for the effect on glints.
Both swings start with a pinhole camera. Increase **aperture** to enable
depth of field and physical pupil sampling on mesh silhouettes and glass.
F8 shows field coverage and F9 isolates [indirect light](light-field.md).

This abbreviated scene shows the gentle launch and the prism. The full
exhibit adds the case, the softbox and the three colored gems.

```lisp
(let meters-per-unit 0.3)
(let rate (/ 1 (sqrt $meters-per-unit)))
(physics on (meters-per-unit $meters-per-unit) (gravity 0 -9.81 0) (bands 13))
(view close)
(render (focal-length 37) (focus-distance 6.28) (aperture 0))
(material filament (type emissive) (rgb 1 1 1) (emissive 250000))
(shape (cylinder (at 1.22 -1.304 2.79) (r 0.004) (h 0.048)) filament)
(projector (source filament) (pitch 109) (aperture 0.037 0.405))
(material crown (type glass) (ior 1.415) (dispersion 0.05))
(body splitter (shape prism) (material crown))
(emitter mount (bodies splitter) (at 1.22 -0.74 1.69) (yaw 13) (fixed on))
(on start (emit mount))
(material diamond (type glass) (ior 2.417) (dispersion 0.05))
(material link (type metal) (rgb 1 0.72 0.32))
(body jewel (shape step-cut) (material diamond))
(pendulum (body jewel) (anchor 0 2.35 0) (chain link)
          (length 2.15) (speed (* 0.12 $rate)) (heading 57)
          (twist (* 0.07 $rate)) (variation 0.15) (damping 0.035))
```

A scene can declare one pendulum. The chain links form one rigid visual
mesh. A Bullet joint holds the diamond at a fixed distance from the anchor.
The horizontal axes have slightly different restoring forces. The seed
varies launch velocity and lateral stiffness. Set variation to zero for
a fixed launch. The step cut has a flat table, clipped corners and
multiple rows of planar facets above and below the girdle.
Heading sets the launch direction in degrees from +X toward +Z. Twist
sets initial angular velocity about the chain in radians per second.
Damping sets the linear and angular coefficients together in the range 0–1.
The exhibit uses 0.035. Raise it to settle faster, or set launch and twist
to zero and gently drag the bob to start it yourself. Omitting damping keeps
the original linear and angular defaults of 0.008 and 0.015.

The [gallery](../scenes/lib/gallery.inc) has open sides. The case retains
its plaster backdrop and side walls to catch the dispersed light.
Set camera to wide, focal-length to 18 and aperture to 0 to inspect
the plinth and room. The gallery-light control adjusts the ceiling panels
and room lighting independently of the display lights.

## Bodies on a land

Every scene with a `land` or a `planet` has balls, boxes and teapots to drop, and nothing to set up for it. Open [drop.scene](../scenes/planet/drop.scene), a sloping meadow, or [mountainside.scene](../scenes/planet/mountainside.scene), where a ball rolls down between trees:

```bash
./build/ray --view --scene scenes/planet/mountainside.scene
```

- **B** throws a ball along the view at 14 m/s, then a box at 9 m/s and then a teapot at 11 m/s, and so on. While you walk or fly, each also gets your speed, up to 1,000 m/s. `toss box` in the terminal chooses one.
- **Shift+B** throws a lamp of 60,000 lm. It lights ground, trees and things on its way, and goes on where it comes to rest. Shift also makes you run or fly faster, so B throws a lamp then too. Letters and F keys that have no meaning of their own with Shift, such as T, work as without it while you walk or fly.
- `drop ball` puts a ball 3 m in front of the camera, moving along the view at 6 m/s, and a `box`, a `teapot` or a `lamp` at 2 m/s. `drop nothing` removes all of them.
- `bodies` lists them in the terminal, with their distance from the camera, their speed and the simulated time since the drop.
- **T** throws you ahead at 12 m/s and up at 9 m/s, and you land on foot. The command is `throw`.
- **F7** walks. Off a steep edge you fall as fast as any body. Trunks stop you.

These bodies have nothing to do with the `physics` form above, which does not work together with a land.

```lisp
(bounce 0.7)
```

`bounce` is the coefficient of restitution of the ground: the share of its speed that a ball keeps when it hits, from 0 to 1. A ball that falls from 5 m rises to 5 m times the square of it. A box has 0.7 times that share and a teapot 0.5 times. Without the form it is 0.4 for bodies, and you land without a bounce. With it, you bounce too.

| Body | Size | Mass |
| --- | --- | ---: |
| Ball | 0.25 m radius | 8 kg |
| Box | 0.6 m edge | 25 kg |
| Teapot | 0.4 m from its middle to the furthest point | 6 kg |
| Lamp | 0.12 m radius | 1 kg |

There is room for 128 bodies. The next one replaces the furthest body that rests out of view, or the oldest if there is none. Of these, 16 can be lamps, and a further lamp replaces the oldest lamp.

### How it works

[fall.h](../src/apps/ray/fall.h) asks an interface, `Solids`, one question: what is solid near this place, down to this size? [land_solids.cpp](../src/apps/ray/land_solids.cpp) answers for a land with triangles of the ground and a capsule for each trunk. It makes them in threads from the seed, in pieces 32 m wide, and does not depend on the tiles on the screen. So a body also falls where nobody looks. Another module can answer the same question for its own things.

Up close, where the picture draws cells of 2 m, the triangles are the same ones as in the picture. Further away the picture draws larger cells, and a body can seem to lie above or below the ground. At cells of 4 m that is 3 cm in half of all places, and more than 20 cm in one of ten.

[Jolt Physics](https://github.com/jrouwe/JoltPhysics) does the simulation, with positions in doubles, and does not show outside of [fall.cpp](../src/apps/ray/fall.cpp). All bodies share one simulation, in the coordinates of the world, so two of them meet however far apart they start. The camera and the origin of the scene play no part in this, and a ball takes the same path 6,000 km from the center of the world as at its center. The `physics` form above stays with Bullet.

Friction and restitution of two bodies are multiplied. Each triangle of the ground can carry a number for its kind of surface, which all behave alike so far. A ground piece knows nothing of the next one, so Ray turns contacts with its outer edges upright. Otherwise a ball at 15 m/s would jump by up to 1.1 m where two pieces meet.

A later question to the simulation could be where awake bodies will be: a bound for each over the next steps, and whether it is in free flight or has just hit something, which makes the bound less certain. Tiles and cached light could then be prepared along the way. Shadows do not need it, since they are traced in every frame. This does not exist yet, and would stand beside `body()` and `touches()`. The [decision record](adr/ADR-026-jolt-for-bodies-on-a-land.md) has measurements and the reasons for Jolt.

A simulation step is 1/120 s, and a picture shows a moment between two steps. A body looks for ground four to eight times a second, as far ahead as its speed can take it in a quarter of a second. Four threads at most make the ground and its collision shapes beside the steps, for the body nearest to the camera first. If a body would reach ground that is not ready, it waits there and then goes on with the same speed. Bodies at rest sleep and take no time, until something hits them. The ground holds back a rolling ball by 0.06 of its weight, so it stops on slopes of less than 3.4 degrees.

In weak gravity a freely falling body can move so little that the solver
would put it to sleep in midair. Ray keeps a slow, unsupported dry body
awake under nonzero gravity. For partial immersion it checks the force
left after buoyancy. A floor or a stack can support weight. A predicted
contact across a gap larger than the solver tolerance cannot.

The `fall` test releases a 60 cm box from 34 m above the datum with
0.1 m/s² of gravity and bounce disabled. After two seconds its centre
has fallen about 20 cm. It eventually rests at 24.30 m on a floor at
24 m. A separate check starts only 19 mm above the floor. The test
also checks that a supported stack and a stationary body in zero
gravity can sleep.

![A falling cube to the left of a tree. The crown darkens before the ground shadow reaches the trunk.](media/weak-gravity.jpg)

In this recorded fall at 0.1 m/s² the tree is 255 m away. Read across
at half-second intervals. The shadow crosses the crown before it
reaches the ground at the trunk. The box used to stop after falling
1.3 cm. With bounce enabled, the first upward velocity sample came
at 14.47 s with the centre at 24.31 m.

### How far does a falling box cast a shadow?

![Each row shows the same crown. The diagnostic switches to blue with distance. The middle lighting view is darker than both neighbours.](media/body-receiver.png)

Read down at 245, 250, 255 and 300 m from the aim point. Across each
row, the first two views identify the splats and their sunlight source.
Green and yellow indicate local samples. Blue indicates the shadow map.
The other three views show the crown before, during and after the shadow.
The crops are enlarged three times. This controlled scene keeps one
aspen at the same size on screen by changing the focal length.

Run `python3 tests/body_receiver.py output/crossing` from Ray with
Vulkan, NumPy and Pillow. Use a new directory, or add `--review` to
measure completed captures again. The test releases a 60 cm cube at
1.62 m/s² beside the tree. It records the body's position around each
capture and compares the crown with the view after removing the cube.
A second patch outside the shadow checks for a change in overall light.

In the illustrated run, peak loss in displayed luma on a 0–255 scale
was 41.0, 41.3, 42.6 and 42.4 levels. By the last sample before removal
the difference was under two levels in every row. The control changed
by less than one. The 250 m switch applies to the distance from the
camera to each sampled piece. The live body attenuates the light on
both sides of it. This checks external shadows through 300 m at a
fixed projected size. Self-shadowing and visibility at the horizon
need separate measurements.

The light on a land comes from [cached rays](planet.md). Falling bodies are left out of all of them, since a cached shadow would stay behind when the body has moved. Each pixel near a body sends rays of its own for the shadow of the bodies, and works out how much of the sky they cover. To find out whether it is near one, it tests at most eight bounding balls, each around a group of bodies that lie close together. In a picture of 1833 x 997 pixels, 41 bodies add 1.3 ms to 10.8 ms on the graphics card, and a single box at rest adds nothing that can be measured. The parts of the shaders for all this would make them slower even where nothing falls, so they are left out there. The passes that light and show the picture have a second version with them. Ray makes these in the background when the land has settled, or at the first throw, and uses them while there is anything on the land. A driver that has not seen them yet takes 5 to 10 s. That is at the first start with a new version of Ray or of the driver. Closing Ray then waits for the shader that is being made, up to 6 s. The last thing you threw before that follows when they are ready, from where you are then.

### Limits

- Bodies do not hit meshes and solids that the scene brings itself, nor the walker.
- A thrown lamp needs a sun with `haze`, as other [lamps](scene-format.md) do. Without it, `toss lamp` and `drop lamp` do nothing and say so. The ground below it gives none of its light back, and it casts no shadow of its own.
- Trunks are solid, branches and leaves are not.
- The surface of a [sea](landforms.md) is solid too. Nothing floats or sinks.
- The light field of solids and meshes that a scene brings itself does not know of bodies, so no shadow of them shows in its indirect light.
- An export of splats takes the things on the land along, but not their shadows.

## Projector and prism

In the pendant, **brightness** (96 by default) controls the white light
sent through the prism. **Panel-power** (15 by default) controls the
separate white softbox reflected in the diamond.

`source` names the emissive material on a single sphere or upright cylinder.
Both are visible in reflections. The sphere uses four projected disk samples.
The cylinder uses three side samples and one cap sample. Its position is the
base, with the beam centered half a length above it. The pendant exposes
lamp-radius and filament-length and holds broadside intensity constant.
Beam-height controls vertical spread. Cell-size sets photon deposit spacing.
Omit `at`, `x` and `intensity` on a projector with a named source.
The renderer refracts 13 bands through the same mesh and
[interpolates their landing positions](light-field.md#how-the-prism-splits-white-light).
Near isolated landings it can also [trace back to the filament](light-field.md#can-the-wall-see-the-lamp)
through the moving stone and the fixed prism. The same check works with
the spherical lamp in Gem Drop. It needs no extra scene directive.
Set dispersion to zero to see a single white band and disable the
[approximate color fringe](light-field.md#a-glint-and-a-colored-edge) on the gem. Change prism-yaw to steer the
spectrum. The prism-x and prism-z controls move the emitter and prism
together. Beam-x offsets the lamp relative to the prism. Beam-pitch
changes its vertical aim. Projector pitch in
degrees turns the beam from downward toward −Z. Aperture specifies
half-width and half-height at unit distance. Emitter yaw sets the
initial Y rotation of each body in degrees.
