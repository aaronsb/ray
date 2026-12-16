# Scene Format Reference

Ray's Bouncy Castle uses S-expressions for scene definition. This format is clean, composable, and supports includes for modularity.

## Overview

Scene files use Lisp-style S-expressions:

```lisp
; Comments start with semicolon
(command arg1 arg2 (nested expression))
```

**Key features**:
- Declarative (order-independent for most declarations)
- Composable (CSG operations nest naturally)
- Modular (includes support)
- Human-readable and parsable

## Basic Syntax

### Comments

```lisp
; This is a comment
; Comments extend to end of line
```

### S-Expressions

```lisp
(keyword arg1 arg2 ...)           ; Simple list
(keyword (property value) ...)    ; Property list
```

Numbers can be integers or floats:
```lisp
1   1.0   -3.5   0.001   1e-3
```

Strings are unquoted symbols:
```lisp
red   my-material   teapot
```

## Top-Level Forms

### Camera paths and tracks

A track is a named numeric value over time. Declare it before use. Keys
start at zero seconds and increase strictly. A scalar track supplies
`$name`. A three-component path supplies `$name.x`, `$name.y` and `$name.z`.
All references read the same playback time. Use them directly or in math
expressions, including `let` bindings.

```lisp
(physics off)
(track eye (loop on) (ease smooth)
  (key 0 -2 1 6) (key 4 2 2 5) (key 8 -2 1 6))
(track turn (loop on) (key 0 0) (key 8 360))
(camera (at $eye.x $eye.y $eye.z) (target 0 0 0))
(render (mode stable) (focus-distance $eye.z) (aperture 0.1))
(material glaze (type stripes) (offset (/ $turn 180) 0 0))
(shape (box (at 0 0 0) (half 1 1 1) (rotate 0 $turn 0)) glaze)
```

Linear interpolation and holding the final value are the defaults.
`(ease smooth)` eases to a stop at each key. `(loop on)` wraps at the last
key, so match the endpoints for a continuous loop. The camera looks from
`at` toward `target` with world Y up. Keep the view direction nonvertical.

Track expressions work in camera coordinates, lens aperture, focus distance,
focal length, analytic shape dimensions and transforms, mesh instance transforms,
materials, background, sun and point lights. Animate a procedural pattern's
phase with `offset`. The scene layout stays fixed. Counts, asset definitions,
physics recipes and simulation commands cannot be animated. Bullet continues
to control simulated body poses. For animated analytic shapes, lights or
materials the renderer clears the [world-space indirect lighting cache](light-field.md).

Use **Developer controls → Pause / resume tracks** to explore the camera by
hand or **Restart tracks** to replay. Pausing physics also holds the clock.
Try [tracks.scene](../scenes/materials/tracks.scene) for a ten-second loop
or [pendant-tour.scene](../scenes/physics/pendant-tour.scene) for a camera
path with a focus pull over a running simulation.

### Material Definition

Define a named material:

```lisp
(material <name> <properties>...)
```

**Properties**:
- `(type <material-type>)` selects the finish. The default is diffuse.
- `(family <name>)` groups a material for selection. Supported families are
  `metals`, `crystals`, `amorphous`, `minerals` and `vegetation`. Omit the
  family for unclassified finishes. Inheritance and generated series retain
  the family unless you override it. The shader uses `type` independently.
  For example, diamond uses `(family crystals) (type glass) (ior 2.417)`.
  The wood finishes use `(family vegetation)` and the procedural marble pattern.
- `(base <name>)` copies a previously declared finish. Place this property first.
- `(rgb <r> <g> <b>)` or `(albedo <r> <g> <b>)` - Color (0-1 range)
- `(roughness <value>)` - Surface roughness (0=mirror, 1=rough)
- `(metallic <value>)` - Metalness (0=dielectric, 1=metal)
- `(ior <value>)` - Index of refraction (glass: 1.5, diamond: 2.4)
- `(emissive <value>)` - Emission multiplier

**Material Types**:
- `diffuse` - Lambertian diffuse (matte)
- `metal` - Conductor with roughness
- `glass` - Dielectric with IOR
- `emissive` - Light-emitting surface
- `checker`, `stripes`, `noise`, `marble` - Two-color diffuse patterns

