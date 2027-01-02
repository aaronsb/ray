# Workspace and controls

The default workspace opens a scene editor beside a Vulkan viewer.
Run these commands from the repository root.

```sh
./build/ray --collection scenes --inspect
./build/ray --scene scenes/physics/pendant.scene --inspect
./build/ray --scene scenes/optics/glass-sphere.scene --frames 128 --screenshot ring.png
```

Use [flight and HUD](camera.md) for camera shortcuts and
[commands and time](spatial-controls.md#commands-and-time) for the difference
between Ray's own prompt and a connected Splativerse session.

## Choose how to launch

| Option | Effect |
| --- | --- |
| `name` | Open a scene in the standalone viewer: a file, or the name of one below `scenes`, such as `ray pendant`. A part of the name will do if it fits only one. |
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
| `--stats live`, `--stats log`, `--stats off` | Show [figures, keys and a prompt](#the-terminal) in the terminal, or only figures as lines, or nothing. In a terminal `live` is the default, but not for captures and not with `--control-stdin`. |
| `--commands` | List all [commands and keys](#commands-and-keys) and exit. |
| `--forms` | Print [scene forms](scene-format.md) and capabilities without a display. Each line lists a name and any advertised features. `spectral-profile` describes the live [session protocol](#measure-thermal-emission). |
| `--control-stdin` | Accept newline-delimited JSON commands on Unix. |
| `-d`, `--debug` | Request Vulkan validation layers. |
| `-h`, `--help`, `-v`, `--version` | Print command help or the application version. |

On a Wayland desktop Qt can use either native Wayland or XWayland.
For a single native launch try `./build/ray -platform wayland --view`.
Qt selects the platform at launch. A test process can set
`QT_QPA_PLATFORM=xcb` independently of the build.

## The terminal

```sh
./build/ray pendant
./build/ray --scene scenes/physics/pendant.scene --stats log > figures.txt
```

When Ray opens a window from a terminal, its messages scroll by as usual and a display stays below them. It has figures of the running program, renewed twice a second, the keys that work in this scene at this moment, and a prompt. A low terminal shows fewer groups of keys. `--stats log` prints one line of figures each time and never moves the cursor. `--stats off` shows no figures. Without a terminal, for example with the output in a file, nothing is shown unless you ask for it. The same holds for captures and with `--control-stdin`.

Type a [command](#commands-and-keys) at the prompt, such as `exposure -1`, `walk on` or `save-image view.png`, and press Enter. The answer appears above the display, also when a command does nothing here. `help` lists the commands and `help exposure` explains one. Tab completes the name of a command, and after `scene` that of a scene, Up and Down go through earlier lines, Ctrl+U clears the line. Ctrl+C ends Ray and Ctrl+Z stops it until `fg`. In the background Ray leaves the terminal alone and only prints its messages. With `--control-stdin` there is never a prompt.

`scene` lists the scenes below `scenes` by folder, with the first line of each file and a `*` at the open one. `scene pendant` opens one in the same window. A whole name wins over a part of one. If a part fits several scenes, Ray names them and keeps the open one, as it does when a scene does not load.

The display has the frame rate with the median and the slowest frame since the last figures, the mean time on the GPU in all and for each pass, splats, plants and meshes in the ray tree, tiles of a live landscape, lamps, memory, processor load and threads. A processor load of 100 % is one core. A scene without tiles or splats has no line for them. `at rest` means that the picture is finished and no frame was drawn.

On a planet the line `place` says where the camera is: latitude and longitude in degrees, positive to the north and east, the height above the zero level of the planet, the height above the ground right below, and the speed of the camera over the frames since the last figures. A jump, as with `goto`, does not count as speed. **F3** copies the full [address](#places-on-a-planet).

`tiles` counts the tiles in use and those still missing, and `workers` the threads that make tiles at that moment. `shadows` has the most rays that one frame asked for since the last figures, for pixels and for splats. Rays that pixels send to the sun on their own are not among them. Rays beyond the number that fits are not sent in that frame, and the figure turns yellow. VRAM is what the driver counts for Ray, and how much it would let Ray have. The line needs `VK_EXT_memory_budget`.

A line of the log starts with `stats`, then keys and values take turns, such as `fps 58.9 frame-ms 16.71 gpu-ms 9.80 gpu-camera 3.05`. Keys keep their names, and one that does not apply is left out, so look for the key and not for its place in the line.

`RAY_SHOW` paints [what the renderer decided](how-it-works.md#look-inside-yourself) over the picture. Set `NO_COLOR` for a display without colors. The time of each pass takes a few extra time stamps on the GPU, which `--stats off` leaves out unless the figures are on the picture.

### On the picture

**F2** or `stats` writes the most important figures into the upper right corner of the window, also in full screen and without a terminal. **F2** again takes them away, and `stats on` and `stats off` do one or the other. They stay when the scene changes.

They come four times a second. The frame rate, the longest frame and the times on the GPU are those of the last second, so they can differ a little from the terminal, which has what came since its last figures. A dash means that there is no value at the moment. The letters are 10 pixels high with their spacing. They grow in whole steps with the scale of the desktop, so they have twice the size at 200 %, and in a window of 2,000 lines or more they do at any scale. In a low window the last groups are left out. The figures are drawn on the window only. PNG screenshots and Gaussian exports omit them. [Window recordings](spatial-controls.md#navigation-overlay-and-movie-capture) include the visible figures.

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
The line also takes [commands](#commands-and-keys) as the terminal does.

**View → Navigator** opens a dock that says what kind of place the camera is
over on a planet: what falls there, which lines between ice, water and vapor
the year crosses, and its climate after Köppen. It follows the camera.

[![The navigator dock with the class of the place, a table and a chart of the phases of water](media/navigator-light.png)](media/navigator-light.png)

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

All keys are listed under [commands and keys](#commands-and-keys).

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
| Left-drag empty space | Orbit. On a land or a planet, look around from where the camera is |
| Middle-drag | Orbit |
| Shift+middle-drag | Pan in the screen plane |
| Right-drag or Ctrl+right-drag | Move along the ground or vertically |
| Wheel | Zoom |
| Left-drag a physics body | Grab, then release to let it move |

Click the viewer before using [its keys](#commands-and-keys). The
[projection room](light-field.md#the-projection-room) and captures add some.
Viewpoints and physics scenes can assign their own keys, which the terminal
shows under `scene`.

### Display optics

Type `optics eye off` or `optics lens off` to change the display profile.
The last argument independently enables a wet lens, for example
`optics clear on`. Return to the default with `optics clear off`. In a
Splativerse session prefix the command with `ray`. The request survives
scene changes in the same viewer. Exposure, focus and aperture have
their own controls.

Check `optics` in `whereami` for the live view or in `view-sample` for
the completed frame. `requestedProfile` and `requestedWetLens` record
the choice. `profile` and `wetLens` give its effective values. The effect
requires a visible-light terrain picture with active splat levels, zero
aperture and a lens buffer. Other views report `supported` as false and
use clear optics with the wet lens off.

From orbit the automatic meter checks sunlight passing through the
atmospheric rim. This keeps a thin crescent from disappearing between
meter samples. Use `exposure fixed 0` to compare atmospheric layers
without camera adaptation. The current clear-air tables end at 100 km.

Small drops cling to the glass while larger drops drain down at rest. By 2 m/s
they spread out from the centre of the view. They move faster and stretch
along that radius as you accelerate, even when flying sideways or climbing.
Between 8 and 40 m/s more of the water runs off in narrow trails. These
speeds tune a visual effect. Contact still comes from local liquid or cloud.
This uses travel relative to the surface, so turning in place or waiting
in a crosswind still lets the glass drain. Each drop bends the picture
under it. Its highlight follows the visible primary star and fades when
the light is blocked.

### Windscreen sound

Use `windscreen on` to hear the rush of air and the patter of drops
as you fly. Return to the default with `windscreen off`. This choice
survives scene changes in the same viewer. Sound works independently
of the wet lens and aperture. Ray records silent video and a camera log.

In `whereami` and `view-sample`, the `windscreen` object reports
`requested`, `supported` and `enabled`. Support requires a planet frame
with terrain and a build with Qt Multimedia. The command remains
available on silent builds, including those configured with
`-DRAY_AUDIO=OFF`. These report `supported` and `enabled` as false.
On an audio build, `enabled` means the viewer accepted the request in
this scene. Check the terminal for warnings if no 48 kHz stereo
output is available.

The wet lens and sound share two inputs. `liquidContact` ranges from
0 for dry air to 1 for immersion. `airSpeedMps` measures speed relative
to the air in metres per second. Both read zero when neither effect
is active.

## Commands and keys

Keys, Developer controls, the terminal, the command line of the editor and
[scripts](#driving-a-session-from-a-parent-process) all use the same commands.
Type them as in the first column. Words in capitals stand for values, and
those in brackets may be left out. Quotes hold a name with spaces together.
Names of actions, bodies, emitters and viewpoints must exist in the scene.

<!-- The table in src/apps/ray/commands.cpp writes this part. -->

| Key | What it does | Command | Where |
| --- | --- | --- | --- |
| Home | Start view | `viewpoint` | With viewpoints, in a capture or in the projection room |
| F7 | Walk | `walk` | Outside the projection room |
| Esc | Free pointer | `walk` | While walking |
| W A S D or arrows | Walk | `stride` | While walking |
| Shift | Run | `stride` | While walking |
| Space | Jump or rise | `stride` | While walking |
| Ctrl | Sink | `stride` | While walking |
| Q E | Roll | `stride` | While walking |
| Space twice | Fly or land | `fly` | While walking on a land |
| F3 | Copy address | `copy-address` | On a planet |
| [ | Darker | `exposure` | In a landscape |
| ] | Brighter | `exposure` | In a landscape |
| F10 | Automatic exposure | `exposure` | In a landscape |
| F11 | Cycle HUD | `hud` | Everywhere |
| F2 | Stats on the picture | `stats` | Everywhere |
| F4 | Shared shadows | `shadow-cache` | Outside the projection room |
| F5 | Light memory | `light-memory` | With glowing spheres and no physics |
| F8 | Field coverage | `field-coverage` | Everywhere |
| G | Show field coverage | `field-coverage` | Outside physics scenes and captures with a surface |
| F9 | Indirect light | `indirect-light` | Everywhere |
| C | Clear field | `clear-field` | Outside physics scenes |
| V | Caustics alone | `room-caustics` | In the projection room |
| R | Polished metal | `room-polish` | In the projection room |
| M | Move the glass | `room-shift` | In the projection room |
| F6 | Meshes as splats | `show-splats` | Outside captures and the projection room |
| G | Collision geometry | `splat-geometry` | In a capture with a surface or physics |
| V | Added caustics | `splat-caustics` | In a capture with a surface and caustics |
| Space | Pause | `pause` | In a capture with physics |
| R | Restart | `restart` | In a capture with physics |
| B | Throw a thing | `toss` | On a land |
| Shift+B | Throw a light | `toss` | On a land |
| T | Throw yourself | `throw` | On a land |
| Ctrl+R | Reload | `reload` | Everywhere |
| Ctrl+Shift+P | Screenshot | `screenshot` | Everywhere |
| Ctrl+O | Open a scene file |  | Everywhere |
| Ctrl+P | Choose a scene of the folder, in the editor a file of the project |  | Everywhere |
| Ctrl+PgUp | Open the previous scene of the folder |  | Everywhere |
| Ctrl+PgDown | Open the next scene of the folder |  | Everywhere |
| Ctrl+N | Start an empty scene |  | In the editor |
| Ctrl+Shift+O | Choose the folder that Explorer shows |  | In the editor |
| Ctrl+S | Save the source file |  | In the editor |
| Ctrl+Shift+S | Save the source file under another name |  | In the editor |
| Ctrl+D | Show or hide Developer controls |  | Everywhere |
| Ctrl+Enter | Go to the command line below the menu |  | In the editor |
| Ctrl+B | Preview the source without saving. An error keeps the picture from before |  | In the editor |
| Ctrl+Shift+B | Check the source without starting the scene again |  | In the editor |
| Ctrl+F | Search the source |  | In the editor |
| Ctrl+G | Go to a line of the source |  | In the editor |
| Ctrl+E | Show or hide the source |  | In the editor |
| Ctrl+Alt+P | Show or hide Explorer |  | In the editor |
| Alt+Enter | Fill the screen, or return to a window |  | In the editor |
| Esc | Close Ray |  | When not walking |
| Ctrl+Q | Close Ray |  | In the editor |

| Command | From a script | What it does |
| --- | --- | --- |
| `viewpoint NAME` | `["viewpoint","home"]` | Jump to a named viewpoint of the scene, or to home, where it started. |
| `walk on/off` | `["walk",true]` | Walk through the scene, or return to its camera path. W, A, S and D walk, the mouse looks around, Space jumps and Shift runs. In flight Space rises, Ctrl sinks, and Q and E roll. Esc frees the pointer. Hold the pointer button over empty space to switch between picking and mouse look. Lamps and other tracks keep moving. Works only outside the projection room. |
| `stride FORWARD RIGHT UP RUN` | `["stride",1,0,0,true]` | Go on walking or flying without a key: forward, right and up as shares of full speed, and whether to run. Works only while walking. FORWARD, RIGHT and UP are numbers from -1 to 1. RUN is on or off. |
| `fly` | `["fly"]` | Start or end flight. Works only while walking on a land. |
| `superhero on/off` | `["superhero",false]` | Land by touching the ground and take off with Space held down, on a land or a planet. It is on at the start. Walking has a light gait, starts and stops have some weight, and on foot Q and E lean around a corner. In flight they roll only while they are down, and near the ground the horizon levels itself. Without it only Space twice changes between flight and foot, and a roll stays. |
| `turn DEGREES` | `["turn",90]` | Turn the camera on the spot, in degrees to the left. DEGREES is a number from -360 to 360. |
| `orbit SPEED` | `["orbit",-20]` | Circle the target at so many degrees per second. Negative speed reverses direction. Zero stops the orbit. SPEED is a number from -360 to 360. |
| `distance UNITS` | `["distance",6]` | Set the distance from the eye to the target in scene units. UNITS is a number from 0.001 to 1000000. |
| `target X Y Z` | `["target",0,1,0]` | Set the point that the camera looks at and circles. X, Y and Z are numbers from -100000000 to 100000000. |
| `goto ADDRESS [LANDING]` | `["goto","1@43.6907387,-10.0435876,500.06,7.59,-5.67"]` | Go to a place on the planet and look the same way as there. An address is PLANET@LATITUDE,LONGITUDE,HEIGHT,HEADING,PITCH. North, east and up are positive, HEADING is clockwise from north, and all angles are in degrees. HEIGHT is in meters above the zero level of the planet, not above its ground. HEADING and PITCH may be left out, and PLANET@ too on planet 1. Append surface to land above the local ground, current or sea. An orbit ends, and all tracks pause unless you walk. Works only on a planet. |
| `fly-to ADDRESS [LANDING]` | `["fly-to","1@43,-10,500,0,-12"]` | Follow a curved route on this planet. Escape stops here. Append surface to end above the local ground, current or sea. The route uses camera time and keeps the command line available. Works only on a planet. |
| `pose X Y Z FX FY FZ UX UY UZ FOCAL [SECONDS]` | `["pose",0,90000000,0,0,0,-1,0,1,0,30,6]` | Set the world position, forward and up vectors and focal length in millimetres. Requires a planet frame without ground. Append a duration to turn and fly there. Escape stops here. X, Y and Z are numbers from -1e+15 to 1e+15. FX, FY, FZ, UX, UY and UZ are numbers from -2 to 2. FOCAL is a number from 5 to 500. SECONDS is a number from 0 to 3600, and may be left out. |
| `stop-flight` | `["stop-flight"]` | Keep the current camera pose during a flight. Works only on a planet. |
| `copy-address` | `["copy-address"]` | Put the address of the camera on the clipboard, for goto, and write it into the terminal. Works only on a planet. |
| `exposure STOPS [ADAPTS]` | `["exposure",-1]` | Correct the brightness in stops, and say whether the exposure adapts to the light. While it adapts, more than 4 stops count as 4. exposure eye adapts to the whole picture, exposure camera mostly to its middle, and exposure fixed not at all, each with the stops after it if you like. exposure alone says how it is now. Works only in a landscape. STOPS is a number from -10 to 16. ADAPTS is on or off, and may be left out. |
| `optics PROFILE on/off` | `["optics","lens",false]` | Choose clear, eye or lens and switch the wet lens on or off independently. The request stays across scene changes. Check whereami for support and the active settings. |
| `windscreen on/off` | `["windscreen",true]` | Switch windscreen sound on or off independently of the display optics. Off by default. Check whereami for audio support and the active setting. |
| `resolution [WIDTH] [HEIGHT] [SCALE]` | `["resolution",1280,1024,1.5]` | Show render and display pixels, or resize the view with optional magnification. Width alone preserves the aspect ratio. Scale defaults to 1. Query again after the desktop applies the resize. WIDTH and HEIGHT are whole numbers from 1 to 8192, and may be left out. SCALE is a number from 1 to 8, and may be left out. |
| `pointer-ease [MS]` | `["pointer-ease",6]` | Set mouse look and orbit easing in milliseconds. Omit MS to restore the local preference. MS is a whole number from 0 to 20, and may be left out. |
| `keys` | `["keys"]` | Print the active Ray shortcuts. |
| `record NAME` | `["record","journey"]` | Start a named MP4 and camera log, inspect status or stop and finalize. |
| `barrier TOKEN` | `["barrier","ready"]` | Echo a token after earlier viewer commands have returned. |
| `overlay LAYER on/off` | `["overlay","standpoint",true]` | Choose navigation for pose and timecode or standpoint for surface regions. |
| `whereami` | `["whereami"]` | Print the live camera frame, position, orientation, field of view, lens and any nearby surface placements as JSON. |
| `view-sample` | `["view-sample"]` | Print the camera of the last completed render as JSON. |
| `restore-view TOKEN` | `["restore-view","TOKEN"]` | Apply a rendered camera sample in this scene, encoded as URL-safe base64. |
| `epoch-sun REQUEST SCENE FROM TO X Y Z R G B INTENSITY AMBIENT RADIUS [SKY_BASE XX XY XZ YX YY YZ ZX ZY ZZ]` | `["epoch-sun",1,1,0,60,0,0,1,1,1,1,2,0.15,0.27]` | Preview a world-space sun and anchored waves at an explicit epoch. Optional sky arguments give the loaded epoch and three columns rotating world directions into the loaded far-light frame. REQUEST and SCENE are numbers from 1 to less than 9.007199255e+15. FROM and TO are numbers from -1e+12 to 1e+12. X, Y and Z are numbers. R, G, B, INTENSITY and AMBIENT are numbers from 0 to 1000000. RADIUS is a number from 0 to 90. SKY_BASE is a number from -1e+12 to 1e+12. XX, XY, XZ, YX, YY, YZ, ZX, ZY and ZZ are numbers from -1.000001 to 1.000001. SKY_BASE and XX and XY and XZ and YX and YY and YZ and ZX and ZY and ZZ may be left out, but only together. |
| `epoch-lights REQUEST SCENE FROM TO X Y Z R G B INTENSITY AMBIENT RADIUS X2 Y2 Z2 R2 G2 B2 INTENSITY2 [SKY_BASE XX XY XZ YX YY YZ ZX ZY ZZ]` | `["epoch-lights",1,1,0,60,0,0,1,1,1,1,2,0.15,0.27,1,0,0,1,0.8,0.6,0.5]` | Preview both world-space directional lights together at an explicit epoch. Optional sky arguments give the loaded epoch and three columns rotating world directions into the loaded far-light frame. REQUEST and SCENE are numbers from 1 to less than 9.007199255e+15. FROM and TO are numbers from -1e+12 to 1e+12. X, Y and Z are numbers. R, G, B, INTENSITY and AMBIENT are numbers from 0 to 1000000. RADIUS is a number from 0 to 90. X2, Y2 and Z2 are numbers. R2, G2 and B2 are numbers from 0 to 1. INTENSITY2 is a number from 0 to 1000. SKY_BASE is a number from -1e+12 to 1e+12. XX, XY, XZ, YX, YY, YZ, ZX, ZY and ZZ are numbers from -1.000001 to 1.000001. SKY_BASE and XX and XY and XZ and YX and YY and YZ and ZX and ZY and ZZ may be left out, but only together. |
| `epoch-spheres ID SCENE FROM TO TOKEN` | `["epoch-spheres",1,1,0,60,"TOKEN"]` | Update lights, the star field and loaded distant spheres together. TOKEN is a URL-safe base64 JSON surface frame. ID and SCENE are numbers from 1 to less than 9.007199255e+15. FROM and TO are numbers from -1e+12 to 1e+12. |
| `epoch-focus REQUEST SCENE FROM TO ID CX CY CZ RADIUS SCALE X Y Z TURN LX LY LZ STRENGTH [TOKEN]` | `["epoch-focus",1,1,0,60,"globe",0,0,10000000,500,1000,0,1,0,90,1,0,0,0.5]` | Preview the orientation and light of the loaded distant focus with the camera attached. Optional TOKEN gives a URL-safe base64 JSON optical sheet replacement for this frame. REQUEST and SCENE are numbers from 1 to less than 9.007199255e+15. FROM and TO are numbers from -1e+12 to 1e+12. CX, CY and CZ are numbers from -1e+16 to 1e+16. RADIUS is a number from 1 to 1e+13. SCALE is a number from 1e-12 to 1e+12. X, Y and Z are numbers from -2 to 2. TURN is a number from -1000000 to 1000000. LX, LY and LZ are numbers. STRENGTH is a number from 0 to 1000000000. |
| `site-sample` | `["site-sample"]` | Read camera and five terrain heights within 100 m and any nearby surface placements as JSON. |
| `highlight [NAME]` | `["highlight","p12"]` | Select a named distant body without moving. Omit the name to clear. |
| `hud [MODE]` | `["hud","full"]` | Cycle the camera readout and control hints. Choose off, minimal, full or maximum. Solid and translucent change the background. Saved pictures stay clean. |
| `stats [on/off]` | `["stats",true]` | Show the running figures in the upper right corner of the picture, or take them away. Without a value it switches over. Saved pictures never have them. |
| `lens FOCAL FOCUS APERTURE` | `["lens",35,6,0.05]` | Set the focal length in millimeters, and the focus distance and the width of the aperture in scene units. An aperture of 0 keeps everything sharp. FOCAL is a number from 5 to 500. FOCUS is a number from 0.001 to 1000000. APERTURE is a number from 0 to 100. |
| `antialias on/off` | `["antialias",false]` | Refine high-contrast edges and divergent glass paths while the pinhole camera and scene are still. |
| `shadow-cache on/off` | `["shadow-cache",true]` | Test each lamp from small pieces of surface and trace only near shadow edges. Without it every lamp is traced for every pixel. Exports always do that. Works only outside the projection room. |
| `light-memory on/off` | `["light-memory",true]` | Keep the bounce light a lamp causes from each place it has been, and blend it as lamps move. Works only with glowing spheres and no physics. |
| `field-coverage on/off` | `["field-coverage",true]` | Color where indirect light is missing, refining or settled. |
| `indirect-light on/off` | `["indirect-light",true]` | Show indirect light alone, six times as strong as it is. |
| `clear-field` | `["clear-field"]` | Clear all measured light and measure again. |
| `room-caustics on/off` | `["room-caustics",true]` | Show the caustics and nothing else. Works only in the projection room. |
| `room-polish on/off` | `["room-polish",true]` | Make the metal sphere smooth, or rough again. Works only in the projection room. |
| `room-shift on/off` | `["room-shift",true]` | Move the glass sphere, or put it back. Works only in the projection room. |
| `show-splats on/off` | `["show-splats",true]` | Place Gaussians on the matte meshes and light them every frame. Glass, metal, lamps and simple shapes stay traced. Placing them takes a few seconds. Works only outside captures and the projection room. |
| `splat-count COUNT` | `["splat-count",3000000]` | Place this many splats on the meshes. More splats show finer pictures and take longer to place, light and draw. COUNT is a whole number from 1000 to 4000000. |
| `splat-size SIZE` | `["splat-size",0.3]` | Shrink the splats to see each one. SIZE is a number from 0.05 to 1. |
| `splat-geometry on/off` | `["splat-geometry",true]` | Draw the surface of a capture that bodies hit. Works only in a capture with a surface or physics. |
| `splat-caustics on/off` | `["splat-caustics",true]` | Draw the caustics that glass bodies add to a capture. Works only in a capture with a surface and caustics. |
| `splat-levels on/off` | `["splat-levels",true]` | Draw distant copies of a mesh as merged splats, and near ones as triangles. Works only in scenes with many copies of a mesh. |
| `level-pixels NEAR PIXELS [MARGIN] [SHARP] [EDGE]` | `["level-pixels",0,1.5]` | Set where splat levels begin and how many pixels wide their splats are. Works only in scenes with many copies of a mesh. NEAR is a number, 0 or more. PIXELS is a number, more than 0. MARGIN and SHARP are numbers, and may be left out. EDGE is a number more than 0, up to 1, and may be left out. |
| `pause-tracks` | `["pause-tracks"]` | Pause the authored motion, or let it go on. Works only in scenes with tracks. |
| `restart-tracks` | `["restart-tracks"]` | Play the authored motion from the start. Works only in scenes with tracks. |
| `seek-tracks SECONDS` | `["seek-tracks",2.5]` | Show one moment of the authored motion and stay there. Works only in scenes with tracks. SECONDS is a number from 0 to less than 1000000000. |
| `pause` | `["pause"]` | Pause the bodies, or let them go on. Works only in physics scenes. |
| `restart` | `["restart"]` | Play the physics scene from the start. Works only in physics scenes. |
| `clear` | `["clear"]` | Take away all bodies. Works only in physics scenes. |
| `reset` | `["reset"]` | Take away all bodies and return the camera. Works only in physics scenes. |
| `call ACTION` | `["call","batch"]` | Run an action of the scene. Works only in physics scenes. |
| `emit EMITTER` | `["emit","chute"]` | Let an emitter of the scene drop its bodies once. Works only in physics scenes. |
| `repeat EMITTER` | `["repeat","chute"]` | Let an emitter drop bodies again and again, or stop it. Works only in physics scenes. |
| `spawn BODY` | `["spawn","lens"]` | Add one body of the scene. Works only in physics scenes. |
| `select BODY` | `["select",0]` | Select a body by its number from 0, or none with -1. Works only in physics scenes. BODY is a whole number, -1 or more. |
| `move INDEX X Y Z` | `["move",0,0,1,0]` | Move a body, or a mesh in a scene without physics, by its number from 0. INDEX is a whole number, 0 or more. X, Y and Z are numbers from -100000000 to 100000000. |
| `impulse BODY X Y Z` | `["impulse",0,0,2,0]` | Push a body by its number from 0. Works only in physics scenes. BODY is a whole number, 0 or more. X, Y and Z are numbers from -100000000 to 100000000. |
| `drop [THING]` | `["drop","ball"]` | Drop a ball, a box, a teapot or a lamp in front of the camera, or remove all of them with nothing. THING is ball, box, teapot, lamp or nothing. Without it the first three follow each other. Works only on a land. |
| `toss [THING]` | `["toss","lamp"]` | Throw a ball, a box, a teapot or a lamp along the view. While you walk or fly, it also gets your speed. THING is ball, box, teapot or lamp. Without it the first three follow each other. Works only on a land. |
| `bodies` | `["bodies"]` | Write into the terminal how far away each dropped thing is, how fast it moves and how much simulated time has passed since its drop. Works only on a land. |
| `throw` | `["throw"]` | Throw yourself up and ahead, to fall and land on foot. Starts walking if needed. Works only on a land. |
| `scene [NAME]` | `["scene","pendant"]` | Open a scene by its name or a part of it, or list the scenes. A whole name wins over a part. The name of a file works too. Without a name, the terminal lists the scenes by folder and marks the open one. |
| `scene-view FILE TOKEN` | `["scene-view","pendant","TOKEN"]` | Open a scene with a restore-view token applied before the first picture. |
| `set NAME VALUE` | `["set","radius",1.2]` | Set a variable of the scene, or a choice by its number from 0, and rebuild the scene. VALUE is a number. |
| `reload` | `["reload"]` | Load the scene again from its files. |
| `save-image FILE` | `["save-image","view.png"]` | Save the view as PNG. FILE is a file that ends in .png. |
| `screenshot` | `["screenshot"]` | Save a dated PNG with camera and build details in ray.screenshotDirectory (default Pictures/Screenshots). |
| `export-ply FILE [VIEWS FRAMES]` | `["export-ply","sweep.ply",24,64]` | Bake the view as Gaussian PLY, or a sweep around the target with so many views and frames for each view. FILE is a file that ends in .ply. VIEWS is a whole number from 2 to 64. FRAMES is a whole number from 1 to 4096. VIEWS and FRAMES may be left out, but only together. |
| `cancel-export` | `["cancel-export"]` | Stop the export that is running. |

<!-- End of that part. -->

`save-image` uses fast lossless compression for interactive capture.
A saved picture is the last frame that was drawn. When a command has come since, the PNG says so in the text field `Outdated`. A script that needs the picture after the command saves again until the field is gone. The field does not tell whether tiles and light have settled, which can take many more frames. The file appears under its name once it is whole.

## Places on a planet

Every view on a planet has an address of one line, such as `1@43.6907387,-10.0435876,500.06,7.59,-5.67`. It holds the name of the planet, latitude, longitude, height, heading and pitch. Press **F3**, or use **Copy the address** under **Place on the planet** in Developer controls, to put the address of the camera on the clipboard. The terminal shows it as well. Type `goto` and an address at the prompt to go there and look the same way. The name is the seed, such as `1`, and more if the scene says more of its planet, such as `3-plates-count12-sea0.6`, see [continents and seas](landforms.md#what-a-scene-can-say). A PNG that Ray saves on a planet carries the address in its text field `Place`.

`goto` ends an orbit. It also pauses all tracks, as a camera path would pull the view back, but not while you walk. If you walk, you arrive in flight more than 30 m above the ground, and on foot below that. An address below the ground is accepted, with a warning.

Ordinary static mesh instances on planetary terrain stay at their original
geographic positions as you travel around the planet. During manual flight
the observer still collides with solid meshes far from the starting point.
Camera cuts and scripted journeys place the camera directly and can cross
a solid.

Some scenes still require a fixed tangent frame, including those with
local CSG shapes, a floor, point lights or spot lights.
You can walk outside and use `fly-to` to climb straight into orbit. Keep
both endpoints within 50 km of the frame origin in the horizontal plane
and at most one planet radius above it. Below that plane the 50 km limit
counts vertical distance too. The same limits apply to the destination
of `goto`. Choose a scene with movable terrain for longer lateral journeys.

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

## Resize the live view

In the standalone viewer, `resolution` reports the rendered pixel dimensions
and suggests nearby sizes aligned to the 16 × 16 resolve groups. Alignment
can reduce partial groups but does not guarantee the fastest setting.
`resolution 1280 800` requests an exact size. `resolution 1280` derives the
height from the current aspect ratio. From Splat, prefix each with `ray`.

Use `resolution 1280 1024 1.5` for a 1920 × 1536 window or
`resolution 1280 1024 2x` for 2560 × 2048. The graphics card magnifies the
finished image. The HUD and movie use the display size. The ray and splat
passes and saved PNG use the render size. Dragging the window keeps the
magnification and changes the render size. Omit the scale to return to 1×.

The request restores a maximized or full-screen viewer to a window.
The reply gives the previous `pixels`, `displayPixels` and `scale` alongside
`requestedPixels`, `requestedDisplayPixels` and `requestedScale`.
Check `resolution` again after the desktop applies its size limits and
rounding. Finish any export before resizing.

## Quick screenshots

Press **Ctrl+Shift+P** or run `screenshot` (`ray screenshot` in Splat).
Ray creates Screenshots under the desktop Pictures folder. To change
the location, set `ray.screenshotDirectory` to an absolute path in
`config.json` under `SPLATIVERSE_SETTINGS` or the default
`~/.config/splativerse`. Keep other keys such as `ray.pointer`.
Explicit paths for `save-image` and `--screenshot` continue to work.

PNG files carry the Ray version and Git revision in EXIF Software. A
`-dirty` suffix means tracked edits were present at build time. Builds
without Git history use `unknown`. EXIF ImageDescription contains compact
JSON with the frame, resolution, scale and available camera settings.
A planetary address is a simulation coordinate. Ray omits scene paths
and GPS tags. An `Outdated` mark means a command arrived after that frame.

## Pointer preferences

See [Inspecting a view](spatial-controls.md) for picking, the command palette and projected surface guides.

Land views start with mouse look. Hold the left button away from a marked target for two seconds to switch modes. With the HUD visible, the corner bar fills as you hold. In picker mode the pointer moves independently and movement keys still work.

Ray reads the optional global profile at `$SPLATIVERSE_SETTINGS/config.json`, normally `~/.config/splativerse/config.json`, when it creates a window. Each module reads its own section. The defaults are

```json
{"ray":{"pointer":{"start":"look","button":"left","holdMs":2000,"easeMs":0}}}
```

Choose `look` or `picker` for the initial mode. The same button handles selection and holding. Choose `left`, `right` or `middle` and a duration from 300 through 10000 milliseconds. Esc always frees the pointer.

During mouse look and right-drag orbit, Ray sums pointer movement until the
next frame. With the default `easeMs` of 0 the whole turn applies immediately.
Values from 1 through 20 average the path over that many milliseconds,
accounting for the time each frame took. At a steady speed a 12 ms window
adds about 6 ms of lag. After the pointer stops, the remaining motion settles
by the first frame at or beyond the window. Release or reversal flushes the
remainder immediately. A long rendering stall can still interrupt the pan.

Use `pointer-ease 6` to try a new value while the viewer runs.
`pointer-ease 0` disables easing. `pointer-ease` without a value returns
to the preference loaded when the window opened. The override survives
scene changes and leaves the file untouched. The camera report gives
the effective value in `pointerEaseMs`.

## Walk through a scene

Press **F7**, or use **View → Walk through the scene** or the checkbox in
Developer controls. The view drops to the floor below the camera, and lamps
and other tracks keep moving around you.

On a land or a planet you start in flight when the camera is more than 30 m above the ground. Tap Space twice to end the flight. From about 100 km up the horizon lets go, and above 1,000 km you turn freely, as in space: the mouse and the keys follow the picture, also across the middle of the planet. On the way down the horizon levels itself again while you move.

This is superhero mode, which is on at the start. Touch the ground in flight, and you land and walk. Hold Space for about half a second on foot, and you rise straight up and fly. Walking has a light gait, and starts and stops have some weight. Q and E hold only while they are down, and near the ground the horizon levels itself after a roll. `superhero off` in the terminal or the navigator ends it: then only Space twice changes between flight and foot, and a roll stays until you roll it back or land.

| Input | Result |
| --- | --- |
| W, A, S, D or the arrow keys | Walk |
| Mouse | Look around |
| Shift | Run |
| Space | Jump |
| Space twice | On a land, start or end flight. The speed of flight grows with the height over the ground |
| Space, Ctrl | In flight, rise and sink |
| Space, held down | On foot on a land, take off and rise |
| Q, E | On foot, lean around a corner to the left and right. In flight, roll |
| Wheel | Change the walking speed |
| Esc | Stop a journey first. Otherwise free the pointer without leaving the walk |
| Left click in picker mode | Select a bracket or name in the maximum HUD. Click the background to clear it |
| Hold left over the background | Switch between mouse look and picker. Release early to cancel |
| F7 | Return to the camera path, or to orbiting from where you stand |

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

The [table of commands](#commands-and-keys) has an example of each. The
screenshot command writes a timestamped PNG in the working directory. A
command that is refused says why on stderr. In this mode Ray line-buffers
stdout even when frame logging is off. Hosts that merge the two streams
can read the startup reply while terrain diagnostics are enabled. Process
complete lines and keep any trailing partial line for the next read.

What follows a `goto`, here or in several lines pasted at the prompt, waits until the camera has arrived, which takes one frame. After five seconds without a frame, for example in a hidden window, Ray goes on with the next command and says so.

Use `move` for continuous updates. Vulkan indices follow the renderer's mesh
order. Analytic CSG primitives use variables
and rebuilds. Physics indices follow creation order and reset on clear.
A moved dynamic body remains subject to physics. Commands are asynchronous,
with diagnostics on stderr. Closing the pipe leaves the viewer open.

### Read and restore a completed camera frame

Use `whereami` for live input. It can reflect a turn before the GPU has
rendered the new direction. Ask for `["view-sample"]` to get the camera
of the last rendered view. Neither operation touches the clipboard.

Ray copies the pose, navigation mode, track clock and lens when it records
the frame. For a sample request it waits for the graphics queue after
Qt's `frameReady()` has returned. A successful JSON reply has
`"sample":"rendered"`. Its `lastRecordedFrame` belongs to this renderer
and restarts with the next scene. The counter excludes loading notices
and held images. The guarantee ends at GPU completion. Qt exposes no
physical display acknowledgement here. A missing completed frame produces
`Rejected scene command: No rendered view.` on stderr.

The `frame` field selects scene or world coordinates. Keep the entire
sample, including `forward` and `up` for orientation with roll, `target`
and `distance` for the orbit pivot, and `filmScale` for the lens.
`timeSeconds` and `paused` describe the scene's authored tracks. A static
scene reports zero and true. The session host supplies reality identity,
revision, saved location and the appropriate scene. A temporary scene
filename cannot identify the same resources after restart.

A groundless `(frame canonical)` scene reports `frame: "world"` and
`cartesian: true`. It has no terrain address or geodetic angles and height.
With a focused sphere, the camera reports `body`, `bodyCenter`, `bodyRadius`
and `metresPerUnit`. Position, centre and radius share scene units.
For the height above that sphere in metres, compute
`(length(position - bodyCenter) - bodyRadius) * metresPerUnit`.
The session observer and movie use the same coordinates.

Once the same scene is open, replay the sample as URL-safe base64 of its
UTF-8 JSON. Ray ignores the old filename. For a Python host with the decoded
object in `sample` and Ray's input pipe in `ray.stdin`, use

```python
import base64, json
data = json.dumps(sample, separators=(",", ":")).encode()
token = base64.urlsafe_b64encode(data).rstrip(b"=").decode()
print(json.dumps(["restore-view", token]), file=ray.stdin, flush=True)
```

Ray validates the frame, lens and pose before changing the camera. Wait
for `Ray restored view` after the first restored frame completes, or a
rejection on stderr. A following `view-sample` in the pipe waits for that
frame under the same five-second timeout as `goto`. For a running track,
later samples may already be advancing. An active journey requires the
host to stop the flight and capture a settled pose first. A restore
excludes pressed keys, velocities, pointer capture preferences, spectral
profile changes and physics history.

When restoring a standing observer near terrain, Ray keeps the saved eye
position while the local collision mesh loads. You can look around at
once. If you start moving or the mesh takes over half a second, the
coarse ground estimate supports the walker until the mesh arrives.
Flight and standalone geometry skip this wait.

### Preview directional lights at another time

Read `sceneSerial` and `epochSeconds` from `whereami` or `view-sample`.
Use `epoch-sun` for an already rendered planet with ground, an explicit
`(epoch SECONDS)` and a single `(sun (toward X Y Z) ...)`. Animated lights
require a reload. Wait for travel, restoration and exports to finish.
An initial probe may reuse the same time.

```json
["epoch-sun",41,7,120,180,0,0,1,1,0.8,0.7,2,0.15,0.27]
```

Request 41 updates scene 7 from 120 to 180 seconds. The remaining values
give the unit vector toward the sun in world axes (length tolerance 1e−5),
linear RGB, intensity, ambient and angular radius in degrees. Request and
scene IDs are positive integers up to 2⁵³−1. Use a new request ID each time.
Scene serials are local to a single Ray process and change on every reload.

For a dry ground scene with a [second directional light](scene-format.md#a-second-directional-light),
check that the `directional` line from `--forms` includes `epoch-lights`.
Use that command with the same first 13 values and append a second world
unit vector, linear RGB (each 0 to 1) and intensity (0 to 1000).

```json
["epoch-lights",42,7,120,180,0,0,1,1,0.8,0.7,2,0.15,0.27,1,0,0,1,0.5,0.4,0.2]
```

Zero intensity disables the second source while retaining its slot and
shadow setting. Both directions and radiometric inputs must pass validation
before either light changes. Ray checks the loaded slot count and refuses
`epoch-sun` on a pair or `epoch-lights` on a single source.

When `--forms` advertises `far-lights epoch-axes`, either command can
also update a loaded angular catalogue. Append the original scene epoch
and the three columns of a right-handed orthonormal matrix taking current
world directions into the loaded sky. Send all ten values together on
each tick, even when returning to the identity. No star file is rewritten.
For example, append `120 0 0 -1 0 1 0 1 0 0` for a quarter turn. Check
`view.farLights` for `sceneEpochSeconds`, `epochSeconds`, `loadedFromWorld`
and `submitted`. A false `submitted` means the sky pass did not run.
Sky previews require the ordinary picture with levels enabled, a fixed
zero aperture and a spectrum that can display the sky. Ray checks again
before applying the update. An incompatible lens or view leaves the
previous epoch and sphere positions intact. Light-only updates without
a sky frame retain their original requirements.
This transform does not move finite distant spheres.

When `distant` advertises `epoch-spheres`, use
`epoch-spheres ID SCENE FROM TO TOKEN` to move the loaded distant
spheres, including their orbit guides, in that same lighting update.
The token is URL-safe base64 of a compact JSON object, up to 128 KiB
encoded. It has three required fields and one optional field.

- `epochSeconds` equals TO.
- `lighting` is the numeric array after TO from the applicable single
  or paired light command, including the sky epoch and nine axes.
- `spheres` lists 1 to 128 entries in scene order. Each has `id`,
  `radius`, `center`, `axis`, `turnDeg`, `lightTowardWorld` and
  `lightStrength`. Use scene units, world directions and the same relative
  strengths as in the scene file. When the original has a track, send
  `track` with its three vectors `center`, `u` and `v`.
- Optional `blendMs` requests an integer interval from 0 to 200 ms.
  It defaults to zero. After the first submitted surface sample, Ray
  can draw intermediate states on the way to the supplied endpoint.
  It uses monotonic elapsed time, independent of the sign of TO − FROM.
  It never extrapolates past TO.

The interpolation path accepts short segments of at most 1,000 simulated
seconds with compatible sky frames, tracks and directional slots. Each
bearing changes by less than five degrees and each sphere turns at most
45 degrees by the shortest arc. Larger changes and active local physics
objects use a single step. The renderer normalizes blended directions,
restores a rigid sky basis and interpolates distance independently of
bearing. The result approximates the path between resolved positions.

Check `view.epochSegment` for the start instant, intermediate frame count
and largest time step in the segment. If a lens or spectrum change
interrupts an update, the displayed frame can still be partway through.
A subsequent rendered view identifies this with `epochInterval`, including
the request ID and both endpoints. Reload the last confirmed scene and
transfer only the camera before resuming.

After the first update use this form for every tick until reload.
Changes to identity, radius, track availability, or the loaded roster
require a new scene. Textures and ring descriptors remain resident.
Check `view.distant.epochSeconds` and the complete `view.distant.spheres`
receipt together with the submitted sky transform. This includes bodies
outside the frustum. It records their scene state, independently of
visibility or the number of bodies submitted to the drawing pass.

A line starting with `Ray epoch ` contains a JSON object with `requestId`,
`ok` and either a rendered `view` or a failure `reason`. Malformed commands
use the usual rejection on stderr. A mismatched scene or previous epoch
is rejected before applying anything. The next pipe command waits for the
preview receipt. Ray places a fence after the endpoint frame and polls
it every 4 ms while drawing continues. Completion means the graphics queue
finished that frame. Presentation and shadow refinement can happen later.
After a timeout, read the current state before retrying.

The preview updates directional lights and the phase of any anchored waves.
Only `epoch-spheres` updates distant positions. Thermal coefficients,
haze and material descriptors retain their original scene values.
Thermal incidence follows the primary.
The track and wind clocks continue independently. Live and rendered samples
carry `epochScope` of `primary-light-preview` for a single source or
`directional-light-preview` for two, the original `sceneEpochSeconds` and
the preview `epochSeconds`. In `terrain`, inspect `primaryTowardWorld`,
`primaryColor`, `primaryIntensity`, `primaryAmbient`, `primaryRadiusDeg` and,
when applicable, `waveTimeSeconds`. For two sources, `terrain.directionalLights`
reports each rendered slot's `towardWorld`, `color`, `intensity`, `enabled` and
`shadow`. Standpoint hatching follows both directions when its sidecar
contains both slots in order. Other overlay layouts keep their authored
directions. Reload a freshly resolved scene at the desired epoch before
saving or analyzing that instant.

### Preview a rotating focus

If the `distant` line in `ray --forms` includes `epoch-focus`, a host can
follow one [reference sphere](scene-format.md#beyond-the-planet) in an
explicitly timed world without ground. Keep the pinhole camera in ordinary
picture mode, with levels enabled. Free flight and the camera view work.
Local objects, tracks, automatic camera motion, travel, camera restoration
and exports must be idle or absent.

```json
["epoch-focus",43,7,120,180,"globe",0,0,10000000,500,1000,0,1,0,90,1,0,0,0.5]
```

Request 43 moves scene 7 from 120 to 180 seconds. Give the focus ID,
centre XYZ and radius in world scene units, and metres per unit exactly
as reported in `view-sample`. The next four numbers give the new north
axis in world coordinates (unit length within 1e−8) and eastward turn in
degrees. These values specify an absolute orientation. The four required
trailing numbers give the world vector toward the sphere’s light and its
relative strength. Ray normalizes a finite nonzero vector and accepts
strengths from zero through 10⁹. Either time can be earlier, and the
same time can serve as a probe.

Ray rotates the camera offset from the centre, the forward vector and
the up vector together. It keeps target distance, lens and exposure.
The sphere and its ring strip receive the new orientation and lighting
in the same frame. Orbital guides, other sphere poses, the shared sun and
all centres remain at the loaded instant. Each loaded `sheet` follows the
applied epoch, including reverse steps. Check `sheet.phaseRad` alongside
the sphere's `turnDeg` to distinguish drift from rotation. A stale request, unmatched
datum, invalid pole or light, or position inside the camera limit is
refused before publishing a change. The limit is 1.001 radii, or
1.000002 radii on a sphere with a positive [sheet thickness](scene-format.md#optical-depth-maps).

Wait for the same `Ray epoch` completion receipt as for the light preview.
Check `epochScope` is `focus-rotation-preview`, `sceneEpochSeconds` is
still the loaded instant and `epochSeconds` is the requested one. The
rendered view includes the applied orientation, `lightTowardWorld`
and `lightStrength` of the focus in `distant.spheres`.
`distant.focusSubmitted` means the reference entered the distant draw,
which cannot guarantee any visible pixels. Looking away still permits a
completed frame. If completion cannot be confirmed, recheck the live
scene before proceeding.

#### Replacing a focus sheet

When the `distant` capabilities include `epoch-sheet`, the same command
accepts one more word. Encode a UTF-8 JSON object as URL-safe base64
without padding (up to 16,384 encoded characters). Omit the word to keep
the current layer. Send `{"sheet":null}` (`eyJzaGVldCI6bnVsbH0`) to remove
it. To add or replace it, send a `sheet` object with the following fields.

| Fields | Meaning |
| --- | --- |
| `picture`, `width`, `height`, `rgbaSha256` | PNG basename beside the loaded scene, integer dimensions up to 4096 each and lowercase SHA-256 of decoded RGBA8 rows |
| `radiusRatio`, `depth`, `driftRadPerSec`, `albedo` | Radius relative to the sphere, radial optical depth, eastward angular rate and three reflection fractions |
| Optional `precision`, `thicknessRatio` | Defaults are 8 bits and a thin sheet. Use 16 for depth packed in red and green. Thickness is the entire width in sphere radii. |
| Optional `detail` | Object with the four image fields above and an even `repeats` count from 2 to 16384 |
| Optional `fractions`, `upperDriftRadPerSec`, `flow` | Four radial fractions, outer drift and five flow coefficients in [scene order](scene-format.md#optical-depth-maps) |
| Optional `taper` | With `sheet-taper`, a number from 0 to 0.75 inclusive. Requires positive thickness, `fractions` and `detail`. Omit `upperDriftRadPerSec` and `flow`. |

Use immutable filenames and publish each file completely before issuing
the command. Ray refuses symlinks and paths with directory components.
The [scene rules](scene-format.md#optical-depth-maps) also apply, including
the separation between sheet and veil. The centre, radius and scale stay
fixed. Ray checks the new camera margin even when removing the layer.
A malformed replacement or failed upload leaves the pose, light and
epoch unchanged. A changed image requires a spare descriptor and a
graphics queue wait. Matching images keep their existing descriptors.

Check `distant.spheres` in the completion receipt. The focus reports the
applied `sheet` with image hashes and phase at the new instant, or omits
`sheet` after removal. The base globe, rings, veil and other spheres keep
their own resources.

#### Resolving a preview

On pause, resolve and load the full scene. Restore the observer from the
**last preview orientation** to the resolved one. Applying the original
rotation again would move the camera twice. Verify the new scene serial
and the absence of `epochScope` before using the scene for saves or
analysis.

When Ray advertises `scene-view FILE TOKEN`, send the replacement
scene path and the same URL-safe base64 camera token used by
`restore-view` in one command. Ray validates the token against the
replacement scene before the first picture. On success it reports
`Ray restored view` before processing further input. An invalid file
keeps the old scene. An invalid pose opens the requested scene at its
default camera, reports a rejection and sends no restoration receipt.
Use separate `scene` and `restore-view` commands with older versions.

When `ray --forms` lists `camera launch-restore`, use
`ray --control-stdin --restore-view TOKEN SCENE` to start a fresh process
at that same pose. The first landscape tile requests use the saved camera.
Wait for the same `Ray restored view` receipt before accepting the restore.
The option applies only to the opening scene. Older viewers accept
`restore-view` over stdin after drawing their initial view.

On a windy world with a movable terrain frame, Ray includes
`windTimeSeconds` in live and rendered camera samples. The value records
elapsed local wind time. On restore Ray uses it before relocating the sky
and selecting cloud shadows. The wind clock advances again after reveal,
even with a paused track. A saved zero starts at zero. Older tokens omit
the field and leave the current scene wind alone. The frame log records
the submitted value as `wind-us` in microseconds.

Keep this clock separate from `timeSeconds`, `epochSeconds` and the
liquid's `waveTimeSeconds`. Waves can follow the track or epoch while
clouds drift independently. Opening a different scene without a camera
token still uses the scene's starting wind. A restored wind phase does
not preserve shadow maps or guarantee identical illumination as tiles load.

For a saved walk on streamed terrain with scatter models, Ray keeps the
loading notice visible while drawing the first frames. The home region
must enter the draw list with its required small instances. During this
wait, CPU workers prioritize the local terrain and scatter tiles and
their visible siblings. Each subdivision requires the whole requested
group. On a world with procedural weather the same priority applies to
cloud tiles along the incoming light path. Ray waits for a shadow map
made with those tiles before revealing the walker. Empty tiles count as
ready. In the frame log, `walk-sky` is 0 while tiles are pending, 1
while waiting for the map and 2 when its upload has been recorded.
A snap moves the wind-displaced sky frame to the destination before
choosing weather tiles. This preserves wind time across the move.

If detail is still missing after 1.5 seconds
from the first unsuccessful check, Ray logs a warning and reveals the
progressive view. The receipt confirms the restored pose. Lighting and
distant regions can still refine. Hidden frames carry `loading 1` in
the frame log and retain their frame numbers for GPU timing.

When a focus preview ends, a retained Vulkan device can carry the last
completed adaptive exposure into `scene-view` or the first `restore-view`
in the next scene. The restore must arrive within the first 120 frames and match
the epoch, world pose, frame, image size, lens, metering mode and stops.
The submitted focus must match in identity, scale, pose, applied light,
decoded surface and ring data. Other bodies and the apparent size of
the background star can update as the scene resolves.

A direct clock jump can also reuse gain when the new scene and view
arrive together through `scene-view`. Only the first frame qualifies.
The epoch must change. The same decoded map can rotate, and its pole
and incident light direction can each drift by up to about one
milliradian. Rings must keep the same decoded data and radii. A
change in light strength, camera pose or lens requires a new reading.
Veils, sheets and relief exclude this path. Live previews still
require the same epoch, turn, pole and light direction.

Ray reads the gain during the existing device drain. It applies a finite
positive value once and resumes normal adaptation on the following frame.
Set `RAY_LOG_DEVICE=1` to see the retained gain. Missing or incompatible
data uses the usual exposure initialization. Fixed exposure, new launches
and bookmarks carry no adaptation history.

### Measure thermal emission

When `ray --forms` includes `spectral-profile emission-wavelength-nm`, the
session can send a saved profile over the viewer link. The same profile
can arrive in the initial `now.spectralProfile`. The example supplies
three narrow band centres in red, green and blue display order.
Each number is in nm and must be in the inclusive range 300–2500.

```json
{"changed":"spectralProfile","to":{"name":"near infrared","emissionWavelengthNm":[953,856,724]}}
```

Use a pinhole camera, terrain detail levels and a fixed exposure, for
example `exposure fixed -5`. The exposure control requires positive
`haze` on the sun. Set `(air 0)` in the planet to keep a vacuum.
The scene needs [dry thermal ground](scene-format.md#thermal-emission-from-dry-ground)
with a `bare` surface. Omit additional directional lights, local objects,
bodies and lamps. Remain in the ordinary picture view with no export active.

The thermal view samples blackbody emission alone. For every pixel with
positive finite terrain depth it reconstructs the hit from the existing
camera ray and the recorded depth along camera forward. Sky pixels stay
black. This pass excludes reflected light, the star, background pictures
and other distant objects. It ignores possible occultations by those
objects. The lookup uses the primary direction and radial up vector,
including during a primary-light preview. As the view settles, edge
coverage can mix neighbouring pixels. For a fully covered pixel with
radiance `B` in W/m²/sr/nm the predicted channel byte is

```text
round(255 × clamp(B / 10 × 2^exposureStops, 0, 1)^(1/2.2))
```

Confirm `spectralScope` is `thermal-emission-only` on a completed
`view-sample`. Check `spectralMapping`, `emissionWavelengthNm` and
`terrain.thermal.emissionNormalRadianceWm2SrNm`. At the local site,
`site-sample` reports `terrain.center.thermal.emissionRadianceWm2SrNm`
and the corresponding values for neighbours. The original visible
radiance fields stay at 640, 550 and 440 nm.

The renderer checks the current request against each new scene and
camera. On a refusal it returns to `eye`, reports `spectralFallback`
and keeps the request visible. To cancel the request, send

```json
{"changed":"spectralProfile","to":{"name":"eye"}}
```

### Observer updates

For a direct window with `--control-stdin`, a host may opt into
`SPLATIVERSE_FINAL_SAMPLE=1`. An ordinary window close then prints
`Ray final view ` followed by the rendered JSON if the scene has a valid
sample and no pending arrival. Process termination and an interrupted
load have no such guarantee. Keep the previous save on a missing sample.
