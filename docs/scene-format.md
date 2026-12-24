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
scene. Ray does not read other maps, such as bump.

### Texture sets on walls

A diffuse material can name a set of pictures that repeats over its surface.

```lisp
(material limestone (type diffuse) (rgb 0.6 0.5 0.4) (surface "ashlar" (repeat 2)))
(shape (box (at 0 2 0) (half 6 2 0.3)) limestone)
```

`"ashlar"` is a folder with a file `surface.txt`, beside the scene or below [content/surfaces](../content/surfaces). The pictures have to continue at their edges.

```lisp
(surface
  (tile 2)                           ; meters to the next copy
  (depth 0.012)                      ; meters from black to white in the height
  (mean 0.652368 0.568319 0.442339)  ; linear color of the whole picture
  (color "color.png")                ; sRGB
  (height "height.png")              ; linear, best with 16 bits, black is deepest
  (rough "rough.png")                ; linear, 0 for polished and white for dull
  (license "MIT") (source "..."))
```

A set with a `recipe` and a picture `grain.png`, or the one of another set named by `grain`, gets its maps from [tools/surfaces](../tools/surfaces/bake.cpp) during the build. Without `surface.txt`, `"wall"` stands for `wall-color.png`, `wall-height.png` and `wall-rough.png` beside the scene.

| Property | Default | Meaning |
| --- | --- | --- |
| `repeat` | from the set, else 2 | Meters from one copy to the next, up and to the side. |
| `depth` | from the set, else 0.012 | Meters from black to white in the height. A set made larger gets deeper with it. |

`rgb` is the mean color of the wall, and the set varies it. Without `rgb` the wall has the colors of the picture. A missing file prints a warning and leaves the plain color, a flat wall or a dull one.

The height turns the surface toward or away from the light, without moving it. Outlines stay straight, and stones neither cover each other nor cast shadows. Relief that is finer than a pixel does not vanish: the mip levels store how far the normals spread, so a wall under a low sun is as bright from 200 m as from close by. The sun also leaves a glint on the wall, as wide as the roughness and the unseen relief make it. In the shade joints are darker, since less light from all around reaches them. In landscapes the relief also shows by the sky.

Pieces such as stones or tiles need not repeat. `(block "block.png")` in `surface.txt` is a map of their numbers, 0 for the joints, and `(palette "palette.csv")` lists colors, one in a line after a number and two places: `7,0.5,0.2,0.65,0.57,0.44`, in linear light. Each piece then takes one of these colors by its place in the world, divided by the mean of all, so the wall keeps its color. Where a joint runs all the way across the picture, each layer of copies also begins at a different place.

A mesh with texture coordinates uses them as meters, u along the wall and v up. Other meshes and shapes need none. Ray measures along the face from the origin of the scene, so courses of stone stay level on a wall that faces any way and go on from one box to the next. On floors the picture lies with its right along x. Around an upright or leaning cylinder it follows the curve, and its width changes a little so that a whole number of copies goes around. Other curved shapes, such as spheres and domes, show it warped. A mesh with curves needs coordinates. What moves takes its picture along.

A form of its own applies a set to the materials of OBJ files whose names start with a word. The longest one that fits counts, and the color of the file stays the mean. The name of the mesh may stand before it, as in `(for "cathedral/plaster")`, for this mesh only.

```lisp
(surface "ashlar" (repeat 2) (for "limestone-wall"))
```

In this first version only diffuse materials take a set. Light that bounces off such a wall has its mean color. Exported Gaussians have that color too.

### Panes that let light through

`(surface "rose" (through))` colors the light that passes a pane, for windows of stained glass. The set brings a picture `through`, the share of light that passes, in sRGB, and may bring `solid`, white where nothing passes, such as lead. Those parts have the color of the material.

```lisp
(obj-mesh window "window.obj")
(material glass (type diffuse) (rgb 0.08 0.08 0.08) (surface "rose" (through)))
(instance window (at 0 5 0) glass)
```

