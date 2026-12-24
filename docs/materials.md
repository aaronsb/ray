# Materials

![Eighteen spheres with procedural patterns, metals, glass and seeded glazes](media/material-library.png)

Open [material-library.scene](../scenes/materials/material-library.scene)
and press **Ctrl+D**. Change the seed to regenerate the back row. Change
the rotation to inspect the front row. The middle row illustrates an
important difference between an optical property and a sampling artifact.
Rough metal broadens a reflection. A fixed camera ray through a complicated
glass mesh can leave persistent flecks even on a perfectly smooth surface.

## Define and reuse a finish

```lisp
(physics off)
(material copper (family metals) (type metal)
  (rgb 0.95 0.49 0.32) (roughness 0.08))
(material brushed (base copper) (roughness 0.32))
(material amber (family amorphous) (type glass)
  (rgb 0.99 0.63 0.18) (ior 1.55) (dispersion 0.018))
(sun (intensity 1))
(shape (sphere (at -1 1 0) (r 1)) brushed)
(shape (sphere (at 1 1 0) (r 1)) amber)
```

Names are unique. Define a base before using it and put `base` first.
Inheritance copies the material, its seed and family. Later properties
override that copy. The [shared library](../scenes/lib/materials.inc)
provides chalk, ink, chrome, brass, crystal, woods and other starting points.

| Property | Default and range | Interpretation |
| --- | --- | --- |
| `type` | `diffuse` | Selects the shading function. Set it before optical properties. |
| `rgb` or `albedo` | (0.8, 0.8, 0.8), each 0–1 | Reflectance, transmission tint or emitter color, depending on type |
| `roughness` | 0.5, range 0–1 | Width of a metal’s specular lobe. Zero is polished. |
| `metallic` | 0, range 0–1 | Bump strength on metal meshes in the current shader. Use `type metal` to select reflection. |
| `ior` | 1, range 1–100 | Index of refraction. Supply a value above 1 for refractive glass. |
| `dispersion` | 0.012, range 0–0.1 | Half the red-to-blue IOR range for glass. Zero keeps one index across all bands. |
| `emissive` | 0, range 0–10⁹ | Radiance multiplier for `type emissive` |
| `color2` or `rgb2` | Black, each channel 0–1 | Second pattern color |
| `scale` | 1, range 10⁻⁶–10⁶ | Spatial frequency. Higher values produce smaller features. |
| `offset` | (0, 0, 0), each ±10⁶ | Translation applied after frequency scaling in pattern coordinates |
| `family` | `unspecified` | Classification for grouping and physics palettes |

## What the shader evaluates

**Diffuse.** Ray multiplies albedo by direct and reconstructed indirect
lighting and adds the reflected contribution from the caustic map. Checker,
noise, granite, marble and stripes supply a spatially varying diffuse color.

