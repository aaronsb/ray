# What converges in Ray?

For a visual introduction, start with [Rays and splats](rays-and-splats.md)
or [download the seven-page PDF](rays-and-splats.pdf). [How light gathers](how-light-gathers.md)
gives an overview of all caches of light, also on a land.

![A narrow spectrum and individual sparks behind the diamond pendant](media/pendant-guided.png)

Watch the plaster behind the [swinging pendant](../scenes/physics/pendant.scene).
It changes slowly as light bounces off the walls. A spark crossing that same
patch of plaster can change direction in one frame. Look through a facet
and a small camera motion can change the entire view.

What another frame improves depends on which kind of light you see.

| Signal | What Ray keeps | What a new frame can improve |
| --- | --- | --- |
| Diffuse bounce | Incident RGB, variance, count and a surface location | Coverage and statistical error wherever the queue sends work |
| Rough metal | Directional reflection estimates on visible surface patches | Up to 128 reflected rays per collector |
| Concentrated reflected or refracted light | Receiver flux, retained projector paths and reverse guides when they fit | Sun and room sampling, or the response to moving optics |
| View through glass or a mirror | Directional estimates of both branches at the first hit | Reuse nearby paths during navigation, refresh stale estimates and refine pixel coverage at rest |

Here **light field** means the collection of lighting measurements that
Ray can query from different views. The general cache stores diffuse
irradiance, rough reflection estimates and directional pinhole paths.
Ray still intersects the scene to find the visible surface. It gathers
nearby measurements there using Gaussian weights. Only the special
[projection room](#the-projection-room) has closed-form visibility and
charts for the whole enclosure.

A [Gaussian PLY](splats/pipeline.md) supplies another source of radiance.
Ray projects its existing colors for the camera, a mirror or a local probe.
The live collectors continue to refine native lighting. A capture keeps its
original coefficients until you [export a new dataset](splats/round-trip.md).

This page is about rooms and single objects. A landscape is too large for these measurements, so its ground and plants use maps of their shadows and [cached rays to the sun and to lamps](planet.md#light). Solids and meshes that a scene brings to a land keep the patches described here.

## Try it in the viewer

```sh
./build/ray --view --scene scenes/physics/pendant.scene
./build/ray --view --scene scenes/physics/pendant-tour.scene
./build/ray --view --scene scenes/showcase/radiance-field.scene
```

- **F8** shows coverage. Blue means missing, amber means refining, green
  means the error test passed and pink means the sample budget ran out.
  Colors blend where several measurements contribute.
- **F9** shows indirect lighting at six times its normal strength. The
  optical paths still run, so the colors of the gems remain visible.
- Orbit to expose a new area, then return. Valid surface measurements
  survive the trip. The tour combines a wider swing with a moving camera.

## How much radiosity does Ray compute?

[![Colored side walls light two white blocks in shadow](media/radiosity.png)](media/radiosity.png)

In [radiosity.scene](../scenes/showcase/radiosity.scene) a white square
panel lights the walls. Light scattered by the walls reaches the blocks.
Ray estimates this one diffuse bounce. It does not iterate the result
through another round of diffuse reflections. Change **walls** to
**reversed** or **neutral** to [see the effect](gallery.md#where-the-color-comes-from).

Each collector stays at its surface point. For a new batch Ray jitters
32 stratified directions over the cosine-weighted hemisphere and rotates
the pattern. The seed depends on the collector and batch. Pixels reuse
the resulting mean, so holding the camera still can reduce sampling noise.
Extra directions cannot help a location with no usable collector.

| Shared cells near a corner | Separate cells on each face |
| --- | --- |
| ![Missing light at a rotated edge](media/neutral-before.png) | ![Continuous light up to the edge](media/neutral-after.png) |

These 400-frame **F9** tests used a neutral box and a point light before
the switch to the square panel. Two sides of the tall block could occupy
one cell. The normal check rejected light from the other face, leaving
black gaps. Ray now indexes simple boxes in each face’s own plane.
The stored positions, sampling directions and distance weights still use
world space. The two faces can converge independently.

## Why the floor used to fill with circles

| Earlier reconstruction at frame 10 | Current reconstruction at frame 10 |
| --- | --- |
| ![Separate islands of light with hard borders on the floor](media/pendant-sparse-before.png) | ![A continuous floor estimate beneath the gems](media/pendant-sparse-after.png) |

Both captures isolate the indirect term and used 1,728 batches. The earlier
run measured 133 floor locations. The revised run reached 283. GPU scheduling
affects the exact counts. Some gaps remain in the first few frames.

A Gaussian can produce a hard border. Suppose a single nearby observation
has color `L` and weight `w`. Normalizing the sum gives `wL / w = L` at
every nonzero weight. At the edge of the search radius the contribution
suddenly vanishes.

[Surface reconstruction](../shaders/includes/field/surfaces.glsl) now uses
the total weight as evidence of coverage. With little support it fades
between ambient light and a broad estimate. A narrower estimate gains
weight as neighboring observations accumulate their first six batches.
Both footprints taper at the search boundary. This works when the camera
reveals a new surface midway through a run.

The other problem was scheduling. A ray through a gem could request a
location before a direct view of the floor did. The first request claimed
that location for the frame, leaving visible work in the lowest priority
queue. Each slot now gets a turn reserved for direct views every other
frame. The shader permutes 16 × 16 display tiles to spread early requests
across the view. The pixel positions stay fixed.

## How the next batch is chosen

1. **Locate the receiver.** The general renderer hashes a surface ID and
   a 0.24-unit cell into 262,144 slots. A box also keys by face. It checks the actual cell,
   surface, normal and distance to the tangent plane on lookup. A gather
   considers up to 25 cells on a box face or axis-aligned plane and up to 27 elsewhere.
   An occupied slot can be reclaimed by a primary view after four absent
   frames or a full display sweep, whichever takes longer.
   A cell can hold several faces of a column, step or ledge. A face that
   finds its slot taken uses a second one, chosen by its direction and
   plane, and a lookup tries that slot when the first holds another face.
   A gap remains only where both slots are taken.
2. **Request work.** One frame stamp coalesces requests for the same
   slot. The [GPU queue](../shaders/includes/field/cache.glsl) serves visible
   holes, urgent refinements, slower refinements and secondary paths in that
   order. Projected size, estimated error and displacement between camera
   poses determine how often an unfinished visible patch gets another turn.
   A camera translation generally moves nearby surfaces farther in pixels.
3. **Measure on the next frame.** An indirect dispatch consumes up to 768
   requests, eight in each workgroup. A general batch traces 32 stratified
   cosine-weighted directions for one diffuse bounce, so eight batches fill
   the 256 lanes of a group. The projection room takes 256 directions for a
   patch and up to 192 patches in a frame. In the general field, a group with
   a single patch would leave 224 lanes waiting for the other 32. In a church
   with 42,000 patches in view, [eight in a group](media/packed-patches.jpg)
   raised the batches of a patch after 20 seconds from 3 to 17, in the same
   time for each frame.
   Analytic surfaces, the floor and fixed meshes contribute. A miss
   contributes ambient light. Every mesh can receive the result.
   In a scene with physics the bounce ray and its shadow test skip
   all meshes. Elsewhere they skip only a mesh that a track, a command or
   auto-spin has moved. A moving one would leave a permanent shadow.
   When tracks move only lights, old measurements stay and newer ones
   replace them step by step, so bounced light trails a moving lamp a little.
   Each patch keeps the frame it was last measured in. Once the lights rest,
   every patch measured before that starts over.
   A track that moves any other shape still clears the field each frame.
   The projector has its own transport pass.
4. **Decide when to stop.** With `N` samples, Ray estimates error as
   `sqrt(max(0, E[|L|²] − |E[L]|²) / (N − 1))`. After six batches it can
   settle below `0.002 + 0.025 × |mean|`. The hard limit is 32 batches.
   A rare bright path can escape this estimate.

The GPU sizes the diffuse dispatch. The CPU reads the diffuse and reflection
job counts when Qt reuses a completed frame slot. Eligible requests can be staggered over
one, two or four frames. Five empty sweeps allow a full cycle and a chance
to reclaim a slot. Once photon work finishes, a stationary view can idle.
Playback, simulation, motion and pending screenshots can still request frames.

## Shadows of many lamps

Traced for every pixel, a glowing sphere needs four shadow rays, or 16 in the soft edge of a shadow. Sixteen lamps then cost most of a frame. The [shadow cache](../shaders/includes/field/shadows.glsl) shares that work between pixels and frames.

1. **Find a cell.** A cell is a small cube of space for surfaces facing one way. It spans 8 to 16 pixels at any distance, and there is room for 262,144 of them. Cells outside the view stay for 1,200 frames without costing any rays.
2. **Test the lamps.** Before a frame is drawn, each cell in view sends one ray to every lamp, from a point that a pixel just shaded. A lamp that stands still is tested 64 times and then once every 16 frames, until it or a shape moves.
3. **Merge with the neighbors.** A cell joins its results with those of the cells around it. If all of them saw a lamp, or none did, the pixels use that result.
4. **Trace the edges.** Where the results differ, a shadow edge is near. Those lamps share up to 16 rays per pixel, spread by how much light each one could add. The limit holds for any number of lamps.

Each pixel still works out its own light from the shape and distance of the lamp. Only the visibility of the lamp is shared, so textures and outlines stay sharp. Point lights use the same path. The sun, spotlights and glowing panels do not. The first 32 lamps have cells, and later ones go straight to step 4.

A shadow thinner than a cell can be missing until a test ray meets it. Soft edges show slightly more grain than with full tracing. Press **F4** to compare the two. Exports and `--screenshot` always trace every lamp for every pixel, while **Ctrl+Shift+P** saves the view as shown. The title of a separate viewer window counts the cells in use.

`python3 tests/lamp_shadows.py` moves lamps along a track and compares both methods at the same moments. It also checks light sent on by a mirror and the width of soft edges.

## Sunlight on grouped splats

A Gaussian can straddle a sharp shadow. Ray uses the same point on its
visible side for the shadow map and the immediate tests against authored
geometry and moving bodies. Picking a different point every frame makes
the whole splat flash. Nearby rays that enter the sun queue still sample
different parts of the Gaussian because the cache averages their results.

To check this, fly toward a low-sun view and hold still. Repeat with
`RAY_SMOOTH=0` to expose the individual samples. Compare three distinct
renderer frames at the same pose. Count pixels that get brighter and
then darker, or the reverse, by at least five gray levels on both steps.
Check local contrast and the lit and shaded means separately. Duplicate
video frames can hide the change.

With smoothing enabled, the first frame of a new view samples pixel
centres. The next five frames expand the sampling radius to its usual
size. Restarting the sequence makes the first offsets independent of
how long the previous view was held.

## Mirrors above terrain

Open [the column scene](../scenes/planet/mirror-column.scene) with
`./build/ray --view --scene scenes/planet/mirror-column.scene`. Press **K**
to look into the corner at about 50 km altitude, then **L** to compare the
direct and reflected limb. Check both faces while holding still and again
during approach. Planetary coordinates can make a fixed ray offset smaller
than a single float step and send rays back into their own face. Both mesh
and analytic metal use a scale-aware offset in landscapes.

For curved reflections, open [the two cylinders](../scenes/planet/mirror-cylinders.scene).
Each analytic mirror is 10 km across and 100 km tall. The axes follow
local up, leaving about 14.5 km between the bases. **J** frames both
mirrors, **K** looks through the gap, **L** approaches one foot and
**H** looks down over the caps. Watch the reflected horizon bend as
you fly sideways through the gap.

Open [the standing ring](../scenes/planet/mirror-ring.scene) to compare
convex and concave reflections on one mesh. The outer diameter is 10 km
and the opening is 6.2 km wide. Ray tessellates the 96 bicubic patches
into 49,152 triangles at load time. The slightly warm metal keeps the
reflections sharp. **J** frames the ring, **K** lines up the opening,
**L** approaches the foot and **H** looks down from the side.

For the first traced metal reflection, Ray samples the atmosphere from the
hit point to the next surface or the edge of the air. The ordinary camera
pass covers the stretch up to the mirror. Forty fixed samples concentrate
near the lowest altitude on the reflected segment. They read cloud density
from the local sunlight map and the coarser outer map. Reflected clouds
therefore have softer edges and can disappear outside resident weather.
The approximation omits shafts of light on that segment. Authored probes,
secondary mirror bounces and the separate lake path retain their own lighting.

### Trees seen in metal

The projected camera splats cover only the direct view. A mirror can see
stands behind the observer. On a streamed landscape with metal, Ray collects
the resident crown and stand Gaussians while updating the shadow maps.
Two 1024 × 1024 grids retain leaf area, linear colour, mean height and
vertical spread. Each 32 × 32 block carries a height range for skipping
empty space. The grids use 2.5 m and 12 m cells and overlap between
950 and 1250 m from the grid centre. The outer contribution fades from
4.6 to 6.1 km, subject to the available pages.

The first reflected ray tests the meshes still drawn as triangles,
authored geometry, ground, low cover and moving bodies. It integrates
the filtered crowns up to that hit. One lighting estimate at the weighted
depth represents each covered ray. This can soften individual branches
and blend trees at different heights on a cliff. Off-screen coverage can
lag a jump until pages and maps arrive. The reflected clouds reuse each
density lookup for lighting, with scattering evaluated toward the mirror.

The display and staging buffers together need about 32 MiB extra. If the
pair does not fit, Ray retries the usual shadow maps and keeps mesh
reflections. Set `RAY_MESH_REFLECTIONS=1` before launch to force this
comparison with the same shadows. `RAY_LOG_LAND=1` reports the time
spent building the reflection maps separately from frame time.

### Shadows on clouds

In [the overcast control](../scenes/planet/cloud-receiver.scene), the
column casts a band across the cloud deck to the right. The cloud shader
checks visibility toward the centre of the primary star against authored
meshes and analytic solids. This affects the solar term in both the direct
and reflected cloud paths. Sky fill, lamps and emission remain visible.
The shape of the penumbra is approximate. Each visible Gaussian receives
one lighting estimate, so very large cloud splats can soften a shadow.

## Rough metal collectors

| One fixed GGX direction per pixel | Directional Gaussian collectors |
| --- | --- |
| ![Speckles cover the emerald cut, sphere and cylinder](media/rough-metal-before.png) | ![The same four metals with softer reflections and sharp facet edges](media/rough-metal.png) |

The [fixed comparison](examples/rough-metal.scene) uses the gumball case
and four metal objects. The old pixel seed repeated one direction even as
the diffuse field converged. A metal surface now collects reflected light
in world space. The camera still intersects the geometry for visibility.
On a cache hit it displays a Gaussian blend of the collected estimates
and skips the corresponding reflection path.

1. A visible rough metal hit requests a [surface patch](../shaders/includes/field/gloss.glsl).
   Ray indexes the dominant plane of the surface at a spacing of roughly
   1.5 to 3 pixels in world units. Nearby facets can share a cell and
   occupy different slots. There are 131,072 slots.
2. On the next frame up to 2,048 patches each trace 16 directions.
   The [update pass](../shaders/ray.comp) averages incident RGB over eight
   batches. Material tint is applied when the camera reads the result.
3. Reconstruction tests object identity, distance to the surface plane,
   normal and incident direction. Position and angle control the Gaussian
   weights. A camera move can reuse compatible patches and request new
   ones for newly exposed surfaces. A first reveal uses a sharp reflection
   until there is a compatible estimate.

### The rough sphere in Cornell

A rare ray hitting the bright panel in [cornell.scene](../scenes/showcase/cornell.scene)
can leave a permanent bright dot on the rough sphere. When a thin horizontal
panel faces the patch, four rays now sample its area and twelve sample the
GGX reflection lobe. Both follow the same visibility tests. If their solid
angle densities are $p_A$ and $p_G$, each result gets the balance weight
$p_G/(0.75p_G+0.25p_A)$. Away from the panel $p_A=0$. Without an eligible
panel all sixteen directions come from GGX.

| Earlier rough reflection | Panel and GGX sampling with settled edges |
| --- | --- |
| [![Scattered white dots around the panel](media/cornell-panel-before.png)](media/cornell-panel-before.png) | [![The bright rectangular reflection on the right sphere](media/cornell-panel.png)](media/cornell-panel.png) |

Both captures requested 184 frames at 1280 × 960. The camera sits at
`(1.25 1.65 3.65)` and looks at `(0.92 0.9 -0.5)`. Look just below the
square highlight. The small image of the other sphere on the left can
still show isolated bright spots. That path reaches the panel indirectly.

### Which reflections can survive a scene change?

| Before moving the red sphere | After moving it in the same session |
| --- | --- |
| ![A red sphere and its reflection on the left half of the metal](media/reflection-left.png) | ![The sphere and its reflection have moved to the right](media/reflection-right.png) |

In the [moving light example](examples/reflection-change.scene), the
reflection on the left has to disappear. The one on the right presents a
different problem. Those rays used to miss the red sphere entirely.
Remembering only the objects each ray hit would leave the right side dark.

Each directional collector keeps a 512-bit mask of the space its rays
[traveled through](../shaders/includes/field/path.glsl). The GPU combines
the cells from every batch, including later bounces, shadow rays and misses.
The 8 × 8 × 8 grid stays fixed in world space. Its outer cells extend
beyond the scene bounds. The grid controls reuse and has no bearing on
the resolution of the reflected image.

When a mesh moves, appears or disappears, Ray marks cells covered by its
old and new bounds. It also checks the previous and current regions where
photons landed. A moving lens can shift a caustic on a wall without ever
crossing the reflected view of that wall.

* A stationary collector whose paths miss those regions keeps its mean
  and sample count. It can continue refining while the scene moves.
* An overlap puts the collector in line for a fresh estimate when visible.
  Sharing a cell is enough to trigger an update, so nearby, unrelated paths
  can still refresh. This test covers the paths actually sampled.
* Collectors on the moving object itself lose their surface anchors and
  must start again.

### Which reflections update first?

Move sideways past two identical spheres. The nearby sphere changes
direction faster. For each collector, Ray measures how much the direction
from the eye to its surface point changed. It compares that change with
the angular width of the metal's reflection. A small eye movement matters
more to a narrow highlight than to a broad one. With a pinhole camera,
Ray also measures the drift since the collector was created, so a series
of small movements can eventually trigger a new direction. Turning in
place reveals new surfaces while leaving that direction unchanged for
points already in view.

For a stationary collector due for refresh, Ray temporarily
keeps its previous estimate and queues a fresh measurement. The new
batch replaces the old lighting. A delayed estimate fades out over
six scene changes. Ray estimates apparent size from the diagonal of
the receiver's bounds divided by its distance to the eye.

| Queue | Examples | How often a stale, compatible patch can request work |
| --- | --- | --- |
| Urgent | New reveal, direction change of at least half a lobe, large nearby receiver | Every frame |
| Regular | Moderate angular change or apparent size | Every second frame |
| Deferred | Small distant receiver with little angular change | Every fourth frame |

The cadence applies to refreshes after scene changes. New coverage and
ordinary refinement can request work each frame. Of the 2,048 slots,
256 are reserved for regular work and 128 for deferred work. Unused
capacity goes to the highest priority with requests remaining. Ray
rotates tile order so the same region cannot monopolize a busy queue.

The [three-sphere example](examples/reflection-priority.scene) places
equal-size metal spheres at depths of 4, 10 and 36 units. A spinning
orange stone changes the scene while the receivers remain fixed.
Patches outside the affected regions can finish all eight batches
while the stone is still spinning.

Reflection requests alone keep an idle view refining for at most 96
frames after motion. Very close views can exhaust that budget. A moving
reflector can look polished until it holds still for a batch. Primary
metals below 0.015 roughness and mirror paths behind glass use the
central reflection. Ray also estimates the radius of the reflected core as
`2 × roughness² × image height / vertical film scale` in pixels. Up to one
pixel it preserves the center ray. Between one and two it fades in the
collector estimate. Neighbors must agree on reflected direction. The
[polished cube](gallery.md#what-stays-sharp-in-a-reflection) tests whether a handle
and a checker edge survive when the view settles.

![Gumballs after the drop, viewed from above](media/gumballs-collectors.png)

This [gumball scene](../scenes/physics/gumballs.scene) uses a higher
camera to expose the reflections of the colored walls. The test above
holds the objects fixed so that changes in landing poses cannot affect
the comparison.

[QuasiRay](https://github.com/jordan-gibbs/QuasiRay/blob/94582fd62344d703ed4ee0f9f5121d5d60608202/docs/rendering.md)
generates surface samples from the mesh and uses rasterization for
visibility. Its [photon pass](https://github.com/jordan-gibbs/QuasiRay/blob/94582fd62344d703ed4ee0f9f5121d5d60608202/src/experiments/shaders/causticSplats.wgsl)
also deposits flux on those samples. Ray creates collectors on demand
and keeps focused photon energy in a separate finer receiver grid.

## Focus and depth of field

| Focus at 5 units | Focus at 10 units |
| --- | --- |
| ![The center panel is sharp and the wall is blurred](media/focus-panel.png) | ![The wall is sharp and the nearer checkerboard is blurred](media/focus-wall.png) |

Open [focus.scene](examples/focus.scene) and change **Focus distance**
under **Ctrl+D → Camera focus**. The two checkerboards have the same
material. The middle panel faces the camera at a depth of 5 units. The
wall behind it is twice as far away. Both views use a 0.17-unit aperture.

With the aperture open, the [lens shader](../shaders/includes/field/lens.glsl)
measures the signed circle of confusion in pixels. For aperture radius
`R`, image height `H`, vertical film scale `S`, focus distance `F` and
axial depth `z`, the radius is `R × H / S × (1/F − 1/z)`. The sign
distinguishes foreground from background.

1. A central camera ray identifies the visible surface. For diffuse and
   broad metal reflections, Ray reconstructs the field and stores linear
   color, surface identity and blur radius for this frame. A focus pull
   leaves the world-space measurements intact.
2. A foreground silhouette can reach pixels where the central ray missed
   it. Ray expands a mask around depth and surface boundaries by the
   foreground blur radius.
3. Away from those boundaries Ray gathers a Gaussian footprint on the
   same surface. Radii under half a pixel keep the center value. Gathering
   happens before tone mapping. Out-of-frame taps drop out of the average.
4. The GPU queues pixels that need physical lens rays, including the
   masked edges, glass, emitters and narrow metal reflections. Adjacent
   GPU lanes sample different parts of one pupil and combine their
   contributions before a single lane writes the pixel.

Defocus lowers the priority of diffuse refinement. Rough metal collectors
pause after four batches above a two-pixel radius and two batches above
five pixels. Bringing the surface back into focus allows refinement to
resume up to eight batches.

The Gaussian approximates a circular aperture. Thin geometry missed by
every central ray can lose coverage, and a few physical samples can leave
grain around silhouettes. An edge radius above 32 pixels sends all
lens-eligible pixels through physical sampling. A pinhole skips defocus
and pupil tracing. With dispersive glass, Ray can
reuse the same buffer for a [color gather](#a-glint-and-a-colored-edge).

## Directional camera paths

The camera still finds the closest surface. For glass or a sharp metal,
the [pinhole cache](../shaders/includes/field/optics.glsl) can supply the
remaining path. It keeps reflected and transmitted RGB separately along
with the exit direction and spectral shift. A camera move leaves these
world-space measurements in place.

The shader looks in one bucket of eight anchors. For world position $p$,
incident unit direction $v$ and approximate pixel width $h$ at the hit,
a candidate has squared error

$$
e_i = \frac{\lVert p-p_i\rVert^2}{h^2} +
      \frac{\lVert v-v_i\rVert^2}{0.005^2}.
$$

During navigation, compatible anchors with $e_i<1$ contribute weights
$\exp(-3e_i)$. The object, material and scene pose must match. The shader
also checks normal, age and pixel scale. For close matches it refreshes
one phase in eight. Larger errors refresh one in two. A miss traces the
full path. Only real traces enter the table.

A stationary view requires the same hit and direction within numerical
tolerance. Refreshes rotate across blocks every four frames during warmup
and every 24 frames afterward. Lighting can lag while the underlying field
settles. Mesh pose changes invalidate the whole directional pinhole cache.
Rough reflections keep the more selective dependency test described above.
Open pupils, jittered samples, selected mesh hits and diagnostics bypass
this cache. Set `RAY_DISABLE_OPTICS=1` for a comparison. With `RAY_FIELD_DUMP`
set, the screenshot log counts exact hits, Gaussian hits, traces and
published records for the final frame. Each hit saves a path of variable length.

## Settled antialiasing

A checker edge, the reflected handle of a teapot and the silhouette of a
[glass dragon](dragon.md#antialiasing-when-the-camera-settles) can all cut
across one pixel. **Antialias when settled** adds subpixel rays when the
pinhole camera and geometry hold still. It is on by default.

The GPU compares linear RGB against each of four neighbors, dividing the
distance between colors by the sum of their lengths plus 0.15. On glass
it also compares exit directions on the same object. Ray uses the highest
qualifying row.

| Surface | Direction difference above | Or contrast above | Extra attempts | Frequency |
| --- | ---: | ---: | ---: | --- |
| Glass | 0.32 | 0.35 | 31 | Every frame |
| Glass | 0.085 | 0.12 | 12 | Every second frame |
| Glass | 0.03 | 0.045 | 4 | Every fourth frame |
| Other | — | 0.35 | 12 | Every second frame |
| Other | — | 0.12 | 4 | Every fourth frame |

A compact queue admits up to 32,768 pixels each frame. Each gets a new
low-discrepancy offset. Rays that hit another surface count toward edge
coverage. The GPU averages full linear radiance, including the center
sample for display. Named projectors use bounded highlight weights.
The color gather limits its shift to light left after subtracting the
center reflection.

Every one of these rays has to find the light that the center ray finds.
Until December 2026 they missed the light of a named projector, and so did
rough metal, the open lens and exported Gaussians. Edges at rest then became
darker than both of their sides, and steel lost the lit floor.

In both pictures the left half shows the fault and the right half the
present state.

![Three gems at rest, with dark jagged facets on the left and clean ones on the right](media/settled-gems.png)

![A steel ball over a lit floor, with a dark lower half on the left and the reflected floor on the right](media/projector-steel.png)

When a rough reflection spans at least two pixels, Ray skips comparisons
within that same metal surface. Its own collectors already integrate a
broad lobe. Averaging the temporary sharp fallback into the pixel would
leave a thin outline after the reflection softens. The silhouette still
gets coverage samples.

A camera, lens, geometry or lighting edit restarts the subpixel estimates.
While the diffuse field and caustics settle, Ray repeats the samples after
24, 96, 384 and further quadrupled frame counts, and twice more once they
are quiet. Each time the old average keeps a quarter of its weight, so early
lighting fades without a flash. From frame 96 on, these rays use the diffuse
field without requesting new measurements. A feature so thin that only they hit it
can keep the ambient light of an unmeasured surface.
A feature missed by every center ray can escape detection. An open lens
uses its pupil samples. The specialized room and diagnostics skip this queue.

## Dense mesh display

In a scene without physics or animation tracks, a mesh of at least 65,536 triangles
triggers a smaller camera workload. A pose change immediately replaces
the view with pinhole rays. Large windows can share a ray across a small
block of pixels during motion. Lighting requests continue during that pass.

At rest the renderer divides the requested pixels and lens samples into
batches targeting about 600,000 camera rays. It chooses an odd number of
slices, up to 31, so a pixel can visit every phase of the four-frame
lighting schedule. Each slice replaces a scattered subset of pixels with
physical pupil samples. These partial frames lack a complete neighborhood
for a Gaussian gather. For example, the 800 × 600 eight-sample
[amber dragon](examples/amber-dragon.scene) takes seven slices per sweep.
The output image holds the other pixels until their turn. There is no
blending across camera poses. A requested command-line capture computes
the full image on its final frame and can use the Gaussian gather.

## Where the sparks come from

![Colored spheres focusing sunlight across a checker pattern](media/glass-spheres.png)

In [glass-sphere.scene](../scenes/optics/glass-sphere.scene), move the sun
or change `height`. Watch the floor inside the shadows. The incident grid
has 512 × 512 cells and the receiving cells are 0.02 scene units across.
Up to 128 passes offset the grid and sample the solar disk. Each pass shares
one direction across the sheet so adjacent rays describe a footprint.
The display divides accumulated flux by the number of passes.

[Photon transport](../shaders/caustics.comp) spreads a coherent footprint
over the receiver. At a discontinuity in the analytic grid, valid corners deposit separately.
A four-million-entry spatial hash stores fixed-point RGB flux. A second
bucket helps with collisions. Subdivision, precision and peak concentration
are bounded. A tiny receiver cell cannot recover a light path that was
never sampled.

### When every corner misses

In the [sunlit dragon](dragon.md#why-the-floor-can-also-lose-detail), the
mesh itself supplies the launch triangles. Ray interpolates a triangle
only when its three paths agree and stay close. Otherwise the pass samples
a fresh point inside it. Even a triangle with three failed corners can
contribute. The sample carries the triangle’s projected flux and replaces
the corner deposits. A shadowed sample contributes zero.

For a nearby floor or box point, the solver holds the outgoing direction
toward the sun fixed and predicts the turn needed to reach a second point
on the triangle. It checks that ray against the actual mesh and solar disk.
A successful pair splits the flux equally. For meshes with at least 65,536
triangles, the solver checks one quarter of the 64-face blocks in each pass
and rotates through all four groups. All torn triangles still get a forward
sample. The receiver hash accumulates
across passes. Sunlight changes direction each pass, so these checks have
no persistent projector guide.

With mesh casters and dispersion, two full RGB passes establish the image.
Thereafter each pass updates one channel in turn. The gather divides each
channel by its own count. At 128 passes each channel has 44 measurements
per scheduled sample. A mesh-only scene skips the analytic launch grid.

For a dispersive scene lit by the sun, set `RAY_SUN_SPECTRUM=continuous`
to try a wavelength sweep. Eight samples span 400–700 nm per pass. All
rays in a sheet and its reverse probes share a wavelength. A bit-reversed
offset shifts each stratum on successive passes, giving 1,024 distinct
samples at 128 passes. Every pass covers the whole range, so the gather
uses the pass count without RGB rotation. The extra traces cost GPU time
until the map settles. Changing the sun restarts accumulation.

This samples dispersion in the caustic map only. The index varies linearly
from IOR minus dispersion at 700 nm to IOR plus dispersion at 400 nm.
Overlapping positive responses project the samples to fixed-point RGB.
Each channel integrates to one per pass before attenuation and the gather
applies the sun tint once. The responses approximate a display, and the
source still has an RGB tint. Camera refraction and physics projectors
keep their own sampling rules. Clear glass with zero dispersion throughout
the scene still uses one full-colour sheet.

On land with at least 32 authored instances, caustic rays between
meshes query the camera's world tree with a mask for authored geometry.
The first glass intersection is refined in mesh coordinates so the
entry and exit use the same transform. Glass interiors and texture
lookups use the local tree. With fixed materials that tree can omit
unrelated opaque meshes. Set `RAY_WORLD_TREE=0` for the instance loop
comparison. On land the camera still uses its world tree.

### A moving projector scene

![Faceted stones and projected colors inside the Gem Drop case](media/gem-drop.png)

[Gem Drop](../scenes/physics/gem-drop.scene) uses a small spherical source.
The [pendant](../scenes/lib/pendant.inc) uses an upright cylindrical filament.
Three origins sample its side and one samples an end. Projected area
determines their weights. The slit sends a fan through the prism. Incidence
varies along the fan, so a single wavelength can already draw a curve.

The pendant defaults to 13 spectral bands and four source origins. Its 52 sheets
of 97 × 385 vertices occupy about 89 MiB. The receiving cells are 0.016
units across, fifteen times finer per axis than the diffuse cells.
Ray batches all 52 layers together. Between tracing and deposition it
queues and checks [sparse receiver paths](#can-the-wall-see-the-lamp).
Both pendant scenes start with a pinhole. Opening the aperture
enables four pupil samples by default. To compare spectral sampling, set
**bands** to 8 for 32 sheets or 3 for 12. Each band uses its own index
at every glass interface. Reducing the count leaves the spatial grid intact.
For a primary glass hit with a named projector source, Ray weights each
lens sample by `1 / (1 + 4 × max(R, G, B))` before averaging in linear
light. This limits the influence of a single intense caustic seen through
the [dragon](dragon.md#a-dragon-on-the-chain). A small real highlight
seen by only one sample can also dim.

For a bounded projector that fits the 100 MiB retention limit, each ray
records which cells of an 8 × 8 XY grid its external segments crossed.
The mask includes empty space. Ray compares both old and new mesh bounds
with those masks. A disjoint path retains its landing point, transmission
and receiver normal. Overlap causes retracing. Ignoring depth can cause
extra work. A changed frame still rebuilds the receiver hash from the
sheets. An unchanged projector can skip the pass. Larger or unbounded
configurations use scratch storage.

### Can the wall see the lamp?

![A known lamp path guides four reverse directions from a nearby wall point.](figures/reverse-guide.svg)

Look at the [fixed gems](gallery.md#gem-spectrum). A small lamp illuminates a
large wall through a handful of facets. A uniform launch grid can leave one
bright dot where an elongated spark belongs. Adjacent rays can also follow
completely different routes. Ray uses a forward ray to find the first
landing, then asks whether nearby points can see the same source through
the same faces.

1. **Find gaps.** On a dense retained sheet, a box face or floor hit with
   fewer than two compatible grid neighbors becomes a candidate. The GPU
   packs only the candidates that need a new solve into an indirect dispatch.
2. **Walk backward.** Starting at the landing, the
   [reverse shader](../shaders/includes/reverse.glsl) follows the outgoing
   ray in reverse, using the material index for this band. It propagates
   small changes in position and direction through refraction and total
   internal reflection. The central path must reach the named emitter.
3. **Aim at the source.** The resulting derivatives predict the footprint
   of one launch cell on the wall. For a stretch of at least two receiver
   cells, Ray tries four nearby locations, bounded to five cells from the
   landing. Each location gets a small quadrilateral in direction space
   covering the projected lamp. The [illustrated derivation](rays-and-splats.md#can-a-nearby-point-see-the-lamp)
   gives the two-by-two solve.
4. **Check visibility.** Ray tests one direction per quadrant against the
   scene. A vote requires the same ordered mesh and triangle signature,
   the same number of glass traversals, an open projector aperture and an
   intersection with the emitting sphere or cylinder. A nearer blocker
   rejects the connection.
5. **Divide the existing flux.** The original landing has weight 4.
   Each nearby point has weight 0–4 from its votes. Ray divides by the
   weight sum before depositing. For example, counts of 3, 1, 0 and 0
   leave half the energy at the landing. The other points receive 3/8,
   1/8, 0 and 0. Quantization and hash collisions still affect stored flux.

For an experimental comparison on a Vulkan display, run

```sh
RAY_PROJECTOR_GUIDE=analytic ./build/ray --view --scene scenes/physics/pendant.scene
```

The default checks four quadrants at each wall offset. The analytic
mode splits the apparent bounding rectangle along its longer angular
axis. For each half it tests one connection and weights it by the
cosine integral over the polygon of directions. Each oriented edge
contributes half its angle times the projection of its unit cross
product on the wall normal. The central rectangle sets the relative
scale. The forward sheet still owns all transmitted flux. A horizon
crossing or unstable projection falls back to quadrant tests.
A point check can miss partial visibility, and the rectangle approximates
the silhouette of the filament. The four-bit offset weights round small
changes away. `RAY_PROJECTOR_GUIDE=reference` tests a 4 × 4 grid per
offset on the same sheet. `off` skips the guide. These choices apply
only to retained finite projectors.

Independently, `RAY_PROJECTOR_FOOTPRINT=edge` enables sub-cell coverage
on dense retained area-light sheets. Two compatible neighbours per axis
estimate the footprint of a launch cell. For a small footprint, project
its uniform parallelogram onto each receiver grid axis. The resulting
trapezoid gives the fraction of flux crossing the nearest cell face.
Split across the strongest crossing only and keep the rounded remainder
at the landing. This bounds the cost at two deposits for a small beam.
Wide beams use the strip sampler. Crossings near a corner and partially
occluded cells remain approximations. The normal guide logic still
handles sparse connections. Neither projector switch affects sunlight
through a mesh on a planet.

The [receiver guide](architecture.md#cpu-and-shader-contracts) caches
the reverse direction, receiver, quantized offsets, votes and the cells
crossed by the reverse probes, including rejected probes. A changed forward
path replaces its guide. Changes overlapping only the reverse paths can
trigger a new solve while keeping the forward landing. Camera movement
alone preserves both. The angle matrices and triangle signature are
temporary. The persistent results stay with the spectral sheet, separate
from diffuse Gaussian estimates.

Both solvers use the triangle plane for the intersection and the interpolated
vertex normal for bending. For the raw interpolated normal $m$ and unit
normal $n=m/\|m\|$, a small change $dm$ gives
$dn=(I-nn^T)dm/\|m\|$. On a flat facet $dm=0$. On smooth glass even a
parallel shift can change the ray direction. Ray carries that change
through refraction and internal reflection at up to 12 mesh interfaces.

Unstable derivatives, small footprints and failed checks keep the forward
deposit. Point projectors, coarse projector grids and scratch sheets use
forward reconstruction alone. A projector path missed by every grid sample
can still leave a gap. Four tests estimate coverage, with no guarantee of
absolute radiometric accuracy.

### A glint and a colored edge

[![The white panel reflected in a step-cut diamond](media/pendant-field.png)](media/pendant-field.png)

The white streak on the crown is an image of the emissive panel. For
the diamond’s IOR of 2.417, the normal-incidence Fresnel factor is about
0.17. Choosing a single path at a cutoff of 0.5 used to discard the
reflection. Ray now saves one reflected ray at the primary glass entry,
weights transmission by `1 − F` and adds the untinted reflection with
weight `F`. If transmission uses all eight iterations, the reflection
still gets one intersection. Deeper interfaces use bounded paths.

With a pinhole camera Ray can estimate dispersion **inside** glass meshes
and analytic shapes. Each material supplies its own IOR and spread. It follows a second, lower-index direction through the
normals that the central ray already hit. This adds arithmetic without
an extra set of intersection queries. The exit direction difference
sets an approximate displacement in image space.

The [lens buffer](../shaders/includes/field/lens.glsl) holds transmitted
light, the separate front reflection, a mesh or analytic surface ID and a signed
offset. The color pass takes five samples along that offset. Opposing
Gaussian weights shift red and blue by up to three pixels. Green stays
at the center. The filter rejects other surfaces and adds the reflection
afterward, preserving white catchlights. The gather can use settled transmission estimates.

The physical red and blue paths can encounter entirely different facets.
This estimate cannot discover those paths or reveal hidden objects.
An open pupil uses the buffer for focus. Motion previews and the **F8** and **F9** diagnostics skip the fringe pass.
Partial pinhole views can gather samples from the same stationary pose. Setting **dispersion** to zero disables both
camera fringing and the spectral separation in the photon calculation.
For a camera-only comparison, use the [fixed pendant](examples/fringing.scene)
with caustics disabled. [Compare both images](gallery.md#a-closer-look-through-glass).

### How the prism splits white light

| Separate deposits | Interpolated deposits | Zero dispersion |
| --- | --- | --- |
| ![Color steps on the plaster and stripes on the velvet](media/pendant-dragon.png) | ![Smooth spectrum on the plaster and a continuous streak on the velvet](media/pendant-spectrum.png) | ![The prism bends a single white beam](media/pendant-spectrum-white.png) |

The projector shapes a white beam. The prism determines where it goes.
Ray applies Snell's law using a refractive index that varies linearly
from `ior − dispersion` at red to `ior + dispersion` at blue. The 13
positions use approximate RGB responses. This models dispersion with
geometric optics. The model omits measured glass spectra, wave phase,
interference and diffraction.

For dense retained sheets, Ray pairs the same launch ray in neighboring
bands. The refractors, internal reflection counts and receiver must agree.
Nearby hits with compatible normals on the same local plane form a segment.
Ray interpolates position and transmitted RGB along it, assigning half of
each endpoint's flux to that interval. Unmatched halves stay at their own
hits. This fills the gaps without tracing more wavelengths. A path change
between two sampled bands can still go undetected.

The stripes on the velvet have a separate cause. At grazing incidence
successive rows of the slit land far apart, even with dispersion disabled.
Ray measures the slope in both grid directions. Where the neighboring
paths on both sides agree, it distributes the same flux across that footprint.
This also fills gaps in a wide beam such as [Gem Spectrum](gallery.md#gem-spectrum).
At a change of facet or receiver, isolated hits can still appear as spots. Both operations happen in world space before the
camera samples the light. Coarse and scratch grids use the original
spatial sheet reconstruction.

## The projection room

![Rough metal and glass in the open-front Cornell room](media/light-field.png)

[Room selection](../src/apps/ray/light_field.h) checks geometry, materials,
lighting and camera constraints. The [room shader](../shaders/room.comp)
projects five planar charts and two analytic spheres at four fixed image
samples per pixel. The cutaway relies on these exact surfaces. Editing
outside that contract takes the scene through general visibility.

| Per wall | Resolution | Measurement |
| --- | --- | --- |
| Direct light | 256 × 256 | Visibility to 128 panel positions |
| Diffuse bounce | 32 × 32 | 256 directions per batch |
| Photon flux | 512 × 512 | Metal reflection, glass reflection and three transmitted color channels |

The glass sphere refracts each color through an analytic chord using the
material’s dispersion. The reflection keeps the incident color.

An additional 64 groups sweep the room each frame. All 5,120 diffuse
locations receive a first batch within 80 frames, including those behind
the camera. The charts are densely allocated. Settled locations skip
further integration. Photon work stops at 1,024 passes per sphere.

- **R** compares roughness 0.48 with polished metal. The rough reflection
  integrates 336 cached lighting samples. The metal photon pass stays specular.
- **M** moves the glass. Direct visibility refreshes where the panel beams
  overlap the old or new footprint. Metal flux survives. Glass flux and
  indirect estimates restart.
- **V** isolates caustics, **G** toggles coverage, **C** clears measurements
  and **Home** restores the camera.

The room omits mutual sphere reflections and cross-occlusion in photon
transport. The [general renderer](../shaders/ray.comp) handles arbitrary
layouts, meshes and moving bodies.

## When more frames cannot help

The [dragon comparison](dragon.md) separates speckled camera paths from the
light they cast on the floor. With [settled antialiasing](#settled-antialiasing) off, a stationary pinhole can keep showing the same
speckles after the diffuse queue empties. Increasing the photon grid in
that situation targets the wrong measurement.

| Change | What happens |
| --- | --- |
| Camera or live lens change | Clear subpixel samples, reuse compatible directional, diffuse and photon data, request new coverage |
| Mesh movement | Keep static diffuse measurements and unaffected reflection paths, reject moved reflectors, prioritize overlapping paths, and update live visibility and affected photon work |
| Animated analytic geometry, material or light | Clear diffuse estimates and invalidate affected lighting state conservatively |
| Preview edits or reload a scene | Create a new viewer and fresh field |

## Verification

Run `python3 tests/light_field.py` from the repository root on a Vulkan
display. The [test](../tests/light_field.py) checks reflection convergence,
angular priorities, exact and moving camera reuse, convergence during motion, both positions of the
moving light, the diffuse queue budget, room
coverage, early floor coverage, projector reuse on both swings and the
progress of the stationary glass scene. The fixed three-gem test also
requires a validated path crossing more than one glass object. The dragon tests
check for a successful smooth-glass projector connection and for sunlight
reaching a receiver even when all three corners miss, with dispersion on and off.
`RAY_VERIFY_SHEETS=1` retraces proposed reuse for comparison, including
the reverse guide offsets, votes and dependency masks. `RAY_FIELD_DUMP` names a binary snapshot
written alongside a screenshot. `RAY_FIELD_BOUNCE=1` selects the indirect
view at startup and `RAY_FIELD_COVERAGE=1` the coverage colors. `RAY_ONE_SHADER=1` draws a landscape through a single shader, to compare the picture with. `RAY_SKY_START` names how many seconds the wind has already blown when a scene starts, in place of `blown` in the scene. Normal playback skips the reference traces and full dump.

For paired `--frames` captures, `RAY_FIXED_PHYSICS_CAPTURE=1` advances
rigid bodies by 1/60 s per rendered frame. `RAY_RETRACE_PROJECTOR=1`
forces all forward paths to be traced on a projector update. With
`RAY_LOG_FRAMES=1` the GPU marks separate tracing (including setup),
guidance and deposition. `RAY_CAUSTIC_DUMP=path` saves the current hash
on a screenshot, as 4,194,304 native uint32 tuples of signature and
fixed-point RGB. Compare occupied cells by signature, since their
bucket can change. Divide RGB by `fluxUnits()` in `spatial_hash.glsl`
for a single pass. The readback adds 64 MiB at capture time.
Run `python3 tests/projector_guide.py` for the moving pendant check.

With Pillow installed, run `python3 tests/images.py` to compare contrast on
both checkerboards against a pinhole view and check the red silhouette
for partial coverage with five and eight pupil samples. It also checks
opaque silhouettes, settled glass with dispersion and caustics disabled,
rough reflection outliers, sharp reflections, color transfer when the walls swap, neutral illumination
and continuous coverage at the tall block’s edge. The optics tests check
white reflections, two different glass spreads in the same frame and
projected color separation with 8 and 13 bands.
