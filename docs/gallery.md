# Ray scene gallery

These images came from Ray’s Vulkan renderer. Select an image to open
the full-size PNG. To try a scene in the editor, run the following from
the repository root and use **Ctrl+P** to switch scenes.

```sh
./build/ray --scene scenes/showcase/radiosity.scene --inspect
```

See the [editor with Developer controls open](scene-controls.md#preview-the-root-scene)
to find the settings used in these examples.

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
Normal playback uses elapsed time and allows damping.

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

## Capture notes

The gallery stills are 1920 × 1440 except for the pendant and the two
matched dispersion measurements. On the capture system the Qt viewer
opened at 800 × 600 logical pixels. A scale factor of 2.4 produced these
PNGs. Window scaling can vary by desktop.

```sh
QT_SCALE_FACTOR=2.4 ./build/ray --scene scenes/showcase/radiosity.scene --frames 210 --screenshot box.png
```

Use the [controls guide](scene-controls.md) for capture options and the
[light field guide](light-field.md) for the sampling budgets behind each view.
