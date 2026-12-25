# Ray scene gallery

These images came from Ray’s Vulkan renderer. Select an image to open
the full-size PNG. To try a scene in the editor, run the following from
the repository root and use **Ctrl+P** to switch scenes.

```sh
./build/ray --scene scenes/showcase/radiosity.scene --inspect
```

See the [editor with Developer controls open](scene-controls.md#preview-the-root-scene)
to find the settings used in these examples.

## Gaussian environments

| [Mirror and teapot](../scenes/optics/park-mirror.scene) | [The same scene with collision geometry](splats/park.md) |
| --- | --- |
| [![The mirror reflects the captured bicycle](media/splat-mirror.png)](media/splat-mirror.png) | [![Prepared contact faces beneath the teapot](media/splat-bike.png)](media/splat-bike.png) |

See the [park setup and hillside drop](splats/park.md) for the optional
capture. The [PLY round trip](splats/round-trip.md) uses only bundled geometry.

## Where the color comes from

| Red on the left | Green on the left |
| --- | --- |
| [![White blocks pick up red and green light from the walls](media/radiosity.png)](media/radiosity.png) | [![Swapping the walls changes the light on the blocks](media/radiosity-reversed.png)](media/radiosity-reversed.png) |

Look at the front of the short block in [the radiosity box](../scenes/showcase/radiosity.scene).
Its paint and the square ceiling panel are white in both images. The
front face points away from the panel. The tint comes from a diffuse
bounce off the side wall. Select **walls → neutral** and **Apply and restart
scene** to remove the color. **F9** isolates the indirect term at 6× gain.

The [collector study](light-field.md#how-much-radiosity-does-ray-compute)
shows why the corners of a rotated block need special care.

## The pendant loop

[![A suspended diamond turns gently above three colored gems](media/pendant.gif)](media/pendant-field.png)

Watch the white line near the top of the diamond, then the flecks on
the wall. Lower **panel-power** to dim the reflection. Change **prism-yaw**
to move the spectrum. These controls affect two different light sources
in [the pendant](../scenes/physics/pendant.scene).

The loop uses a pinhole, a fixed 43 mm view and a step cut with **launch**
0.26, **heading** 14°, **twist** 0.078 and **variation** 0. A temporary
capture build held the opening pose for the light field, then advanced
physics by 1/60 second per frame. The GIF plays one half-swing forward
and backward between turning points, omitting duplicate endpoints.
Its 98 frames run at 25 fps for a calm 3.92-second loop. The linked
[1920 × 1200 still](media/pendant-field.png) preserves the original detail.
Normal playback uses elapsed time and allows damping. The loop predates
the reverse solver. [See the updated pendant at 1920 × 1440](media/pendant-guided.png)
for a frame from the live swing with [reverse checks](light-field.md#can-the-wall-see-the-lamp)
enabled.

## A closer look through glass

| Dispersion 0 | Dispersion 0.05 |
| --- | --- |
| [![Diamond with a white reflected panel and neutral facet edges](media/fringe-off.png)](media/fringe-off.png) | [![Red and blue edges appear inside the same diamond](media/fringe-on.png)](media/fringe-on.png) |

The [fixed pendant](examples/fringing.scene) disables caustics. Look just
below the white reflection on the upper left. A pair of Gaussian filters
estimates [color separation](light-field.md#a-glint-and-a-colored-edge)
from the transmitted image. The first reflection stays separate.

```sh
QT_SCALE_FACTOR=1.5 ./build/ray --scene docs/examples/fringing.scene --dispersion 0 --frames 72 --screenshot clear.png
QT_SCALE_FACTOR=1.5 ./build/ray --scene docs/examples/fringing.scene --dispersion 0.05 --frames 72 --screenshot fringe.png
```

On a Radeon RX 7900 XTX at 1200 × 900, the renderer reported 61.0 and
61.3 ms per frame with dispersion off, 60.4 and 61.4 ms with it on.
Those ranges overlap. The four runs isolate the camera approximation
and say little about a moving projector with spectral caustics enabled.

## Gem Spectrum

| All spreads set to zero | Shared gem materials |
| --- | --- |
| [![White and tinted dots on the wall behind three stones](media/gem-spectrum-neutral.png)](media/gem-spectrum-neutral.png) | [![Rainbow streaks on the wall above a diamond, pink spinel and aquamarine](media/gem-spectrum.png)](media/gem-spectrum.png) |

[Gem Spectrum](../scenes/optics/gem-spectrum.scene) holds three cuts still
under a small white lamp. The diamond at upper left has an index of 2.417,
the pink spinel at right 1.72 and the aquamarine below 1.58. Each uses the
same exaggerated ±0.05 spread from the [gem library](../scenes/lib/gems.inc).
The lamp, camera and cuts stay fixed between these 1920 × 1440 captures.
Compare the [eight-band render](media/gem-spectrum-eight.png) with the
13-band default. Reducing the number of wavelengths leaves the gaps
between many of the same streaks. Use **Ctrl+D → bands** to compare them.

Look above the diamond. White dots stretch into spectra as different
wavelengths leave the stone in different directions. Gaps persist where
adjacent rays cross different facets or miss the receiver. Turn **caustics**
off to inspect just the colored edges inside each stone.

```sh
QT_SCALE_FACTOR=2.4 ./build/ray --scene scenes/optics/gem-spectrum.scene --frames 48 --screenshot spectrum.png
QT_SCALE_FACTOR=2.4 ./build/ray --scene scenes/optics/gem-spectrum.scene --dispersion 0 --frames 48 --screenshot neutral.png
```

### Where did the dots go?

| Forward sheet alone | With reverse checks |
| --- | --- |
| [![Separate white and cyan points on the upper wall](media/gem-forward-neutral.png)](media/gem-forward-neutral.png) | [![Several points extend along the direction of the spark](media/gem-spectrum-neutral.png)](media/gem-spectrum-neutral.png) |

Both captures use zero dispersion. Open them full size and follow the
white diagonal above the pink stone. In the earlier build, the lamp grid
leaves a row of dots. The current renderer [checks nearby wall points](light-field.md#can-the-wall-see-the-lamp)
by tracing toward the lamp. More of the line fills in. Isolated flecks
remain where no nearby path passes the test. This happens automatically
on eligible surfaces. The left image comes from the earlier executable.

The reverse checks added about 2 ms per frame in both scenes below.
Each cell shows the average GPU time per frame for two separate runs
at 800 × 600 on a Radeon RX 7900 XTX under Wayland. Both builds used
`--frames 110` with verification off. Physics advances in real time, so
poses and the number of falling stones can differ between runs.

| Scene | Forward sheet alone | With reverse checks |
| --- | ---: | ---: |
| Pendant (384 × 384 grid) | 28.3 ms, 28.1 ms | 30.7 ms, 30.1 ms |
| Gem Drop (512 × 512 grid) | 16.8 ms, 16.6 ms | 19.1 ms, 18.5 ms |

The clock of the card was not recorded, and it can differ from run to run.

## What stays sharp in a reflection?

[![Teapot handle and checkerboard reflected in a blue cube](media/basic.png)](media/basic.png)

In [Basic](../scenes/showcase/basic.scene), the teapot sits behind the
camera for this view. Its handle and the checker pattern should stay
legible after the camera stops. For this angle append
`(camera (at 1.05 1.32 -1.5) (target 0 0.9 2.1))` and press **Ctrl+B**.
The image shows frame 128.

Now try [the spinning orange gem](examples/reflection-priority.scene).
Three equally sized metal spheres sit at different distances. The
[reflection queue](light-field.md#rough-metal-collectors) gives a larger
apparent change more opportunities to refresh.

## Two spheres in a room

[![Rough metal spreads the panel reflection while glass focuses light on the floor](media/light-field.png)](media/light-field.png)

In [the projection room](../scenes/showcase/radiance-field.scene), press
**R** to polish the left sphere. **M** moves the glass sphere and **V**
isolates the light it concentrates. This room has a dedicated surface
chart per wall. It shares its [square panel](../scenes/lib/cornell.inc)
with [Cornell](../scenes/showcase/cornell.scene) and the radiosity box.

## Materials under one sun

[![The material library with granite in the front row](media/material-library.png)](media/material-library.png)

Change **rotation** in the [material library](../scenes/materials/material-library.scene).
Follow one of the dark specks in the [granite](materials.md#granite).
The mineral grain rotates with the ball. Reflections on the metals
track the surroundings. Changing **seed** regenerates the glazes at the back.

[![Colored glass spheres on a checker floor](media/glass-spheres.png)](media/glass-spheres.png)

The [ring of glass spheres](../scenes/optics/glass-sphere.scene) makes
it easy to follow a checker boundary through glass. Move the sun and watch
the bright regions travel across the floor. The photon pass estimates
their intensity from the area covered by neighboring light paths.

## From a scan to a casting

[![Clear and amber dragons standing in sunlight beside a white sphere](media/dragon-sun.png)](media/dragon-sun.png)

The [two dragons](../scenes/showcase/dragon.scene) use the same scan at
different scales. Compare the [glass along the larger dragon’s spine](dragon.md#antialiasing-when-the-camera-settles)
as extra camera samples arrive. Then look at the [crossing lines on the floor](dragon.md#why-the-floor-can-also-lose-detail).
Those come from rays launched toward the mesh from the sun.

This 1920 × 1440 capture uses a closer camera. To reproduce it from the
repository root, run

```sh
printf '(include "../scenes/showcase/dragon.scene")\n(camera (at 3.9 5.65 10.85) (target 0.39 1.04 0))\n' > build/dragon-sun.scene
QT_SCALE_FACTOR=2.4 ./build/ray --scene build/dragon-sun.scene --frames 224 --screenshot dragon-sun.png
```

[![Amber dragon over a checker floor and wall](media/amber-dragon.png)](media/amber-dragon.png)

In the [amber studio](examples/amber-dragon.scene), follow a checker edge
through the belly and along the tail. Set **dragon-smoothing** to zero to
inspect the original scan. [The dragon study](dragon.md) separates three
sources of fine detail using controlled changes to geometry, camera
sampling and photon transport.

[![Faceted stones on the floor of the two-color exhibit](media/gem-drop.png)](media/gem-drop.png)

In [Gem Drop](../scenes/physics/gem-drop.scene), press **Space** to pour
another batch. Look for the small white panel reflections on the stones
and the moving spectral deposits on the back wall.

## One teapot in two roles

| [Tessellated patches](../scenes/showcase/teapot.scene) | [Suspended silver pot](../scenes/physics/pendant.scene) |
| --- | --- |
| [![Amber, glass and chrome teapots](media/teapot.png)](media/teapot.png) | [![Silver teapot suspended above ruby, emerald and sapphire](media/silver.png)](media/silver.png) |

The left scene reuses the same patch mesh with three finishes. In either
pendant scene, choose **cut → teapot** to hang it by the lid. In the
[dispenser](../scenes/physics/gumballs.scene), choose **shape → teapot**
to see how the convex collision hull behaves when several land together.

## From the forest floor to orbit

[![Treetops in front, open land with the shadows of clouds, and a range with bare rock](media/planet-ridge.png)](media/planet-ridge.png)

All of these views show one [planet](planet.md) that Ray makes around the camera. In [the ridge](../scenes/planet/ridge.scene), follow the trees from the front to the range. Close by they are models of single trees, then a few Gaussians each, and far away one Gaussian stands for several trees. Look for the soft shadows that the clouds draw on the slopes.

| [Under the trees](../scenes/planet/forest.scene) | [A mirror and a glass ball](../scenes/planet/spheres.scene) |
| --- | --- |
| [![Trunks with furrowed bark, bushes and grass in spots of sunlight](media/planet-forest.png)](media/planet-forest.png) | [![A glass ball that shows the forest upside down, a mirror ball and a glowing ball among trunks](media/planet-spheres.png)](media/planet-spheres.png) |
| [Snow under a high sun](../scenes/planet/noon.scene) | [180 km up](../scenes/planet/orbit.scene) |
| [![Clouds around white mountains with patches of rock](media/planet-noon.png)](media/planet-noon.png) | [![The edge of the planet with a thin blue line of air](media/planet-orbit.png)](media/planet-orbit.png) |

Press **F7** to walk through the forest or to fly over the snow. From orbit, the clouds toward the horizon merge into an even gray cover, which is one of the [limits](planet.md#limits).

[![Pools of light from hundreds of street lamps around a floodlit field, with lit trees at the edge](media/planet-town.png)](media/planet-town.png)

[The town](../scenes/planet/town.scene) is made of 1,856 lamps and no houses. Look at the edge of the forest, where the lamps light the trees from the side. Press **F10** to fix the exposure at ordinary daylight, and nearly all of it goes dark.

## Capture notes

The gallery stills are 1920 × 1440 except for the pendant, the planet and the two
matched dispersion measurements. Those of the planet are 1833 × 997, about
13 seconds after the start. On the capture system the Qt viewer
opened at 800 × 600 logical pixels. A scale factor of 2.4 produced these
PNGs. Window scaling can vary by desktop.

```sh
QT_SCALE_FACTOR=2.4 ./build/ray --scene scenes/showcase/radiosity.scene --frames 210 --screenshot box.png
```

Use the [controls guide](scene-controls.md) for capture options and the
[light field guide](light-field.md) for the sampling budgets behind each view.
