# How Gaussian datasets fit Ray’s rendering pipeline

[![A live glass teapot and a mirror beside a captured bicycle](../media/splat-mirror.png)](park.md)

Look at the bicycle twice. Once it is in the captured park, and once it
appears in a mirror that was added in Ray. The second bicycle comes from
projecting the same data from a reflected camera. The glass teapot samples
the surroundings at its own position. All three views reuse the capture.

Ray already separates **measuring light** from **reusing a measurement**.
A Gaussian gives a sample a location and a footprint. That makes it useful
both for gathering nearby ray results and for looking up what a captured
environment looks like from a new direction. The quantities differ.

| Data | What one sample means | What changes it |
| --- | --- | --- |
| Ray light collector | An estimate made by tracing paths at a surface, with history or directional data depending on the pass | New ray measurements, motion and invalidation |
| Imported Gaussian | A center, covariance, opacity and directional color encoded as spherical harmonics | Its projection and evaluated color vary with the view. The source record stays fixed |
| Exported native sample | An oriented ellipsoid at a surface hit | Ray fits directional color when it discovers the hit. A later bake preserves imported records |

## Follow a pixel

1. **Register the capture.** The [reader](../../src/parametric/mesh/splat_set.h)
   validates a binary 3DGS PLY. A scene supplies an optional basis, uniform
   scale and translation. The [upload](../../src/apps/ray/splat.cpp) transforms
   centers and covariance into world space and retains the original axes for
   directional color. A scene can contain just this resource.
2. **Project its appearance.** The [sort pass](../../shaders/splat_sort.comp)
   groups visible centers into 65,536 logarithmic depth bins. The
   [vertex shader](../../shaders/splat_vertex.vert) projects each ellipsoid
   onto the screen. For world covariance Σ and perspective Jacobian J, the
   screen covariance is `C = J Σ Jᵀ + 0.3 I` in squared pixels. A footprint at
   pixel offset d contributes opacity proportional to
   `α exp(−½ dᵀ C⁻¹ d)`. The rasterizer blends color and depth back to front.
   The images hold half floats, the color as premultiplied alpha and the
   transmittance in the alpha channel. Cards round half floats when they
   blend, toward zero or to the nearest, and many thin layers would come out
   too dark or too bright. So the alpha of each layer is
   [dithered](../../shaders/includes/splat_share.glsl): it moves by a random
   share of a step. One draw before the first splats
   [finds out](../../src/apps/ray/blend_rounding.cpp) how the card rounds, and
   which mean the share has to have. `RAY_BLEND_ROUNDING=zero` or `nearest`
   sets the answer, to test the other way.
3. **Trace live objects.** Ray shades native surfaces with its
   [light field](../light-field.md). A primary visibility pass records
   depth along the camera axis and a surface normal for each hit.
4. **Resolve visibility.** The [resolve shader](../../shaders/splat_resolve.comp)
   compares native depth to opacity-weighted capture depth. Accumulated
   coverage must exceed 0.5 for the capture to occlude a native hit.
   Thin spokes, translucent layers and stretched Gaussians can put the
   average between two surfaces. They are the places to check for errors.
5. **Reuse the result.** With a stationary camera the projected capture can
   stay resident while native bodies move. A mirror uses a second projection
   that also depends on the mirror plane. A local light probe refreshes one
   cube face at a time. Rendering a moving object still costs work even when
   the background is unchanged.

## Where the light comes from

The image already includes the lighting of the photographed scene. Native
objects can sample a fixed environment from a registered cache, or opt
into a moving probe with `(update-probe on)`. The scheduler considers
apparent size, displacement, changes in direction and how long each object
has waited. A finished cube remains available while its replacement fills.
A single probe approximates the surroundings across the object.

The first polished metal box thin along local Z can show the capture with
planar parallax. The renderer keeps a traced reflection where a ray reaches
a live mesh. For a general glass path, the renderer intersects live geometry
and uses environment samples for escaping rays. No per-ray traversal of
millions of Gaussian ellipsoids is required.

| Visible park and live stones | Geometry used around the stones |
| --- | --- |
| [![Glass gems on the photographed bench](../media/splat-seat.png)](../media/splat-seat.png) | [![Gold active faces over teal reconstructed bench slats](../media/splat-active.png)](../media/splat-active.png) |

The optional **RSC1** cache connects particular Gaussians to reconstructed
triangles. Where a triangle hit agrees with the projected depth and the
confidence-weighted support depth, Ray can darken the captured color under
a live mesh and gather photon flux at that world position. The contact
shadow uses mesh bounds. The caustic comes from live light transport.
This adds local effects while retaining baked shadows and highlights.

## How a falling object finds support

A capture is a collection of overlapping footprints. To give Bullet a
contact surface, Ray indexes the registered mesh where available. Beyond
its extent, or throughout a PLY-only scene, it collects compact evidence
while streaming the file. In each quarter-unit cell the shortest axes of
the Gaussians vote for one of the three world axes, weighted by opacity.
An isolated splat cannot establish support. A sufficiently supported cell
can generate two triangles at the weighted depth.

