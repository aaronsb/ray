# How Ray renders a scene

Ray has two applications. `ray` owns the Qt workspace, simulation and
Vulkan viewer. `scenecheck` uses the same scene loader from the command
line. Start with the [light field guide](light-field.md) for the visual
effects or the [feature matrix](feature-matrix.md) for limitations.

## From source to viewer

| Stage | Code | Responsibility |
| --- | --- | --- |
| Startup | [main.cpp](../src/apps/ray/main.cpp) | Parse the command line, select a scene, create the Vulkan instance and configure device features |
| Editing | [workspace.cpp](../src/apps/ray/workspace.cpp), [scene_editor.cpp](../src/apps/ray/scene_editor.cpp), [scene_graph.cpp](../src/apps/ray/scene_graph.cpp) | Manage documents and navigation, expose includes and relationships |
| Session | [scene_session.cpp](../src/apps/ray/scene_session.cpp) | Preview the root with open buffers, apply control values, route commands and replace the viewer on a successful load |
| Parsing | [sexp.h](../src/parametric/scene/sexp.h), [scene_loader.h](../src/parametric/scene/scene_loader.h) | Parse S-expressions, resolve includes and names, evaluate expressions and construct `SceneData` |
| Motion | [scene_track.h](../src/parametric/scene/scene_track.h), [physics.cpp](../src/apps/ray/physics.cpp) | Sample authored channels and advance the Bullet world |
| Rendering | [ray_renderer.cpp](../src/apps/ray/ray_renderer.cpp) | Prepare geometry, own device resources, record commands and schedule further frames |

The editor embeds a `RayWindow` in a widget container. The direct viewer and
screenshot path show the same `QVulkanWindow` on its own. Preview reads the
current source, including unsaved dependency tabs. Check runs validation
without replacing the live viewer. A failed parse preserves the current
preview. Applying a new scene creates fresh renderer state.

## Geometry

Analytic shapes are CSG trees. The CPU builds a BVH over roots. The camera
shader evaluates ray intervals for the primitives, combines them with
Boolean operations and picks a boundary. A floor is a separate infinite
plane. See [CSG data](../src/parametric/csg/csg.h) and the
[interval routines](../shaders/includes/csg.glsl).

OBJ faces and tessellated Bézier patches use the same indexed triangles.
Ray builds one Vulkan bottom-level acceleration structure per local mesh.
Both [camera and photon rays](../shaders/includes/mesh.glsl) use the same
ray query and interpolate normals from the hit triangle’s barycentric
coordinates. Transforming rays into local space leaves the structure
unchanged when a body moves, rotates or scales.

The shared top-level structure reserves mask bit zero for analytic photon
queries. The other seven bits select mesh assets. With more than seven
assets, the shader checks each candidate’s instance index before accepting
it. The photon pass tests primitive bounding boxes and individual analytic
surfaces. The camera still evaluates the full CSG expression.

## One displayed frame

1. `startNextFrame` advances simulation and tracks, handles camera motion
   and checks the completed frame slot for pending work.
2. `recordComputeCommands` uploads changed instances. In general scenes
   `recordCausticsPass` updates the receiver map before camera shading.
   [caustics.comp](../shaders/caustics.comp) traces and deposits light sheets.
   For retained area sources, it also queues isolated landings and dispatches
   [reverse checks](../shaders/includes/reverse.glsl) before deposition.