**Examples**:

```lisp
; Matte red
(material red (type diffuse) (rgb 0.9 0.2 0.2))

; Shiny gold
(material gold (type metal) (rgb 0.83 0.69 0.22) (roughness 0.02))

; Clear glass
(material glass (type glass) (rgb 0.95 0.95 0.95) (ior 1.5))

; White light
(material light (type emissive) (rgb 1.0 1.0 1.0) (emissive 10.0))
```

### Math and random values

The loader evaluates scalar expressions before it sends the scene to the
renderer. Declare a constant with `let` and refer to it with `$name`.
Use `var` for an editable value. Names are shared across includes.

```lisp
(physics off)
(var seed 17 0 100)
(seed $seed)
(include "lib/materials.inc")
(let tint (random 0.25 0.85))
(material blush (base chrome) (rgb 1 $tint $tint))
(materials glaze 6 (base chalk)
  (rgb (random 0.2 0.9) (/ (index) 5) (noise 0.5 (index))))
(shape (sphere (at 0 1 0) (r (sqrt 1))) glaze-3)
```

A single `material` is evaluated once. Objects referencing it share its
values. `materials` evaluates the properties independently for each member,
creating names `glaze-1` through `glaze-6`. Inside the series, `(index)`
runs from zero through count minus one. Counts must be integers from 1 to
4096. Duplicate names and missing bases are errors.

| Expression | Meaning |
| --- | --- |
| `(random)`, `(random high)`, `(random low high)` | Uniform draw from zero to one, zero to high, or low to high |
| `(seed n)` | Reset the sequence using an unsigned 32-bit integer. The default is zero |
| `(+ a b ...)`, `(- a b ...)`, `(* a b ...)`, `(/ a b ...)` | Left-to-right arithmetic. `(- a)` negates a value |
| `(pi)`, `sin`, `cos`, `tan`, `atan2` | Angles in radians. Use `(sin (/ (pi) 2))` for example |
| `abs`, `sqrt`, `exp`, `log`, `floor`, `ceil`, `round`, `fract` | Single-argument functions |
| `min`, `max`, `pow`, `mod` | Minimum and maximum accept multiple arguments. Power and modulo accept two |
| `(clamp x lo hi)`, `(mix a b t)`, `(smoothstep lo hi x)` | Bounds, linear interpolation and smooth interpolation |
| `(noise x y z)`, `(fbm x y z)` | Seeded value noise or a normalized five-octave sum. Omitted Y and Z default to zero |

Random draws follow source order, including nested includes. Reusing a seed
repeats the sequence. Sampling noise at the same coordinates gives the same
value regardless of intervening draws. These functions run at scene load.
For variations across a surface, use a pattern material.

### Object-local patterns

```lisp
(material enamel (type checker) (rgb 0.92 0.88 0.8)
  (color2 0.05 0.16 0.21) (scale 3) (offset 0.2 0 0))
(material stone (base enamel) (type marble) (scale 1.4))
(shape (box (at 0 1 0) (half 1 1 1) (rotate 0 35 0)) stone)
```

Pattern coordinates are local position times `scale` plus `offset`. Increasing
the scale makes details smaller. The checker alternates across three axes,
stripes run across X, noise interpolates between lattice values and marble
uses five octaves to bend its veins. A material captures the seed when
declared. A derived material inherits its base's seed.

Vulkan evaluates these functions at each surface hit. The pattern follows
the object through movement, rotation and uniform scaling. The floor uses
XZ coordinates with local Y set to zero. Boolean solids share the first
operand's coordinate system so the pattern continues across cuts.

See [the reference scene](../scenes/materials/material-library.scene) and
[the shared definitions](../scenes/lib/materials.inc). To inspect the resolved
colors, run `./build/scenecheck scenes/materials/material-library.scene --dump`.

### Shape Definition

Define a geometric shape with a material:

```lisp
(shape <geometry> <material-name>)
```

