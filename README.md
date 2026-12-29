# Ray’s Bouncy Castle

**[Explore Ray on GitHub Pages](https://splativerse.github.io/ray/)** · Watch a swinging diamond, compare lighting and dispersion, or [orbit a Gaussian scene in 3D](https://splativerse.github.io/ray/#splats).

Ray is an interactive Vulkan renderer with a Qt 6 scene editor and Bullet physics. It powers [Splativerse](https://github.com/splativerse/splativerse) and can also [run scenes independently](docs/architecture.md#engine-and-application).

[Run a standalone scene](#quick-start) · [Build for Splativerse](#build-for-splativerse) · [Fly and inspect a view](docs/spatial-controls.md) · [Read the scene format](docs/scene-format.md)

Grab the diamond in the pendant scene, let it swing, and watch the patterns of light move across the floor. Ray stores indirect light on surfaces and tracks fine caustics in a separate photon map. [How Ray draws a frame](docs/how-it-works.md) follows a single image through the renderer.

The [light field guide](docs/light-field.md) explains how Ray [reuses camera paths](docs/light-field.md#directional-camera-paths) through glass and off polished metal and [traces light back to a lamp](docs/light-field.md#can-the-wall-see-the-lamp) through glass. The [dragon example](docs/dragon.md#why-the-floor-can-also-lose-detail) shows how sampling inside a triangle can recover a patch of sunlight that all three corners missed.

[![A diamond swaying gently above ruby, emerald and sapphire](docs/media/pendant.gif)](docs/media/pendant-field.png)

[Full-size still](docs/media/pendant-field.png) · [Scene gallery](docs/gallery.md) · [How we captured the loop](docs/gallery.md#the-pendant-loop)

## Quick start

Build from the repository root. You need a C++17 compiler, CMake 3.20 or newer,
Qt 6 Core, Gui, Widgets and Network, Vulkan headers and loader, `glslc` and `spirv-opt` from the Vulkan SDK, and Bullet.
CMake fetches Jolt Physics 5.7.0 once, checks its checksum and builds it.
For a local copy, pass `-DJOLT_SOURCE=/path/to/JoltPhysics` at configure time.
The renderer needs a graphical session and a Vulkan device with ray queries,
acceleration structures, deferred host operations and buffer device addresses.
The shader target is Vulkan 1.2.

```sh
cmake -S . -B build
cmake --build build --target ray scenecheck --parallel
./build/scenecheck scenes/physics/pendant.scene
./build/ray --scene scenes/physics/pendant.scene --inspect
```

`scenecheck` validates the file without a display. To skip the editor,
open the same scene with `./build/ray --view --scene scenes/physics/pendant.scene`.
These commands work with Ray alone.

The first time a scene of a new kind is shown, the driver may compile shaders for a minute or two. The window shows a clock. Ray [saves compatible pipelines](docs/shader-startup.md) for subsequent launches.

[![Ray’s editor with the pendant scene open, Explorer on the left and Developer controls on the right](docs/media/workspace-pendant.png)](docs/media/workspace-pendant.png)

In **Explorer → Scene**, double-click `../lib/pendant.inc` to see how the
diamond, prism and chain are built. The short `pendant.scene` tab sets the
launch and twist. [Explore the workspace](docs/scene-controls.md#preview-the-root-scene).

Drag the diamond, then let it go. Drag empty space to orbit and scroll to zoom.
Press **F8** to inspect diffuse coverage and **F9** to isolate indirect lighting.
Press **Ctrl+D** to hide or show **Developer controls**.

Running `./build/ray` opens the gumball dispenser in the editor. **Space**
drops a batch. **Ctrl+P** finds a scene. **Ctrl+B** previews changes from the
open tabs. **Ctrl+Shift+B** checks them without restarting the scene.

## Build for Splativerse

For the full application, follow the [sibling build and first flight](https://github.com/splativerse/splativerse/blob/main/docs/tutorials/meadow-to-moon.md#build-the-siblings).
For Ray's part, install Python 3 with NumPy before configuring and keep
`scenes/planet` writable. From this repository, run

```sh
cmake -S . -B build
cmake --build build --target ray planet_models wind_fetch --parallel 8
./build/ray --forms
./build/wind_fetch --forms
```

`planet_models` generates the plant and town assets. `wind_fetch` is a
separate [CPU terrain probe](tools/README.md#terrain-measurement) for
built-in terrain. Building just `ray` can leave a working viewer without
the probe needed for surface queries. The launcher looks beside the
selected Ray executable unless `SPLATIVERSE_TERRAIN_PROBE` names another
probe. Check its `ray.terrain` output for `point`, `footprint` and
`footprints` before running a surface survey.

From the application checkout, run `./splat 190`. Use
[the session controls](docs/spatial-controls.md#commands-and-time)
to inspect the camera, preview time and record the flight. Ray draws
[optical layers](docs/scene-format.md#optical-depth-maps) from the supplied
maps and parameters. The provider chooses where material is present.

## Pick an experiment

For a simple test of color bleeding, open the [radiosity box](scenes/showcase/radiosity.scene).
Both blocks are white. Swap the wall colors in **Ctrl+D** and look at the
blocks in shadow. [Compare the renders](docs/gallery.md#where-the-color-comes-from).

| [Glass spheres](scenes/optics/glass-sphere.scene) | [Material library](scenes/materials/material-library.scene) |
| --- | --- |
| [![Eight colored spheres focusing sunlight on a checker floor](docs/media/glass-spheres.png)](docs/media/glass-spheres.png) | [![Procedural patterns, metals, glass and generated colors](docs/media/material-library.png)](docs/media/material-library.png) |
| Move the sun or change the height of the ring. Look for the focus inside each shadow. | Change the seed or rotate the objects. Follow the surface patterns through the rotation. |
| [Projection room](scenes/showcase/radiance-field.scene) | [Gem drop](scenes/physics/gem-drop.scene) |
| [![A glass sphere and a rough reflector in a cutaway room](docs/media/light-field.png)](docs/media/light-field.png) | [![Faceted gems tumbling into a two-color case](docs/media/gem-drop.png)](docs/media/gem-drop.png) |
| Press **R** to change the metal finish, **M** to move the glass and **V** to isolate caustics. | Press **Space** to pour ten more stones. Change the lamp radius to soften the projected colors. |

Open [Gem Spectrum](scenes/optics/gem-spectrum.scene) for a fixed view of
three cuts. Use **Ctrl+D → Camera orbit → Start orbit** to circle them at
a fixed distance. [Compare the wall before and after reverse checks](docs/gallery.md#where-did-the-dots-go).

[![A clear dragon and a smaller amber dragon casting caustics in sunlight](docs/media/dragon-sun.png)](docs/media/dragon-sun.png)

In [dragon.scene](scenes/showcase/dragon.scene), stop the camera and watch
the glass settle. Toggle **Antialias when settled** in **Ctrl+D** to
[compare the same view](docs/dragon.md#antialiasing-when-the-camera-settles).

Other starting points include the [pendant tour](scenes/physics/pendant-tour.scene),
[animated focus pull](scenes/materials/tracks.scene), [Bézier teapots](scenes/showcase/teapot.scene)
and the [amber studio scene](docs/examples/amber-dragon.scene).

## Fly around a planet

[![Conifers and a few golden trees around open land, with clouds over a range in the distance](docs/media/planet.png)](docs/media/planet.png)

`scenes/planet` holds a planet as big as the Earth. Ray makes its ground, forests and clouds around the camera while you move, from a single leaf up to orbit. The build grows the plant models, which takes Python 3 with NumPy and about 90 MB.

```bash
./play planet
```

[play](play) fetches the newest version, builds it and opens the scene. `./play` alone lists all scenes, including those that only a branch in the works has. A part of a name will do, and `--on BRANCH` opens a scene as it is on that branch. The clone and the builds lie below `~/.cache/ray-play`, so your checkout stays as it is, and pictures you save land in the folder you started from. To open a scene with your own build, run `./build/ray --view --scene scenes/planet/planet.scene --stats live`.

| Scene | What it shows |
| --- | --- |
| [planet](scenes/planet/planet.scene) | Above the valley where the planet starts |
| [forest](scenes/planet/forest.scene), [ridge](scenes/planet/ridge.scene) | Under the trees, and across them to the eastern range |
| [noon](scenes/planet/noon.scene), [orbit](scenes/planet/orbit.scene) | Snow below a high sun, and a height of 180 km |
| [continents](scenes/planet/continents.scene) | Another planet, with [continents, a sea and coasts](docs/landforms.md) |
| [tour](scenes/planet/tour.scene) | From among the trees to 400 km and back in a minute |
| [village](scenes/planet/village.scene), [field](scenes/planet/field.scene), [town](scenes/planet/town.scene), [snow](scenes/planet/snow.scene) | Lamps at night, up to 1,856 of them |
| [town-built](scenes/planet/town-built.scene), [town-day](scenes/planet/town-day.scene) | The same town with houses and a cathedral to walk into, at night and in the afternoon |
| [town-glass](scenes/planet/town-glass.scene) | Inside the cathedral, with a pane in each window |
| [spheres](scenes/planet/spheres.scene) | A mirror, a glass ball and a lamp in the woods |
| [crystals](scenes/planet/crystals.scene) | Clear crystals up to 700 m tall in the valley |
| [cornell-meadow](scenes/planet/cornell-meadow.scene) | A Cornell box with a hole in its roof, in a mountain meadow |

Press **F7** to walk. Move with WASD and the mouse, and tap space twice to start or end flight. In flight, W goes where you look, space climbs, and shift is faster. The speed grows with the height.

[A planet as big as the Earth](docs/planet.md) shows what is there and where its limits are. [How a land grows](docs/how-land-grows.md) explains the engine behind it.

## Run and capture

```sh
./build/ray --collection scenes --inspect
./build/ray --view --scene scenes/showcase/radiance-field.scene
./build/ray --scene scenes/optics/glass-sphere.scene --frames 128 --screenshot ring.png
```

The editor, standalone viewer and screenshot runs share one rendering policy.
A screenshot opens a Vulkan window and saves the rendered view without editor
chrome. It still needs a display. In a static scene, moving the camera
restarts the [capture count](docs/scene-controls.md#choose-how-to-launch).
Different scenes can have very different amounts of lighting work left
at frame 128.

## Gaussian datasets

Open a compatible 3DGS PLY with `(splat-set "capture.ply")`. Ray can mix
it with live objects, sample it for reflections and build local collision
surfaces as bodies move. **Render → Export Gaussian PLY…** also works on
a scene built entirely from Ray geometry. Even a single view records
[directional color](docs/splats/bake-notes.md) at glass and metal hits.
Choose **Render → Export Gaussian
sweep…** to capture the far side of the objects and include the sky.

[![A mirror reflects the bicycle while a glass teapot rests on the grass](docs/media/splat-mirror.png)](docs/splats/park.md)

[Rendering pipeline](docs/splats/pipeline.md) · [Park and physics](docs/splats/park.md) · [Bake, reload and add an object](docs/splats/round-trip.md)

## Check a change

Build the default targets to include tests. For the planet examples,
use the Python and NumPy setup [above](#build-for-splativerse).

```sh
cmake --build build --parallel
./build/scenecheck scenes/physics/pendant.scene --dump
ctest --test-dir build --output-on-failure
python3 tests/light_field.py
python3 tests/live_splats.py
python3 tests/lamp_shadows.py
python3 tests/places.py
python3 tests/bodies.py
python3 tests/images.py
python3 tests/splats.py
python3 tests/wide_splats.py
python3 tests/textures.py
```

The build, scene check and CTest suite work without a visible window. Install `spirv-val`
before configuring to include shader validation in CTest. The Python checks
use a Vulkan display with validation enabled. The image checks also need Pillow.
They start in this folder and test `build/ray`, or the program that `RAY_BIN` names.

KWin can supply a virtual display when no monitor is available, or to keep test windows off the desktop:

```sh
export XDG_RUNTIME_DIR=$(mktemp -d)
dbus-run-session -- kwin_wayland --virtual --width 1600 --height 1200 \
  --no-lockscreen --no-global-shortcuts --socket ray-test &
WAYLAND_DISPLAY=ray-test QT_QPA_PLATFORM=wayland python3 tests/images.py
```

Use a separate shell for this. The private runtime directory matters: without it, the session replaces the desktop's document portal, which sandboxed applications need to open files.

Set `QT_FORCE_STDERR_LOGGING=1` when you run Ray with `--debug` and capture its output. Without it, Qt may send validation errors to the system journal. The Python checks set it themselves.

## Documentation

| Goal | Guide |
| --- | --- |
| See how rays and Gaussian splats share lighting work | [Illustrated explainer](docs/rays-and-splats.md) · [PDF](docs/rays-and-splats.pdf) |
| Explore the renderer through full-size captures | [Scene gallery](docs/gallery.md) |
| Navigate the editor, run a capture or drive Ray over stdin | [Workspace and controls](docs/scene-controls.md) |
| Pilot the camera, pick a moon or record an overlay | [Flight and HUD](docs/camera.md) · [Inspection and recording](docs/spatial-controls.md) |
| Supply a distant atmosphere, moving sheet or two wind speeds | [Optical depth maps](docs/scene-format.md#optical-depth-maps) · [Clock previews](docs/scene-controls.md#preview-a-rotating-focus) |
| Fly around a planet, and learn how Ray makes it | [Planet](docs/planet.md) |
| Write geometry, lights, cameras, expressions and tracks | [Scene format](docs/scene-format.md) |
| Build a library of finishes and procedural patterns | [Materials](docs/materials.md) |
| Simulate bodies, emitters, pendulums and timers | [Physics](docs/physics.md) |
| Understand sampling, artifacts and cache invalidation | [Light field](docs/light-field.md) |
| Find the code behind a frame | [Architecture](docs/architecture.md) |
| Check support and known limits | [Feature matrix](docs/feature-matrix.md) |
| Trace earlier design decisions | [Decision records](docs/adr/README.md) |

## Contributing and license

This is a personal research project. Issues and pull requests are welcome.
Ray’s code is available under the [MIT License](LICENSE).
The program includes [Jolt Physics](LICENSES/JoltPhysics.txt), also under the MIT License.

See the [asset notes](scenes/assets/README.md) for the sources of the XYZ RGB
Dragon and Martin Newell’s Utah teapot. The dragon has separate usage terms.