A pane has to be a mesh of its own, apart from the wall. With coordinates from 0 to 1 and `(repeat 1)`, the default without a `tile`, the picture fills it once. Sunlight takes the color, blurred by the size of the sun, and so do bounced light and the lamps of a landscape. The picture is what passes when seen straight. At a flat angle less does, as with other glass. The pane does not bend light, and reflects only an even sheen. Photons that cast caustics treat it as solid.

Still open: point lights and glowing shapes in a room shine through a pane without its color. At night that is wrong on the ground outside a lit window.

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

`planet` does the same on a ball as big as the Earth, with weather of its own.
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

## Lights and receivers

- `(sun (azimuth 35) (elevation 60) (intensity 1.2) (color 1 0.98 0.94) (radius 0.27) (ambient 0.05))`
  sets directional light. Azimuth starts at +Z and increases toward +X.
  Angles and the apparent disk radius are in degrees. A direction vector
  can replace the angles.
  `(haze 0.000025)` is the part of the light that haze takes away per meter
  at the ground. It works in landscapes, which are scenes of 32 or more
  meshes without physics or caustics, and all scenes on a land or a planet. They have the air of the Earth, where
  one unit is a meter and the air is densest at y = 0.
- `(planet (seed 1) (weather warm-front) (cover 0.6))` gives a planet clouds of
  all kinds. The names are `fair`, `warm-front`, `overcast`, `thunderstorm`,
  `storm` and `wisps`, and also `high`, `trades`, `tropics`, `polar`,
  `warm-sector`, `cold-front`, `showers` and `low`. Each puts such weather above
  the start. Without a name, or with `today`, the sky has one layer of cumulus.
  `cover` is the share of the planet that clouds cover, 0.6 if left out. It has
  no effect on the sky without a name.
- `(substance rust (scatter 0.975 0.9 0.78) (absorb 0.025 0.1 0.22) (ahead 0.889) (back 0.094) (share 0.743))`
  is matter in suspension, such as dust or smoke. `scatter` and `absorb` are what
  each unit of optical depth does to red, green and blue. `ahead` and `back` are
  the mean cosines of the two lobes of a Henyey-Greenstein phase function, `share`
  is the light in the first, and
  `(glow r g b)` is light of its own. `(planet (weather fair) (substance rust))`
  makes all clouds of it.
- `(wind (speed 9) (azimuth 115))` carries the clouds of a landscape and their
  shadows along, in units per second and in degrees as for the sun. Clouds
  then also roll and change, and the view never comes to rest.
  `(blown 62)` starts the scene as if the wind had blown for 62 seconds,
  which gives other clouds. A second `wind` replaces the first.
- `(background 0.1 0.12 0.16)` gives the miss color when sunlight is off.
  Ambient controls the diffuse environment separately.
- `(light (at 0 4 2) (rgb 1 0.9 0.8) (intensity 6))` creates a point source.
  An emissive analytic shape can also light diffuse surfaces.
- `(lamp (at x y z) (lumens 4500) (rgb r g b) (r 0.15) (beam 130) (aim x y z))` puts a lamp on a land or a planet. The sun of the scene needs `haze`, and without it the loader refuses the lamp. It gives off the light that `lumens` says and fades with the square of the distance. `beam` is the width in degrees at half the brightness, from 1 to 180, and focuses the same light, so a narrow beam reaches further. Without `beam` or with 0 the lamp shines all around, and without `aim`, a point, a beam shines down. Numbers have no exponent, so a million is `1000000`. Up to 4,096 lamps are used, together with point lights, spotlights and glowing shapes, which light like a sphere with as much surface. Lamps close together merge with distance, and ground below a lamp gives back a part of its light.
- `(spot (at 0 5 0) (aim 0 0 0) (rgb 1 1 1) (intensity 10) (angle 30 24))` creates a spotlight in landscapes with `haze`. The two angles in degrees, from the middle to the edge and to where it starts to fade, become one soft beam. Other scenes load a `spot` and do not show it, and no scene shows its `gobo`. Use the [physics projector](physics.md#projector-and-prism) for a patterned beam.
- `(floor (y 0) tiles)` names an infinite receiver. Append `(collision on)`
  inside the form for physics contact.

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
