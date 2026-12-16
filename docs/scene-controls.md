# Scene workspace and controls

Run these commands from the repository root.

```sh
./build/ray --collection scenes --inspect
./build/ray --scene scenes/physics/gumballs.scene --inspect
./build/ray --scene scenes/optics/lens-study.scene --mode auto --seconds 8 --inspect
```

The default app window keeps the scene viewer and editor side by side.
Choose **View → Developer controls** to show the active scene's fields,
buttons and expanded definitions. `--inspect` opens this dock at launch.
In `--view` the panel floats alongside the standalone viewer. Use Ctrl+D to toggle it.

Press **Ctrl+Enter** to focus the command line below the menu bar.
A drawer filters menu actions and scene controls as you type. Use Up and
Down to select, Tab to complete, Enter to run, and Esc to cancel. Choosing
a field opens the dock and focuses that field. Type `@` to search files.

**View → Explorer** contains three independent sections. Click a section
header to collapse it and give the others more room.

- **Project** lists the files under **File → Open folder**. Double-click a file to open it.
- **Scene** follows includes from the current editor buffer. Shared files and
  cycles link back to their first occurrence. Missing files stay visible.
- **Relationships** follows references such as control → action → emitter →
  body → palette. Expand with the arrows. Double-click a declaration to
  jump to its line in **Scene source**. A ↗ or cycle link reveals the original row.

Double-click a file in Scene or a declaration in Relationships to open its
editable tab. The first tab is the root scene. **Ctrl+S** saves the active
file. **Ctrl+B** and **Check scene** use the root and the current contents
of all open includes, even before saving. Closing a modified tab prompts
you to save or discard its changes.

Both graphs refresh after typing stops. They describe the source, including
alternative material choices. A graph never expands a definition twice.
The browser limits traversal to 64 levels, 256 include edges, 4 MiB of
source, 4,096 forms and 8,192 relationships. A limit appears in the tree.

**Run → Check scene** validates the editor
buffer without resetting the renderer or simulation. **Run → Preview edits**
loads a new preview. The standalone viewer retains directory browsing.

| Key | Action |
| --- | --- |
| Ctrl+N / Ctrl+O | New scene / open a file |
| Ctrl+Enter | Focus the command line |
| Ctrl+B | Preview unsaved source, keeping the previous render on a parse error |
| Ctrl+S / Ctrl+Shift+S | Save / save as |
| Ctrl+F | Search the source |
| Ctrl+E | Show or hide the editor |
| Alt+Enter | Toggle full screen |
| Ctrl+P | Quick open a project file |
| Ctrl+Shift+O | Open folder |
| Ctrl+Alt+P | Toggle Explorer |
| Ctrl+G | Go to line |
| Ctrl+Shift+B | Check scene |
| Ctrl+R | Reload from disk, including dependencies |
| Ctrl+PgUp / Ctrl+PgDown | Previous / next scene |
| Ctrl+D | Show or hide Developer controls |
| Ctrl+Shift+P | Save a timestamped screenshot |
| Ctrl+1 / 2 / 3 / 4 | Auto / Immediate / Quality / Stable |

The workspace stays open when changing scenes. A successful preview
replaces the viewer and resets the camera, simulation and accumulation
history. Diagnostics appear in the editor. Saving writes the source to disk
without restarting the simulation. Includes resolve relative to the current
file, or the working directory for an untitled scene. The editor prompts
before closing, reloading or changing files with unsaved edits.

## Variables and includes

```lisp
(var radius 1 0.1 2)
(material lens (type glass) (ior 1.46) (rgb 1 1 1))
(shape (sphere (at 0 $radius 0) (r $radius)) lens)
```

A variable takes a name, default, minimum and maximum. Use `$name` after
declaration anywhere a number is accepted. Includes resolve relative to the
file containing them. Variables share a namespace across includes. The panel
shows the expanded definitions and collects edits. **Apply and restart scene**
validates them together in memory. Ctrl+R restores the disk values.

## Choices, commands and rendering modes

