# Ray's Bouncy Castle

A GPU-accelerated path tracer using Vulkan compute shaders with support for CSG primitives, Bezier patches (Utah teapot), and physically-based materials. Scenes are defined using a clean S-expression format.

![Path Tracer Screenshot](docs/media/screenshot.png)

[Deferred sparse lighting](docs/light-field.md) explains the GPU radiance cache,
the moving pendant stress test and the Cornell room projection.

## Features

- **GPU Path Tracing**: Real-time progressive rendering using Vulkan compute shaders
- **CSG Primitives**: Sphere, box, cylinder, cone, torus with boolean operations (union, subtract, intersect)
- **Bezier Patches**: Bicubic parametric surfaces with Newton-Raphson ray tracing (Utah teapot included)
- **Physically-Based Materials**: Diffuse, metal, glass, emissive with configurable properties
- **S-Expression Scene Format**: Clean, declarative scene definition with includes support
- **Interactive Camera**: Orbit controls with mouse (drag to rotate, scroll to zoom)

## Quick Start

```bash
# Build
mkdir -p build && cd build
cmake ..
cmake --build .

# Interactive editor and physics sandbox
./ray

# Native Vulkan renderer with RGB caustics
./ray --scene ../scenes/showcase/dragon.scene --dispersion 0.008

# Slow swing, full camera tour and Gaussian projection
./ray --view --scene ../scenes/physics/pendant.scene
./ray --view --scene ../scenes/physics/pendant-tour.scene
./ray --view --scene ../scenes/showcase/radiance-field.scene

# Take screenshot after 100 frames
./ray --scene ../scenes/showcase/teapot.scene --screenshot teapot.png --frames 100
```

## Editor workspace

Ray opens a persistent Qt workspace with the viewer on the left and the
scene source on the right. Drag the divider to resize. Use **Ctrl+B**
to preview unsaved changes, **Ctrl+S** to save and **Ctrl+E** to hide or
show the editor. Invalid edits leave the previous preview running.
**File → Open folder** fills the Project tree. **Ctrl+P** searches project files,
**Ctrl+G** jumps to a line, and **Run → Check scene** lints the current buffer
without replacing the preview.
The **Render** menu selects the active Vulkan mode. Press **Ctrl+Enter**
to focus the command line below the menu bar. Matches appear as you type.
Tab completes the selected
match and Enter runs it. **View → Developer controls** opens the scene panel.

For a standalone viewer, run `./build/ray --view --scene scenes/showcase/demo.scene`.
Screenshot runs also bypass the workspace.

## Projects and developer controls

Run `./build/ray --collection scenes --inspect` from the repository root.
**Ctrl+O** opens a file, **Ctrl+P** searches project files, **Ctrl+R** reloads, **Ctrl+PgUp/PgDown**
step between files, and **Ctrl+D** toggles Developer controls. Try
[gumballs.scene](scenes/physics/gumballs.scene) and press Space to drop a batch.
See [scene controls](docs/scene-controls.md) for variables, actions, physics,
and the optional stdin command interface.

## Vulkan convergence

| Key | CLI | Behavior |
| --- | --- | --- |
| Ctrl+1 | `--mode auto` | Default when a scene omits its mode. Switch to Immediate during motion and return to Quality after 250 ms of stillness. |
| Ctrl+2 | `--mode immediate` | Three ray bounces, simplified specular shading and adaptive 50–100% linear resolution. Stop after 16 stationary frames. |
| Ctrl+3 | `--mode quality` | Full resolution and progressive sampling for five seconds after each edit. |
| Ctrl+4 | `--mode stable` | Fixed samples, full resolution and one cached caustic pass until the scene changes. |

Set `--seconds 10` for longer refinement or `--seconds 0` to continue
indefinitely. A screenshot's `--frames` takes precedence. Mode and resolution
changes discard incompatible color history. The photon map remains reusable
when only the camera changes. Immediate uses the existing compute renderer
with cheaper shading and linear upscaling. The GPU timing thresholds aim
for interactive motion and do not guarantee a particular frame rate.

## Scene browser

Use **Ctrl+P** to search by folder or file name. **Ctrl+Page Up** and
**Ctrl+Page Down** cycle through examples by filename. Ray and scenecheck
also accept an old flat path when the filename uniquely identifies an example.

- [Showcase](scenes/showcase) covers the Cornell box, lighting, CSG, teapot and dragon.
- [Optics](scenes/optics) explores lenses, refraction and caustics.
- [Physics](scenes/physics) contains the dispensers, collision, gem drop and pendant.
- [Materials](scenes/materials) contains the reference library and interactive pattern lab.
- [Tests](scenes/tests) isolates shapes, glass and cube arrays.

