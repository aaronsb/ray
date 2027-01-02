# Scene format

A `.scene` file is a sequence of S-expressions. Parentheses group a form,
spaces separate arguments and a semicolon starts a line comment. Quote
paths and labels containing spaces. Use **Ctrl+Shift+B** to check an editor
buffer or `./build/scenecheck path/to/file.scene --dump` to inspect a file.

## A complete scene

```lisp
(physics off)
(camera (at 0 2.2 6) (target 0 0.9 0))
(var radius 1 0.1 2)
(material lens (type glass) (ior 1.5) (rgb 0.91 0.98 1))
(material tiles (type checker) (rgb 0.9 0.9 0.9) (color2 0.15 0.15 0.15))
(sun (azimuth 40) (elevation 55) (intensity 1.2) (ambient 0.08))
(floor (y 0) tiles)
(shape (sphere (at 0 $radius 0) (r $radius)) lens)
```

Y points up. The sphere’s center follows its radius, so it stays on the
floor when you change **radius** in Developer controls. Distances use scene
units. See [physical scale](physics.md#physical-scale) for conversion to meters.

## Names and expressions

| Form | Use |
| --- | --- |
| `(include "../lib/materials.inc")` | Expand a file relative to the including file. Ray loads each canonical path once and rejects include cycles. |
| `(let diameter (* 2 $radius))` | Bind a numeric expression. Define dependencies first. |
| `(var radius 1 0.1 2)` | Expose a number with default, minimum and maximum. |
| `(choice finish copper brass chrome)` | Expose a list of symbols or numbers. The first entry is selected initially. |
| `(seed 17)` | Set the random sequence used for generated values. |
| `(materials glaze 6 (type diffuse) (rgb (random) 0.4 0.5))` | Create `glaze-1` through `glaze-6`. Inside the form `(index)` starts at zero. |

Use `$name` for references. Included definitions share the same namespace.
A file in `scenes/optics` can use `(include "../lib/checker-floor.inc")`
to declare the checker material **and** the floor. Avoid defining either
again. The [material library](materials.md) covers inheritance and patterns.

[Scene math](../src/parametric/scene/scene_math.h) evaluates numeric forms
before their enclosing properties are read.

| Group | Forms |
| --- | --- |
| Arithmetic | `+`, `-`, `*`, `/`, `min`, `max`, `pow`, `mod`, `abs`, `sqrt`, `log`, `exp` |
| Angles | `(pi)`, `sin`, `cos`, `tan`, `atan2`. Trigonometric inputs use radians. |
| Rounding and ranges | `floor`, `ceil`, `round`, `fract`, `mix`, `clamp`, `smoothstep` |
| Symbol comparison | `(if-eq $cut dragon 2 1)` returns 2 when the cut is dragon and 1 otherwise. The two results must both be numbers or both be symbols. |
| Sampling | `(random)`, `(random high)`, `(random low high)`, `noise` and `fbm` with one to three coordinates |

## Analytic geometry

Wrap a geometry expression in `(shape geometry material-name)`. Apply
`(rotate x y z)` in degrees and a positive uniform `(scale s)` to a
primitive. Coordinates describe the unrotated primitive.

| Primitive | Example | Dimensions |
| --- | --- | --- |
| Sphere | `(sphere (at 0 1 0) (r 1))` | Center and radius |
| Box | `(box (at 0 1 0) (half 2 1 0.5))` | Center and half extents |
| Cylinder | `(cylinder (at 0 0 0) (r 0.5) (h 2))` | Base, radius and height along +Y |
| Cone | `(cone (at 0 0 0) (r 1) (h 2))` | Base, radius and height along +Y |
| Torus | `(torus (at 0 1 0) (major 1) (minor 0.2))` | Ring radius and tube radius |

`union`, `intersect` and `subtract` combine two or more operands from left
to right. `intersection` and `difference` are aliases. The entire solid
shares the material on the outer `shape`. This example cuts a bore through
a block.

```lisp
(physics off)
(material chalk (type diffuse) (rgb 0.84 0.86 0.89))
(sun (intensity 1))
(shape (subtract
  (box (at 0 1 0) (half 1 1 1))
  (cylinder (at 0 -0.1 0) (r 0.55) (h 2.2))) chalk)
```

Camera paths evaluate CSG intervals. The caustic pass intersects individual
analytic primitives, so a cut in a glass solid may disagree with its light
footprint. Static shapes supply visual geometry. For collisions use
[physics bounds or a colliding floor](physics.md#manipulating-bodies).

## Meshes and Bézier patches

![Glass, amber and chrome instances of the Utah teapot](media/teapot.png)

The [teapot scene](../scenes/showcase/teapot.scene) shares one patch group
between three instances. Its source uses `newell-patch`, also accepted as
`patches`, with a `vertices` list of XYZ triples and a `patch` form for
each 4 × 4 block of 16 zero-based indices. Ray tessellates these patches
before rendering. OBJ meshes use the same instance syntax.

These lines assume a file in `scenes/showcase`.

```lisp
(physics off)
(include "../lib/materials.inc")
(include "../assets/teapot-patches.scene")
(sun (intensity 1))
(instance teapot (at -2 0 0) (rotate -90 0 0) (scale 0.6) copper)
(obj-mesh dragon "../assets/xyzrgb_dragon.obj")
(smooth-mesh dragon (passes 32) (limit 0.01))
(instance dragon (at 2 0.95 0) (scale 0.015) (caustics off) amber)
```

The final argument names the instance material. `(caustics off)` here
excludes the amber instance from the sunlight mesh sheet pass. Camera
visibility still includes it.

### Colors and images from an OBJ file

Name `file-materials` as the instance material to use the OBJ's own
material library.

```lisp
(obj-mesh chapel "chapel.obj")
(instance chapel (at 0 0 0) file-materials)
```

Ray reads `Kd`, `Ke` and `map_Kd`. Its own line `translucent 0.6` lets a
thin leaf pass on that share of the sunlight it would reflect. The image path is relative to the
library and may contain spaces or backslashes. Ray ignores options such as
`-s`. It samples the image at the `vt` coordinates with bilinear filtering
and repeat wrapping, converts it to linear color and multiplies it by `Kd`.
Mip levels, smaller copies of the image, serve pixels that cover more than one texel, also in a mirror.
A mask always uses the full image. The images are compressed on the
graphics card, to a third of the size of plain texels.
A missing image prints a warning and leaves `Kd`.
Normals in the file are kept. Without them, Ray smooths across edges
flatter than 40 degrees.
Materials with a `Ke` glow ignore their images. A `map_d` mask cuts holes
where it is darker than half. If parts of the mask are transparent, its alpha
counts instead. Light and shadows pass through the holes. Edges are hard,
without partial transparency. Photons that cast caustics still treat the
surface as whole, and so does the planar mirror in a captured Gaussian
scene. The OBJ importer ignores other MTL maps, including bump.

### Relight a textured surface

Use a dielectric finish on a diffuse floor or as the material of a mesh
with UVs. The same scene works without an external material provider.
The files below are caller-supplied, relative to the scene or include.

```lisp
(material clay (type diffuse) (finish dielectric) (rgb 1 1 1)
    (albedo-map "clay.png") (normal-map "normal.png")
    (roughness 1) (roughness-map "roughness.png")
    (height-map "height.png") (relief 0.02) (occlusion-map "ao.png"))
(material smooth-clay (base clay) (roughness 0.65))
(floor (y 0) smooth-clay)
```

Each map is optional. Use identical orientation across the set. The floor
repeats once per scene unit, with U along +X and V along −Z. Meshes use OBJ
UVs. `scale` multiplies both coordinates, then the first two components of
`offset` translate them. All maps share filtering and the same sample point.

Add `(tile-blend 263056)` inside the material for irregular ground. The
unsigned 32-bit seed selects translations on a triangular grid. All channels
blend up to three samples with the same weights. Two broader octaves
vary tint without enlarging surface features. This costs extra texture
reads. Omit the property for exact repetition or authored UV layouts.
The translations follow the [Studies world sampler](https://github.com/splativerse/studies/blob/aa54ea8/materials/tiling.js).

| Channel | Interpretation |
| --- | --- |
| Albedo | sRGB colour multiplied by the material's linear RGB after decoding. |
| Normal | Linear tangent-space +Y. Red and green store X and Y. Ray reconstructs positive Z. |
| Roughness | Linear red multiplied by the scalar roughness, which defaults to 0.5. Set the scalar to 1 for the full map range. |
| Height | Linear red, with white highest. Requires positive `relief` up to 0.1 in tile widths. A single parallax offset leaves geometry, silhouettes and cast shadows unchanged. |
| Occlusion | Linear red scales indirect diffuse light. White leaves it unchanged. |

Direct camera shading uses a GGX lobe with 4% reflectance at normal
incidence. Sunlight and local point lights use their own light directions
and shadow visibility. A sphere light uses its centre for the highlight.
This is a local surface response. Indirect bounces, panel lights, grouped
splats and the distant landscape lighting field retain diffuse approximations.
CSG shapes lack UVs and reject this finish. A missing image produces a
warning and leaves that channel at its untextured value. Ordinary diffuse
surfaces keep their existing shading.

### Group triangles for distant views

A repeated OBJ mesh can suggest which faces should become a single
Gaussian at the finest optical level. For example, these OBJ comments
group the first six triangles and another four starting at index 10.

```obj
# ray-piece-v1 0 6
# ray-piece-v1 10 4
```

Each standalone comment gives a zero-based first triangle and positive
count in file order after fan triangulation. Comments may precede or
follow faces. Supply up to 65,536 ordered, nonoverlapping ranges per
mesh. Each range must fit and use a single material. Any invalid range
discards all hints for that mesh with a diagnostic. Leave gaps between
distinct surfaces by grouping each separately. Unlisted triangles keep
the usual pairing of adjacent faces.

Ray computes area, centre, covariance and facing from the displaced
vertices for both display levels and shadow summaries. Close tracing
keeps every triangle. When active, `view-sample` reports
`opticalPieces.groups` and `opticalPieces.triangles` across the shared
meshes built for display, counting each mesh once regardless of how
many instances are visible. For scatter resources, check for
`scatter-pieces-v1` under `planet` in `--forms` before emitting hints.

### Grouped representations

An OBJ can include a single standalone `# ray-aggregate-v1` comment.
Use it when the whole mesh represents a group and its faces approximate
optical area. Supply valid `ray-piece-v1` ranges in the same file.
Scatter producers should check for both `scatter-aggregate-v1` and
`scatter-pieces-v1` before emitting such a model.

When the mesh participates in display levels, Ray starts with Gaussian
pieces even at close range. The usual projected size and budget select
coarser levels. Pieces follow the projected depth across their footprints.
Optional spectral detail applies from the first level. Other meshes can
stay in triangles alongside the group. This hint has no effect with
missing or rejected piece ranges, duplicate or malformed aggregate
comments, or outside the level pass. Keep usable faces for fallback,
including meshes below the eight-copy threshold.

### Smoothing a mesh

Use one `smooth-mesh` per named OBJ or physics casting (`dragon` or
`teapot`). The example above shows the defaults. Each pass moves a
vertex halfway toward the mean of its edge neighbors. Open edges, split
seams and edges shared by more than two triangles stay pinned. Ray limits
total displacement from the input positions, then recomputes normals.
All instances share the result. The source asset stays untouched.

- `passes` takes an integer from 0 to 128.
- `limit` takes a fraction from 0 to 1 of the diameter of the enclosing
  sphere centered on the mesh bounding box. The default caps travel at 1%.
- Omit the directive or set either argument to zero to use the original mesh.

The [shared dragon settings](../scenes/lib/dragon.inc) expose **dragon-smoothing**
in **Ctrl+D**. See [the glass and steel comparison](dragon.md#the-dispenser-test)
to decide how much surface detail to keep.

## Gaussian splat sets

Add one optional Gaussian PLY to a scene with `(splat-set "capture.ply")`.
The path is relative to the file containing the form. A missing file
produces a warning and leaves the other objects visible. A present file
with an unsupported header or wrong length fails validation.

```lisp
(splat-set "garden.ply"
    (scale 2) (at 0 -1 0)
    (basis 1 0 0  0 1 0  0 0 1))
(material silver (type metal) (rgb 0.9 0.9 0.9) (roughness 0))
(shape (sphere (at 0 1 0) (r 1)) (update-probe on) silver)
```

Ray computes `at + scale × basis × position`. The basis consists of three
orthonormal rows. Defaults are zero translation, unit scale and the
identity matrix. The GPU projects the ellipsoids with their directional
color and compares depth with Ray objects. The viewer needs Vulkan ray
queries and enough storage for the capture.

The binary little-endian 3DGS PLY must contain only vertices, with float32
properties in order. Supply XYZ, normals, `f_dc_0` through `f_dc_2`, then
0, 9, 24 or 45 numbered `f_rest_*` coefficients for harmonic degrees 0–3.
Follow with logit `opacity`, three log scales and a scalar-first quaternion
(`scale_0` through `scale_2`, `rot_0` through `rot_3`). The ceiling is
16,776,960 splats, subject to device limits.

In a physics scene Ray can infer local collision patches from the PLY
without any bounds or extra files. For detailed support and photon reception add `(cache "garden.rsc")` inside
`splat-set`. The optional cache includes world-space triangles, associations
and a fixed environment. Regenerate it if the capture or registration
changes. A physics scene can also supply a finite support using
`(fallback (box (at 0 -1 0) (half 2 0.1 2)))`. It is used only when the
PLY is missing. See the [park registration](../scenes/lib/park.inc),
[cache preparation](splats/park.md) and [rendering pipeline](splats/pipeline.md).

### Local reflections and refractions

Set `(update-probe on)` on a physics `body`, or before the final material
name in a `shape` or `instance`. Each spawned body gets its own probe.
The default is `off`, which uses the fixed probe when available or the
scene sky. Local probes work directly from a loaded PLY without a cache.

The light field schedules one 128 × 128 cube face per frame across all
objects. A capture keeps one origin until all six faces are ready. The
previous cube remains visible in the meantime. Moving less than 2% of
the bounding diameter or less than one projected pixel defers a refresh.
The scheduler favors missing data, larger apparent diameters, greater
angular motion and longer waits. Radial travel counts even when the
bearing stays constant. Turning the camera alone can reuse the cube.

Each cube samples the captured surroundings at one position. Native
objects still participate in ray intersections. A moving probe can lag
behind the object. The [park mirror](../scenes/optics/park-mirror.scene)
also shows a planar reflection with camera parallax on the first polished
metal box whose shortest local axis is Z.

### Export and reload

```sh
./build/ray --scene scenes/showcase/basic.scene --frames 30 --splat-out build/basic.ply
printf '%s\n' '(splat-set "basic.ply")' > build/reload.scene
./build/ray --view --scene build/reload.scene
```

The default single view collects visible native surfaces with pinhole
rays. Ray traces additional directions at metal and glass hits and stores
degree-three spherical harmonics in a native PLY. Diffuse surfaces use
only the constant coefficient. Add `--splat-views 24` for a sweep around
the current target. The valid range is 1–64. `--frames` sets the settling
time at each stop. The command-line sweep holds the scene still after its
first capture. Later views add uncovered surfaces. Unseen surfaces, motion
and material definitions remain outside the bake.

Outdoor sweeps also sample the sky in every direction. The optional line
`comment ray_sky_v1 N` identifies the first N vertices as distant environment
splats. Ray uses their color and excludes them from depth and collision
support. The vertices are ordinary Gaussians in other viewers.

The optional PLY line `comment ray_camera_v1 ex ey ez tx ty tz mm`
records the first eye position and target in file coordinates plus the focal
length in millimeters. Ray applies the set transform to both points. An
authored `camera` replaces this hint. The file remains readable by viewers
that skip PLY comments.

With an imported set, Ray preserves the original vertex records and
transforms the new samples into that file's coordinates. Reuse its
placement when reloading and omit the old cache. Choose a different
output path and check the source dataset terms before sharing the result.

Use **Render → Export Gaussian PLY…** for the current view or
**Render → Export Gaussian sweep…** for several views. The
[round-trip walkthrough](splats/round-trip.md) shows a native scene,
its PLY-only reload and an edit baked into a second file.

## Camera and lens

A named `viewpoint` adds a button in Developer controls and an unmodified
letter shortcut. It changes the camera and focal length without restarting
physics. **Home** restores the starting camera. Use a unique lowercase
letter other than g, r or v. A shortcut cannot also trigger a physics hook.
The name `home` is reserved.

```lisp
(viewpoint wide (at -7.8 5.5 11.9) (target 1 -1 0) (focal-length 33) (key w))
```

Use `ray --viewpoint wide file.scene` to start the viewer at this pose
and lens before the first frame. Ray prepares terrain for that view.
**Home** still returns to the authored camera. Reloading or opening
another scene uses that scene's own camera. A later `viewpoint NAME`
command works as usual.

Callers can check for `viewpoint launch` in `ray --forms` before passing
the option. Use one name with a positional scene or `--view --scene FILE`.
Ray rejects unknown names and conflicts with camera or focal-length
tracks. Captures and automatic `--orbit` use their own camera controls
and reject this option.

`(camera (at x y z) (target x y z))` defines a look-at pose. Keep the eye
and target distinct and avoid looking straight along the Y axis. The
camera model uses a 24 mm vertical film gate.

| Render property | Default | Meaning |
| --- | --- | --- |
| `focal-length` | 30 | Millimeters, range 5–500. Longer lenses narrow the view. |
| `focus-distance` | 6 | Axial distance to the in-focus plane, range 0.001–1,000,000. |
| `aperture` | 0 | Lens diameter in scene units, range 0–100. Zero selects the pinhole and allows [camera fringing](light-field.md#a-glint-and-a-colored-edge) on glass. |
| `lens-samples` | 4 | Integer from 2 through 8 for pixels requiring physical pupil samples. |
| `lens-sampling` | `full` | `full` enables defocus throughout the view, `meshes` covers mesh bounds, `objects` also covers analytic object bounds. |

The [lens projection](light-field.md#focus-and-depth-of-field) reconstructs
opaque surfaces with a Gaussian footprint and traces the pupil where
visibility or reflection direction requires it. Selective sampling
expands bounds to account for defocus. A visible blur
transition is possible where extra lens rays stop. Reflections and
refractions still search the scene. See [tracks.scene](../scenes/materials/tracks.scene)
for a focus pull and [workspace controls](scene-controls.md#developer-controls)
for adjusting a live lens.

### Surface gravity

```
(surface-gravity 1.62)
```

This optional scene form supplies the local downward acceleration in m/s², from 0.001 to 100 inclusive. Use it once. Walking keeps the configured jump height and changes the time in the air. Dropped objects accelerate toward the ground. The sea and lakes use the same magnitude for wave dispersion. Gravity stays constant with height in this local approximation.

Without the form, walking retains 9.8 m/s² and landscape objects and waves retain 9.81 m/s². Standalone rigid-body scenes use their existing `(physics (gravity x y z))` vector separately. A host can check for `surface-gravity` in `ray --forms` before supplying it.

### Walking height

```lisp
(walk (height 0.64))
```

`walk` sets the eye height of the [walking camera](scene-controls.md#walk-through-a-scene)
above the floor, in scene units. The default is 1.6, which suits a scene in
meters. A building scaled by 0.4 needs 0.64. Walking speed, jump, step height
and body width grow with it.

```lisp
(land (seed 1))
```

`land` grows ground, plants and distant forest around the camera, wherever it
goes. It works without physics, and next to meshes that
stand still. The scene has to bring the models: an `obj-mesh` for each plant and one
named `covers`, with a triangle in the color of each kind of ground.
`python3 tools/landscape/generate.py folder --live` writes such a scene as
`folder/land.scene`. Read [ADR-017](adr/ADR-017-land-in-tiles-around-the-camera.md)
for how it works.

```lisp
(planet (seed 1))
```

`planet` does the same on a sphere with its own weather. Its default radius is 6,371 km.
The scene starts in a valley at 43.7 degrees north, where y is the height
over the ball in meters and north is -z. The camera can go anywhere, also far
out into space. The scene then moves along, unless it has solids, meshes, a
floor, point lights or spotlights of its own. The option `--planet` writes
such a scene as `folder/planet.scene`.
Read [ADR-018](adr/ADR-018-a-planet-of-tiles.md) for how it works.

```lisp
(planet (seed 1) (landforms plates (count 12) (seed 4)) (sea 0.71 water))
```

This planet has continents and ocean floors from 12 plates, and 71 % of its surface is under water. All but the first `seed` can be left out. A second `planet` adds to the first, so that scenes can share one, and no property may stand twice. [Continents and seas on a planet](landforms.md#what-a-scene-can-say) has the ranges and the defaults. Such a scene starts on dry land that the planet looks for.

### Clouds without a water survey

A renderer advertising `planet cloud-field-v1` can load an independent
Atmos snapshot. See [the fair sky](../scenes/planet/weather-fair.scene).

```lisp
(planet (cloud-field "sky/fair.cloud" "c965bf9f4402685fe00467736a89968bb14fb71357c951d3e6232c745a0d8940"))
```

The digest covers the exact file. Use a planet with air and ground.
Omit competing weather, cover and weather-grid forms. A scene can still
override the suspended substance, as the dust and smoke examples do.
A missing or changed snapshot fails the load. The sky supplies no sea
state. Inspect `terrain.cloudField` for the revision, digest, seed, tick,
local layer coverage, lower base and depth and both optical depths.

The JSON object contains only `kind` ("cloud-field"), `version` (1),
a nonempty `revision`, unsigned 32-bit `seed` and `tick`, two
`condensates` (drops or ice, lower then upper), and `rows`. Supply
one uniform sounding or a 128 × 65 spherical grid. Each 17-number
row concatenates slots 0–6 and 16–25 from the weather grid below.
Both formats share the optical projection and global sampling rules.
The independent field has no inset. The tick identifies the snapshot.
Advancing the scene clock does not compute another forecast.
Scene wind carries the visible cloud shapes of a uniform sounding.
A spherical survey or a storm band stays at its geographic coordinates.

Use [continents.inc](../scenes/planet/continents.inc) as the plate
template for a generated body. The [standalone example](../scenes/planet/continents.scene)
adds its own Atmos sounding. For valley scenes, use
[world.inc](../scenes/planet/world.inc) to supply your own weather or
[fair-world.inc](../scenes/planet/fair-world.inc) for the shared fair sky.
Load only one cloud source. The [elevated sounding](../scenes/planet/high-sky.inc)
is a control for light shafts seen from below the cloud base at 4,873 m.

To rebuild the example, set `RAY` to this checkout and run the following
from the Modules workspace. Copy the result beside its prescription
and update the scene digest if changing the inputs. Only the snapshot
is needed by the viewer.

```sh
cargo run --locked -p atmos --example cloud_field < "$RAY/scenes/planet/sky/fair.json" > fair.cloud
sha256sum fair.cloud
```

#### Localized storm cells

A viewer advertising `planet cloud-field-v2` also accepts version 2.
It requires the v1 background fields plus `radiusM` matching the scene
and a nonempty `storms` array of at most 128 rows. Each row is a
separate cell. The background should exclude their condensate.

| Slot | Meaning |
| --- | --- |
| 0–2 | Latitude, longitude and bearing clockwise from north in degrees |
| 3 | Warm side looking along the bearing, +1 right or −1 left |
| 4 | Zero-based index of the next cell for the low bank, self for no link |
| 5–6 | Base and top above datum in metres |
| 7–8 | Age and anvil spread, each in [0, 1] |
| 9 | Anvil spacing in metres, zero for an isolated cell |
| 10 | Through-cell optical depth |

The maximum bank chord and spacing are 60 km. Base is 1–18,000 m,
top at most 20,400 m and depth at least 100 m. Optical depth is
between 0.000001 and 100,000. Ray applies the projected fraction
`1 − exp(−depth)` once to the Gaussian areas. The storm can render
over an otherwise clear column. Both close and distant shapes use the
two supplied condensates. The camera reports `cloudField.stormCount`
for the whole field, independent of visibility.

[At ground level](../scenes/planet/storm-front.scene),
[from the east](../scenes/planet/weather-thunderstorm.scene) and
[at sunset](../scenes/planet/weather-storm-line.scene) show one
[squall line](../scenes/planet/sky/squall.json). The
[tropical view](../scenes/planet/weather-storm.scene) uses a separate
[cluster prescription](../scenes/planet/sky/tropical.json).

### Signed terrain from a provider

A renderer advertising `planet weather-grid-v2` accepts
`(weather-grid "file" "sha256")` on a planet with air, ground and a
liquid sea. Omit competing weather, cover and sea wind forms. The
digest covers the exact provider file. See the [reader](../src/parametric/scene/height_source.cpp)
for field names, units and validation.

With `planet weather-currents-v1` a v2 grid may include `currents`
and `currentHeight` together. The latter must equal the scene's
height-source SHA-256. Omit both for dry ground. Each array element
describes a continuous strip with `halfWidthM` from centre to the
outer support and at least two `knots` in downstream order. There
are at most 1024 intervals across the snapshot. Each knot contains
six numbers in order.

| Slots | Quantity |
| --- | --- |
| 0–2 | Unit direction in body XYZ |
| 3 | Surface elevation in metres above the datum, nonincreasing |
| 4 | Positive downstream speed in metres per second |
| 5 | Ice cover between zero and one |

The sea pass clips the strips against primary depth and uses the
liquid's attenuation and optics. Ripples travel with the local animation
clock. Full ice stops surface motion. Inspect `terrain.weatherGrid`
for `currentHeight`, `currentSpans` and `currentMotion`. These describe
the loaded field, independent of the viewing direction. For `goto` and `fly-to` with
`surface`, the highest visible strip provides at least 2 m of clearance
at arrival. The curved path also clears the strips while travelling.
Explicit destination heights still allow an underwater view. Physics
queries continue to sample the sea and lakes.

Inspect `terrain.cloudSource` in a camera report for `weather-grid`, `cloud-field`,
`local`, `clear` or `vacuum`. The separate `terrain.cloudsActive` flag
reports whether Ray constructed the cloud renderer. A fully transparent
grid skips the cloud renderer and keeps water and ice active. This
decision includes the entire inset and both global layers. A clear sky
at the camera alone cannot suppress clouds elsewhere.

The JSON snapshot has `version: 2` and a `condensates` pair ordered
lower then upper. Each name selects a suspension (`drops` or `ice`).
Both `tick` and the optional climate `seed` are unsigned 32-bit integers.
Ray uses the seed for cloud detail and travelling wave phases. A change
of tick alone keeps the random sequence. For archived snapshots without
a seed, cloud detail uses the scene seed and waves use station indices.
The 128 × 65 global grid starts at longitude zero and the south pole
and wraps eastward. Each row contains 26 numbers in this order.

| Slots | Quantity |
| --- | --- |
| 0–3 | Lower area fraction, base above datum and thickness in metres, upper area fraction |
| 4–12 | Lower wind and current in m/s, wave flux in W/m, each in body XYZ |
| 13–15 | Local and incoming wave energy in J/m², wet fraction |
| 16–19 | Lower optical depth, relative extinction centre, free rise fraction and outflow spread |
| 20–22 | Upper base above datum and thickness in metres, upper optical depth |
| 23–25 | Upper wind in body XYZ, m/s |

The 97 × 97 tangent inset around the survey anchor refines slots
0–2 and 16–19 in that order. Ray converts lower coverage to
`fraction * (1 − exp(−depth))` at each sample, then filters heights and
moments by projected coverage and blends the inset radially.

Lower clouds with through-cloud optical depth up to 0.35 use translucent
sheets. Ray smoothly increases the fraction assigned to individual banks
until depth 1.5, where banks take the full projected area. If the total
projected fraction is `c` and banks take `b`, the sheet transmits
`(1 − c) / (1 − b)`. This keeps thin layers from becoming isolated
opaque spots. The same split applies to distant decks. Lower sheets
below 0.1% projected coverage per filtered cell are culled.

The upper
veil uses wind-aligned streaks and sheets. It can cross clear lower
columns. Its area and through-cloud depth stay separate until projection.
Both layers share the renderer's lighting and shadow maps. In a camera report,
`terrain.sheetTilesByLevel` counts selected tiles for the shared lower
sheets and upper layer. `terrain.bankTilesByLevel` counts tiles for the
lower cloud banks. Both include empty tiles. `terrain.cloudShadowFrames`
records the terrain frame counter (`frame`), the last full cloud shadow
map upload (`global`) and the last independent patch upload (`nearPatch`).
Zero means no recorded upload. These are renderer frame counters. They
can advance several times between movie samples. Compare them within
the same scene and check the pixels separately for visible changes.

For a weather grid, Ray constructs one local ocean spectrum per frame
from the four surrounding grid points under the observer. Each point
retains up to eleven wind modes and one swell mode with its own current,
phase and direction. The renderer caches these modes by grid index,
preserves height and slope variance when combining nearby frequencies,
rotates them into the local frame and mixes amplitudes by the square
root of each interpolation weight. The total stays within the existing
48-mode packet. Explicit shoreline wind and lake spectra are independent.

Local water energy is the interpolated extensive energy divided by wet
fraction. Below 50% wet area Ray uses 0.5 as the divisor so waves taper
continuously to dry ground. `terrain.seaSurface` on v2 includes
`windSeaJm2`, `swellJm2` and `significantHeightM` where wet fraction
is at least 0.5. The rendered spectrum reports its RMS height through
`terrain.heightRmsM`. Multiply that value by four to compare with the
local significant height. Wave quantities under `terrain.weatherGrid`
and the reported east/south wind still describe the survey anchor.
A distant point query can sample the provider at its own coordinates,
but the current packet covers the whole visible sea with the same
observer-local spectrum.

A renderer advertising `weather-sea-ice-v1` also accepts two optional
fields together on a v2 grid. `seaIce` is a flat array of 8,320 numbers
in the same order as the global rows. Each value is the ice-covered
fraction of the entire cell and must lie between zero and wet area
(slot 15). `iceReflectance` holds three linear diffuse RGB values in
[0, 1]. Interpolate wet and ice areas separately before division.
There is no reported ice fraction on a dry cell.

`terrain.seaSurface` reports the local wet fraction and, when supplied
over water, ice fraction at the sampled position. Ray tints inundated vertices with the
provided reflectance and reduces the liquid reflection as ice cover
increases. The reflection mask uses 31 vertex values interpolated
across triangles. At full cover the diffuse surface remains and the
liquid pass skips the pixel. This regional mask supplies appearance.
It does not provide a collision surface or a moving ice boundary.
The `(ice ...)` form still declares an entire solid sea.

Archived v1 files have 16 global and three inset channels, with
effective lower cover already supplied. They only report the veil in
telemetry. The v1 reader does not synthesize an upper layer.

Cloud cover sets a projected area budget. Seeded variations in size and
spacing concentrate this area in banks, with smaller fragments between
them. Depth guides model selection independently of the footprint. A
shallow layer can have gaps at any cover fraction. Shapes stretch along
the local wind, and camera motion never reseeds them. Near the switch
to distant clouds, Ray measures coverage from these same shapes, then
blends into the filtered field. Lighting and shadows use the active
shapes. Size limits and overlap can change the realized coverage.

A renderer advertising `planet height-source-v1` accepts
`(planet (seed 1) (height-source "planet.height" "<sha256>") (sea 0.61 water))`.
Use the 64 lowercase hexadecimal digits of the SHA-256 of the exact file
bytes. The file is an opaque snapshot description of 1 to 65,536 bytes.
The operator sets `SPLATIVERSE_HEIGHT_PROVIDER` to an absolute path to a
trusted native library. A scene cannot choose the library. Missing code,
a bad digest or a rejected snapshot prevents the scene from loading.

The v1 C interface exports three functions.

```c
void *splat_height_open_v1(const unsigned char *bytes, size_t length, double radius_m, double sea_fraction);
int32_t splat_height_sample_v1(const void *handle, const double (*up)[3], size_t count, float *height_m);
void splat_height_close_v1(void *handle);
```

Open must own any data it needs after returning, or return null on failure.
Sampling must support concurrent calls on the same immutable handle and
return 1 on success. A batch of 1 to 65,536 unit directions uses +Y north,
+Z at zero longitude and +X east. Return one finite height in metres per
direction. A repeated direction must give the same height at every level.
Ray closes the handle after the last use. The provider runs in process.

Use ground on and an explicit partial sea. The default radius is
6,371,000 m. A host advertising `planet height-source-radius-v1` also
accepts a whole-metre `(radius ...)` with a signed survey and a layered
`weather-grid-v2` resource. With `height-source-clear-v1` the host may
instead supply explicit `(cover 0)` with no weather preset, cloud field
or weather grid. This preserves the signed ground when local weather is
unavailable. Use bare ground or a matching
[`height-source-stream-v1` stream](#placement-on-signed-terrain). The allowed range is 100,000 to
20,000,000 m. The height provider checks the datum against the recipe.
Keep gas profiles, ice, thermal fields and fixed scenery out of this
combination. An explicit radius adds `-r<metres>` to the terrain address.
Tile coordinates remain angular. Cloud heights, wind speeds and lighting
distances use physical units on the selected sphere.

The frame starts at latitude and longitude zero. This source replaces
landforms, the dry map, lake carving and relief synthesis. Terrain probes
retain negative heights. Ray fills the displayed sea to zero and applies
wave optics separately. The address includes the snapshot digest.
`whereami` reports `terrain.heightSource` and ready `heightPages` under
the camera. `selected` refers to the last terrain selection. With
`RAY_LOG_LAND=1`, each reported page includes the SHA-256 of the filled
65 × 65 grid in native float order, x varying first, before mesh construction.

### Dry terrain from a height map

An adapter can supply broad relief in metres with
`(planet (seed 1) (height-map "relief.map" "ridge-3" 0.5))`.
The optional scale defaults to 1 and must be positive and at most 1.
Use a complete [world map](../tools/worldmap/README.md) with a finite
`height` field, a matching `note terrain ridge-3` header and no sea.
Ray accepts scaled elevations within ±6,000 m, leaving headroom for
local detail. Omit other landforms and seas. A changed field needs a new
revision. The filename is relative to the scene. Ray checks the map
before replacing the current view and keeps the validated field in memory.

The example address prefix is `1-map-ridge-3@`. The scene origin is on
the reference sphere at zero latitude and longitude. Use `goto ADDRESS
surface` to stand at the local ground, including in a basin below the
datum. The `site-sample` result includes `terrain.heightMap` with the
revision ID, interpolated source elevation in metres and render scale.
Local `groundM` also includes Ray's finer procedural relief.

The default datum has radius 6,371,000 m. For a dry, bare height map in
vacuum, set a whole number of metres from 100,000 through 20,000,000.

```lisp
(planet (seed 1) (height-map "relief.map" "ridge-3" 0.5)
        (radius 4444066) (air 0) (cover 0) (bare 0.25 0.22 0.19))
```

This changes the address prefix to `1-map-ridge-3-r4444066@`. Ray keeps
the map and terrain detail at the same angular coordinates. Heights,
camera offsets and sampling footprints stay in metres. Gravity is an
independent input. Distant bodies use centre-relative metres. For a height map, explicit
radius requires ground and excludes liquids, ice, clearings and placed
local geometry or lights. The sun, optional terrain emission and distant
sky remain available.

A renderer advertising `planet radius-sea-full` also supports a whole
ocean at a specified radius within the same range. For example,

```lisp
(planet (seed 1) (landforms plates) (sea 1) (radius 10090199)
        (air 0) (cover 0) (bare .3 .2 .1))
```

Its address starts with `1-plates-sea1-r10090199@`. The datum controls
the ocean, atmosphere, wind anchor, reflection rays and collision surface.
Choose vacuum or a clear gas column with at least 50 scale heights per
radius. The seabed is estimated. A local solid can float here.

Check for `planet radius-sea-ice` separately before specifying the
radius of a completely frozen sea. Use the same radius range and
clear atmosphere options as for a liquid ocean. Keep ground on,
use `bare` and set cloud cover to zero. For a scene under
`scenes/planet`, try the following forms.

```lisp
(include "bare.inc")
(planet (seed 1) (landforms plates) (sea 1) (radius 4444066)
        (ice .62 .70 .78) (solid-facets 1.309 .06)
        (bare .3 .2 .1) (air 0) (cover 0))
(sun (azimuth 0) (elevation 12) (intensity 3.6))
(camera (at 0 3 0) (target 0 1 -10))
```

The address starts with `1-plates-sea1-r4444066@`. Check
`terrain.frozenSea` to confirm the phase. The ice surface lies on
the reference sphere. A [static reflection](#static-reflections-on-a-solid-layer)
is optional. Omit `solid-facets` for matte ice. Streamed pieces with
`frozen-sea` support rest on the ice. The estimated 4,000 m depth
gives no information about ice thickness. Skip `sea-wind` on this
surface. Partial seas, lakes, fixed scenery and clouds still require
the default radius.

Read `terrain.referenceRadiusM` on live, rendered and site samples.
`terrain.radiusM` describes the site footprint. Camera restoration checks
the supplied datum before applying a Cartesian position. Older samples
without a datum assume the default. Camera and tile origins use doubles.
The shader uses single precision for the reference sphere, so above
16,777,216 m adjacent whole metre radii can round to the same GPU value.

### Snow on a planet

```lisp
(planet (seed 1) (snow "earth.snow"))
```

`snow` names a file, relative to the file with this line. It says for which share of the year snow lies, by latitude and height:

```text
# From the south pole over the equator to the north pole
snow 3 4 2000
1 1    1 1
0 0    0 1
1 1    1 1
```

The first line has the number of latitudes, the number of heights, and the meters between two heights. A line for each latitude follows, evenly from the south pole to the north, with a share from 0 to 1 for each height, from the sea up. What follows a `#` is left out. Between two latitudes the height of the snow changes evenly. [How the planet uses it](planet.md#snow) is on the page about planets.

### Explicit surface placements

When `ray --forms` lists `scatter-v1` under `planet`, a scene can supply
the complete set of surface instances. For a scene in `scenes/planet`:

```lisp
(include "plants.inc")
(planet (seed 1) (scatter "site.json"))
```

Ray resolves the JSON path relative to the scene and reads the file once
at load. For example, `site.json` can place a single tree.

```json
{
  "version": 1,
  "id": "shore-1",
  "instances": [
    {"id": "stem-42", "model": "aspen", "variant": 1,
     "latitudeDeg": 43.7, "longitudeDeg": -10, "scale": 0.8, "turnDeg": 11}
  ]
}
```

Use the model name and zero-based numeric suffix from
[plants.inc](../scenes/planet/plants.inc) in separate fields. Latitude
ranges from −90 to 90 degrees, longitude from −180 to 180, scale from
0.01 to 2 and turn from −360 to 360 degrees around local up, measured
from the cube face's x axis. Keep nominal scaled tree height within 54 m.
Each instance needs a unique ID. Use 1–128 printable characters without
spaces for all IDs. The file can contain at most 8 MiB and 32,768
instances. Each level-zero terrain tile (128 nominal metres per side)
holds up to 800 trees and 1,640 small models (grass, bush or fern),
counted before filtering. Invalid input fails scene loading.

When `planet` also advertises `scatter-sample`, the JSON object may
include `"smallPolicy": "sample"` alongside `version`, `id` and
`instances`. Omit the field for
strict validation. With sampling enabled Ray filters out water and
clearing exclusions first, then selects up to 1,640 eligible small
meshes per level-zero tile. Each ID has a stable rank from its UTF-8
bytes, with ties settled by ID. List order and camera motion do not
affect selection. Tree counts and file-wide limits remain strict.

When Ray also advertises `scatter-layered`, include
`scenes/planet/layered.inc` in place of `plants.inc`. Set `smallPolicy`
to `layered`. The extended palette adds `sward` variants 0, 1 and 2,
each a short, open group of 96 bent blades. A small instance can carry
`"secondary": true`. Omit this key for primary instances. Ray rejects
secondary trees and any secondary field in a strict or sampled file.

The original 1,640 primary slots per level-zero tile retain their own ID
ranking. Up to 4,920 secondary instances fit beside them. Layered scenes
use 16 active small-plant tiles instead of 64 within the same total instance
allocation. `terrain.scatter.secondarySupplied` and `secondaryAccepted`
are subsets of the corresponding totals. A secondary root passes the
same water and clearing checks as any primary root. No parent link is required.

With `scatter-meadow`, include `scenes/planet/meadow.inc` and select
the layered policy. It supplies `meadow` and `tall-grass` variants 0–2.
Each has 480 blades with a common root plane. Using any of these meshes
enables the meadow path. Ray deforms these shared meshes once at scene
load using the steady wind vector driving the waves. A validated
shoreline observation supplies an east/south frame. Otherwise the
scene wind or the default wave forcing applies. With calm wind the
geometry retains its original shape.

Lateral displacement increases quadratically above the root plane.
`terrain.scatter.steadyTipLean` is the ratio of tip offset to model
height. This illustrative response saturates at one half. The transformed
mesh supplies both near geometry and the Gaussian hierarchy. Sway over
time and contact for every individual blade remain open.

When Ray advertises `scatter-prototypes`, a layered file can supply 1 to
64 shared models in a top-level `prototypes` array. For example, declare
`(obj-mesh sprig0 "sprig0.obj")` in the scene and use this JSON file.

```json
{
  "version": 1, "id": "bank-1", "smallPolicy": "layered",
  "prototypes": [
    {"model":"sprig","variant":0,"heightM":0.34,"trunkRadiusM":0,"flexible":true}
  ],
  "instances": [
    {"id":"root-1","model":"sprig","variant":0,
     "latitudeDeg":43.7,"longitudeDeg":-10,"scale":1,"turnDeg":11}
  ]
}
```

The model starts with an ASCII letter and uses at most 64 ASCII letters,
digits, underscores or hyphens. Append the variant (0 through 3) to form
a unique mesh name. Stock names are reserved. Include a mesh for each
declaration and each referenced stock model. Bind materials with
`mtllib` and `usemtl` in the OBJ. A mesh with neither inherits material 0.

Place the contact at the origin with +Y up. Declare a positive height
in metres at most 54, with the top of the mesh within that height.
Zero trunk radius selects the small instance budget. A positive radius
supplies trunk contact. Flexible models share the wind deformation across
local geometry and splats. The scene keeps the accepted placements while
tiles and detail can leave memory. Read `terrain.scatter.prototypeCount`
to count custom shapes. Multiple materials can require separate distant
Gaussians even in a single spatial cell.

With a scatter file, an empty list leaves the entire planet without plants.
Omit the field to retain procedural placement. Use ground on and omit
`bare`. Ray excludes roots in water and clearings at a fixed two-metre
nominal resolution. Surviving roots attach to the current ground triangles.
Level zero uses the mesh instances, including small plants. Levels one
and two use sketches of the same tree models. Layered scenes also use
filtered sketches of their small meshes at both levels. Meadow scenes
merge grass by material in 8 m and 32 m bins at levels one and two.
Coarser levels merge the trees too. Level six uses a single Gaussian
per occupied tile and material. Beyond it the terrain palette takes over.
`fieldGaussians` counts these merged pieces in active tiles before
view filtering. `sketched` counts the represented placements.

Meadow scenes weight the projected size of small plants by 0.65 for
detail selection. The shared frame budget still applies. With
`RAY_LOG_FRAMES=1`, `small-meshes` and `small-splats` count the small
instances in the frustum for each representation. The sun map uses the
compact grass sketches separately from the near canopy litter estimate.
A separate low leaf area channel in the canopy map reduces diffuse
sky light on the ground under nearby groups. It fades from 45 m to
120 m and leaves direct sunlight and lamp intensity alone.

Small meshes rest at their authored roots while
trunks extend into the ground by up to 10 cm. The underlying palette
remains procedural. At walking range, Ray shades fallen leaves under
the projected crowns of the supplied trees. Litter fades as the pixel
footprint grows from 2 to 6 cm. It adds no instances or collision shapes.

The camera sample's `terrain.scatter` reports the patch ID, `supplied`,
`accepted` and `capacityDropped`. The number excluded for water or
clearings is `supplied - accepted - capacityDropped`.
Ray reports `submitted` as the sum of `trees`, `small` and
`sketched` in active tiles before visibility tests. These counts include
offscreen placements. `distant` reports support for stands beyond level two.
A terrain address alone does not identify the patch.

### Streamed surface placements

A launcher can supply one local worker executable through
`SPLATIVERSE_REGION_WORKER`. The scene can name **data only**. With
`planet scatter-stream`, the scatter file may contain a relative
`stream` path to a sibling provider resource. The palette is loaded
once. Authored placements retain ownership of their occupied regions.
With `scatter-solid-stream` a bare scene can also choose `support` set
to `ground` or `frozen-sea`. The latter requires continuous frozen water.
Older static scenes and standalone geometry need no worker.

<a id="placement-on-signed-terrain"></a>
When Ray advertises `planet height-source-stream-v1`, a signed terrain
survey can carry a layered prototype stream. Put the same 64 lowercase
hex digits from the planet's `height-source` SHA-256 in the scatter
object's `heightSource` field. Leave `instances` empty. Ray rejects a
missing or mismatched terrain binding before publishing the scene.

A planted stream can also declare `detailSpan` when Ray advertises both
`height-source-detail-v1` and `scatter-detail-v1`. The rectangle stays
in page coordinates. The worker uses the requested physical radius for
survey centres, plant contacts and exclusions, and returns positions in
the same chart as the base page. A refinement must use the same digest
and radius as that page.

Ray sends the digest as `heightSource` alongside `radiusM` and ground
samples in both local requests and wider canopy surveys. The worker
should reject a different terrain or radius. Weather can change while
the ground remains the same. Omit `heightSource` on other streams.

With `scatter-detail-v1`, a layered planted stream can declare
`"detailSpan":16` alongside `stream`. Supported spans are 4, 8, 12 and
16 nominal units. Such streams may declare up to 72 shared prototypes.
This changes neither the instance budget nor the eight-bit index into
the model list in each reply.

Ray keeps the original page while it requests a replacement with
`"detail":[left,top,right,bottom]` on the full level-zero request.
The half-open rectangle follows the camera in four-unit steps. Each
neighbour uses its own axes. Return the complete page with stable IDs
and a `detail` object for provider counts. Ray applies the ordinary
support tests and layered budgets to the combined set. When more than
4,920 eligible secondary records compete, up to 3,690 inside the rectangle
get first choice, with the remainder selected across the page. Rare model
protection and stable rank order apply within each set. The primary
budgets are unchanged. Ray retains one original page for each active
owner and restores it when the rectangle leaves. Stale or failed
replacements leave the resident page intact. A changed digest triggers
a rebuild of the affected vegetation leaf. Inspect `detailBounds` and
`detail` in the surface stream report. These describe the worker page.
Use frame-matched selection diagnostics to check submitted instances.

For streamed low cover alone, the first compact page retains separate
silhouettes for the light map. Within its horizontal footprint Ray
keeps individual pages through 300 m and compact pages through 900 m
of page distance. Magnification and page bounds can extend those
ranges. The shadow on the receiver fades over the last half of the
900 m slant range and also fades near the horizontal edge.
With a valid map and no authored casters, splats blend from sampled
sunlight to the map over 190–250 m. This leaves the local ray budget
and map dimensions unchanged. Retaining pages longer can increase
the number of field splats drawn during ascent.

Ray passes the resource as an argument to the trusted worker. Each
placement request names an owned cube-face region at level zero. The
three-part `home` is the face and two indices. Each of the 64 rows in
`cells` supplies seven numbers in order, a three-component unit direction,
elevation, sea datum, grade and fraction of five wet probes. A ring of
36 measurements surrounds a detailed planted region.

Coarse and detailed ground requests include an optional `reliefM` array
in the same order as `cells` (X varies fastest, then Z). Each of its 64
rows gives the four edge midpoint elevations in metres above the same
datum as the centre, ordered −X, +X, −Z, +Z. These probes lie half a
cell (8 nominal chart metres) from the centre and together with it
determine the wet fraction.

The optional `profileM` array uses the same 64 rows. Each row contains
12 finite elevations in metres above the same datum, grouped by direction
(−X, +X, −Z, +Z). Each group gives the existing ground heights at 2, 4
and 6 nominal chart metres from the centre, in that order. Together with
the centre in `cells` and the edge in `reliefM`, these trace four ground
intervals. The intermediate heights do not affect the wet fraction.
Frozen-sea requests, sparse surveys and halo samples omit both arrays.
For a rooted level-zero page, the full and canopy-only requests share the
same 36 neighbouring cell measurements in `halo`, including across cube
edges. Changing detail leaves the provider's boundary conditions intact.

The provider resolves its own rules and returns a bounded list
of IDs, chart positions, model references, scales and turns, plus a
two-channel material grid. The adapter documents the
[record layout](https://github.com/splativerse/bodies/blob/main/looks/README.md#inspecting-a-streamed-surface).
All mesh contacts use the level-zero surface, including exclusions for
water and authored clearings. The immutable source is scoped to a scene.

At most four processes serve background tile builders. Identical
outstanding requests share work. Each process has a queue of 32 and a
five-second deadline per exchange. One transport retry is allowed.
Ray retains up to 64 detailed and 256 coarse replies, and separately
caches 128 terrain measurements. Detailed GPU residency and the
lifetime of each reply differ. A warm mesh may need a new request
for entity inspection. `terrain.surfaceStream` describes the camera
region. `terrain.scatter` measures the submitted frame across regions.
`RAY_LOG_FRAMES=1` records `field-splats` after choosing projected detail
and before GPU culling. Initial grouping counts alone do not measure
how many Gaussians reached the display.

### Follow one page into the shadow maps

For a planet, copy the three integers in `terrain.surfaceStream.home`
from `whereami`. Start a new run with `RAY_LOG_FRAMES=1` and
`RAY_LOG_SHADE_TILE=face,x,z`, replacing the names with those numbers.
The tile address is relative to the active planet. The trace follows
its level-zero page and whichever ancestor currently represents it.

* `shade-visible` is the current level. Zero means individual instances,
  positive values mean a coarser page and −1 means no selected page.
* On `mapped 1`, `shade-level` records the source level at submission.
  `shade-lag` counts land updates until the map copy. `shade-local`
  and `shade-wide` report inclusion in each map's input set. Carry
  these values forward by scene and recorded frame until the next
  copy. Start a new comparison on teleport or scene replacement.
* A page can be visible and contribute to neither grid. Inclusion
  alone says nothing about the shadow at a particular receiver.
  Check the light, camera and image separately.

When a coarse map at the observer's position outlasts the arrival
of its detailed page, Ray schedules one replacement once the page is
shown and pending work settles. A submission with `shade-arrived 1`
identifies a refresh triggered solely by that arrival. The existing
copy interval applies.
Neighboring pages can still change independently.

### Projected ground finish

The planet capability `ground-finish-v1` accepts a previously declared
diffuse dielectric material with an albedo map. Ground must be enabled.
For example, add `(ground-finish mineral)` inside the planet after defining

```lisp
(material mineral (finish dielectric) (rgb 1 1 1) (roughness 1)
  (albedo-map "base.ppm") (normal-map "normal.ppm")
  (roughness-map "rough.pgm") (height-map "height.pgm")
  (occlusion-map "ao.pgm") (relief 0.01))
```

Each repeat covers one projected metre. Ray selects a plane from the
dominant component of the body radial direction. Primary hits on exposed
land use the same mip filtering and tangent convention as a UV mesh.
Existing ground takes over as the projected pixel grows from 2 to 8 cm
or distance grows from 24 to 48 m. Streamed ground cover reduces the
finish share. Sea and secondary hits keep their original ground.
Height shifts texture reads only. Projection can change at dominant-axis
boundaries. Set `RAY_LOG_FINISH=1` to inspect the image bindings. A zero
index means that channel is unavailable. If albedo is unavailable,
the existing ground remains visible.

### Local material on a solid surface

Add `(surface-mix "ground.json")` to a planet with ground enabled.
It accepts a bare surface or any placement policy, including no scatter.
A renderer advertises this independently as `surface-mix` under `planet`.

```json
{"version":1,"id":"sample-1","latitudeDeg":0,"longitudeDeg":0,
 "widthM":8,"side":2,"rg8":"AAD/AP+A//8="}
```

The centre anchors a tangent square. Width is 1–1,024 m and side is
2–1,025 nodes including both edges. The bottom row runs west to east
and rows advance north. Encode exactly two bytes per node in standard
padded base64. The first channel is the area fraction of fine soil,
the second the organic mat fraction. Each ranges from 0 to 255. They
can overlap. The example runs from coarse mineral at the southwest
corner to full fine soil and organic cover at the northeast corner.

Ray bilinearly samples the static grid, then adds world-fixed surface
detail. The effect fades over the outer tenth of the half-width, from
24 to 48 m of view distance and up to a 5 cm pixel footprint.
`terrain.surfaceMix` reports the resource ID and frame. The material
remains the same as instances switch between meshes and splats.
Without a supplied grid the ordinary terrain palette applies. Plant
shadows and tree litter remain separate. The grid has no collision
geometry, species labels or growth rules.

### Inert fragments

With `fragment-v1` in the `planet` line of `ray --forms`, a bare scene can
attach a small, fixed set of pieces without loading plant models.

```lisp
(include "bare.inc")
(planet (seed 1) (bare .23 .20 .16) (fragments "site.fragments.json"))
```

The file lives beside the scene. For example, this block is at the equator
on the prime meridian.

```json
{
  "version": 1, "id": "outcrop", "support": "ground",
  "instances": [
    {"id":"b7","model":"block","latitudeDeg":0,"longitudeDeg":0,
     "axesM":[1.2,0.8,0.6],"turnDeg":25,"burialM":0.18,"albedo":[0.3,0.27,0.21]}
  ]
}
```

The provider chooses every point and linear RGB diffuse albedo. Ray shapes
a convex `block` or tapered `chip` from the instance ID and model. The three
dimensions are full lengths in metres along east, north and up before rotation.
Positive turns run east toward north. The bottom starts `burialM` below the
rendered triangle at the placement. Only the centre is sampled, so a large
piece can overhang a slope. `ground` skips wet sites. `frozen-sea` requires
`ice` and positive sea coverage, and skips sites outside the frozen interface.
It uses the filled tile, even over a deep bed. On a completely frozen
sea the scene can supply the radius with `radius-sea-ice`. Older scenes
that omit the radius keep the nominal sphere.

Ray validates the snapshot at load. Use unique instance IDs with the same
limits as scatter. Latitude is in [−90, 90], longitude in [−180, 180], turn in
[−360, 360], each axis in [0.03, 8] m, burial in [0, height) and each colour
channel in [0, 1]. The limits are 8 MiB, 4,096 pieces, 64 distinct float RGB
triples, 64 occupied level-zero tiles and 800 pieces per tile. A malformed or
over-budget resource rejects the scene.

Ray groups each tile’s pieces into powers of two by longest axis, with up to
32 triangles per piece. It measures the largest piece in each group at the
distance to the nearest point in the group’s bounding box. A group enters
the local ray tree at 0.7 pixels and leaves below 0.5 pixels. A longer lens
or a taller image keeps smaller features visible at a given distance.

While a group is visible, the terrain selector asks for its original support
triangles even when the surrounding hills coarsen. Pieces and ground share
the same transform across frame changes. Each terrain traversal allows 32
extra splits within the existing tile pool. A group with unavailable support
waits. This can still cause a visible transition under pressure. There is no
distant proxy, collision or motion for these pieces yet.

If Ray advertises `fragment-fines` under `planet`, the patch can also
include one optional `fines` object alongside `instances`. For example,
to cover 20% of a 40 m square with 1.5 mm grains, use this value.

```json
{"latitudeDeg": 0, "longitudeDeg": 0, "widthM": 40, "diameterM": 0.0015, "share": 0.2}
```

All five numbers are required. The centre follows the same angular
limits as the pieces. `widthM` is the full side along local east and
north (0.1 to 1,024 m). `diameterM` ranges from 0.00001 to 0.03 m.
`share` is the mean covered area fraction from 0 to 1. The camera
reports this input in `terrain.fragments.fines` when supplied.

Ray varies colour and surface normals on the selected support. It
filters two bands, individual grains and groups eight diameters wide,
using the pixel footprint along the ground. Variance scales with the
area fraction. Both bands fade at the patch edges and between 32 and
48 m from the eye. The material stays anchored when the camera frame
changes. This detail adds no instances, contact geometry or separate
shadows. Omit the field or set `share` to zero for the base material.

The camera sample’s `terrain.fragments` reports ID, support, tile and group
counts, `extraSplits`, `supplied` and `accepted`. The accepted pieces divide
into `resolved` (full geometry submitted before visibility tests), `proxy`
(currently zero), `subpixel` (below the group threshold) and `unavailable`
(requested but lacking active support). `submitted` counts resolved and
proxy pieces together.

### Bare ground

From a scene in `scenes/planet`, use the ground palette on its own.

```lisp
(include "bare.inc")
(planet (seed 1) (bare 0.28 0.25 0.23))
```

With `bare` nothing grows on the planet. Its ground is rock that sends back about this share of red, green and blue, some of it a little darker and some a little brighter, and snow stays white where it lies. The heights are the same as without it.

[bare.inc](../scenes/planet/bare.inc) supplies the usual frame and the
`covers` mesh for terrain materials. Ray skips the forest tiles and plant
instance buffers. Explicitly placed meshes still appear. The `bare` field
in the planet form controls growth, so keep it when using this include.

Scene generators can check for `planet/bare.inc` on the `include` line
of `ray --forms` and for the file in the selected scene directory.
If either is missing, use [plants.inc](../scenes/planet/plants.inc).
That still works with `bare`, though the loader reads all the plant files.

`(air 0)` in the same place takes the air away, and with it all clouds and the weather. The sky is black by day, the sun is white at any height, and only the sun, the ground around and the faint light of the night reach a place. A positive value up to 1 scales atmospheric density relative to Earth. The default is 1. Cloud cover is independent of this density. The sun of the scene keeps its color and intensity as they would arrive at the ground of the Earth where it stands 30 degrees high, so one sun serves for all bodies of a system.

`(ice 0.62 0.7 0.78)` in the same place freezes the sea. It keeps its level and its coasts, and has this color in place of that of water.

### Static reflections on a solid layer

When `ray --forms` advertises `solid-facets` under `planet`, an optional
dielectric interface reflects the sky, clouds and sun above the diffuse color.
For example, the following layer uses an illustrative surface roughness.

```lisp
(planet (seed 1) (sea 1) (ice .62 .70 .78) (solid-facets 1.309 .06))
```

The first number is the refractive index relative to the surrounding medium,
from 1 to 3. The second is dimensionless RMS slope along each of two tangent
axes, from 0.001 to 0.5. A single isotropic Gaussian slope distribution
applies at all distances. The pass uses the same sea-level mask as a liquid
surface. The layer stays solid for walking and collisions. It has no wave
spectrum, buoyancy, transmission through the layer or resolved relief.

This form requires ground on, positive sea coverage and `ice`. It excludes
`sea-wind`. Without the form, the surface stays matte. For a controlled
comparison keep the camera, exposure and sun fixed and set the index to 1,
which gives zero Fresnel reflection. Check `terrain.solidFacets` in
`whereami` or `site-sample` for the applied `refractiveIndex` and `rmsSlope`.

### Clear gas columns

If `ray --forms` lists `gas` under `planet`, a scene can supply the optical
depths of a cloudless atmosphere directly. For example, in a scene
under `scenes/planet` use

```lisp
(include "bare.inc")
(planet (seed 1) (bare 0.25 0.22 0.19) (cover 0)
        (gas (height 5684.93) (scatter 0.219955 0.408884 1.02774)
             (absorb 0 0 0)))
(sun (toward 0 0 1) (intensity 3.6) (haze 0.000025))
```

`height` is the exponential scale height H in metres from 1,000 to
20,000. Each triple gives dimensionless vertical optical depths for
640, 550 and 440 nm, in that order. Each depth must be nonnegative.
Scattering plus absorption may reach 8 per band. Specify both triples,
including explicit zeros. A gas column replaces `air`, requires ground
and `(cover 0)`, and includes no default ozone or suspended particles.
For an unsupported profile a caller can explicitly select a legacy
preview. Omit the numeric column to keep the existing Earth model.

At the datum each coefficient per metre is its optical depth divided
by H. It decreases by a factor of e with each H above the datum. The
stated depth is integrated to infinity. The renderer uses a 100 km top,
so the applied fraction is `1 − exp(−100000 / H)`. The [column tables](atmosphere.md) use the scene radius. Scattering uses the Rayleigh phase function. Absorption
removes light without generating a scattered source. Camera rays and
reflected rays share the same transmission calculation.

Scene sunlight retains the legacy thin-air convention. Set the
reference color and intensity for the sun under Earth air at 30°
elevation. The `haze` setting still calibrates that reference and enables
landscape features such as exposure. It adds no aerosol to the numeric
column. For visual comparisons hold exposure fixed. Sky ambient light,
multiple scattering and the three wavelength bands remain approximations.

Camera and site reports include `terrain.gas` with the applied inputs,
`wavelengthNm`, `referenceRadiusM`, `topM`, `columnFraction` and
`zenithTransmission` at the datum. With the primary enabled a site
report adds `surfaceHeightM`, `primaryCosine` and `primaryTransmission`
for the centre sample. These transmissions come from the same lookup
table as the rendered light and exclude terrain shadows.

### A second directional light

Check for `directional toward color intensity shadow` in `ray --forms`.
One extra source can light directly visible bare ground on a dry height
map with `(ground on)`, `(air 0)` and `(cover 0)`. The map, optional
radius and terrain palette follow the [dry terrain contract](#dry-terrain-from-a-height-map).

```lisp
(sun (toward -1 0 0.6) (color 1 0 0) (intensity 0.6) (ambient 0))
(directional (toward 1 0 0.6) (color 0 0 1) (intensity 0.6) (shadow on))
```

All four `directional` properties are required once. Ray normalizes the
nonzero `toward` vector in planetary Cartesian axes. Linear RGB components
range from 0 to 1, intensity from 0 to 1,000 in the same scene units as
the sun. Zero intensity disables the extra source. With the primary
off, the second source still illuminates the ground. Both lights share
the Earth-at-30° reference calibration even in vacuum.

The second light contributes above the local radial horizon. With
`shadow on` Ray checks one ray toward it against the loaded meshes and
solid shapes. With `shadow off` only the horizon and surface orientation
limit its contribution. This version has no second sky disk, penumbra,
distant eclipse, bounce or thermal heating. The primary keeps its own
lighting, shadows and heat. Additional scene geometry can block the
second light on the default sphere. Only the terrain receives it.

When the extra light is present, `terrain.directionalLights` records
both sources in order. Entries carry `slot`, `towardWorld`, `color`,
`intensity`, `enabled` and `shadow` (`primary`, `local-hard` or `off`).
In `site-sample`, each entry includes `incidence`, the nonnegative
cosine at the footprint centre against the radial normal, or zero for a
disabled source. Local slopes and blockers still affect the pixel.
`terrain.thermal.primaryOnly` describes the thermal model when present.

Run `python3 tests/directional.py` from the Ray checkout on a Vulkan
display for a fixed-exposure comparison. An optional directory argument
keeps the generated scenes, reports and images.

### Thermal emission from dry ground

When `ray --forms` lists `thermal` on the `planet` line, Ray accepts
`(thermal base normal)` in a vacuum with dry ground and no lakes. Give
both values in W/m² from 0 to 10¹². Omitting the form disables emission.
For a hot surface in a file under `scenes/planet`, try

```lisp
(include "bare.inc")
(planet (seed 1) (bare 0.28 0.25 0.23) (air 0) (sea 0)
        (thermal 140.77 1600000))
(sun (toward 0 0 1) (intensity 3.6))
```

`base` is constant power. `normal` is additional absorbed power where
the primary stands overhead. Multiply it by the positive part of the
cosine between the primary direction and the radial up vector. The
night side keeps the base term, as does the entire globe if the sun is
disabled. Reflected sunlight is separate. Emission adds once to the
ground mesh before camera exposure. Placed objects keep their own
materials.

The ground emits as a blackbody at the temperature given by
`T = (power / 5.670374419e-8)^(1/4)`. At normal incidence this example
reaches about 2305 K. Camera reports include `terrain.thermal` with
the applied flux terms, primary direction in planetary coordinates,
normal temperature and Planck radiance at 640, 550 and 440 nm.
`site-sample` also gives incidence, power, temperature and radiance for
the centre and each neighbour. These are narrow bands in W/m²/sr/nm.
The display uses a fixed compression of 10 W/m²/sr/nm per scene unit
to coexist with relative scene light levels. Reflected light and
camera output have no absolute radiometric calibration. This model
assumes instantaneous equilibrium with a single primary and ignores
terrain shadows and heat transport. A session can also
[measure only the emitted light](scene-controls.md#measure-thermal-emission)
at three wavelengths on bare terrain.

### Geographic placement

Add `(placement-origin 12 -40 305 90 2)` inside `planet` to place the
scene's fixed mesh instances, lamps and vegetation clearings together.
The arguments are latitude north and longitude east in degrees, height in
metres above the reference sphere, yaw in degrees about local +Y, and
uniform scale. Here a local metre spans two metres and +X points north.
At zero yaw the axes are east, up and south. Height is independent of scale.
Lamp radii scale with the mesh. Lumens stay fixed.

One placement applies to the whole group, including forms loaded by
`include`. The camera, sky, terrain and streamed scatter keep their original
frames. The viewer restores the group's local transforms at each change
of camera origin. The provider is responsible for fitting a rigid group to
the terrain. Use ground on, with no floor, CSG, local-solid, point or spot
lights. Omit the form to anchor ordinary static meshes on planetary terrain
in the starting frame. The camera can still fly around the planet and
return. See [travel limits](scene-controls.md)
for scenes with fixed local objects.

### Clearing vegetation

```lisp
(clear (box 755.6 -1266 763.6 -396) (margin 1))
```

`clear` keeps the plants of a `land` or a `planet` off a place, such as a
street. The box is the lowest x and z, then the highest, in coordinates of the
scene, and it has no limit in height. `margin` makes it wider on all sides and
is 0 without one. No tree and no small plant stands in there, though a
crown or a tuft can lean over the edge. Forest in the distance leaves out the
same places. Repeat the form for more boxes. They may overlap, and thousands
are fine. Other plants, and the ground itself, stay as they were.

### Beyond the planet

```lisp
(planet (seed 1))
(distant ringed (at 0 30000000 -90000000) (r 2600000) (axis 0.3 0.9 0.2) (turn 30)
  (picture "ringed.png") (rings (inner 3400000) (outer 6000000) (picture "rings.png")))
(distant gray (at 384400000 0 0) (r 1737400) (color 0.12 0.12 0.12))
(far-lights "sky.lights")
```

`distant` puts a ball into the sky. It needs a name, a place and a radius.

| Property | Default | Meaning |
| --- | --- | --- |
| `at` | | Meters from the center of the planet. y leads to its north pole, and longitude 0 lies toward +z |
| `r` | | Radius in meters |
| `axis` | 0 1 0 | Toward the north pole of the ball |
| `turn` | 0 | Degrees that the ball is turned to the east around its axis |
| `color` | 1 1 1 | The share of red, green and blue that it sends back |
| `picture` | | An image around the ball, from 180 degrees west on the left to 180 east, with north at the top. `color` multiplies it |
| `light` | the sun of the scene | A star of its own, as in `(light (toward 1 0 0.2) (strength 385))`: the way from the ball to that star along the axes of the planet, and its light against that of the sun of the scene, both outside the air. Another planet of the same star needs it |
| `rings` | | A flat disc around its equator with `inner` and `outer` in meters and a `picture` from the inner edge on the left to the outer one. The alpha of the picture is what the disc hides, seen from straight above |
| `sheet` | | One spherical scattering layer with its own depth map and eastward drift |
| `veil` | | A homogeneous spherical shell with constant optical properties |

Use `whereami` or `view-sample` to inspect the distant spheres in the
loaded scene. The `distant` object appears when the scene has any spheres.
`count` covers all of them. Normally `spheres` lists up to 16, the explicit
focus first and then the others in scene order. A live [surface preview](scene-controls.md#preview-directional-lights-at-another-time)
with `epoch-spheres` includes the complete set. The report covers loaded
inputs, including objects outside the field of view. Per-frame movie logs
omit this list.

Each sphere has an `id`, world `center`, `radius`, unit `axis` and eastward
`turnDeg`. Coordinates and radii use scene units. An explicit `focus` adds
`distant.focusId` and `distant.metresPerUnit`. Multiply `radius` by that
scale for the physical radius. A scene may omit the scale.

`picture.status` is `absent` for a plain sphere, `unloaded` for a requested
map that Ray could not use, and `loaded` for an accepted colour map. Loaded
pictures include `width`, `height` and `rgbaSha256`. The lowercase SHA-256
covers decoded RGBA8 pixels in row order from top left, before texture
compression, without padding, metadata or filenames. For example, compute
`hashlib.sha256(image.convert("RGBA").tobytes()).hexdigest()` on the same
decoded image in Pillow. `reliefApplied` says whether the separate relief
texture was accepted, in which case `reliefRange` gives its range in radii.

For a sphere with its own `light`, `distant.spheres` includes the
normalized `lightTowardWorld` vector and relative `lightStrength`.
Spheres inheriting the shared sun omit these fields.

#### Optical depth maps

A distant sphere accepts a uniform outer `veil` and one mapped `sheet`.
Both are optional. The scene supplies the optical inputs. Ray samples
them for the eye and for light reaching the sphere. A sheet can represent
a supplied cloud layer. It does not create local terrain weather or
calculate how much ice or gas is present.

When `ray --forms` lists `veil` under `distant`, a sphere can carry a
uniform shell. It works with or without a picture or a sheet.

```lisp
(distant example (at 0 0 60000000) (r 5000000) (color .15 .12 .09)
  (veil (inner 1.015) (outer 1.025) (depth .12) (albedo .7 .8 .9)))
```

Both distances are ratios to the sphere radius. The shell starts at
or above 1 and ends at or below 2. The outer radius must exceed the
inner radius in single precision. If the sphere has a `sheet`, the
veil starts at or above the sheet's outer face. Set `depth` to the
optical depth of one radial crossing, positive and at most 100.
Each RGB channel of `albedo` gives a scattering fraction from 0 to 1.
Three zeros give pure absorption. Omit the veil for an empty shell.
The sphere report lists `veil.innerRatio`, `veil.outerRatio`,
`veil.depth` and `veil.albedo`.

Ray attenuates light passing through the shell on its way to the sphere
or sheet and again on the way to the eye. A camera can enter the shell.
The single-scattering estimate uses isotropic scattering and the sphere's
shadow. It omits multiple scattering and shadows cast onto the veil by
sheets and rings. The unresolved point representation omits the veil.

When `ray --forms` lists `sheet` under `distant`, a scene can add a thin
layer above a ball. The layer also works in a frame with `(ground off)`.

```lisp
(distant example (at 0 0 60000000) (r 5000000) (color .15 .12 .09)
  (sheet "layer.png" (radius 1.012) (depth 2) (drift .00003) (albedo .9 .92 .96)))
```

The map follows the same longitude and latitude as `picture` at epoch
zero. Its red byte divided by 255, without gamma correction, multiplies
`depth` (0 to 100) to give vertical optical depth. The radius ratio must
exceed 1 in single precision and be at most 2. Drift is signed radians
per second in [−1, 1]. Positive drift moves the map east relative to the
ball. Ray uses the applied epoch, including live previews, and assumes
zero when the scene has no epoch. Rewinding follows the same path.

When `distant` lists `sheet-depth16`, a thin sheet or finite band can use
`(precision 16)` to retain small differences in optical depth. Supply
an RGBA8 PNG with the high byte in red, low byte in green, a copy of
red in blue and alpha 255. Ray multiplies `depth` by
`(256 * R + G) / 65535`. It averages this linear scalar for each mip
level and uploads the result as uncompressed `R16_UNORM`. If the device
cannot upload and filter this format, Ray warns and omits the sheet.

```lisp
(sheet "fine.png" (precision 16) (radius 1.012)
  (depth 2) (drift .00003) (albedo .9 .92 .96))
```

The direct light crosses the layer on its way to the surface. Reflected
light crosses again toward the camera. The sheet uses the rings' approximate
single scattering law with RGB albedo components from 0 to 1. Both sides
can show beyond the limb. Unresolved point sources omit the sheet. Rings
and sheets do not cast shadows on each other.

When `distant` also lists `sheet-band`, an optional `thickness` gives
the full radial width in units of the ball's radius. For example, on a
ball of radius 5,000 km this band runs from 400 to 600 m above the surface.

```lisp
(sheet "layer.png" (radius 1.0001) (thickness .00004)
  (depth 2) (drift .00003) (albedo .9 .92 .96))
```

Each edge must exceed one radius, be at most two radii and remain
distinct from the other edge in single precision. A missing or zero
thickness selects the original thin sheet.

By default a column has uniform extinction through its height, with the same
total vertical optical depth as the thin sheet. Ray clips the path at
the eye, the solid surface and the two spherical boundaries. It samples
four equal steps on each visible half chord. Each step uses the map at
its midpoint and interpolates optical depth toward the light between
its ends. Light reaching a scatterer samples each half chord once.
For the shadow on the solid, Ray takes eight steps when a detail tile
is loaded and one otherwise. This approximates horizontal variation
along long grazing paths. Ray omits multiple scattering and adds no
collision surface. Inside the band, a camera can
see the material above as well as the attenuated surface below. For
balls with a positive thickness the camera limit is 1.000002 radii.
The wheel scales the gap above the surface when orbiting a target
inside such a ball.

With `sheet-profile`, a finite band can also carry four fractions of
its vertical optical depth in order of increasing radius.

```lisp
(sheet "layer.png" (radius 1.0001) (thickness .00004)
  (profile .05 .2 .35 .4) (depth 2) (drift .00003) (albedo .9 .92 .96))
```

Each quarter spans the same radial distance. In the example the
outermost quarter accounts for 40% of the depth. A ray going straight
out from the middle sees 75% of the column. Each fraction must be
between zero and one. Ray normalizes the sum if it lies within one
millionth of unity and rejects larger errors. It reports the applied
values as `sheet.fractions` in the camera sample.

For each view or light segment Ray intersects the three internal
spheres and weights the path length in each quarter by its relative
extinction. A ray grazing the edge may cross only the outermost quarter.
The horizontal map and detail filter still use the full geometric
footprint. The radial integral is exact for constant lateral depth.
Lighting within a step and scattering still use the approximation above.

When `distant` lists `sheet-shear`, a finite band with a profile can
also specify a second drift rate.

```lisp
(sheet "layer.png" (radius 1.0001) (thickness .00004)
  (profile .05 .2 .35 .4) (depth 2)
  (drift .00003) (upper-drift 0) (albedo .9 .92 .96))
```

Here the lower two quarters move east and the upper two stay fixed
relative to the ball. Both rates use signed radians per second in
[−1, 1]. Omit `upper-drift` to move all four quarters together.
Each phase comes from its rate times the applied epoch. The sheet
report adds `upperDriftRadPerSec` and `upperPhaseRad` (wrapped to ±π)
only when the upper rate is supplied.

A step spanning both halves uses the same midpoint and footprint for
each phase. Ray weights the two map samples by the optical path in
their respective quarters, for both viewing and lighting. Each half
carries its own copy of the same pattern, including any detail tile.

When Ray advertises `sheet-flow`, a profiled band with `upper-drift`
can keep a single large-scale pattern while finer structures shear.

```lisp
(sheet "layer.png" (radius 1.0001) (thickness .00004)
  (profile .05 .2 .35 .4) (depth 2) (albedo .9 .92 .96)
  (drift .00003) (upper-drift -.00001)
  (flow .00002 .015 .0004 -.02 .0008)
  (detail "tile.png" 4096))
```

The five flow inputs are the shared drift, then two amplitude and
rate pairs. The drift can reach ±1 rad/s, each amplitude ±0.1 rad
and each rate ±40 rad/s. At epoch `t` in seconds, let `y` be the sine
of latitude. The eastward displacement of the coarse map in radians is

```text
phase = sharedDrift * t
a = amplitudeA * sin(rateA * t)
b = amplitudeB * sin(rateB * t)
shift = phase + a * sin(11 * y) + b * cos(23 * y)
```

Ray wraps the time-dependent angles to ±π in double precision.
The sheet report includes `flow.phaseRad`, `flow.sineRad` and
`flow.cosineRad` for the applied phase, a and b. The eye and shadow
paths sample the same shifted map. Only the optional detail uses the
separate lower and upper drifts. Ray also rotates the upper tile by
180° to separate the two patterns, even at equal drift rates. When
a tile is too small to resolve, only the shared map contributes.

With `sheet-detail` in the same capability list, a finite band can
include `(detail "tile.png" 4096)`. Supply an even number from 2 to
16,384. The tile wraps that many times around the equator and half as
many times from pole to pole. Without `flow`, it follows the base map.
The detail always uses linear red in BC4, the default for the base map.
The detail multiplies the local depth by twice its
red value. A value of 0.5 leaves the depth unchanged. The same
modifier applies on paths to the eye and to the light.

The filter accounts for both the pixel and the projected length of each
sample. To hide repetition at a distance, the modifier fades to 1 as
the frame diagonal at that distance spans 0.5 to 1.25 local tile widths.
It also fades to 1 as the cosine of latitude falls from 0.1 to zero.
Ray allocates all base maps before detail tiles. If a tile cannot load,
the base layer keeps its original depth.

With `sheet-taper` in the `distant` capability list, a band can narrow
where the detail tile carries less optical depth.

```lisp
(sheet "layer.png" (radius 1.0001) (thickness .00004)
  (profile .05 .2 .35 .4) (detail "tile.png" 4096) (taper .5)
  (depth 2) (drift .00003) (albedo .9 .92 .96))
```

`(taper K)` takes one finite number from 0 to 0.75 inclusive. It requires
positive thickness, a profile and a detail tile. All quarters must share
one drift. Ray rejects `upper-drift` and `flow` with taper, even if the
rates or taper are zero.

Let `d` be the filtered tile red value before fading and `w` the detail
weight after the distance and latitude fades. The local band retains
a fraction `1 − K w (1 − d)` of its width. All four quarters shrink
about the optical centroid, the sum of each profile fraction times its
quarter midpoint (⅛, ⅜, ⅝, ⅞ from the inner edge). Ray divides extinction
by the retained fraction to preserve the local radial optical depth
after detail modulation. Both view and light rays use this rule.
At full weight the example keeps 75% of the width at `d = 0.5`.
At zero weight or with an unavailable tile the band keeps its full width.

The report includes `sheet.taper` for an explicit value, including zero,
when both maps are loaded and the sheet has positive depth. Omit the
field in the scene to retain the original profile and report.

The [regional cloud comparison](https://github.com/splativerse/splativerse/blob/main/docs/reference/milestone-6.md#regional-clouds-in-ray)
shows how 16-bit depth reduced visible contours in one supplied map. A
1024 × 512 base map with mip levels costs about 1.33 MiB in R16 and
0.33 MiB in BC4. Higher precision leaves the number of samples along a
ray unchanged. Close views through a finite band at a shallow angle can
still show streaks.

The sphere's `sheet` report gives `radiusRatio`, `depth`, `driftRadPerSec`,
`phaseRad` (wrapped to ±π) and `albedo`. A finite band also reports
`thicknessRatio`. A `loaded` status includes the same dimensions and
decoded digest as a picture. Only a sheet requesting 16 bits reports
`precision` with value 16. Its `rgbaSha256` still covers the decoded
RGBA8 rows before unpacking. A loaded sheet with zero depth has
no optical effect. An `unloaded` sheet leaves the underlying ball visible. A requested tile adds `sheet.detail` with
`repeats`, its own `status` and, when loaded, `width`, `height` and
`rgbaSha256`.

To check a time change, compare `sheet.phaseRad` (or `sheet.flow.phaseRad`
for the shared map) with `sheet.rgbaSha256` and `precision`. A [live preview](scene-controls.md#preview-a-rotating-focus)
can move the pattern while reusing the same texture. To change the
underlying map, load a new scene.

#### Surface relief

A distant surface can also supply relief. A PNG with the text key
`radiusHeightRange` uses RGB for colour and straight alpha for a linear
height field. The value is the height span divided by the sphere radius,
greater than zero and at most one. Alpha 0 and 255 represent the low and
high ends. Only height differences affect shading. An untagged surface
keeps spherical lighting. Ring pictures always use alpha for opacity.

Ray filters the scalar map separately from colour, computes slopes along
the local east and north directions and lights them with the body's star.
The sphere still sets coverage, the horizon, ring shadows and collision
bounds. Unresolved points use the mean colour. If the scalar image exceeds
the texture budget, the colour image still works.

#### Visibility and motion

Ray draws the local planet, clouds and air in front of distant spheres
regardless of distance. A surface preview can move their centres with
[`epoch-spheres`](scene-controls.md#preview-directional-lights-at-another-time).
In a groundless scene an attached camera can [follow a rotating focus](scene-controls.md#preview-a-rotating-focus)
while the centres stay fixed. Distant bodies cast no shadow on the planet
or on each other. Mirrors, glass and cameras with a nonzero `aperture`
omit distant bodies.

`far-lights` names a file, relative to the file with this line. It has a line for each light, at most 65,536:

```text
# x y z, lux, red green blue
0.31 0.80 -0.51  0.0000025  1 0.95 0.9
```

The first three numbers are a direction along the axes of the planet. Lux is the light that arrives before any air, and of the color only the ratio counts. Exponents such as `2.5e-6` work in this file. A light fills few pixels and keeps its brightness at any size of the picture. Such lights are faint. They show at night, when the [exposure](planet.md#automatic-exposure) opens.

With `(planet (seed 1) (ground off))` the planet itself is not there, and neither are its air and its clouds. The frame can hold a giant with its moons and lights beyond them. Use [frame.inc](../scenes/planet/frame.inc) for shared lens and flight settings without a cover palette or plant meshes. Scenes that include [plants.inc](../scenes/planet/plants.inc) still load those files. Ray keeps any explicitly placed geometry and skips terrain and forest buffers. All places still count from the middle of that planet. The camera circles its `target` when you drag the mouse, at any distance, and the wheel goes nearer and further. So a `target` in the middle of a ball lets you look at it from all sides. A flight with **F7** gets slower on the way to a ball and ends above it.

### Fixed axes without ground

For a world-space catalogue, the `planet frame-canonical` capability gives
the camera a deterministic starting frame. A seed is optional. The
following scene looks along world +X towards the centre of the sphere.

```lisp
(planet (ground off) (frame canonical))
(camera (at 0 90000000 0) (target 1600000 90000000 0))
(distant example (at 1600000 0 96371000) (r 500000))
(sun (toward -1 0 0) (intensity 1))
```

The anchor is the zero-latitude, zero-longitude point at world
`(0, 0, 6371000)`. Local axes are east, up and south. Convert local
camera or geometry coordinates `(x, y, z)` to world coordinates with
`(x, -z, y + 6371000)`. The inverse maps `(X, Y, Z)` to
`(X, Z - 6371000, -Y)`. Omit the translation for directions.
Distant sphere centres, poles and `sun toward` already use world axes.
`whereami` reports world coordinates and uses the address prefix
`canonical@`. The datum serves as a coordinate reference only. Existing
seeded scenes without this field keep their original starting frames.

## Lights and receivers

- `(sun (azimuth 35) (elevation 60) (intensity 1.2) (color 1 0.98 0.94) (radius 0.27) (ambient 0.05))`
  sets directional light. Azimuth starts at +Z and increases toward +X.
  Angles and the apparent disk radius are in degrees. A direction vector
  can replace the angles. On a planet `(toward x y z)` can replace them too: the way to the sun along the axes
  of the planet, as for a [distant body](#beyond-the-planet), wherever the scene starts. `color` and `intensity` then
  say how its light arrives at the ground where it stands 30 degrees high.
  `(haze 0.000025)` is the part of the light that haze takes away per meter
  at the ground. It works in landscapes, which are scenes of 32 or more
  meshes without physics or caustics, and all scenes on a land or a planet. They have the air of the Earth, where
  one unit is a meter and the air is densest at y = 0.
- `(planet (seed 1) (weather warm-front) (cover 0.6))` selects a bundled
  [Atmos field](#clouds-without-a-water-survey). These standalone names
  select fixed snapshots. Use a supplied field for a particular climate,
  location and time. Ray no longer simulates fronts or rotates weather to
  the camera. With no cloud request the sky has no generated clouds.
  Gaussian files still contribute their authored geometry.
- Positive `cover` from 0.05 to 0.95 sets the occupied fraction of the
  lower layer before optical projection, or the upper layer for wisps.
  This keeps the other layer, winds and any storm cells. Omitting the
  fraction preserves the snapshot bytes. A changed fraction appears in
  the revision and digest under `terrain.cloudField`.
- `(planet (seed 1) (air 0.00514) (cover 0))` keeps a thin atmosphere and
  removes generated clouds and cloud samples from a Gaussian file.
  Distant forest in the file remains. Check for `cover-zero` on the
  `planet` line of `ray --forms` before requesting this mode.

  | Standalone request | Bundled Atmos snapshot |
  | --- | --- |
  | Positive cover alone, `today`, `fair`, `trades`, `showers` | fair |
  | `warm-front`, `warm-sector` | warm-front |
  | `overcast`, `low` | overcast |
  | `wisps`, `high`, `polar` | wisps |
  | `cold-front`, `thunderstorm` | squall |
  | `storm`, `tropics` | tropical |

  Unknown names warn and select fair. Missing or corrupt explicit fields
  fail to load. Rebuild Ray after replacing the bundled files.

- `(substance rust (scatter 0.975 0.9 0.78) (absorb 0.025 0.1 0.22) (ahead 0.889) (back 0.094) (share 0.743))`
  is matter in suspension, such as dust or smoke. `scatter` and `absorb` are what
  each unit of optical depth does to red, green and blue. `ahead` and `back` are
  the mean cosines of the two lobes of a Henyey-Greenstein phase function, `share`
  is the light in the first, and
  `(glow r g b)` is light of its own. `(planet (weather fair) (substance rust))`
  makes all clouds of it.
- `(wind (speed 9) (azimuth 115))` carries the clouds of a landscape and their
  shadows along, in units per second and in degrees as for the sun.
  Spatial fields and linked storm cells remain geographically anchored.
  `(blown 62)` starts the scene as if the wind had blown for 62 seconds,
  which gives other clouds. A second `wind` replaces the first.
  Use `(wind (speed 0) (azimuth 0))` for a calm sea. Engines advertising
  `wind speed-zero` keep this distinct from a missing speed. Omitting the
  speed retains the open-sea default of 6 m/s east and leaves lakes calm.
  The default open-sea spectrum assumes 500 km of fetch.
  Camera and site reports expose `terrain.fetchM`, `windSpeedMps` and
  `windDefaulted`. The components `windXMps` and `windZMps` describe motion
  toward positive x (east) and z (south) at the scene origin in the
  `scene-xz` frame. Azimuth is measured from +z toward +x. These inputs
  drive the sea spectrum independently of local cloud drift.
- `(sea-wind (at lat lon) (offset east north) (toward degrees) (speed mps))`
  sets the ocean wave spectrum from [shoreline fetch](landforms.md#shoreline-fetch)
  measured once at a wet point. Latitude and longitude are in degrees.
  The optional offset is in metres. Direction runs clockwise from north.
  This setting leaves cloud motion and lakes unchanged.
- `(bounce 0.7)` sets how much of its speed a body keeps when it hits the
  ground of a land, from 0 to 1. See [bodies on a land](physics.md#bodies-on-a-land).
- `(background 0.1 0.12 0.16)` gives the miss color when sunlight is off.
  Ambient controls the diffuse environment separately.
- `(light (at 0 4 2) (rgb 1 0.9 0.8) (intensity 6))` creates a point source.
  An emissive analytic shape can also light diffuse surfaces.
- `(lamp (at x y z) (lumens 4500) (rgb r g b) (r 0.15) (beam 130) (aim x y z))` puts a lamp on a land or a planet. The sun of the scene needs `haze`, and without it the loader refuses the lamp. It gives off the light that `lumens` says and fades with the square of the distance. `beam` is the width in degrees at half the brightness, from 1 to 180, and focuses the same light, so a narrow beam reaches further. Without `beam` or with 0 the lamp shines all around, and without `aim`, a point, a beam shines down. Numbers have no exponent, so a million is `1000000`. Up to 4,096 lamps are used, together with point lights, spotlights and glowing shapes, which light like a sphere with as much surface. Lamps close together merge with distance, and ground below a lamp gives back a part of its light.
- `(spot (at 0 5 0) (aim 0 0 0) (rgb 1 1 1) (intensity 10) (angle 30 24))` creates a spotlight in landscapes with `haze`. The two angles in degrees, from the middle to the edge and to where it starts to fade, become one soft beam. Other scenes load a `spot` and do not show it, and no scene shows its `gobo`. Use the [physics projector](physics.md#projector-and-prism) for a patterned beam.
- `(floor (y 0) tiles)` names an infinite receiver. Append `(collision on)`
  inside the form for physics contact.


### A mobile solid on a planet

Ray builds advertising `local-solid box` in `--forms` can release one
unanchored box in the original scene frame. The example below is a slab
over calm water. Save the scene under `scenes/` so the relative include resolves.

```lisp
(include "planet/bare.inc")
(material fluid (type liquid) (density 1000) (tension .072) (ior 1.333))
(material pale (type diffuse) (rgb .8 .88 .96))
(planet (seed 1) (bare .2 .2 .2) (sea 1 fluid) (cover 0))
(sun (azimuth 105) (elevation 44) (intensity 3.6) (ambient .34))
(wind (speed 0) (azimuth 0))
(local-solid sample-1 (box (half .30 .06 .30)) (density 917) (at .125 .25 0) pale)
(camera (at .125 .95 1.5) (target .125 0 0))
```

Use one identifier of 1–64 ASCII letters, digits, dots, underscores,
colons or hyphens, written as a symbol. Declare the diffuse material first.
The three half extents in metres each range from 0.03 to 0.30. Density
ranges from 10 to 30000 kg/m³. The starting centre uses scene x, y, z
in metres, each between −100000 and 100000. Choose a point clear of
solid ground. This form needs a planet with ground enabled. Use the
default radius or a supported continuous ocean at an explicit radius. Standalone `physics` scenes remain separate.

Once body shaders are ready, the solver releases the box at rest with
its local y axis pointing up against gravity. The starting coordinates
stay fixed even if the observer moves during preparation. The solid then
moves and rotates freely, subject to the same contacts, drag, buoyancy
and capacity limits as a dropped box. `drop nothing` clears it. Reloading
the scene starts it over. The [immersion calculation and report](landforms.md#floating-and-sinking-objects)
describe how to inspect the motion.

### Lakes

```lisp
(material water (type liquid) (ior 1.333)
  (absorb 0.395 0.085 0.0565) (scatter 0.28 0.28 0.205) (ahead 0.924))
(lake (at 1520 -3000) (r 450) (depth 25) water)
```

A lake digs a hollow of its own into the land of a planet. `at` gives x and z of
its middle and `r` its mean radius, from 20 to 5000 m. `depth` is that of the
middle. `(level m)` sets the height of the surface above the ball. Without it the
surface lies a little under the lowest point of its rim. A planet has room for
eight lakes, which share the wind of the scene. Hills keep about half of that
wind away from them.

A material of the type `liquid` is glass where a shape uses it. For a lake it
has these properties, for red, green and blue where three numbers are given:

| Property | Meaning |
| --- | --- |
| `absorb` | Light lost for good, per meter |
| `scatter` | Light that particles in the liquid send another way, per meter |
| `ahead` | The mean cosine of that way. 0.924 is that of average particles in the sea |
| `deep` | The color of endless depth, if you want another than the one that follows from the three above |
| `density`, `tension` | kg/m³, from 10 on, and N/m, for the waves. Those of water are the default. All lakes of a scene share one set of waves, made from the liquid of the first lake |

## Photon settings

```lisp
(render (caustics on) (mesh-caustics on)
        (caustic-grid 512) (caustic-cell-size 0.02))
```

Both switches default to on. The grid controls launch density for analytic
shapes and projectors, with a default of 384 and a maximum of 512.
Sunlit meshes use their own triangles for sampling. Cell size controls landing resolution
in scene units, default 0.08 and range 0.005–1. See the
[light field guide](light-field.md#where-the-sparks-come-from) for mesh,
sun and projector differences. The CLI grid override takes precedence.

For older files, remove `mode`, `temporal`, `history-cap` and `caustic-decay`
from `render`. Omit `(caustic-grid adaptive)` to use the current default.
The editor, viewer and screenshot path share the same renderer.

## Scene epoch

Use `(epoch -42.125)` to sample a fixed instant in seconds relative to
the scene's time origin. The optional declaration accepts one finite
decimal in the inclusive range −10¹² to 10¹². An explicit zero selects
the origin. The instant stays fixed during ordinary camera motion and
animation playback. A host can request a [preview at another time](scene-controls.md#preview-directional-lights-at-another-time)
in compatible scenes. During preview, `sceneEpochSeconds` retains the
loaded instant, `epochSeconds` gives the applied instant and `epochScope`
identifies the preview. A new scene resolves changes to the assets.

Camera and terrain reports include `epochSeconds` only when the scene
declares it. An applied [shoreline wind](landforms.md#shoreline-fetch)
holds its waves at that instant. [Distant sheets](#optical-depth-maps)
also use the epoch for drift. Camera tracks, physics, local terrain
clouds and lakes keep their own clocks. In a rendered camera report, `timeSeconds`
still refers to the animation track.

Use `terrain.primaryTowardWorld` to check the applied primary direction
in planetary coordinates across changes of local origin. It is a unit
vector while `terrain.primaryEnabled` is true and zero otherwise.

## Camera paths and tracks

```lisp
(physics off)
(track eye (loop on) (ease smooth)
  (key 0 -2 1.4 6) (key 4 2 2 6) (key 8 -2 1.4 6))
(track turn (loop on) (key 0 0) (key 8 360))
(camera (at $eye.x $eye.y $eye.z) (target 0 1 0))
(sun (intensity 1))
(material band (type stripes) (rgb 1 0.6 0.1) (color2 0.1 0.2 0.4))
(shape (box (at 0 1 0) (half 1 1 1) (rotate 0 $turn 0)) band)
```

Each track has at least two keys. Times start at zero seconds and increase
strictly. Use one scalar or three components throughout a track. Defaults
are linear interpolation and holding the final key. `ease smooth` uses a
cubic smoothstep per segment, so motion stops at each key. `ease spline`
runs a smooth curve through the keys without stopping, which suits a camera
or a traveling light. A position can swing slightly past a key. A single
number, such as a brightness, stays between its keys. Match loop endpoints for
continuity.

`follow` repeats an earlier track some seconds behind it. One rail can carry
a light and a camera that chases it:

```lisp
(track light (loop on) (ease spline)
  (key 0 0 1 0) (key 3 4 1 0) (key 6 4 1 4) (key 9 0 1 0))
(track look (follow light 0.4))
(track eye (follow light 1.5))
(camera (at $eye.x $eye.y $eye.z) (target $look.x $look.y $look.z))
(light (at $light.x $light.y $light.z) (intensity 5))
```

A glowing shape can move and change its color or `emissive` strength without
losing the bounce light in the scene. Other animated materials rebuild it.

Tracks can drive the camera, shape and instance values, materials, sunlight,
point lights, background and the three continuous lens properties. A `let`
can depend on a track. Keep material counts and scene topology fixed.
On land and planets, an instance track moves the scene's own meshes in
the starting frame. Terrain and plants stream independently. Give a
chain and its pendant the same local pivot and drive both rotations with
the same angle to swing them together. Each change of pose restarts
solar caustics. Hold a pose with `seek-tracks` to let the light settle.
Instance tracks on land cannot be combined with `placement-origin` or
`local-solid`. Physics scenes still require a separate setting without land.

Physics events use a [separate simulation clock](physics.md#instance-buffers-and-clocks).

## Validate

```sh
./build/scenecheck scenes/materials/tracks.scene
./build/scenecheck scenes/physics/pendant.scene --dump
./build/scenecheck scenes/physics/gem-drop.scene --json
```

Normal validation checks each choice alternative independently with other
controls at their defaults. `--dump` prints scene details. `--json` exports
the selected physics configuration and requires an active physics scene.
The [loader](../src/parametric/scene/scene_loader.h) and
[runtime tests](../tests/scene_runtime.cpp) define the accepted forms.