**Metal.** Visible rough metals use [directional Gaussian collectors](light-field.md#rough-metal-collectors)
with up to 128 GGX samples per patch. During motion or on a fresh reveal
you may see a sharper reflection. When the reflected core fits inside
one pixel Ray keeps the central ray, preserving fine lines on polished metal. The [projection room](light-field.md#the-projection-room)
integrates cached incident samples for its rough sphere. Press **R**
there to compare the two finishes with the same light field.

**Glass.** Trace the same checker edge through the colored spheres and the
[dragon](dragon.md). Refraction depends on incidence and IOR. At an interface
where transmission is impossible the ray reflects internally. Ray uses
different approximations for each geometry path.

| Geometry | Treatment |
| --- | --- |
| Standalone analytic sphere | RGB describes transmission through one scene unit. Transmission over length `d` is `rgb^d` per channel. The primary entry splits off one reflected path. Light rays lose Fresnel energy at both boundaries. |
| Other analytic glass | The primary entry splits off an untinted Fresnel reflection. The camera applies tint at transmitted boundaries. It takes no Fresnel loss after the entry. The light path applies the tint twice per traversal. |
| Mesh glass | The primary entry splits off an untinted Fresnel reflection. Transmission applies boundary tint and distance-dependent absorption on exit. Every other boundary takes away the Fresnel share that it reflects, and the camera does not follow that light. The photon path uses paired tint, without Fresnel loss or absorption. |
| Projection room | Analytic sphere directions sample the room charts. See its [projection shader](../shaders/includes/field/projection.glsl). |

Consequently, identical RGB values need not give matching apparent density
on every shape. The general renderer has no rough-glass scattering control.

**Dispersion.** Each glass material supplies its own index and spread.
For the amber above, the red, green and blue indices are 1.532, 1.55
and 1.568. The lower bound for a spectral sample is 1.001. A higher
central index bends the ray more. A wider spread separates the colors.
The [gem library](../scenes/lib/gems.inc) uses an exaggerated 0.05
half-spread so you can see the effect in [Gem Spectrum](gallery.md#gem-spectrum).
These are illustrative settings, without measured wavelength curves.

The photon pass uses the material at each crossing. The pinhole camera can
[estimate color separation in glass](light-field.md#a-glint-and-a-colored-edge)
even when caustics and physics are off. For comparisons, `--dispersion`
overrides every glass material. The older `(physics (dispersion ...))`
also overrides material values when no command-line override is present.

**Emission.** A visible emitter returns its color times `emissive`.
For example, `(material panel (type emissive) (rgb 1 0.95 0.85) (emissive 15))`
defines the finish only. Apply it to geometry. Direct area-light sampling
uses analytic emitters. A named [projector source](physics.md#projector-and-prism)
has additional shape requirements.

The three Cornell scenes use the same [square panel](../scenes/lib/cornell.inc).
The general renderer integrates the facing side of thin horizontal box
emitters. It uses 16 fixed samples for direct shading, a single center
sample for live projector scenes and a changing sample for diffuse
collector updates. The projection room integrates its own chart.

A glowing sphere is integrated exactly, and only its shadow is sampled: four
rays per point, sixteen in a penumbra. Its light also reflects once off flat
mirrors, which are metal boxes with a roughness up to 0.02 and one side much
thinner than the others. Ray skips these reflections in scenes with more
than 32 solids. Glass blocks this light and casts a plain shadow.
The **panel-power** control also sets the pendant and Gem Drop catchlight
independently of their projectors.

## Patterns and generated sets

```lisp
(physics off)
(seed 17)
(material tile (type checker) (rgb 0.9 0.9 0.9)
  (color2 0.08 0.14 0.25) (scale 2))
(materials glaze 3 (type diffuse) (family minerals)
  (rgb (random 0.2 0.95) 0.4 (+ 0.2 (* 0.2 (index)))))
(sun (intensity 1))
(floor (y 0) tile)
(shape (sphere (at -2 1 0) (r 1)) glaze-1)
(shape (sphere (at 0 1 0) (r 1)) glaze-2)
(shape (sphere (at 2 1 0) (r 1)) glaze-3)
```

`materials` creates 1–4,096 entries. Names count from one and `index`
counts from zero. `random` and numeric `noise` expressions are evaluated
during scene expansion. A material with `(type noise)` instead evaluates
a pattern at each shading point.

[Procedural patterns](../shaders/includes/patterns.glsl) use local
coordinates on instances. A CSG solid takes its coordinate frame from
the first operand. The floor uses world X and Z with local Y set to zero.
`checker` alternates cells, `stripes` splits each X period in half,
`noise` interpolates lattice values and `marble` distorts veins with five
noise octaves. An OBJ mesh can also
[use the images in its material library](scene-format.md#colors-and-images-from-an-obj-file).

### Granite

[![A close view of the granite grain on a sphere](media/granite.png)](media/granite.png)

The second sphere in the front row uses `(type granite)`. The shader
places jittered mineral grains in three dimensions and warps their
boundaries with seeded noise. Dark mica, cool grey quartz and pale
feldspar share two palette endpoints. A finer noise layer breaks up the
grain with dark flecks. The pattern supplies diffuse color only.

Try `(material coarse (base granite) (scale 9))` after including the
[material library](../scenes/lib/materials.inc). The standard scale is 17.
Choose **finish → granite** in [Pattern Lab](../scenes/materials/pattern-lab.scene)
to see the grain rotate with the object.

## Families and palettes

The recognized families are `unspecified`, `metals`, `crystals`,
`amorphous`, `minerals` and `vegetation`. The shader uses the type,
independently of family. A body can draw a finish from a family with
`(palette stones (family crystals))` or from an explicit list with
`(palette stones (pick diamond ruby emerald))`. Define those materials
first. See [gems.inc](../scenes/lib/gems.inc) and the
[physics guide](physics.md#recipes-palettes-and-events).

The CPU and GPU share a 80-byte material layout. Keep
[material.h](../src/parametric/materials/material.h) and
[surface_material.glsl](../shaders/includes/surface_material.glsl) in sync.