Open **Developer controls** with **Ctrl+D**. Increase aperture from zero
to see depth of field. Use **lens-sampling** to compare selective and full
lens sampling. See the [sampling guide](docs/scene-controls.md#lens-sampling).

## Camera paths

Open [the pendant tour](scenes/physics/pendant-tour.scene) to follow the
diamond from three viewpoints. [Tracks](scenes/materials/tracks.scene)
uses the same clock for the camera, focus, geometry and stripe phase.
See [camera paths and tracks](docs/scene-format.md#camera-paths-and-tracks).

## Material reference

Open [material-library.scene](scenes/materials/material-library.scene) to compare
seeded colors, polished metals, glass and procedural surfaces. Reuse the
[materials include](scenes/lib/materials.inc) in another file with
`(include "lib/materials.inc")`. The [scene language guide](docs/scene-format.md#math-and-random-values)
covers expressions, random series and object-local patterns.

## Native physics

Ray opens [gumballs.scene](scenes/physics/gumballs.scene) by default or with
`--dispenser`. Bullet advances rigid bodies at 120 Hz. Vulkan traces the
moving meshes and projects light through them. In Developer controls,
choose the shape and material, apply your changes, then click **Dispense**.
The scene drops a batch on startup and on Space. The default **random**
material draws from seeded glass and metal finishes. Change **seed** to
generate new colors, glass indices of refraction and metal roughness.
Choose **gems** for a random [gemstone](scenes/lib/gems.inc) per drop,
or limit the draw to **metals**, **crystals**, **amorphous**, **minerals**
or **vegetation**. Try **step-cut** with **gems**.
**Restart** replays the same sequence. Open [gumballs-outdoors.scene](scenes/physics/gumballs-outdoors.scene)
to compare the same drops in daylight over a checker floor.
Both use 2.64 cm balls. Adjust **case-width-cm** to change the
[physical scale](docs/scene-controls.md#physical-scale) of the drop.

The bundled scenes use `(render (mode stable))` for a fixed full-resolution image without
progressive refinement. The CLI `--mode` overrides the scene on load.
Changing modes from the menu keeps the running simulation intact.

Open [gem-drop.scene](scenes/physics/gem-drop.scene) for five cuts with
seeded gemstone finishes. Space pours ten stones at a time, up to 32.
The default case is 10 cm wide. Increase **case-width-cm** for a larger
display with a longer fall under the same gravity.
Adjust **warmth** to change the emitter color or **lamp-x** to move it.
Reduce **lamp-radius** for sharper caustics at the same lamp power. The
**cell-size** control sets the spacing of photon deposits. Smaller values
resolve finer details but can reveal gaps between samples.

Open [pendant.scene](scenes/physics/pendant.scene) and left-drag the diamond
through the spectrum. Release to let it swing. **Ctrl+D** exposes focal
length, chain length, launch speed and seed.

Open [pattern-lab.scene](scenes/materials/pattern-lab.scene) to grab patterned bodies.
Use **Ctrl+D** to select a target by name, set its position or apply an impulse.
Declare `(physics on)` for simulation and `(physics off)` for a static scene.

The [dragon asset](scenes/assets/README.md) is for research and non-commercial
use with attribution to XYZ RGB Inc.

## Requirements

- **CMake** 3.20 or higher
- **Qt6** (Core, Gui, Widgets)
- **Bullet** rigid body physics library and development headers
- **Vulkan SDK** 1.2 or higher
- **glslc** shader compiler (included with Vulkan SDK)
- C++17 compatible compiler

### Installing Dependencies

**Arch Linux:**
```bash
sudo pacman -S cmake qt6-base bullet vulkan-devel
```

**Ubuntu/Debian:**
```bash
sudo apt install cmake qt6-base-dev libbullet-dev vulkan-sdk
```

**macOS:**
```bash
brew install cmake qt6 vulkan-sdk
```

## Building

```bash
mkdir -p build && cd build
cmake ..
cmake --build .
```

For optimized release build:
```bash
cmake -DCMAKE_BUILD_TYPE=Release ..
cmake --build .
```

## Usage

### Command Line Options

```bash
./ray [OPTIONS]

Options:
  --view                  Open just the viewer
  --dispenser             Open the physics sandbox
  --dispersion <offset>   Vulkan photon IOR offset from 0 to 0.1 (default 0)
  -s, --scene <file>       Load scene file (.scene format)
  --screenshot <file>      Take screenshot and optionally exit
  --frames <count>         Frames to accumulate before screenshot (default: 30)
  --no-exit               Don't exit after screenshot (keep window open)
  -d, --debug             Enable Vulkan validation layers
  -h, --help              Show help message
  -v, --version           Show version
```

### Examples

```bash
# Load and display a scene
./ray --scene ../scenes/showcase/demo.scene

# Render scene to image (headless mode)
./ray --scene ../scenes/showcase/demo.scene --screenshot output.png --frames 200

# Debug mode with validation layers
./ray --scene ../scenes/showcase/demo.scene --debug

# Interactive mode with screenshot option
./ray --scene ../scenes/showcase/demo.scene --screenshot output.png --no-exit
```

### Interactive Controls

- **Left-click** selects a physics body. Drag it while running or paused.
- **Middle-drag** or dragging empty space with the left button orbits the camera.
- **Shift+middle-drag** pans parallel to the screen.
- **Right-drag** pans across the XZ plane.
- **Ctrl+right-drag** moves the camera up or down along the Y axis.
- **Scroll wheel**: Zoom in/out
- **Ctrl+Shift+P** saves a timestamped screenshot
- **Esc**: Quit application

## Scene Files

Scenes are defined using S-expressions. Here's a minimal example:

```lisp
; Define materials
(material red (type metal) (rgb 0.9 0.2 0.2) (roughness 0.05))
(material glass (type glass) (rgb 0.95 0.95 0.95) (ior 1.5))

; Add primitives
(shape (sphere (at 0 1 0) (r 1.0)) red)
(shape (box (at 3 1 0) (half 0.8 0.8 0.8)) glass)

; CSG operations
(shape (subtract
         (sphere (at -3 1 0) (r 1.2))
         (box (at -3 1 0) (half 0.6 1.5 0.6)))
       red)

; Bezier patch instances (Utah teapot)
(include "assets/teapot-patches.scene")
(instance teapot (at 0 0 -5) (scale 0.5) (rotate 0 45 0) glass)
```

See [docs/scene-format.md](docs/scene-format.md) for complete syntax reference.

## Project Structure

```
raydemo/
├── src/
│   ├── core/                   # Core rendering library (header-only)
│   │   ├── types.h            # Vec3, math utilities
│   │   ├── scene.h            # Scene container (legacy)
│   │   ├── materials.h        # Material types
│   │   └── renderer.h/cpp     # Vulkan renderer
│   │
│   ├── parametric/            # Parametric primitives library
│   │   ├── types.h            # Shared types (Vec3, AABB, Ray)
│   │   ├── bezier/            # Bezier patch implementation
│   │   │   ├── patch.h        # Patch data structure
│   │   │   ├── subdivision.h # De Casteljau subdivision
│   │   │   ├── bvh.h          # BVH acceleration
│   │   │   └── instance.h     # Transform instances
│   │   ├── csg/               # CSG tree data structures
│   │   │   └── csg.h          # CSGScene, CSGNode, CSGPrimitive
│   │   ├── materials/         # Material library
│   │   │   └── material.h     # MaterialLibrary
│   │   └── scene/             # Scene loader
│   │       ├── sexp.h         # S-expression parser
│   │       └── scene_loader.h # .scene file loader
│   │
│   └── apps/                  # Applications
│       ├── ray/               # Main ray tracer
│       │   ├── main.cpp       # Entry point
│       │   └── ray_renderer.cpp
│       └── scenecheck/        # Scene file validator
│           └── main.cpp
│
├── shaders/
│   ├── ray.comp              # Main compute shader
│   └── includes/
│       ├── bezier.glsl       # Bezier intersection (Newton-Raphson)
│       ├── csg.glsl          # CSG tree traversal
│       ├── sdf.glsl          # Signed distance functions
│       ├── materials.glsl    # Material scattering
│       ├── geometry.glsl     # Ray-primitive intersections
│       ├── noise.glsl        # Procedural noise
│       └── random.glsl       # RNG (PCG)
│
├── scenes/                    # Example scene files
│   ├── showcase/ optics/ materials/ physics/ tests/
│   ├── lib/                   # Shared scene declarations
│   └── assets/                # Meshes and patch data
│
└── docs/
    ├── architecture.md       # Code structure overview
    ├── scene-format.md       # Scene file syntax reference
    ├── materials.md          # Material system guide
    └── adr/                  # Architecture Decision Records
```

## Documentation

- [Architecture Guide](docs/architecture.md) - Code structure and data flow
- [Scene Format Reference](docs/scene-format.md) - Complete .scene file syntax
- [Materials Guide](docs/materials.md) - Material types and properties
- [ADRs](docs/adr/) - Architecture Decision Records

## CLI Tools

### scenecheck

Validates scene files and reports statistics:

```bash
./scenecheck ../scenes/showcase/demo.scene
```

Output:
```
Scene loaded successfully!
Primitives: 45
CSG nodes: 92
Materials: 6
Patch groups: 1 (teapot: 32 patches)
Instances: 2
```

## Technical Details

- **Compute shader based**: Vulkan mode requires VK_KHR_ray_query and acceleration structures
- **Newton-Raphson intersection**: Direct ray-Bezier intersection without tessellation
- **De Casteljau subdivision**: CPU-side patch subdivision for BVH acceleration
- **SDF-based CSG**: Smooth boolean operations using signed distance fields
- **Progressive accumulation**: Multi-sample anti-aliasing with temporal accumulation

## Contributing

This is a personal research project. Issues and pull requests welcome.

## License

MIT License - see LICENSE file for details.

## References

- [ADR-007: SDF-based CSG](docs/adr/ADR-007-sdf-based-csg.md)
- [ADR-008: Parametric Primitives Library](docs/adr/ADR-008-parametric-primitives-library.md)
- Kajiya 1982: Ray Tracing Parametric Patches
- Inigo Quilez: SDF functions and CSG operations

## Acknowledgments

- **Utah Teapot**: Original model by Martin Newell (1975)
- **S-Expression Parser**: Custom implementation for scene format
