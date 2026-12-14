# Scene collections and controls

Run these commands from the repository root.

```sh
./build/ray --collection scenes --inspect
./build/ray --scene scenes/gumballs.scene --inspect
./build/ray --scene scenes/lens-study.scene --mode auto --seconds 8 --inspect
```

The default app window keeps the scene viewer and editor side by side.
Use `--view` to open a standalone viewer. `--inspect` adds a dock to the
workspace or a floating panel to a standalone viewer.

A collection is a directory of `.scene` files. The picker lists files in name
order. Opening a file also makes its directory the current collection.

| Key | Action |
| --- | --- |
| Ctrl+N / Ctrl+O | New scene / open a file |
| Ctrl+Enter | Preview unsaved source, keeping the previous render on a parse error |
| Ctrl+S / Ctrl+Shift+S | Save / save as |
| Ctrl+F | Search the source |
| Ctrl+E | Show or hide the editor |
| F11 | Toggle full screen |
| F4 | Choose from the current collection |
| F5 | Reload from disk, including dependencies |
| F6 / F7 | Previous / next file, wrapping at either end |
| F8 | Show or hide the panel when started with `--inspect` |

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
validates them together in memory. F5 restores the disk values.

## Physics scenes

```lisp
(include "lib/physics.inc")
(var gap 0.6 0.1 2)
(projector (x -0.65) (pattern solid))
(view wide)
(emitter chute (bodies lens bead roller ingot)
  (at 0 1.55 0) (count 8) (interval $gap) (spin 1 2 0.5))
(action batch (emit chute))
(on start (call batch))
(on (key space) (call batch))
(on (key c) (clear))
```

The shared [physics include](../scenes/lib/physics.inc) defines gravity and
body recipes. See [collision.scene](../scenes/collision.scene) for two
independent emitters triggered by a timer. The WebGL physics renderer and
the Vulkan scene renderer support different object definitions. Use separate
files for each renderer. Both support includes and numeric variables.

- `(physics (gravity 0 -9.81 0) (ior 1.46) (dispersion 0.008) (bands 3))`
  sets world gravity, glass index, spectral spread and 3 or 13 photon bands.
- `(projector (x -0.65) (pattern solid))` accepts solid, grid or stripes.
  `(view close)` selects the close camera. The default is wide.
- `(body lens (shape sphere) (material glass) (friction 0.72) (restitution 0.27))`
  defines a reusable body. Supported shapes are sphere, rod, cone, round-brilliant,
  emerald, princess, hexagonal-rose, icosahedron, octahedron, teapot, dragon
  and mixed. Materials are glass, steel, gold, copper and mixed.
- `(emitter name (bodies a b))` cycles through named recipes. Optional properties
  are `(at x y z)`, `(velocity x y z)`, `(spin x y z)` in radians per second,
  `(start seconds)`, `(interval seconds)`, `(count n)` and `(fixed on)`.
  The default emits once. A fixed emitter places a single immovable object.
  Coordinates must lie within ±1.6. A blocked emitter waits for clearance.
  All emitters share the 48-object limit.
- Actions run commands in order. `(emit name)` schedules a new emitter,
  `(call name)` runs another action, and `(clear)` empties the box and cancels
  timers and queued drops. Cyclic calls are rejected. Triggers are `start`,
  `(after seconds)` and `(key space)` or a lowercase letter or digit.
  Timers follow simulation time. Click the canvas to return focus from a form control.
- In the inspector, click a body to spawn it, an emitter to start it or an
  action to invoke it. **Restart** replays the startup hooks. The sandbox's
  **Clear** and **Reset** leave the box empty.

Check a file with `./build/scenecheck scenes/gumballs.scene --dump`.
Use `--json` for the resolved physics configuration consumed by the engine.

## Driving a session from a parent process

On Unix, start Ray with `--control-stdin` and send one JSON array per line
through a pipe. Flush after each command. The inspector is optional.
For example, this animates the first mesh in the dragon scene.

```python
import json, math, subprocess, time

with subprocess.Popen(["./build/ray", "--scene", "scenes/dragon.scene",
                       "--control-stdin"], stdin=subprocess.PIPE, text=True) as ray:
    for i in range(240):
        print(json.dumps(["move", 0, math.sin(i / 30), 1.89, 0]), file=ray.stdin, flush=True)
        time.sleep(1 / 30)
```

| Command | Scope |
| --- | --- |
| `["set","radius",1.2]` | Validate a declared numeric variable and rebuild the scene |
| `["reload"]` | Reload disk defaults |
| `["move",0,0,1,0]` | Move a Vulkan mesh instance or a spawned physics body by zero-based index, then X, Y, Z |
| `["mode","quality"]` | Set Vulkan mode to auto, immediate or quality |
| `["target",0,1,0]` | Change the Vulkan camera target |
| `["call","batch"]`, `["emit","chute"]`, `["spawn","lens"]` | Invoke a named physics action, emitter or body |
| `["pause"]`, `["clear"]`, `["restart"]` | Toggle pause, clear, or replay the physics scene |

Use `move` for continuous updates. Vulkan indices follow the renderer's mesh
order (Tab prints the selected index). Analytic CSG primitives use variables
and rebuilds. Physics indices follow creation order and reset on clear.
A moved dynamic body remains subject to physics. Commands are asynchronous,
with diagnostics on stderr. Closing the pipe leaves the viewer open.
