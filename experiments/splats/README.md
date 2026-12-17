# Physics and light in the bicycle capture

[Park bench](../../scenes/physics/park-bench.scene) drops gems on the seat.
[Park mirror](../../scenes/optics/park-mirror.scene) puts a full-length mirror
and a falling clear glass teapot on the grass. Both scenes use the same
[registered splat set](../../scenes/lib/park.inc). Ray projects the original
Gaussians and checks their depth against its own ray intersections.

## Run the live client

Download the [INRIA pretrained models](https://repo-sam.inria.fr/fungraph/3d-gaussian-splatting/datasets/pretrained/models.zip)
and extract `bicycle/point_cloud/iteration_30000/point_cloud.ply` as
`scenes/assets/bicycle.ply`. The transform expects this particular
6,131,954-splat reconstruction of the [Mip-NeRF 360 bicycle](https://jonbarron.info/mipnerf360/).
Keep the data local. Build Ray normally and run either scene from the repository root.

```sh
./build/ray --view --scene scenes/optics/park-mirror.scene
./build/ray --view --scene scenes/physics/park-bench.scene
```

The PLY alone supplies the visible park. Without the optional cache below,
a small invisible box supports the drop. Without the PLY, Ray skips the park
and still loads the native objects. See [scene format](../../docs/scene-format.md#gaussian-splat-sets)
for other captures and synthetic exports.

Drag an object to lift it, drag empty space to orbit and scroll to zoom.
The following shortcuts apply in the viewer with a loaded capture.

| Input | Action |
| --- | --- |
| **Home** | Return to the authored camera |
| **R**, **Space** | Restart the drop or pause and resume physics |
| **G** | Inspect the reconstructed surface if cached |
| **W**, **F** | With the cache, look at the wider bench or the path |
| **D** | In the bench scene, release three gems over the path. They need the cache to land there. |
| **V** | With cached bench geometry, toggle the added caustics |

## Reconstructing the surface

The optional preparation uses Qt 6 Gui, OpenMP, NumPy, SciPy and Pillow.
Run these commands from the repository root and reopen the scene.

```sh
d=build/bicycle
mkdir -p "$d"
g++ -std=c++20 -O3 -fPIC -fopenmp experiments/splats/bicycle.cpp \
    $(pkg-config --cflags --libs Qt6Gui) -o "$d/preview"
export OMP_NUM_THREADS=10
python3 experiments/splats/bench.py "$d"
OPENBLAS_NUM_THREADS=1 python3 experiments/splats/pack.py "$d"
```

[The extractor](surface.py) samples a 400 × 225 × 475 grid at 0.08 scene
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
can have holes. Nearby surfaces can merge. Objects can fall off the
reconstruction, which ends well before the visible park does. A density
estimate alone cannot distinguish transparency from missing evidence.

## Linking light and contact

[The packer](pack.py) writes `build/bicycle/bicycle.rsc`. An RSC1 header
holds the point count and probe side length. Six RGBA8 faces are followed
by a one-based triangle index and a confidence per splat (uint32 and
float32). Zero marks an unmatched splat. The packer matched 1,050,026
centers to triangle centroids within 0.24 units. The file ends with the
RSM1 mesh, storing vertex and triangle counts, float32 XYZ positions
and zero-based uint32 index triples. Numbers are little-endian.

Bullet searches the [local collision surface](../../docs/physics.md#manipulating-bodies)
along predicted trajectories. The photon pass retains full geometry.
The [resolve shader](../../shaders/park_resolve.comp) checks both projected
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

The bench gems share a fixed environment sampled over the seat. The
teapot opts into local probes. Move it away from the bench and the
light field schedules a new cube of the park at its new position.
The probe approximates the whole object with a single viewpoint.
Only native geometry is intersected directly along individual glass
paths. Caustics are disabled in the mirror scene.

## Optional offline comparison

The separate CPU still renderer fits seven boxes to the seat for comparison.
Run the setup above first. Only this reference uses the board fit and
the exported photon file. For numbered training views also put
`bicycle/cameras.json` in `build/bicycle/`.

```sh
d=build/bicycle
python3 experiments/splats/bench.py "$d" --reference
for view in bench wide
do
    RAY_RADIANCE_PROBE="$PWD/$d/probe.png" RAY_CAUSTIC_DUMP="$PWD/$d/$view.rcf" \
        QT_SCALE_FACTOR=2 ./build/ray --scene "$d/$view.scene" --frames 180 \
        --screenshot "$d/$view-gems.png"
    "$d/preview" "$d" "$view" 1600 "$d/$view-base.png"
    "$d/preview" "$d" "$view" 1600 "$d/$view-lit.png" "$d/bench.rcf" 12
    "$d/preview" "$d" "$view" 1600 "$d/$view-result.png" "$d/bench.rcf" 12 "$d/$view-gems.png"
done
```

The foreground images must match the 4∶3 preview size. Adjust 1600 to
the actual screenshot width on a different display. Both views deliberately
read one settled photon field. Physics advances with elapsed time, so check
that the stones have settled in both captures. The last numeric argument
controls the display gain of the added light. Omit the gem layer to inspect
the light alone. Use a camera index in place of `bench` for a training
view without the foreground.

## How the offline reference works

1. **Find the boards.** Project the rotated covariance of each seat splat
   onto the horizontal plane. At each sample, estimate vertical transmission
   as `T = product(1 - alpha_i)`, using each splat's opacity and elliptical
   falloff. Run lengths where the row median falls below 0.5 give seven
   boards. The crop, basis, thickness and scene scale are hand chosen.
   `transmission.pgm` shows the result, with white for open space. This
   estimates coverage. Clear glass and missing geometry can both have low
   opacity. The fitted boxes use an opaque material and leave the gaps open.
2. **Sample incoming light.** Render six 256² views from above the seat,
   evaluating the degree-three spherical harmonics and compositing front
   to back. `RAY_RADIANCE_PROBE` reads an RGBA8 vertical strip ordered
   +X, −X, +Y, −Y, +Z, −Z. In the general camera shader a secondary ray
   escaping the scene looks up its direction in that probe. Primary misses
   keep the flat background for compositing. A single probe cannot reproduce
   local parallax at every gem, and the captured sky clips bright highlights.
3. **Estimate a key light.** On the upper cube face, find the brightest
   smoothed patch weighted by elevation. Integrate luminance times the
   elevation cosine and pixel solid angle. Place one white point source five
   units away and scale its intensity to match this relative irradiance at
   the center. Ray sends 13 spectral bands through the moving meshes. This
   concentrates broad skylight into a small source, so expect sharper
   caustics than under a real overcast sky. Absolute exposure is unknown.
4. **Receive the result.** Each [collider](../../docs/physics.md#manipulating-bodies)
   has a Bullet box and a photon primitive. It has no camera BVH root.
   `RAY_CAUSTIC_DUMP` exports the world-space hash at screenshot time.
   The preview reads the board tops and adds illumination only to nearby
   splat samples on that board. The constant spherical harmonic term serves
   as a rough color multiplier. Existing illumination stays baked in.
5. **Preserve small highlights.** In the seat crop 94.7% of projected
   footprints exceed a 5∶1 axis ratio. A single color per splat stretches
   light across the seat. For pixel displacement `d`, covariance `S` and
   projection Jacobian `J`, the preview estimates the contributing location
   as `center + S Jᵀ (J S Jᵀ + 0.3 I)⁻¹ d`. The pixel ray and this estimate
   must agree on the supporting board before the local photon lookup.
   The CPU reference uses a uniform background key and assumes a clear
   line of sight. The live version adds the depth comparison and approximate
   contact shadows described above.

The experimental RCF1 file starts with four magic bytes, a float cell size
and two uint32 values for pass count and sun interleaving. Then come 2²²
records with a uint32 cell signature and three uint32 fixed-point flux
channels. This reader targets the one-pass, 0.02-unit case and divides by
2²⁴ as defined in [spatial_hash.glsl](../../shaders/includes/spatial_hash.glsl).