The geometry can be:
- A primitive (sphere, box, cylinder, cone, torus)
- A CSG operation (union, subtract, intersect)

**Examples**:

```lisp
; Simple sphere
(shape (sphere (at 0 1 0) (r 1.0)) red)

; Box with CSG
(shape (subtract
         (box (at 0 1 0) (half 1 1 1))
         (sphere (at 0 1 0) (r 1.2)))
       glass)
```

### Include Files

Include another scene file:

```lisp
(include "<filename>")
```

Relative paths are resolved from the including file's directory.

**Example**:

```lisp
; Include teapot patch data
(include "assets/teapot-patches.scene")

; Now can instantiate teapot
(instance teapot (at 0 0 0) (scale 1) (rotate 0 0 0) red)
```

### Bezier Patch Groups

Define a named group of Bezier patches (Newell format):

```lisp
(newell-patch <name>
  (vertices
    (<x> <y> <z>)
    (<x> <y> <z>)
    ...)
  (patch <i0> <i1> ... <i15>)
  (patch <i0> <i1> ... <i15>)
  ...)
```

Each patch references 16 vertices (4x4 control point grid) by index.

**Example**:

```lisp
(newell-patch simple-patch
  (vertices
    (0 0 0) (1 0 0) (2 0 0) (3 0 0)
    (0 1 0) (1 1 1) (2 1 1) (3 1 0)
    (0 2 0) (1 2 1) (2 2 1) (3 2 0)
    (0 3 0) (1 3 0) (2 3 0) (3 3 0))
  (patch 0 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15))
```

For the Utah teapot, see `scenes/showcase/teapot.scene` (306 vertices, 32 patches).

### Bezier Instances

Instantiate a patch group with a transform:

```lisp
(instance <patch-group-name>
  (at <x> <y> <z>)
  (scale <s>)
  (rotate <rx> <ry> <rz>)
  <material-name>)
```

**Transform Properties**:
- `(at <x> <y> <z>)` - Position
- `(scale <s>)` - Uniform scale factor
- `(rotate <rx> <ry> <rz>)` - Rotation in degrees (X, Y, Z axes)

**Example**:

```lisp
; Two teapots with different materials
(instance teapot (at -3 0 0) (scale 0.5) (rotate 0 90 0) glass)
(instance teapot (at  3 0 0) (scale 0.5) (rotate 0 -90 0) gold)
```

## Primitives

### Sphere

```lisp
(sphere (at <x> <y> <z>) (r <radius>))
```

**Example**:
```lisp
(sphere (at 0 1 0) (r 1.5))
```

### Box

Axis-aligned box defined by half-extents:

```lisp
(box (at <x> <y> <z>) (half <hx> <hy> <hz>))
```

The box extends from `center - half` to `center + half`.

**Example**:
```lisp
; 2x2x2 box centered at origin
(box (at 0 1 0) (half 1 1 1))

; Thin slab
(box (at 0 0 0) (half 10 0.1 10))
```

### Cylinder

Vertical cylinder (Y-axis aligned):

```lisp
(cylinder (at <x> <y> <z>) (r <radius>) (h <height>))
```

The base is at `(x, y, z)` and extends `height` units upward.

**Example**:
```lisp
; Column 2 units tall
(cylinder (at 0 0 0) (r 0.5) (h 2.0))
```

### Cone

Vertical cone (Y-axis aligned):

```lisp
(cone (at <x> <y> <z>) (r <radius>) (h <height>))
```

The base is at `(x, y, z)` with radius `r`, tapering to a point at `y + h`.

**Example**:
```lisp
; Cone pointing upward
(cone (at 0 0 0) (r 1.0) (h 2.0))
```

### Torus

Torus (donut) aligned with Y-axis:

```lisp
(torus (at <x> <y> <z>) (major <R>) (minor <r>))
```

- `major`: Distance from center to tube center
- `minor`: Tube radius

**Example**:
```lisp
; Donut on ground
(torus (at 0 0.3 0) (major 1.0) (minor 0.3))
```

## CSG Operations

Constructive Solid Geometry combines primitives using boolean operations.

### Union

Combine shapes (additive):