```lisp
(physics on)
(render (mode stable))
(include "lib/physics.inc")
(choice camera wide close)
(view $camera)
(var gap 0.6 0.1 2)
(emitter chute (bodies lens bead roller ingot)
  (at 0 1.55 0) (count 8) (interval $gap) (spin 1 2 0.5))
(action batch (emit chute))
(control "Drop batch" (call batch))
(control "Auto drop / stop" (repeat chute))
(on start (call batch))
(on (key space) (call batch))
```

Each `var` creates a bounded numeric field. A `choice` creates a dropdown
whose first option is the default. Options may be numbers or symbols.
Both substitute into the syntax tree via `$name`. A `control` creates
a button with a unique label. Buttons invoke `(call action)`, `(emit emitter)`,
`(repeat emitter)`, `(spawn body)`, `(pause)`, `(clear)`, `(restart)` or
`(reset)`. Repeat toggles continuous emission. Clear empties the simulation.
Reset also restores the camera. Restart runs the startup hooks again.

The Render menu selects `auto`, `immediate`, `quality` or `stable` without
restarting the simulation. Declare a default with `(render (mode stable))`.
An omitted mode defaults to Auto. An explicit `--mode` wins on every load.
Stable draws at full resolution with fixed samples and no temporal history.
The light pass uses a fixed 384×384 grid unless a grid size is specified.
It reuses the photon map during camera motion. Quality progressively
accumulates samples. Auto switches from Immediate to Quality after motion.

The bundled scenes select Stable directly or through a shared include.
Vulkan still traces primary visibility, shadows and specular paths. With
an open aperture, the meshes and objects settings reuse lens bounds to
skip primary intersection searches that cannot hit. Reflections and
refractions still search the whole scene.

### Caustic detail

In [Gem Drop](../scenes/physics/gem-drop.scene), the small emitter and
`(render (caustic-grid 512) (caustic-cell-size 0.025))` preserve narrow
bands of refracted light on nearby surfaces. The grid controls how many
light rays are launched. Cell size sets the world-space resolution of
their landing positions. It accepts 0.005 through 1 and defaults to 0.08.
Use a finer grid if reducing the cell size makes the pattern grainy.
Camera aperture controls depth of field independently of the lamp radius.

## Physics scenes

Use `(physics off)` to declare a static scene. The loader rejects simulation
commands in that scene. `(physics on)` activates simulation. Add settings
directly, as in `(physics on (gravity 0 -9.81 0))`, or include a shared
settings block. For older scenes, physics-only forms still activate the
simulation implicitly. A scene without physics forms is static.

### Physical scale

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

### Manipulating bodies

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


The shared [physics include](../scenes/lib/physics.inc) defines gravity and
body recipes. See [collision.scene](../scenes/physics/collision.scene) for two
independent emitters triggered by a timer. Bullet simulates the bodies and
Vulkan renders every scene. Physics scenes support static CSG scenery,
materials, background, fill lights, sun and an optional floor.
The teapot and dragon use convex hulls for collision.

There are no implicit walls or ground. CSG shapes are visual only.
Use `(bounds (box (min -2 -2 -2) (max 2 2 2)))` to add six invisible
collision planes, as in the indoor physics include. Use
`(floor (y -2) terrace (collision on))` for a visible infinite colliding
floor, as in [gumballs-outdoors.scene](../scenes/physics/gumballs-outdoors.scene).
Floor collision defaults to off. Set position and dragging account for the
size and orientation of the collision shape.

- `(physics (gravity 0 -9.81 0) (dispersion 0.008) (bands 3))`
  sets world gravity, spectral spread and 3 or 13 photon bands.
  Declare IOR on each glass material, for example `(material lens-glass (type glass) (ior 1.52))`.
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

## Swinging pendant

