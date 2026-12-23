# Workspace and controls

The default workspace opens a scene editor beside a Vulkan viewer.
Run these commands from the repository root.

```sh
./build/ray --collection scenes --inspect
./build/ray --scene scenes/physics/pendant.scene --inspect
./build/ray --scene scenes/optics/glass-sphere.scene --frames 128 --screenshot ring.png
```

## Choose how to launch

| Option | Effect |
| --- | --- |
| `-s`, `--scene file` | Open one root scene. Gumballs is the default. |
| `--collection directory` | Start at the first playable scene. Use without `--scene`. |
| `--dispenser` | Compatibility option. Gumballs is already the default. An explicit scene or collection still wins. |
| `--view` | Open a standalone viewer. |
| `--inspect` | Show the Developer controls dock or floating panel. |
| `--screenshot file.png` | Open a viewer, capture the rendered image and exit. Requires a graphical session. |
| `--splat-out file.ply` | Bake visible surfaces to a Gaussian PLY. Use separately from `--screenshot`. |
| `--splat-views n` | Bake 1–64 views around the current target. Default 1. A sweep settles at each camera pose and includes the native outdoor sky. |
| `--frames n` | Set frames per view. The default is 64 for multi-view PLY sweeps and 30 otherwise. Physics, tracks, auto-spin and orbit count total displayed frames. In a static view, camera changes restart the count. |
| `--no-exit` | Keep the viewer open after the capture. |
| `--seconds s` | Limit idle refinement after a change to 0–86,400 seconds. Zero lets it finish. Captures and active playback can keep rendering. |
| `--spin` | Rotate the first mesh continuously. Physics scenes disable auto-spin. |
| `--orbit` | Start a horizontal orbit at 20°/s around the current target. |
| `--caustic-grid n` | Override the scene grid. Use 1–512. The default is 384. |
| `--dispersion n` | Override [glass dispersion](materials.md) for the entire scene. Use 0–0.1. Zero gives a comparison without spectral splitting. |
| `--stats`, `--stats live`, `--stats log` | Show [running performance figures](#watch-the-performance) in the terminal, with or without `--view`. |
| `--control-stdin` | Accept newline-delimited JSON commands on Unix. |
| `-d`, `--debug` | Request Vulkan validation layers. |
| `-h`, `--help`, `-v`, `--version` | Print command help or the application version. |

On a Wayland desktop Qt can use either native Wayland or XWayland.
For a single native launch try `./build/ray -platform wayland --view`.
Qt selects the platform at launch. A test process can set
`QT_QPA_PLATFORM=xcb` independently of the build.

## Watch the performance

```sh
./build/ray --view --scene scenes/physics/pendant.scene --stats
./build/ray --scene scenes/physics/pendant.scene --stats log > figures.txt
```

`--stats` shows figures of the running program in the terminal and renews them twice a second. `live` is the default and draws them again in the same place, as wide as the terminal is at that moment. Other messages appear above the display. `log` adds one line each time, and `live` does the same when the output goes to a file or a pipe.

The display has the frame rate with the median and the slowest frame since the last figures, the mean time on the GPU in all and for each pass, splats, plants and meshes in the ray tree, tiles of a live landscape, lamps, memory, processor load and threads. A processor load of 100 % is one core. A scene without tiles or splats has no line for them. `at rest` means that the picture is finished and no frame was drawn.

`tiles` counts the tiles in use and those still missing, and `workers` the threads that make tiles at that moment. `shadows` has the most rays that one frame asked for since the last figures, for pixels and for splats. Rays that pixels send to the sun on their own are not among them. Rays beyond the number that fits are not sent in that frame, and the figure turns yellow. VRAM is what the driver counts for Ray, and how much it would let Ray have. The line needs `VK_EXT_memory_budget`.

A line of the log starts with `stats`, then keys and values take turns, such as `fps 58.9 frame-ms 16.71 gpu-ms 9.80 gpu-camera 3.05`. Keys keep their names, and one that does not apply is left out, so look for the key and not for its place in the line.

Set `NO_COLOR` for a display without colors. The time of each pass takes a few extra time stamps on the GPU, and only with `--stats`.

## Preview the root scene

[![Gumballs open in Ray with the include tree expanded on the left and the dispenser controls on the right](media/workspace-gumballs.png)](media/workspace-gumballs.png)

Run `./build/ray --inspect` to open [Gumballs](../scenes/physics/gumballs.scene).
The root file is only six lines long. To find the code behind **Drop batch**,
double-click `../lib/dispenser.inc` under **Explorer → Scene**. Near the
bottom, the button and **Space** both call `batch`. Try changing the
chute’s `(count 8)` to `(count 3)` and press **Ctrl+B**. The preview
starts with three drops. **Ctrl+R** lets you discard the experiment and
reload the saved scene.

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
| Ctrl+Shift+P | Save a timestamped screenshot of the rendered view |

The workspace stays open when changing scenes. A successful preview
replaces the viewer and resets the camera, simulation and lighting
cache. Diagnostics appear in the editor. Saving writes the source to disk
without restarting the simulation. Includes resolve relative to the current
file, or the working directory for an untitled scene. The editor prompts
before closing, reloading or changing files with unsaved edits.

To share the entire workspace, use your desktop’s window capture tool.
The **Render** menu saves the current view as a PNG or exports a
[Gaussian PLY](splats/round-trip.md). **Export Gaussian sweep…** holds the
scene still for 2–64 views with 1–4096 frames per view. Completion or
cancellation restores your original camera. **Quick screenshot** writes a
timestamped PNG. In [capture scenes](splats/park.md), Developer controls
can show collision faces, usage counters and added caustics when available.
Named viewpoints switch cameras without resetting a drop.

Ray’s **Ctrl+Shift+P** and `--screenshot` both leave out the editor and docks.

## Camera and inspection

| Gesture | Result |
| --- | --- |
| Left-drag empty space or middle-drag | Orbit |
| Shift+middle-drag | Pan in the screen plane |
| Right-drag or Ctrl+right-drag | Move along the ground or vertically |
| Wheel | Zoom |
| Left-drag a physics body | Grab, then release to let it move |
| F7 | Walk through the scene, or return to its camera path |
| F4 | Share lamp shadows between pixels, or trace every lamp for every pixel |
| F5 | Remember bounced light by lamp place, an experiment |
| F6 | Show meshes as splats, or as traced surfaces |
| F10, [ and ] | In a landscape: let the eye adapt to the light or keep it at ordinary daylight, darker, and brighter by half a stop |
| F8 or F9 | Toggle coverage or indirect light |

Click the viewer before using scene keys. Outside physics scenes **G**
also toggles coverage and **C** clears the field. The
[projection room](light-field.md#the-projection-room) adds **R**, **M**,
**V** and **Home**. Physics scenes can assign their own keys.

## Show a live scene as splats

Press **F6**, or tick **Show meshes as splats** in Developer controls. Ray
places Gaussians on every matte mesh, which takes a few seconds, and then
draws those in place of the traced surfaces. The camera, lamps and tracks
keep moving. Each frame lights the visible splats with the same lamps,
shadows and bounce light as the traced picture.

Glass, metal, lamps, the floor and simple shapes stay traced. So do meshes
that appear after the splats were placed, such as bodies dropped later in a
physics scene. Reflections and refractions show the traced meshes, not the
splats. Splats stay sharp when the lens is open. Exports always use the traced
meshes.

| Control | Result |
| --- | --- |
| Splats | Place 300 thousand, 1 million or 3 million. More keep finer pictures |
| Size | Shrink the splats until each one stands alone |

The title of a separate viewer window shows GPU time, lamps and splats, so
you can see what each one costs. The control is not available in capture
scenes, which already draw their own Gaussians.

## Walk through a scene

Press **F7**, or use **View → Walk through the scene** or the checkbox in
Developer controls. The view drops to the floor below the camera, and lamps
and other tracks keep moving around you.

| Input | Result |
| --- | --- |
| W, A, S, D or the arrow keys | Walk |
| Mouse | Look around |
| Shift | Run |
| Space | Jump |
| Space twice | On a land, start or end flight. Space also rises then, and the speed grows with the height over the ground |
| Wheel | Change the walking speed |
| F7 or Esc | Return to the camera path, or to orbiting from where you stand |

The cursor is hidden and held in the window until you leave or switch to
another window. If your desktop does not let Ray move the cursor, hold a
mouse button and drag to look around.

Walls, furniture and the floor are solid, stairs up to a quarter of your eye
height can be climbed, and slopes up to 50 degrees can be walked. The lens
stays as it was when you started. Set your size with
[`walk`](scene-format.md#walking-height). A few things differ from what you
see:

- Glowing shapes and simulated bodies do not stop you. A mesh with a glowing
  material does.
- Triangles with a cutout image, such as leaves, do not stop you as long as
  the holes show. An `instance` with a material of its own fills the holes,
  and is solid.
- A shape made with `subtract` or `intersect` is solid over all of its first
  part, so you cannot walk through a doorway cut into a box.
- With nothing below you, for example in a plain Gaussian file, you float. W
  then follows the view direction and Space rises.

## Developer controls

[![The pendant with the live lens sliders, physics target and scene parameters in Developer controls](media/workspace-pendant.png)](media/workspace-pendant.png)

Open [Pendant](../scenes/physics/pendant.scene) and press **Ctrl+D** if the
dock is hidden. Try moving **Focal length (mm)** to frame the diamond
while it swings. **Reset lens** restores the original framing without
restarting the swing.

`var` creates a bounded number. `choice` selects a number or symbol.
**Apply and restart scene** rebuilds the scene with the panel values.
**Ctrl+R** restores disk values. A `control` button can call an action,
emit or repeat a batch, spawn a body, pause, clear, restart or reset.
See [physics and moving scenes](physics.md) for the differences.

**Antialias when settled** is on by default in Developer controls.
With a pinhole camera and still geometry, it spends up to 32,768 extra
rays per frame on high-contrast edges and [divergent glass paths](dragon.md#antialiasing-when-the-camera-settles).
This includes silhouettes, textures, reflections and analytic shapes in
the general renderer. The specialized projection room has its own sampling.
Uncheck it to compare the center-ray view without reloading the scene.
Opening the pupil uses the physical lens sampler instead.

Under **Camera orbit · live**, set the target coordinates and **Distance**
in scene units. Choose **Start orbit** to circle that point in a horizontal
plane. The camera holds its elevation and distance to the target. A negative
speed reverses direction and zero stops motion. You can pan or zoom to
adjust the path during playback. An active orbit takes precedence over an
animated camera while other tracks keep playing.

In **Developer controls → Camera focus**, the sliders update the running
scene. **Stop down** reduces the aperture diameter by √2 for one stop
of extra depth of field. **Open up** reverses that step. From pinhole it
sets the diameter to 0.005 scene units, subject to the scene’s limits. **Deep focus**
targets a sharp range from 0.75 to 1.5 times the focus distance, within
the scene's aperture limits. The estimate uses a blur diameter of 0.1%
of frame height. **Pinhole** removes defocus and the extra lens rays.
**Reset lens** restores the last loaded settings. Bind numeric scene
variables directly to the three render properties to expose these controls.

The [scene format](scene-format.md#camera-and-lens) explains focus distance,
aperture and selective lens sampling. The track controls pause or restart
authored animation. Physics controls operate on the simulated bodies.

### Follow a control back to the source

[![Caustics Showcase with glass materials and sun variables in the editor, and azimuth and elevation in the dock](media/workspace-caustics.png)](media/workspace-caustics.png)

In [Caustics Showcase](../scenes/optics/caustics-showcase.scene), find
`(var azimuth 35 0 360)` in **Scene source**. That line gives the
**azimuth** field its starting value and range. The next two lines
define **elevation** and pass both values to the sun. Change **azimuth**
to 125 and select **Apply and restart scene** to rotate the sunlight a
quarter turn. Watch where the shadows and bright spots land on the floor.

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
| `["target",0,1,0]` | Change the Vulkan camera target |
| `["turn",90]` | Turn the camera on the spot, in degrees to the left |
| `["exposure",-1]`, `["exposure",0,false]` | In a landscape, correct the brightness in stops, from -10 to 10, or up to 4 while the eye adapts. The third value says whether it does |
| `["distance",6]` | Set the distance from the eye to the target in scene units |
| `["viewpoint","wide"]` | Jump to a named viewpoint or `home` |
| `["splat-geometry",true]`, `["splat-caustics",false]` | Set the collision overlay or registered caustics on a loaded capture |
| `["save-image","view.png"]`, `["export-ply","view.ply"]` | Save the live view as PNG or bake it as Gaussian PLY |
| `["export-ply","sweep.ply",24,64]`, `["cancel-export"]` | Sweep with a view count and frames per view, or cancel the current export |
| `["show-splats",true]` | Show matte meshes as splats, or `false` for traced surfaces |
| `["splat-count",3000000]` | Place this many splats, from 1,000 to 4 million |
| `["splat-size",0.3]` | Shrink the splats, from 0.05 to 1 |
| `["antialias",false]` | Turn off settled antialiasing for the current view. Use `true` to restore it. |
| `["walk",true]` | Start or stop walking |
| `["fly"]` | Start or end flight while walking on a land |
| `["stride",1,0,0,true]` | Go on walking or flying: forward, right, up, and whether to run |
| `["orbit",-20]` | Orbit at a signed speed in degrees per second, from −360 to 360. Use 0 to stop. |
| `["call","batch"]`, `["emit","chute"]`, `["spawn","lens"]` | Invoke a named physics action, emitter or body |
| `["pause"]`, `["clear"]`, `["restart"]` | Toggle pause, clear, or replay the physics scene |

Additional commands include `["repeat","chute"]`, `["reset"]`,
`["pause-tracks"]`, `["restart-tracks"]` and `["screenshot"]`.
Names must exist in the active scene. The screenshot command writes a
timestamped PNG in the working directory.

Use `move` for continuous updates. Vulkan indices follow the renderer's mesh
order. Analytic CSG primitives use variables
and rebuilds. Physics indices follow creation order and reset on clear.
A moved dynamic body remains subject to physics. Commands are asynchronous,
with diagnostics on stderr. Closing the pipe leaves the viewer open.