```lisp
(union <shape1> <shape2> ...)
```

**Example**:
```lisp
; Snowman (three spheres)
(shape (union
         (union
           (sphere (at 0 0.6 0) (r 0.6))
           (sphere (at 0 1.5 0) (r 0.45)))
         (sphere (at 0 2.2 0) (r 0.3)))
       white)
```

### Subtract (Difference)

Subtract second shape from first:

```lisp
(subtract <base> <subtrahend>)
```

For multiple subtractions, nest operations:

```lisp
(subtract (subtract <base> <sub1>) <sub2>)
```

**Examples**:

```lisp
; Sphere with box-shaped hole
(shape (subtract
         (sphere (at 0 1 0) (r 1.2))
         (box (at 0 1 0) (half 0.5 1.5 0.5)))
       red)

; Sphere with three perpendicular holes
(shape (subtract
         (subtract
           (subtract
             (sphere (at 0 1 0) (r 1.2))
             (box (at 0 1 0) (half 1.5 0.4 0.4)))
           (box (at 0 1 0) (half 0.4 1.5 0.4)))
         (box (at 0 1 0) (half 0.4 0.4 1.5)))
       gold)
```

### Intersect

Keep only the overlap of shapes:

```lisp
(intersect <shape1> <shape2> ...)
```

**Examples**:

```lisp
; Rounded box (sphere ∩ box)
(shape (intersect
         (sphere (at 0 1 0) (r 1.3))
         (box (at 0 1 0) (half 0.9 0.9 0.9)))
       silver)

; Lens shape (two spheres intersecting)
(shape (intersect
         (sphere (at -0.5 1 0) (r 1.2))
         (sphere (at  0.5 1 0) (r 1.2)))
       glass)
```

### Complex CSG

Combine operations:

```lisp
; (sphere ∪ cylinder) - box
(shape (subtract
         (union
           (sphere (at 0 1 0) (r 1.0))
           (cylinder (at 0 0 0) (r 0.4) (h 2.0)))
         (box (at 0.5 1 0) (half 0.8 1.5 0.3)))
       blue)
```

## Complete Examples

### Minimal Scene

```lisp
; One red sphere
(material red (type diffuse) (rgb 0.9 0.2 0.2))
(shape (sphere (at 0 1 0) (r 1.0)) red)
```

### Material Showcase

```lisp
; Define materials
(material diffuse_white (type diffuse) (rgb 0.9 0.9 0.9))
(material shiny_gold (type metal) (rgb 0.83 0.69 0.22) (roughness 0.02))
(material brushed_steel (type metal) (rgb 0.78 0.78 0.78) (roughness 0.3))
(material clear_glass (type glass) (rgb 0.95 0.95 0.95) (ior 1.5))
(material blue_light (type emissive) (rgb 0.3 0.5 1.0) (emissive 5.0))

; Arrange primitives
(shape (sphere (at -4 1 0) (r 1.0)) diffuse_white)
(shape (sphere (at -2 1 0) (r 1.0)) shiny_gold)
(shape (sphere (at  0 1 0) (r 1.0)) brushed_steel)
(shape (sphere (at  2 1 0) (r 1.0)) clear_glass)
(shape (sphere (at  4 1 0) (r 1.0)) blue_light)
```

### CSG Gallery

```lisp
(material red (type metal) (rgb 0.9 0.2 0.2) (roughness 0.05))
(material green (type metal) (rgb 0.2 0.8 0.3) (roughness 0.05))
(material blue (type metal) (rgb 0.2 0.4 0.9) (roughness 0.05))

; Row 1: Plain primitives
(shape (sphere (at -6 1 0) (r 1.0)) red)
(shape (box (at -2 1 0) (half 0.8 0.8 0.8)) green)
(shape (cylinder (at 2 0 0) (r 0.7) (h 2.0)) blue)
(shape (cone (at 6 0 0) (r 1.0) (h 2.0)) red)

; Row 2: CSG subtract
(shape (subtract
         (sphere (at -6 1 3) (r 1.2))
         (box (at -6 1 3) (half 0.5 1.5 0.5)))
       red)

(shape (subtract
         (cylinder (at 2 0 3) (r 1.0) (h 2.0))
         (cylinder (at 2 0 3) (r 0.6) (h 2.5)))
       blue)

; Row 3: CSG intersect
(shape (intersect
         (sphere (at -6 1 6) (r 1.3))
         (box (at -6 1 6) (half 0.9 0.9 0.9)))
       green)

; Row 4: CSG union
(shape (union
         (sphere (at -6 1 9) (r 0.9))
         (box (at -6 0.5 9) (half 0.6 0.5 0.6)))
       red)
```