3. `recordField` clears invalid estimates or dispatches the last frame’s
   requests indirectly. The first three words of storage binding 13 form
   a `VkDispatchIndirectCommand`. The GPU resets queue counters before
   the display pass appends the next requests. In general scenes,
   mesh changes first trigger a GPU pass that carries unaffected
   [reflection paths](light-field.md#which-reflections-can-survive-a-scene-change)
   into the new pose. A separate dispatch updates [rough metal collectors](light-field.md#rough-metal-collectors)
   against the current meshes and can request diffuse work along those rays.
4. The display pass covers the viewport in 16 × 16 workgroups and writes
   an RGBA8 storage image. [ray.comp](../shaders/ray.comp) handles general
   visibility. On full frames with an open lens, the GPU marks silhouettes,
   [gathers defocused light](light-field.md#focus-and-depth-of-field) and
   indirectly dispatches the remaining physical pupil samples.
   Complete pinhole views with dispersive glass reuse the lens records for
   [a separate color gather](light-field.md#a-glint-and-a-colored-edge).
   [room.comp](../shaders/room.comp) handles the specific
   cutaway matched by [LightField::supportsRoom](../src/apps/ray/light_field.h).
   The room also runs chart updates and a background sweep.
5. A barrier makes compute writes visible to transfer and fragment work.
   Ray copies the next job counts into a host-visible slot. The
   [vertex](../shaders/present_vertex.vert) and
   [fragment](../shaders/present_color.frag) shaders draw a full-screen
   triangle in Qt’s default render pass. The screenshot path reads the
   completed display image.
6. Qt presents the frame. Active motion, capture, unfinished lighting or
   simulation can request another update. The scheduler reads the count
   only after Qt fences that slot for reuse.

## CPU and shader contracts

| Data | CPU side | GPU side |
| --- | --- | --- |
| Camera, scene counts and field flags | [ray_renderer.h](../src/apps/ray/ray_renderer.h) and the camera upload | [scene_buffers.glsl](../shaders/includes/scene_buffers.glsl) |
| Materials | [material.h](../src/parametric/materials/material.h) | [surface_material.glsl](../shaders/includes/surface_material.glsl) |
| Queue, estimates and anchors | [light_field.h](../src/apps/ray/light_field.h) | [cache.glsl](../shaders/includes/field/cache.glsl) |
| Receiver hash and cell size | `causticSpecialization` in the renderer | [spatial_hash.glsl](../shaders/includes/spatial_hash.glsl) shared by deposition and lookup |

Both display layouts have an image at binding 0 and storage buffers at 1–15.
Binding 5 holds the previous camera pose, optical settings, mesh pose
number, world grid transform and changed mesh cells. General
scenes also bind the acceleration structure at 16 and the
[lens buffer](../shaders/includes/field/lens.glsl) at 17. Its 20-byte
header starts with an indirect dispatch command. Each pixel has a 16-byte
record. With an open pupil the work words hold one mask per 32 horizontal
pixels followed by the pixel queue. Each row therefore needs an extra
record for every 32 pixels.

For a complete pinhole view with dispersive glass, bit 8 of the display
flags enables the color gather. The 80-byte material record supplies
the IOR offset to both camera and photon shaders. Pass 7 reads the lens
records as transmitted RGB, front reflection RGB, a 16-bit surface ID and
two signed displacement bytes. Separate mesh and analytic ID ranges
prevent a gather from pulling color across an object silhouette.
This pass and the pupil passes 4–6 are mutually exclusive.

Ray reserves this space at viewport creation for live aperture changes.
If it exceeds the device storage buffer range, Ray uses physical lens
sampling directly and skips camera-side fringing. The photon pipeline
uses a separate descriptor layout. The [display schedule](light-field.md#dense-mesh-display)
refreshes the whole output image on a pose change.

In the photon layout, binding 10 holds the 48-byte forward vertices.
Binding 12 holds a 32-byte `ReceiverGuide` per allocated vertex for
bounded area projectors. The GPU stores a direction and surface ID, a
64-bit dependency mask, four signed offset components and a word for
votes and flags. Only the owner of a slot writes it. Binding 13 uses the
same allocation as the sun’s mesh sheet at binding 11. Projectors use
it as a dispatch command, a request count and one 32-bit index per possible
request. No frame needs both layouts of that allocation.

Specialization constant 1 selects forward work (0), the projector solve (1)
or the sunlit mesh triangle pass (2). Only the relevant reverse pipeline
is built. Under sunlight, binding 11 holds the per-instance mesh vertices.
The triangle pass can sample the interior and verify a displaced landing
directly, without an indirect queue. The sun axis and cosine of its angular
radius occupy the unused source position and radius slots. Field flag 512
selects per-channel normalization for interleaved solar passes.

For projectors, the forward pass prepares an indirect command.
Mode 2 of the forward pipeline compacts requests. A barrier makes the
command visible to the indirect stage and the indices visible to compute.
Each group solves up to 256 requests. Another barrier publishes the results
before spectral deposition. A camera-only frame can skip this whole sequence.
At the pendant defaults, forward sheets occupy 88.9 MiB, guides 59.3 MiB
and the request buffer 7.4 MiB. Storage is dense even when work is sparse.

The general diffuse field occupies about 6 MiB for 65,536 measurements,
anchors and pending replacements plus a small queue. Directional reflection
collectors and their [three priority queues](light-field.md#which-reflections-update-first)
add about 8.9 MiB. Their 131,072 path masks add 8 MiB. Scenes with
active photon work also allocate a 64 MiB receiver hash with a 160-byte
header for the grid transform and two generations of photon coverage.
The room has a separate chart layout. These sizes cover individual components. Mesh data, acceleration structures,
photon sheets, display resources and staging allocations add to the total.

## Changing the renderer

- For a material, update the loader and CPU layout, shader evaluation,
  inspector output and relevant photon behavior. Test both analytic and
  mesh examples. The [materials guide](materials.md) lists differences.
- For a new scene form, check the parser, editor relationships, variable
  substitution, animation restrictions and validation of alternatives.
- For a cache layout change, update the CPU byte counts, shader buffers,
  clear ranges and binary readers in [the GPU test](../tests/light_field.py).
  Include a moving scene so stale reuse is observable.
- For a new shader, add it to `SHADERS` in [CMakeLists.txt](../CMakeLists.txt).
  Output files use the source basename. Keep basenames distinct.

## Build and verification

The CMake targets `ray_scene` and `raycore` supply interface dependencies.
`ray_physics` links Bullet. `ray` depends on the shader target.
`scenecheck` uses Qt Core and the scene headers. The default build type
is `RelWithDebInfo` for single-configuration builds.

```sh
cmake -S . -B build
cmake --build build --parallel
ctest --test-dir build --output-on-failure
python3 tests/light_field.py
python3 tests/images.py  # requires Pillow
```

CTest discovers playable scene files, excludes library data and runs the
[offscreen runtime suite](../tests/scene_runtime.cpp). With `spirv-val`
available it also validates the compiled modules. The Python suite needs a
working display, compatible GPU and validation layers. Passing scene
validation alone says nothing about image quality.

The [decision records](adr/README.md) preserve earlier architecture and
experiments. Use this page and the linked code for the current pipeline.