[pendant.scene](../scenes/physics/pendant.scene) uses a diamond with IOR 2.417.
Left-drag the diamond and let go to add energy. Pause first to position the
diamond along its arc. Restart replays the seeded launch. The default view
starts with a gentle sway. The [tour](../scenes/physics/pendant-tour.scene)
keeps the wide swing. Both use the [same exhibit](../scenes/lib/pendant.inc).
F8 shows field coverage and F9 isolates [indirect light](light-field.md).

```lisp
(physics on (dispersion 0.05) (bands 13))
(view close)
(render (mode stable) (focal-length 37) (focus-distance 6.28) (aperture 0.16))
(material filament (type emissive) (rgb 1 1 1) (emissive 250000))
(shape (cylinder (at 1.22 -1.304 2.79) (r 0.004) (h 0.048)) filament)
(projector (source filament) (pitch 109) (aperture 0.037 0.405))
(material crown (type glass) (ior 1.415))
(body splitter (shape prism) (material crown))
(emitter mount (bodies splitter) (at 1.22 -0.74 1.69) (yaw 13) (fixed on))
(on start (emit mount))
(material diamond (type glass) (ior 2.417))
(material link (type metal) (rgb 1 0.72 0.32))
(body jewel (shape step-cut) (material diamond))
(pendulum (body jewel) (anchor 0 2.35 0) (chain link)
          (length 2.15) (speed 2.85) (heading 57) (twist 1.1) (variation 0.15) (damping 0.035))
```

A scene can declare one pendulum. The chain links form one rigid visual
mesh. A Bullet joint holds the diamond at a fixed distance from the anchor.
The horizontal axes have slightly different restoring forces. The seed
varies launch velocity and lateral stiffness. Set variation to zero for
a fixed launch. The step cut has a flat table, clipped corners and
multiple rows of planar facets above and below the girdle.
Heading sets the launch direction in degrees from +X toward +Z. Twist
sets initial angular velocity about the chain in radians per second.
Damping sets the linear and angular damping coefficients together from 0 to 1.
The exhibit uses 0.035. Raise it to settle faster, or set launch and twist
to zero and gently drag the bob to start it yourself. Omitting damping keeps
the original linear and angular defaults of 0.008 and 0.015.

The [gallery](../scenes/lib/gallery.inc) has open sides. The case retains
its plaster backdrop and side walls to catch the dispersed light.
Set camera to wide, focal-length to 18 and aperture to 0 to inspect
the plinth and room. The gallery-light control adjusts the ceiling panels
and room lighting independently of the display lights.

The projector sends white light through a triangular glass prism.
`source` names the emissive material on a single sphere or upright cylinder.
Both are visible in reflections. The sphere uses four projected disk samples.
The cylinder uses three side samples and one cap sample. Its position is the
base, with the beam centered half a length above it. The pendant exposes
lamp-radius and filament-length and holds broadside intensity constant.
Beam-height controls vertical spread. Cell-size sets photon deposit spacing.
Omit `at`, `x` and `intensity` on a projector with a named source.
The renderer refracts 13 bands through the same mesh. Set dispersion
to zero to see a single white band. Change prism-yaw to steer the
spectrum. The prism-x and prism-z controls move the emitter and prism
together. Beam-x offsets the lamp relative to the prism. Beam-pitch
changes its vertical aim. Projector pitch in
degrees turns the beam from downward toward −Z. Aperture specifies
half-width and half-height at unit distance. Emitter yaw sets the
initial Y rotation of each body in degrees.

Focal length uses millimeters on a 24 mm high film gate. The default of
30 mm preserves the original field of view. The range is 5–500 mm and
applies to the camera, picking, panning and temporal reprojection.

In **Developer controls → Camera focus**, the sliders update the running
scene. **Stop down** reduces the aperture diameter by √2 for one stop
of extra depth of field. **Open up** reverses that step. **Deep focus**
targets a sharp range from 0.75 to 1.5 times the focus distance, within
the scene's aperture limits. The estimate uses a blur diameter of 0.1%
of frame height. **Pinhole** removes defocus and the extra lens rays.
**Reset lens** restores the last loaded settings. Bind numeric scene
variables directly to the three render properties to expose these controls.