### Teapot Scene

```lisp
; Load teapot patch data
(include "assets/teapot-patches.scene")

; Define materials
(material silver (type metal) (rgb 0.95 0.95 0.97) (roughness 0.02))
(material glass (type glass) (rgb 0.95 0.95 0.95) (ior 1.5))
(material gold (type metal) (rgb 0.83 0.69 0.22) (roughness 0.02))

; Three teapots with different materials and orientations
(instance teapot (at -3 0 0) (scale 0.5) (rotate 0 90 0) silver)
(instance teapot (at  0 0 0) (scale 0.5) (rotate 0 0 0) glass)
(instance teapot (at  3 0 0) (scale 0.5) (rotate 0 -90 0) gold)
```

## Coordinate System

- **Y-up**: Y-axis points upward
- **Right-handed**: X-right, Y-up, Z-toward viewer
- **Camera default**: Looking down -Z axis from (0, 5, 10)

**Typical scene layout**:
```
Y
|
|__ X
/
Z (toward viewer)

Ground plane at Y=0
Objects typically centered around Y=1
```

## Tips and Best Practices

### Organization

Structure scene files for readability:

```lisp
; ============================================================================
; Materials
; ============================================================================
(material red ...)
(material blue ...)

; ============================================================================
; Primitives
; ============================================================================
(shape (sphere ...) red)
(shape (box ...) blue)

; ============================================================================
; CSG Operations
; ============================================================================
(shape (subtract ...) ...)
```

### Modularity

Use includes for reusable components:

```
scenes/
  demo.scene          ; Main scene
  materials.scene     ; Material library
  assets/teapot-patches.scene  ; Teapot patch data
  props.scene         ; Reusable props
```

```lisp
; demo.scene
(include "materials.scene")
(include "assets/teapot-patches.scene")
(include "props.scene")

(instance teapot (at 0 0 0) (scale 1) (rotate 0 0 0) gold)
```

### CSG Guidelines

1. **Keep trees balanced**: Nested operations perform better when balanced
   ```lisp
   ; Good: balanced tree
   (union (union A B) (union C D))

   ; Avoid: deep linear chain
   (union A (union B (union C D)))
   ```

2. **Use appropriate operations**:
   - `subtract` for holes, cutouts
   - `intersect` for rounded corners, lenses
   - `union` for combining separate parts

3. **Material inheritance**: Material is specified at the root `(shape ...)` level

### Performance

- **Bezier patches**: Larger scenes benefit from fewer, larger patch groups
- **CSG depth**: Limit nesting to 5-7 levels for best performance
- **Primitive count**: Scenes with 50+ CSG operations may see slowdown

## Validation

Use `scenecheck` to validate scene files:

```bash
./scenecheck scenes/showcase/demo.scene
```

Output shows:
- Parse errors (if any)
- Scene statistics (primitives, nodes, materials, patches)
- Warnings (missing materials, invalid references)

## Future Additions

Planned features for scene format:

- **Cameras**: `(camera (pos ...) (target ...) (fov ...))`
- **Lights**: Point, directional, area lights
- **OBJ meshes**: `(mesh "file.obj" material)`
- **Transformations**: Arbitrary rotation axes, non-uniform scale
- **Material libraries**: Import preset materials
- **Texture maps**: Image-based materials

## Related Documentation

- [Materials Guide](materials.md) - Material types and properties
- [Architecture Guide](architecture.md) - Scene loader implementation
- [ADR-007: SDF-based CSG](adr/ADR-007-sdf-based-csg.md) - CSG design decisions
