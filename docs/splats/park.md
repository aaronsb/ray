# Physics and light in the bicycle capture

[Park bench](../../scenes/physics/park-bench.scene) drops gems on the seat.
[Park mirror](../../scenes/optics/park-mirror.scene) puts a full-length mirror
and a falling clear glass teapot on the grass. Both scenes use the same
[registered splat set](../../scenes/lib/park.inc). Ray projects the original
Gaussians and checks their depth against its own ray intersections.

[![The mirror reflects the bicycle beside the falling glass teapot](../media/splat-mirror.png)](../media/splat-mirror.png)

For another dataset, start with the [PLY format and placement](../scene-format.md#gaussian-splat-sets).
For a scene made entirely in Ray, try the [round trip](round-trip.md).
The placement and optional tools below are specific to this example.

## Open the two scenes

Download the [INRIA pretrained models](https://repo-sam.inria.fr/fungraph/3d-gaussian-splatting/datasets/pretrained/models.zip)
and extract `bicycle/point_cloud/iteration_30000/point_cloud.ply` as
`scenes/assets/bicycle.ply`. The transform expects this particular
6,131,954-splat reconstruction of the [Mip-NeRF 360 bicycle](https://jonbarron.info/mipnerf360/).
Keep the data local. Build Ray normally and run either scene from the repository root.

```sh
./build/ray --inspect --scene scenes/optics/park-mirror.scene
./build/ray --inspect --scene scenes/physics/park-bench.scene
```

Use **Ctrl+P** and type `park` to switch scenes. Both files are in the
Project tree, under **physics** and **optics**. Open **Developer controls**
with **Ctrl+D**. Drag a body to lift it, drag empty space to orbit and
scroll to zoom.

| Files present | What to expect |
| --- | --- |
| Neither | Native objects and a small invisible support at the starting drop. The rest of the park has no ground. |
| PLY | Captured appearance, planar reflection, moving probes and approximate collision patches wherever the data supports them |
| PLY and matching RSC | The above plus a fixed environment, reconstructed mesh and support for local lighting on the captured surface |

## Follow a drop

1. Open **park-bench.scene**. Three stones land on the seat. Use **Drop gem**,
   **Drop six gems** or **Auto drop / stop**. To change the horizontal
   release point or interval, edit `drop-x` or `gap` and apply the settings.
2. Turn on **Show collision geometry**. Teal shows the prepared surface.
   Gold shows the faces currently held for nearby contacts. The counters
   report occupied pages, prepared faces and evictions. Lift a gem and
   move it to see where new detail appears.
3. Choose **Path** and **Drop on path** for a second landing. Then choose
   **Hillside** and **Drop on hillside**. The third location is beyond the
   prepared mesh. With just the PLY the same method works across the capture.
4. Use **Clear** to empty the simulation or **Restart** to replay the
   opening. **Home** restores the original camera without moving the bodies.

| Bench with added light | The same camera showing active contacts |
| --- | --- |
| [![Three stones on the seat](../media/splat-seat.png)](../media/splat-seat.png) | [![Prepared faces on the slats](../media/splat-active.png)](../media/splat-active.png) |

[![Hillside contacts generated from splats past the edge of the teal mesh](../media/splat-hill.png)](../media/splat-hill.png)

The hillside drop starts at x = −13. The prepared grid starts at x = −10.
Gold patches come from local opacity and orientation evidence. The gaps
between patches are real limitations of this approximation.

Open **park-mirror.scene** and switch the overlay on to see how much of
the bicycle, bench and ground the cache recovered. The wheel rims are
clearer than the thin spokes. Only the region around the teapot needs
detailed contacts here. **Drop teapot** adds another once the chute clears.

[![Teal bicycle and bench with gold contact faces below the glass teapot](../media/splat-bike.png)](../media/splat-bike.png)

| Viewer keys | Action |
| --- | --- |
| **Home**, **W**, **F** | Starting camera, wide view, path |
| **R**, **Space** | Restart or pause and resume with the capture loaded |
| **G** | Toggle the geometry inspector |
| **B**, **D** | Bench scene only. Drop six gems on the seat or three on the path |
| **H**, **J** | Bench scene only. View the hillside or drop three gems there |
| **C**, **V** | Bench scene only. Clear bodies or toggle added caustics on the cached surface |

## Reconstructing the surface

The optional preparation uses Qt 6 Gui, OpenMP, NumPy, SciPy and Pillow.
Run these commands from the repository root and reopen the scene.

```sh
d=build/bicycle
mkdir -p "$d"
g++ -std=c++20 -O3 -fPIC -fopenmp tools/splats/probe.cpp \
    $(pkg-config --cflags --libs Qt6Gui) -o "$d/probe"
export OMP_NUM_THREADS=10
OPENBLAS_NUM_THREADS=1 python3 tools/splats/pack.py "$d"
```

[The extractor](../../tools/splats/surface.py) samples a 400 × 225 × 475 grid at 0.08 scene
units from (−10, −10, −24). The orientation, scale and crop are specific
to the capture. The mirror scene estimates 0.08 meters per scene unit,
giving the frame a height of 2 meters and width of 0.76 meters.

1. Convert opacity to approximate optical thickness with `−log(1 − α)`.
   Distribute it across five samples along the longest covariance axis.
   Limit the axis scale to four cells to reduce streaks, then blur the grid.
2. Estimate ground height from the dominant low layer and interpolate
   across nearby holes. This assumes an upright scene. The ground under
   the bench is partly inferred. Suppress small grass clumps there.
3. Threshold the density at 0.53 and discard components smaller than 32
   cells. Place one vertex per boundary cell, join neighboring vertices
   around each crossing, smooth the surface and triangulate the quads.

This run produced 470,124 vertices and 947,650 triangles. Thin structures
can have holes. Nearby surfaces can merge. Beyond the reconstructed mesh, the [contact cache](pipeline.md#how-a-falling-object-finds-support)
can generate local support from the PLY. Objects can still fall through sparse regions. A density
estimate alone cannot distinguish transparency from missing evidence.

## Linking light and contact

[The packer](../../tools/splats/pack.py) writes `build/bicycle/bicycle.rsc`. An RSC1 header
holds the point count and probe side length. Six RGBA8 faces are followed
by a one-based triangle index and a confidence per splat (uint32 and
float32). Zero marks an unmatched splat. The packer matched 1,050,026
centers to triangle centroids within 0.24 units. The file ends with the
RSM1 mesh, storing vertex and triangle counts, float32 XYZ positions
and zero-based uint32 index triples. Numbers are little-endian.

Bullet searches the [local collision surface](../../docs/physics.md#manipulating-bodies)
along predicted trajectories. The photon pass retains full geometry.
The [resolve shader](../../shaders/splat_resolve.comp) checks both projected
depth and the confidence-weighted depth of nearby triangles against an
actual mesh hit. It adds a soft contact shadow from the bounds of each
live mesh and gathers photon deposits in the bench scene. The underlying
photographed lighting stays baked in. Depth discontinuities can give
false matches.

## What moves in the reflection

The mirror uses a second splat projection from the camera reflected
across the polished face. It clips centers behind the plane, reuses the
image while the camera and plane are stationary and applies the metal's
RGB reflectance. Where the reflected ray hits a live mesh, Ray keeps
the traced result. This supports one mirror, the first zero-roughness
metal box whose local Z axis is its thinnest dimension.

The gems and teapot opt into local probes. Move one and the light field
schedules a new cube of the capture near its new position. The fixed probe
in the cache supplies a fallback while the first cube fills. A local cube
approximates the whole object with a single viewpoint. Native geometry
participates in the actual glass paths. Caustics are disabled in the
mirror scene.
