# Why does the glass dragon look speckled?

The dragon exposes two separate limits. Its finely curved surface sends
adjacent camera rays in different directions. The light it casts on the
floor also folds and stretches across thousands of small triangles.
The fastest way to tell those effects apart is to turn off the photon pass.

## Antialiasing when the camera settles

| One camera sample | Adaptive pinhole sampling |
| --- | --- |
| [![Speckled glass along the spine](media/dragon-interior.png)](media/dragon-interior.png) | [![The same dragon with smoother transmission](media/dragon-settled.png)](media/dragon-settled.png) |

Open the images at full size. Look at the ridge between the shoulder and
the tail. Both views used 128 frames, the same 1280 × 960 camera and the
same caustics solver. The left capture predates camera antialiasing.
The floor pattern remains sharp as the glass clears. These captures and
timings show the first glass-only implementation. The current renderer
also [samples opaque edges](light-field.md#settled-antialiasing) and
[reuses directional camera paths](light-field.md#directional-camera-paths).

Open [dragon.scene](../scenes/showcase/dragon.scene), press **Ctrl+D** and
toggle **Antialias when settled**. The default is on. Stop moving the
camera to let [divergent paths](light-field.md#settled-antialiasing) accumulate
inside each pixel. Camera movement clears these samples. The
[gallery](gallery.md#from-a-scan-to-a-casting) shows both dragons in full.

For a rough measure, take the mean of the three 8-bit channels at a pixel
and compare it with the mean of its four direct neighbors. Count absolute
differences greater than 70. In the interior of the rectangle from
(400, 180) to (1100, 560), with the upper bounds excluded, the count fell
from 6,773 to 379. This also counts real edges. It measures local variation
and cannot establish physical accuracy. Some tiny highlights and
silhouette speckles remain.

| View on Radeon RX 7900 XTX | Before | With settling |
| --- | ---: | ---: |
| Default view, 800 × 600, 80 frames | 59.5 ms | 60.4 ms |
| Close view above, 1280 × 960, 128 frames | 66.2 ms | 78.3 ms |

The clock of the card was not recorded. It can change the time of the same
work by up to 60 % from start to start, so small differences mean little.

These are GPU averages for individual runs, including the photon passes.
Extra work depends on how much glass fills the image and how quickly
nearby rays diverge. The [close camera commands](#why-the-floor-can-also-lose-detail)
recreate the framing of the right image.

## How much does path reuse save?

To isolate the camera work, use the same close view with caustics off.
Leave settled antialiasing enabled in both runs.

```sh
printf '(include "../scenes/showcase/dragon.scene")\n(camera (at 3.8 5.5 6.7) (target 0 0.65 0))\n(render (caustics off))\n' > build/dragon-camera.scene
RAY_DISABLE_OPTICS=1 ./build/ray --scene build/dragon-camera.scene --frames 96 --screenshot uncached.png
./build/ray --scene build/dragon-camera.scene --frames 96 --screenshot cached.png
```

On a Radeon RX 7900 XTX at 800 × 600, two runs in opposite order averaged
31.6 ms per frame without the pinhole cache and 16.5 ms with it. The
first pair of final images differed by less than 0.03 levels per channel
on average on an 8-bit scale. These measurements cover a stationary view.
The clock of the card was not recorded, so the size of the gain is uncertain.
Orbiting exposes new paths, and enabling sunlight caustics adds separate
photon work. Neither cost is represented by that speedup.

## Earlier measurements

The early showcase images and pixel counts below predate both the shared
[smoothing rule](../scenes/lib/dragon.inc) and the separate
[front reflection](light-field.md#a-glint-and-a-colored-edge). Setting
**dragon-smoothing** to zero restores the scan’s original geometry. The
current shader keeps the front reflection separate at pinhole.

## Hold the camera still and remove the caustics

| Original scan with caustics | Same camera with `(render (caustics off))` |
| --- | --- |
| ![Light pools beneath two glass dragons](media/dragon.png) | ![The pools disappear while the dragons still look speckled](media/dragon-no-caustics.png) |

Both runs requested 128 frames. The bright pools disappear from the floor.
The dark flecks on both dragons remain. The camera still traces glass,
reflection, sunlight and shadows with the photon pass disabled.

To compare caustics in the current renderer, open
[dragon.scene](../scenes/showcase/dragon.scene) and press **Ctrl+B**. Append
`(render (caustics off))` and preview again. Use **Ctrl+R** to reload the
saved version. The commands below run both versions from the repository
root with the current default of 32 smoothing passes.

```sh
./build/ray --scene scenes/showcase/dragon.scene --frames 128 --screenshot dragon.png
printf '(include "../scenes/showcase/dragon.scene")\n(render (caustics off))\n' > build/dragon-no-caustics.scene
./build/ray --scene build/dragon-no-caustics.scene --frames 128 --screenshot dragon-no-caustics.png
```

### Why the floor can also lose detail

| Earlier corner deposits | Interior samples and reverse checks |
| --- | --- |
| [![Colored dots in the shadow beneath the dragon](media/dragon-corners.png)](media/dragon-corners.png) | [![Finer light patterns in a more neutral shadow](media/dragon-interior.png)](media/dragon-interior.png) |

Open both images at full size. Look at the shadow just to the right of the
front leg and the crossing white lines beneath the foot. Both captures used
128 frames at 1280 × 960, the same camera, 32 smoothing passes and the
same 0.02 receiver cell size. The finer cell size is now the scene default.
The speckles **inside the glass** come from a separate camera path.

Both dragons instance the same 249,882-triangle mesh. For sunlight the
[mesh photon pass](../shaders/caustics.comp) traces lit vertices. A triangle
can distribute its flux continuously when all three paths have the same
nonzero path key and each landed edge is shorter than eight times the
longest source edge. The earlier build deposited valid corners separately
when this test failed. That reused the same points as the sun moved
slightly each pass. With three misses it deposited nothing.

Ray now picks a new point inside each failed triangle. It shifts a
low-discrepancy sequence by a fixed offset for each triangle and folds
the unit square across its diagonal. This samples the triangle uniformly.
The sample carries the triangle’s projected area times the incident
irradiance and transmission. When a [reverse check](light-field.md#when-every-corner-misses)
succeeds, two landings share that amount.

In a 130 × 26 patch of shadow starting at pixel (820, 509), the average
difference between the brightest and dimmest RGB channel fell from 7.25
to 3.14 on a 0–255 scale. Mean brightness stayed close to 118. This measures
the colored variation in that patch, including any genuine dispersion.
It cannot establish the absolute accuracy of the light.

The same RX 7900 XTX averaged 73.9 ms per frame for the earlier close
view and 66.2 ms for the improved photon pass before camera antialiasing.
At the default camera and 800 × 600,
an 80-frame run took 60.0 and 59.5 ms respectively. Both builds used 0.02
cells for these comparisons. These figures include rendering during
convergence, and the clock of the card was not recorded. The improved photon pass rotates the spectral work after the first
two passes, so the ray counts differ.

In one eight-pass verification run the interior samples reached a receiver
1,292,075 times. Of those, 66,245 came from triangles with three misses
and 13,595 shared light with a verified neighbor. The groups can overlap.
Counts include repeated visits and separate wavelength samples.

To reproduce the close view, run these commands from the repository root.

```sh
printf '(include "../scenes/showcase/dragon.scene")\n(camera (at 3.8 5.5 6.7) (target 0 0.65 0))\n' > build/dragon-close.scene
QT_SCALE_FACTOR=1.6 ./build/ray --scene build/dragon-close.scene --frames 128 --screenshot dragon-close.png
```

## Follow the camera rays

![Ray endpoints for the two dragons in red, green and blue](media/dragon-paths.png)

A diagnostic shader classified the pinhole ray at each dragon pixel.
This image records endpoints, so its colors are independent of glass tint.
Black marks pixels outside the sample. The following counts combine both
dragons at 800 × 600 with caustics disabled.

| Endpoint | Pixels | Very dark pixels in the ordinary render |
| --- | ---: | ---: |
| Blue · reached a diffuse surface | 11,402 | 0 |
| Green · escaped to the sky | 3,891 | 901 |
| Red · exhausted the eight-step loop | 2,480 | 477 |

Here “very dark” means a mean of the three 8-bit display channels below
40. On exhaustion [the shader](../shaders/ray.comp) uses the sky in the
remaining direction, weighted by the throughput so far. The cutoff does
not force a black pixel. A long path can lose substantial energy through
repeated tinting. The sky itself also varies strongly with direction.

## Test the sampling hypothesis

| Original pinhole test, one sample per pixel | Diagnostic build, 4 × 4 subpixel grid |
| --- | --- |
| ![Fine dark flecks through the dragons](media/dragon-1.png) | ![Fewer isolated dark flecks in a supersampled test](media/dragon-16.png) |

Both captures used five displayed frames and disabled caustics. The second
build held the lens closed and the Fresnel threshold at 0.5. It averaged
16 linear colors before display conversion. Of the same 17,773 pixel
positions, 1,378 fell below the dark threshold with one sample and 39
with sixteen. In the one-ray control, 128 frames still left 1,378.

This is evidence for spatial aliasing in this view. The threshold only counts dark pixels. It cannot establish physical accuracy. More camera samples also
smooth real detail and cost more intersections. The diagnostic shaders
were temporary. The current camera chooses subpixel samples adaptively. The regular lens control
samples a finite pupil, which changes depth of field.

## A different composition using the same scan

![One amber XYZ RGB Dragon against a checker wall](media/amber-dragon.png)

```sh
./build/ray --view --scene docs/examples/amber-dragon.scene
```

The [studio example](examples/amber-dragon.scene) brings one dragon close
to a checker wall, uses a small aperture with eight lens samples over the
mesh and lights the enclosure with two point lights. Caustics are off to
isolate the appearance of the glass. The IOR of 1.32 was chosen for this
study. The checker gives the eye a pattern
to follow. Fine variation remains across the surface.

The [QuasiRay reference](https://github.com/jordan-gibbs/QuasiRay/blob/main/docs/gallery/06-glass-dragon.png)
uses the Stanford Dragon Attenuation asset. Its [scene notes](https://github.com/jordan-gibbs/QuasiRay/blob/main/docs/scenes.md#glass-dragon--follow-the-checkered-cloth-through-the-glass)
describe how longer paths deepen the amber. Ray’s [XYZ RGB Dragon](../scenes/assets/README.md)
is a different scan. Ray’s mesh shader tints transmitted light at each
boundary and applies distance-dependent absorption on the way out.
The front reflection stays untinted. The two images differ in
geometry, framing, lighting and optical model. The controlled captures
above change one part of Ray at a time.

## In the Gem Drop case

| Gem-sized casting | 4.5× casting |
| --- | --- |
| ![Small dragon on the floor of the case](media/dragon-gem-size.png) | ![Amber dragon with caustics below the body and tail](media/dragon-drop.png) |

[Dragon Drop](../scenes/physics/dragon-drop.scene) shares the red and
green walls, close camera and spherical projector with [Gem Drop](../scenes/physics/gem-drop.scene).
These pinhole captures predate the white softbox. Fine dark flecks remain
on the glass, and the projector scatters colored points across the back wall.
In the current scene, set **size** to 1 for the small casting or 4.5 for
the large one. Both use the same release point. Press **Space** to repeat
the drop.

```sh
./build/ray --view --scene scenes/physics/dragon-drop.scene
```

## A dragon on the chain

In either [pendant scene](physics.md#swinging-pendant), open **Ctrl+D**,
set **cut** to **dragon** and select **Apply and restart scene**. Ray hangs
a double-size dragon from its back. Every shipped dragon scene now uses
[the same smoothing rule](../scenes/lib/dragon.inc).

| Diamond test | Opaque control | Polished amber glass |
| --- | --- | --- |
| ![Isolated highlights cover the diamond dragon](media/pendant-dragon-diamond.png) | ![The opaque dragon shows the continuous shape](media/pendant-dragon-opaque.png) | ![Glass dragon at rest before spectral interpolation](media/pendant-dragon.png) |

These captures predate [spectral interpolation](light-field.md#how-the-prism-splits-white-light).
With the swing stopped and four lens samples, the diamond test had 135
isolated bright pixels inside a fixed silhouette. The opaque control had
one. Removing a pair of coincident triangles from a test copy left the
diamond count at 135. Disabling the caustic pass brought it down to ten.
The polished amber version with weighted lens samples had 31.

The count flags pixels whose brightest channel exceeds the local 3 × 3
median brightness by at least 100 on an 8-bit scale. It can include real
glints. The comparison implicates intense caustics seen through a curved
refractor, and leaves room for small local mesh defects.

## The dispenser test

| Original scan | 32 passes with a 1% travel limit |
| --- | --- |
| ![Glass and steel castings before smoothing](media/dragon-pair-raw.png) | ![The same castings after smoothing](media/dragon-pair-scene.png) |

The pendant used to smooth its dragon privately. The dispenser loaded the
raw scan, so tiny changes in facet angle sent neighboring rays toward very
different highlights. For this comparison two fixed, double-size castings
share the same enclosure, camera and lighting.

Using the bright-pixel test above inside the shared silhouettes, the
glass count fell from 74 to 63 and the steel count from 202 to 125.
Turning off caustics alone left 67 and 195. The largest improvement here
comes from reducing fine surface variation on the metal. Some glints
remain, and increasing smoothing can erase real details in the scan.

Return to [what converges in Ray](light-field.md).