In `render`, focus-distance is measured forward from the camera to a
plane perpendicular to the optical axis. Aperture is the lens diameter
in world units. Zero (default) gives pinhole rendering. A larger diameter
makes out-of-focus highlights form larger disks.
The pendant focuses slightly beyond the bottom of the swing so the
near pass softens. Zooming moves the camera, so adjust focus-distance
after a large zoom.

### Lens sampling

With an open aperture, Vulkan distributes rays over equal-area rings of
a circular pupil. This gives defocused highlights a round bokeh shape.
`(render (lens-samples 8))` sets the ray count per sampled pixel from
2 to 8. The default is 4.
Choose 2 for faster interaction, or try 8 for close-ups.
Increasing the count smooths the blur without changing the depth of field.

Choose `lens-sampling` in Developer controls and apply the change.

- `(render (lens-sampling objects))` checks meshes and the bounding boxes
  of analytic shape groups in the acceleration tree. Static examples use
  this setting. Floor planes and sky outside those bounds remain sharp.
- `meshes` limits extra rays to mesh bounds. The moving scenes use it so
  the static enclosure stays sharp around the moving subjects.
- `full` samples every pixel. Use it for background blur, reflections outside
  the subject bounds or comparisons. This is the parser default.

Bounds expand to cover the lens footprint around defocused silhouettes.
Selective sampling can leave a visible change in blur along a boundary.
It saves work when the subject occupies a small part of the frame. At zero
aperture every setting uses one ray and skips the bounds checks. All three
settings keep the whole scene available to reflections, shadows and photons.
Stable and Immediate approximate direct lighting from a spherical projector
with its projected area and a shadow ray toward the center. Quality samples
the emitting surface to resolve soft shadow edges.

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

## Verifying a scene

Run `./build/scenecheck scenes/physics/gumballs.scene --dump` to lint and list
the controls. `--json` exports the selected physics configuration.
The header-only `ray_scene` CMake target exposes `parametric::parseSExp`
and `SceneLoader::verify` for checking an existing syntax tree. Pass a fresh
`SceneData`, a base directory ending in a slash and an optional error string.
`SceneLoader::lint` additionally verifies each alternative independently
with the other controls at their defaults.

## Driving a session from a parent process

On Unix, start Ray with `--control-stdin` and send one JSON array per line
through a pipe. Flush after each command. The inspector is optional.
For example, this animates the first mesh in the dragon scene.

```python
import json, math, subprocess, time

with subprocess.Popen(["./build/ray", "--scene", "scenes/showcase/dragon.scene",
                       "--control-stdin"], stdin=subprocess.PIPE, text=True) as ray:
    for i in range(240):
        print(json.dumps(["move", 0, math.sin(i / 30), 1.89, 0]), file=ray.stdin, flush=True)
        time.sleep(1 / 30)
```

| Command | Scope |
| --- | --- |
| `["set","radius",1.2]` | Set a numeric variable or zero-based choice index and rebuild the scene |
| `["reload"]` | Reload disk defaults |
| `["move",0,0,1,0]` | Move a Vulkan mesh instance or a spawned physics body by zero-based index, then X, Y, Z |
| `["select",0]` | Select a physics body by index. Use -1 to deselect |
| `["impulse",0,0,2,0]` | Apply an upward impulse to body 0 |
| `["mode","quality"]` | Set Vulkan mode to auto, immediate, quality or stable |
| `["target",0,1,0]` | Change the Vulkan camera target |
| `["call","batch"]`, `["emit","chute"]`, `["spawn","lens"]` | Invoke a named physics action, emitter or body |
| `["pause"]`, `["clear"]`, `["restart"]` | Toggle pause, clear, or replay the physics scene |

Use `move` for continuous updates. Vulkan indices follow the renderer's mesh
order. Analytic CSG primitives use variables
and rebuilds. Physics indices follow creation order and reset on clear.
A moved dynamic body remains subject to physics. Commands are asynchronous,
with diagnostics on stderr. Closing the pipe leaves the viewer open.
