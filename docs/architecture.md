# How Ray renders a scene

Ray has two applications. `ray` is a small program on a library, `rbc`, that
owns the Qt workspace, simulation and Vulkan viewer. `scenecheck` uses the same scene loader from the command
line. Start with the [light field guide](light-field.md) for the visual
effects or the [feature matrix](feature-matrix.md) for limitations.
[How Ray draws a frame](how-it-works.md) explains the engine with diagrams
and times. This page is about the program around it and its buffers.

## Engine and application

Ray's Bouncy Castle (RBC) can load and trace an authored scene directly.
The [library](library.md) exposes a view, text or file input and commands.
`./play showcase/basic` opens analytic shapes, metal and glass alongside the tessellated Newell teapot.
The same file works with `./build/ray --view --scene scenes/showcase/basic.scene`.
Keep these paths usable without Splativerse, its graph, a body, a geographic origin or a network service for world data.

[The engine boundary](https://github.com/splativerse/ray/issues/97) assigns world semantics to the application.
In Splativerse, Bodies supplies planetary facts and coordinates. The application resolves named assets and asks modules for the contents of a region at the required scale.
Ray handles local transforms, primitives, meshes, splats, materials, lights, visibility, tracing and resource budgets.
A provider for a curved habitat could submit the same local geometry as a provider for a planetary surface.
Neither requires a new engine primitive.

The present viewer still has a built-in landscape path.
The scene loader recognizes planet forms, `LiveLand` selects tiles, and the camera and shaders use landscape assumptions.
Moving those responsibilities behind a general request for a box, detail level and estimated cost is ongoing work.
There is no general streaming callback in the public library yet.

When changing that boundary, check a standalone scene for primary hits, shadows, reflections and refraction alongside a landscape.
Compare GPU time at the same resolution and settings. A scene with no world provider should do no graph traversal.

## From source to viewer

| Stage | Code | Responsibility |
| --- | --- | --- |
| Startup | [main.cpp](../src/apps/ray/main.cpp) | Parse the command line and select a scene |
| Windows | [viewer.cpp](../src/apps/ray/viewer.cpp) | Create the Vulkan instance, configure device features, host a direct view across scene changes and pass commands to its active renderer |
| Library | [rbc.h](../include/rbc/rbc.h), [view.cpp](../src/apps/ray/view.cpp) | Show a scene inside another program, see [Ray as a library](library.md) |
| Editing | [workspace.cpp](../src/apps/ray/workspace.cpp), [scene_editor.cpp](../src/apps/ray/scene_editor.cpp), [scene_graph.cpp](../src/apps/ray/scene_graph.cpp) | Manage documents and navigation, expose includes and relationships |
| Session | [scene_session.cpp](../src/apps/ray/scene_session.cpp) | Preview the root with open buffers, apply control values, route commands and commit a parsed scene to the active view |
| Parsing | [sexp.h](../src/parametric/scene/sexp.h), [scene_loader.h](../src/parametric/scene/scene_loader.h) | Parse S-expressions, resolve includes and names, evaluate expressions and construct `SceneData` |
| Motion | [scene_track.h](../src/parametric/scene/scene_track.h), [physics.cpp](../src/apps/ray/physics.cpp) | Sample authored channels and advance the Bullet world |
| Landscape | [land.h](../src/parametric/land/land.h) | Make ground, plants and distant forest of any tile from a seed |
| Planet | [planet.h](../src/parametric/land/planet.h), [landforms.h](../src/parametric/land/landforms.h), [weather.h](../src/parametric/land/weather.h), [high_clouds.h](../src/parametric/land/high_clouds.h) | The same for a ball as big as the Earth, with continents and a sea, and its clouds and storms |
| Climate | [climate.h](../src/parametric/land/climate.h), [world_map.h](../src/parametric/land/world_map.h) | Warmth and rain of a place by a simple rule, or from a file that another tool wrote. The viewer does not use it yet, and [worldmap](../tools/worldmap/README.md) draws it |
| Live landscape | [live_land.cpp](../src/apps/ray/live_land.cpp) | Choose tiles around the camera, make them and bring them to the GPU |
| Tiles in memory | [tile_store.h](../src/apps/ray/tile_store.h), [residency.h](../src/apps/ray/residency.h) | Run the threads that make tiles, and decide which tiles stay in video and system memory |
| Rendering | [ray_renderer.cpp](../src/apps/ray/ray_renderer.cpp) | Prepare geometry, own device resources, record commands and schedule further frames |
| Commands | [commands.cpp](../src/apps/ray/commands.cpp) | One table of all commands and keys, for the checks, key presses, control labels, help and the [documentation](scene-controls.md#commands-and-keys) |
| Figures | [stats.h](../src/apps/ray/stats.h), [frame_stats.cpp](../src/apps/ray/frame_stats.cpp) | Collect counts and times, and turn them into text |
| Terminal | [console.cpp](../src/apps/ray/console.cpp), [terminal.h](../src/apps/ray/terminal.h) | Keep figures, keys and a prompt below the messages, and restore the terminal |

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

The [root BVH](../src/parametric/csg/csg_bvh.h) stores nodes in preorder.
On a hit the camera and lens queries advance to the first child. On a miss
a branch gives the index past both subtrees. This avoids a traversal stack.
Vulkan specialization constants let the driver omit Boolean interval stacks
for scenes with only primitive roots and omit mesh traversal for scenes
without mesh assets. A dispenser with no live bodies still has mesh assets.

On one RX 7900 XTX with RADV at 800 × 600, the Cornell viewer went from
894 to 280 MiB resident VRAM and the dragon from 1,019 to 444 MiB. These
are per-client amdgpu fdinfo samples after 12 frames, including driver
allocations. The compiler reported a drop in Cornell scratch size from
270,592 to 60,928 bytes. In separate 96-frame runs the average GPU time
fell from 9.8 to 3.0 ms for Cornell and from 50.9 to 34.1 ms for the dragon.
Resolution, scene topology and driver compilation all affect these numbers.

Ray fingerprints compiled shaders during startup and opens a per-device
Vulkan pipeline cache while preparing the scene. The device budget limits
parallel compilation. Visible pipelines have priority. A new specialization
can still require a long driver compile. After half a second the window
shows a clock drawn with rectangles. Those frames do not count for
`--frames`. Scene commands wait for the first picture.

The device stays alive until compiler and cache workers finish. See
[shader preparation](shader-startup.md) for the cache key, writer
lifetime, memory thresholds and when Ray can release optional passes.

### Sharing pipelines across views

Scene data changes more often than the code that reads it. The atmospheric
density, sky ratio, reference sunlight and ground visibility now occupy
the last 32 bytes of the canopy header. The GPU sees them beside the tables
for that scene. The header layout is shared by [WorldTree](../src/apps/ray/world_tree.h)
and [the landscape shader](../shaders/includes/field/landscape.glsl).
Body updates still stop at the end of the body groups. The start of the
cells moves with the size of the complete header.

The Vulkan descriptor layout also affects reuse. A scene with distant
lights or objects reserves up to 16 sampled image descriptors for small
image sets, bounded by device limits. The first image is white. Unused
descriptors refer to the same view, so the extra slots need no duplicate
image storage. Larger sets and scenes without a distant sky keep their
actual counts. Keep the pool, layout and writes in agreement.

For a repeatable check, run the application's
[scene switch recording](https://github.com/splativerse/splativerse/blob/main/programs/README.md#record-scene-changes).
Check the descriptor counts in the shader log, then compare p8 and p4 on
the first visit and on return. The same layout lets the driver reuse
compatible work. A different shader, material path or topology can still
require a compile. Measure scene preparation separately from compilation
and presentation.

### Changing the scene in a direct view

`SceneSession` parses a requested scene before changing the view. A failed
parse leaves the current scene in place. A ready, exposed `--view` window
can keep its logical device, swapchain and live Vulkan pipeline cache. The
renderer for each scene owns its geometry, physics, acceleration structures,
descriptors, pipeline handles, light field and camera history.

```mermaid
flowchart TD
    A[Parse the scene] --> B{Valid?}
    B -->|No| C[Keep the current view]
    B -->|Yes| D{Direct view and device ready?}
    D -->|No| E[Create a new window and device]
    D -->|Yes| F[Drain the device before switching scenes]
    F --> G[At the next frame join workers and retire scene resources]
    G --> H[Transfer the live pipeline cache and valid output image]
    E --> I[Prepare the new renderer]
    H --> I
    I --> J[Submit first picture and resume commands]
```

Qt owns the [surface](../src/apps/ray/ray_renderer.cpp) for the life of
the window. While the destination prepares, the surface can show the last
RGBA image with a status strip. A resize invalidates that image. A new
device looks up the compatible disk snapshot again. The launcher, camera
stream and movie recorder need no knowledge of Vulkan handles. Only a
newly recorded scene frame can resume observer reports and movie sampling.

The editor, embedded library, command-line screenshot mode and unexposed
windows use replacement windows. Retaining a device still requires draining
submitted work. Scene loading and uploads can block the viewer thread.
See [diagnostic switches](shader-startup.md#cache-and-diagnostics) for
comparing these paths.

On a cold start of the planet the process peaked at 5.4 GB of system memory,
and at 4.9 GB when the driver knew the shaders.

| From the start to the first picture | One after the other | Side by side | Known shaders |
| --- | ---: | ---: | ---: |
| [Cornell box](../scenes/showcase/cornell.scene), RX 7900 XTX with RADV | 31 s | 20 s | 0.2 s |
| [Planet](../scenes/planet/planet.scene), the same card | 70 s | 47 s | 7 to 13 s |
| Cornell box, RTX 4060 Ti | 48 s | 53 s | 0.3 s |
| [Gem Spectrum](../scenes/optics/gem-spectrum.scene), the same card | 98 s | 68 s | 0.3 s |
| Planet, the same card | 121 s | 117 s | 14 to 18 s |
| [Box in the meadow](../scenes/planet/cornell-meadow.scene), the same card | 129 s | 96 s | 13 s |

These are single runs beside other work. Ray keeps no store
of its own. The driver's store has a limit, and shaders that fall out of it
are compiled again. Mesa takes `MESA_SHADER_CACHE_MAX_SIZE`, NVIDIA
`__GL_SHADER_DISK_CACHE_SIZE` in bytes.

The [Gaussian rendering pipeline](splats/pipeline.md) accepts one optional
3DGS PLY. The [splat pass](../src/apps/ray/splat.cpp) projects the capture
and combines it with native hits using depth. Reflected views and scheduled
local probes reuse that projection code. Bullet requests detailed contacts
along predicted trajectories. An optional registered mesh also receives
photons. The [exporter](splats/round-trip.md) uses the same primary hit
depth, normal, surface and material to resume camera paths with different
view directions at each new glass or metal hit. The [collector](../src/apps/ray/splat_sweep.h)
fits spherical harmonics and reprojects the footprint at later camera
stops to avoid duplicate shading. A separate sweep pass samples the sky once.

OBJ faces and tessellated Bézier patches use the same indexed triangles.
Ray builds one Vulkan bottom-level acceleration structure per local mesh.
Both [camera and photon rays](../shaders/includes/mesh.glsl) use the same
ray query and interpolate normals from the hit triangle’s barycentric
coordinates. Transforming rays into local space leaves the structure
unchanged when a body moves, rotates or scales.

The shared top-level structure reserves mask bit zero for analytic photon
queries and the optional world-space collision mesh. The other seven bits select mesh assets. With more than seven
assets, the shader checks each candidate’s instance index before accepting
it. The photon pass tests primitive bounding boxes and individual analytic
surfaces. The camera still evaluates the full CSG expression.

## Landscape tiles

The scene determines which tiles a view can request. A planet with
[`bare` ground](scene-format.md#bare-ground) keeps terrain and weather.
Ray omits the forest quadtree and slots for generated trees and grass.
The scene writer can omit the plant assets by selecting `planet/bare.inc`.
A groundless frame omits the entire tile store. These choices leave
authored meshes, lights and geometry available in each view.

A `land` or `planet` form in a scene turns on [LiveLand](../src/apps/ray/live_land.h). It takes tiles from a seed to the screen in these steps. The [planet page](planet.md) describes the result, and [How a land grows](how-land-grows.md) the reasons.

1. **Choose.** At the start of a frame, `LiveLand::update` walks quadtrees of ground, forest, clouds and high clouds and splits what would look too coarse from the camera. It asks [TileStore](../src/apps/ray/tile_store.h) for all tiles that the view needs, and the store puts missing ones on a list.
2. **Make.** Threads take the tile that looks largest. `LiveLand::make` calls [planet.cpp](../src/parametric/land/planet.cpp), or [land.cpp](../src/parametric/land/land.cpp) for a flat `land`, to make the ground and plants. On a planet, [weather.cpp](../src/parametric/land/weather.cpp) gives the clouds, and [high_clouds.cpp](../src/parametric/land/high_clouds.cpp) the sheets and storms of a named weather. Then [splat_levels.h](../src/apps/ray/splat_levels.h) merges Gaussians into coarser levels.
3. **Place.** At the start of the next frame, `TileStore::send` gives finished tiles a place, coarse ones first, for up to 3 ms. `LiveLand::place` copies them there. Each slot of ground has a bottom-level structure of its own, which the GPU builds again for a new tile. Trees and clouds close by are instances of models. Other tiles of forest and clouds go into one large buffer of Gaussians, in [pages](../src/apps/ray/tile_pages.h) of 256.
4. **Draw maps.** `LiveLand::refreshMaps` has a thread draw the shadows of plants, hills and clouds and the leaves over the ground. When the camera has gone far, the origin of the scene moves together with new maps.
5. **Pick.** `LevelPass::pick` in [splat.cpp](../src/apps/ray/splat.cpp) decides for each plant between triangles and a level of Gaussians, and [world_tree.cpp](../src/apps/ray/world_tree.cpp) builds one ray tree over the instances that rays need. [lamps.cpp](../src/apps/ray/lamps.cpp) writes the tree of lamps.
6. **Render.** Pass 35 of [ray.comp](../shaders/ray.comp) adds up the shade of the clouds along lines from the eye, pass 30 lights the air, pass 33 finds [which shader draws which block](how-it-works.md#three-shaders-share-one-picture), and the display pass traces ground and triangles. Passes 25 to 29 find, light and prepare the Gaussians in view, passes 31 and 32 send the shadow rays that were asked for, pass 34 restores the depth of dispersive glass, and the splat pass draws over the traced picture. For a land it first writes the traced depth into a depth buffer, so that the card drops hidden splats early, see [traced_depth.glsl](../shaders/includes/traced_depth.glsl). `RAY_COUNT_WRONG=1` counts frames in which that drops something that shows, and `RAY_COUNT_WRONG=planted` proves the count. The shaders are in [levels.glsl](../shaders/includes/field/levels.glsl), [landscape.glsl](../shaders/includes/field/landscape.glsl), [air.glsl](../shaders/includes/field/air.glsl), [shafts.glsl](../shaders/includes/field/shafts.glsl), [clouds.glsl](../shaders/includes/field/clouds.glsl) and [lamps.glsl](../shaders/includes/field/lamps.glsl).

### Low cover at an angle

Regional cover surveys use wavelet detail by default. Set
`RAY_COVER_WAVELETS=0` before launch to compare the earlier sheet shading. [The survey reducer](../src/apps/ray/canopy_survey.h)
takes two levels of Haar detail from each existing 8 × 8 grid of cover
fractions. Two three-bit magnitudes travel with each sheet in its spread
field. Merging averages each magnitude by optical area. Uniform blocks
share the same base octave with both residual gains set to zero. Disabling
wavelets restores the earlier shading across the whole survey. The fractions
are regional estimates. Individual roots still come from the placement provider.

When a fine tile has no grass slot, a cached grouping of its plants can
supply its share of the cover. If the parent survey is also visible, the
grouped plants fade out by the same distance ramp as individual plants.
The renderer skips the cached page once the survey covers the whole tile.
This handoff applies with either choice of shading.

Ray reduces each material separately for ordinary objects, grouped low
plants and survey sheets. The layer survives every merge in the existing
56-byte Gaussian record. The local light map records low plants in its
ground cover channel. They still cast shadows. Both the distant canopy
material and the filtered crown reflection map exclude low plants in
every representation. The visibility pass may overlap levels while the
light maps use a single cut through the hierarchy.

Each Gaussian supplies its own tangent plane and line-of-sight depth
variance. [The vertex shader](../shaders/splat_vertex.vert) uses these
to separate the upper and lower sample positions by viewing angle.
The projected area of a pixel determines the texture scale, with a lower
bound on the width for very elongated footprints. [The colour pass](../shaders/splat_color.frag)
blends adjacent octaves with unit sum of squared weights so independent
patterns retain their expected contrast at the handoff. Contrast then
decreases gradually as each pixel covers more ground. All octaves are
fixed to the planet with a common 65,536 m wrap.
The bands control contrast. The covariance also supplies a slope for
direct diffuse light. This approximation leaves coverage, cast shadows,
the mesh budget and the choice of geometry versus splats unchanged.

### Which tiles stay

[Residency](../src/apps/ray/residency.h) decides that, from keys and numbers alone. [TileStore](../src/apps/ray/tile_store.h) carries it out, and neither knows Qt or Vulkan.

- **Nothing is dropped because time has passed.** When room is needed, tiles that the view does not need go first, those out of use for longest before the others.
- **Places on the card come in five kinds:** slots for ground, for whole trees, for single clouds and for small plants, and pages of 256 Gaussians. A tile with pages also takes one of 4,096 anchors. A lack of one never drops another.
- **What the view needs stays,** and so do the coarsest tiles, which stand in for all others. `RAY_TILE_TRADE=1.5` is a trial: when a kind has no room left, a tile in view gives way to one that looks 1.5 times as large, and the coarser one around it shows instead. It comes back only when the sizes have changed by the square of that. With too little room this gives finer ground and far fewer tiles of clouds, so it stays off until somebody has compared the clouds in flight.
- **A place is used again** only when the card has finished the last frame that could read it.
- **When nearby plants change**, a worker prepares one replacement leaf while the current plants stay visible. Ray checks the tile generation and placement digest before reusing the resident slots. The frame log counts successful replacements under `leaf-updated`.
- **A tile that leaves the card** keeps its copy in system memory. It is made again only when that copy had to go too.
- **System memory** for tiles is a quarter of what is free on the machine, 8 GB at most. Ray looks about once a second, or every three seconds while it draws no frames, and gives memory back when other programs need it. This is a limit for tiles out of use and not for the whole. Tiles that the view needs are always made and always stay, or a machine with little free memory would show coarser land, and a picture for a file would wait forever. On a planet they take about 1.7 GB when every place on the card is in use. `RAY_LAND_MEMORY` sets the limit in megabytes instead. `--stats` shows both figures.

If the view needs more than fits, detail falls: coasts first, then the extra detail in the middle of the picture, then the reach of whole trees. When the middle has no extra detail left, the largest tiles that wait are refused, and the coarser one around them stays.

A window that has just opened stops waiting after 0.6 seconds and shows the tiles it has. A run with `--screenshot` waits for all of them in its first frame, and not for tiles that a moving camera needs later.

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

Pictures on surfaces are sampled images in one array at binding 36, with the sampler at 37. The table at 18 tells which of them a material uses. [texture_blocks.h](../src/apps/ray/texture_blocks.h) makes the mip levels and compresses them while a scene loads, colors as BC7 and ordinary masks as BC4. An optional [16-bit sheet](scene-format.md#optical-depth-maps) uses uncompressed R16. [image_textures.cpp](../src/apps/ray/image_textures.cpp) distinguishes the two sheet encodings even when they share a filename. A lookup passes the ellipse that the ray covers on the surface, so the sampler picks the right mip level and filters anisotropically on walls at a flat angle. The [texture test](../tests/texture.cpp) runs that part of the shader on the processor against many rays.

For a complete pinhole view with dispersive glass, bit 8 of the display
flags enables the color gather. The 80-byte material record supplies
the IOR offset to both camera and photon shaders. Pass 7 reads the lens
records as transmitted RGB, front reflection RGB, a 16-bit surface ID and
two signed displacement bytes. Separate mesh and analytic ID ranges
prevent a gather from pulling color across an object silhouette.
This pass and the pupil passes 4–6 are mutually exclusive. On a landscape
the records also hold the depth that Gaussians are compared with. Pass 0
keeps a copy in the second plane, and pass 34 puts it back after the
gather. Without storage for that plane, a landscape skips the gather.

The [directional pinhole cache](../shaders/includes/field/optics.glsl)
occupies an optional tail of binding 13. Flag 2048 enables lookup, and
4096 permits nearby angular matches during navigation. Each of 65,536
buckets holds eight 64-byte records. The camera pass atomically claims
destinations and stages up to 65,536 freshly traced paths. Pass 10 follows
a compute barrier and publishes each destination once. The claims, slot
indices and records occupy 38.25 MiB. General field dumps include the four
counters after the rough reflection masks and omit the large table.

For [settled antialiasing](light-field.md#settled-antialiasing), flag 1024 enables
a second 16-byte record per pixel and 32,768 work slots after the two
planes. The second plane holds the half-precision mean and weight, the
attempt count and either a packed direction or a rough surface ID. Pass 8 compares neighbors and
builds an indirect command. Pass 9 adds one ray per selected pixel before
pass 7 reads the estimates. The fenced feedback slot gains a third word
for pending camera work. A reset clears both planes before a new estimate
starts, including pixels that a sliced display has yet to refresh.

Ray reserves this space at viewport creation for live aperture changes.
If the extra plane would exceed the storage buffer range, it retains the
ordinary lens buffer when that fits.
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

The general diffuse field occupies about 24 MiB for 262,144 measurements,
anchors and pending replacements plus a small queue. The
[shadow cache](light-field.md#shadows-of-many-lamps) at binding 23 takes 17 MiB. Passes 22, 23
and 24 list, test and merge its cells before each display pass. Directional reflection
collectors and their [three priority queues](light-field.md#which-reflections-update-first)
add about 8.9 MiB. Their 131,072 path masks add 8 MiB. The
optional sharp reflection and glass cache adds 38.25 MiB. Scenes with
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
`ray_physics` links Bullet, and `ray_fall` links Jolt for bodies on a land. `ray` depends on the shader target.
`scenecheck` uses Qt Core and the scene headers. The default build type
is `RelWithDebInfo` for single-configuration builds.

```sh
cmake -S . -B build
cmake --build build --parallel
ctest --test-dir build --output-on-failure
python3 tests/light_field.py
python3 tests/images.py  # requires Pillow
python3 tests/land.py    # requires Pillow, shapes on a planet
python3 tests/distant.py # requires Pillow, balls and lights beyond the planet
python3 tests/bodies.py  # requires Pillow and NumPy, bodies on a land
python3 tests/lake.py    # requires Pillow, what lakes mirror
```

CTest discovers playable scene files, excludes library data and runs the
[offscreen runtime suite](../tests/scene_runtime.cpp). With `spirv-val`
available it also validates the compiled modules. The Python suite needs a
working display, compatible GPU and validation layers. Passing scene
validation alone says nothing about image quality.

The [decision records](adr/README.md) preserve earlier architecture and
experiments. Use this page and the linked code for the current pipeline.
