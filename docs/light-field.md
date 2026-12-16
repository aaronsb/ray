# Deferred sparse lighting in Ray

![Slow swing under a cylindrical filament, with ruby, emerald and sapphire](media/pendant-field.png)

Move the camera around the pendant. A patch of plaster can leave the image,
appear in a facet, then come back into view. Its indirect lighting belongs to
the surface. Ray keeps that measurement as the camera moves. The diamond can
still redirect a narrow beam across the same patch, so the renderer tracks
refracted light separately at much higher spatial resolution.

## Try it

Run these from the project root after [building Ray](../README.md#quick-start).
Each command opens one interactive scene.

```sh
./build/ray --view --scene scenes/physics/pendant.scene
./build/ray --view --scene scenes/physics/pendant-tour.scene
./build/ray --view --scene scenes/showcase/radiance-field.scene
```

- **Pendant** starts with a small sway and slow twist. Drag the diamond and
  release it. Ctrl+D opens controls for damping, launch, twist, the filament,
  the beam and the lens. The tour combines the original wide swing with an
  18-second camera loop. Both load [one exhibit](../scenes/lib/pendant.inc).
- **F8** colors diffuse coverage. Blue marks a gap, amber means refining,
  green means the error estimate met its target, and pink means sampling
  stopped at the budget. A pink patch can still be noisy.
- **F9** shows the indirect contribution at six times its normal brightness.
  Use it to distinguish a reconstruction artifact from a shadow or caustic.
  Both diagnostic views still use the scene's visibility and optics.

## One frame behind the camera

The GPU uses a [shared queue and estimator](../shaders/includes/field/cache.glsl).
The previous frame's requests become this frame's indirect Vulkan dispatch.
Each workgroup measures one location. The display pass reads those results
and proposes work for the following frame. A frame stamp coalesces requests
from many pixels. The CPU never needs to read the queue to size a dispatch.

1. Fill visible holes first. Give urgent visible refinements priority over
   slower ones. Secondary paths through mirrors and glass use spare capacity.
   A single refractive silhouette can otherwise reveal enough remote surfaces
   to prevent the wall behind it from ever getting a second sample.
2. Rank refinements by projected patch size, estimated error and the change in
   projected position between camera poses. The same sideways translation
   generally moves a nearby patch further in pixels than a distant one.
   Refresh eligible patches every one, two or four frames, staggered by ID.
3. Dispatch at most 192 requested batches per rendered frame. Record mean RGB,
   mean squared vector length and sample count. The estimated error is
   `sqrt(max(0, E[|L|²] − |E[L]|²) / (N − 1))`. After six batches, stop when
   error is below `0.002 + 0.025 × |mean|`. Stop unconditionally at 32 batches.
   This is a scheduling estimate. Rare bright paths can escape it.

The Gaussian is the spatial weight used to reconstruct nearby measurements.
The cache stores incident diffuse light and statistics. It has no learned
view-direction model. A new viewpoint changes visibility, optical directions
and scheduling. Camera motion alone leaves valid world measurements intact.

## General scenes and the swing

[Surface reconstruction](../shaders/includes/field/surfaces.glsl) hashes
0.24-unit world cells and surface IDs into 65,536 slots. The queue, estimates,
anchors and pending replacements use about 6 MiB. A lookup checks the actual
cell, surface, normal and distance from the tangent plane before blending.
Axis-aligned walls use up to nine neighbors. The Gaussian fades smoothly to
zero before a neighbor leaves the lookup. Abrupt changes here produced the
visible squares on the gallery walls.

A batch samples 32 stratified hemisphere directions for one diffuse bounce
from analytic geometry and the floor. Meshes receive that light. Mesh
occlusion and the projector are excluded from this estimate so a passing
chain cannot bake a shadow into the wall. The general renderer still traces
camera visibility, direct shadows, reflections, refractions and lens samples.
It can also use screen history outside Stable mode. Animated changes to
analytic geometry, materials or lighting clear the diffuse field. Mesh
motion alone does not. Hash collisions can still cause replacement and
unseen surfaces can still have gaps.

### Why the sparks stay sharp

The filament is an upright emissive cylinder. Three samples cover the visible
side and one covers the facing end. Their weights follow projected area.
The same four origins serve all 13 spectral bands. The slit sends a fan of
directions through the prism. Incidence changes along its height, so even one
color traces a curve across the wall. A larger emitter softens that curve
and broadens the sparks. The scene uses 0.016-unit photon cells, fifteen
times finer per axis than the diffuse cache. A second hash location catches
colliding deposits. Fixed-point precision increases for smaller cells.

In Stable mode the projector uses repeatable source samples. A bounded scene
can keep a [sheet of landing points](../shaders/caustics.comp) per origin
and wavelength. Each ray records a conservative 8×8 mask of the XY cells
its external segments traverse, including empty space. Ray compares old and
new mesh transforms and marks both sets of bounds. A disjoint path keeps
its previous landing point, transmission and receiver normal. An overlapping
path gets traced again. Ignoring depth introduces extra retracing. It keeps
the mask small and protects newly blocked paths as well as newly exposed ones.

The pendant's default grid uses 52 sheets of 97×385 vertices, about 89 MiB.
Retained storage is capped at 96 MiB. Larger configurations, unbounded scenes
and jittered passes can use a single scratch sheet. A changed frame still
rebuilds the receiver hash by depositing the sheets, including reused rays.
An unchanged stable frame can skip the whole pass. The mask saves intersection
work. It does not yet provide incremental subtraction of old deposits.

## The projection room

![Rough metal and glass projected from the Cornell field](media/light-field.png)

The [room shader](../shaders/room.comp) goes further. It inverse-projects
five planar charts, evaluates analytic sphere silhouettes and samples the
cached room along reflected and refracted directions. Four fixed image
samples cover each pixel. There is no stochastic eye pass or temporal image
history in this view.

| Per wall | Resolution | Work |
| --- | --- | --- |
| Direct light | 256 × 256 | Integrate visibility to 128 panel locations |
| Indirect light | 32 × 32 | 256 cosine samples per batch |
| Caustic flux | 512 × 512 | Separate metal reflection, glass reflection and transmission |

An additional 64 workgroups sweep the indirect charts each frame, skipping
settled patches. All 5,120 locations receive a first batch within 80 rendered
frames, even behind the camera. Photon passes stop at 1,024 per sphere.
Allocation is dense here. Sampling work is sparse.

**R** toggles between roughness 0.48 and polished metal. The rough reflection
integrates GGX and Smith masking over 336 cached lighting samples. The
metal's photon pass stays specular in both views. **M** moves the glass
sphere between two poses. Direct samples whose panel beams overlap either
footprint are recomputed. Metal flux survives. Glass flux and the indirect
estimates restart. **V** isolates caustics, **G** toggles coverage, **C**
clears measurements and **Home** restores the camera.

[Room selection](../src/apps/ray/light_field.h) checks the geometry and
lighting contract when loading a scene. The open-front cutaway assumes five
specific planes, a downward panel and two spheres. It omits mutual sphere
reflections and cross-occlusion in photon transport. Other layouts use the
general renderer. Extending direct projection to arbitrary moving meshes
remains open work.

## Verification

```sh
ctest --test-dir build --output-on-failure
python3 tests/light_field.py
```

The optional GPU check requires a Vulkan display. It orbits the room, checks
the work limits and coverage, then runs the slow swing and tour. With
`RAY_VERIFY_SHEETS=1` it retraces every proposed reuse and checks the landing
point, path key, transmission and normal against the retained vertex.
The counters report the last measured projector pass. `RAY_FIELD_DUMP` names
a binary snapshot taken alongside a screenshot. Normal playback needs
neither readback nor reference tracing.