At each physics tick Ray predicts the center along
`p(t) = p₀ + v₀t + ½gt²`. It expands successive 25 ms segments by the
body's rotational radius and a curvature allowance, then stops at the
first candidate patch or 300 ms. Within 75 ms it builds the actual triangles.
An unexpected Bullet query can demand them immediately.

[![A patch of gold triangles under two gems outside the edge of the teal mesh](../media/splat-hill.png)](park.md)

**Gold** marks prepared collision faces, including nearby and recently used
faces. **Teal** marks the registered mesh. The grass between them still has
Gaussian data. There is no need to generate triangles over the whole park
to support a stone here. These extra collision faces do not receive photons.
Thin features and unevenly sampled grass can produce holes or false support.

The [contact cache](../../src/apps/ray/surface_lod.h) has 128 reusable pages
of up to 1,024 triangles each. Recently used pages get a second chance when
the ring fills. Cold entries expire after roughly half a second of simulated
time. The page payload here is about 11.3 MiB at capacity. That figure excludes
the spatial index, optional mesh, upload buffers and GPU resources. The
index and visible capture still scale with dataset size.

## Going back to PLY

The camera locates surfaces. Each new surface sample then measures how
its appearance changes with viewing direction. Even a single camera can
capture that change on the near side of a sphere. Orbiting the camera
during a [sweep](round-trip.md#capture-the-back-and-the-sky) adds the far side.

### Find the surface once

The primary pass saves depth, normal, surface ID and material ID. Ray
reconstructs a world position and aligns a thin ellipsoid with its tangent
plane. A grazing hit stretches the footprint along the projected ray.

At each subsequent camera stop the [collector](../../src/apps/ray/splat_sweep.h)
projects existing samples into the new view. Coverage requires matching
surface and material IDs, similar normals, compatible depth and a small
distance to the tangent plane. Uncovered hits seed new Gaussians. As the
budget fills, spacing and footprint grow together. Each new Gaussian is
shaded once, then written to the file. Later views only need its geometry.

### Trace directions at the hit

Ray shades the original viewing direction at every new hit. Diffuse and
emissive surfaces keep that constant color. For glass and metal, Ray also
places virtual eyes over the visible hemisphere at the discovery camera's
distance from the hit. A Fibonacci pattern covers 64 directions, or 48 for
rougher metals. An intersection between the hit and a virtual eye removes
that observation from the fit. The original camera gives at least one
visible direction even in a narrow recess.

The [shader](../../shaders/ray.comp) starts the camera path at the known
boundary, with the recorded normal and material. Reflection, transmission
and secondary intersections follow the camera shading code. The analytic
room uses its own [sphere and wall shading](../../shaders/includes/field/projection.glsl).
Ray skips screen effects such as lens blur and selection outlines.
For rough metal it averages four paths per direction above roughness 0.06.
It caps individual path channels at 16 before averaging, then applies the
display conversion and packs the result into eight bits per channel.

### Fit the colors a viewer will show

For each visible direction, let `d` point **from eye to hit** in PLY
coordinates. The physical outgoing direction is `-d`. The [viewer](../../shaders/splat_vertex.vert)
evaluates one channel as `max(0, 0.5 + Y(d) · a)`. The vector `Y` contains
the 16 real spherical harmonics through degree three, starting with
`Y₀ = 0.282094792`. With display color `cᵢ` and incidence weight
`wᵢ = max(0.01, |n · dᵢ|)`, the exporter minimizes

```text
Σᵢ wᵢ (Y(dᵢ) · a − (cᵢ − 0.5))²
  + 0.0002 (Σᵢ wᵢ) Σⱼ ℓⱼ(ℓⱼ + 1) aⱼ²
```

Here `ℓⱼ` is the degree of coefficient `j`. Higher bands pay a larger
penalty, which limits ringing outside the sampled directions. The constant
term is free. All three channels share one Cholesky factorization. A fit
with total weight below 2 or regularized RMS error above 0.065 gets up to
192 extra directions on a rotated hemisphere. The [writer](../../src/apps/ray/splat.cpp)
fits and writes these in batches. Imported sets retain their harmonic order.

This captures broad highlights. A sharp reflection can cross several
checker squares within a small turn, faster than degree three can follow.
See the [held-out views and measurements](bake-notes.md).

### Capture the sky

The [ray shader](../../shaders/ray.comp) samples the environment once on a
Fibonacci sphere, using the same sky and display conversion as the live
render. This covers directions outside every camera frustum. Sky splats
form a distant shell centered on the target. Ray excludes them from
collision sampling and the blended depth used to place live objects.
This is a baked background. It cannot relight the original surfaces.

Try the [illustrated round trip](round-trip.md), the [park walkthrough](park.md)
or the [file format and transform reference](../scene-format.md#gaussian-splat-sets).
