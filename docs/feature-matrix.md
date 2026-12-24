# What Ray supports

Use the rightmost column to pick a scene that exposes a particular behavior.
The [architecture guide](architecture.md) maps these features to code.

## Geometry and lighting

| Feature | Current behavior and limits | Example |
| --- | --- | --- |
| Analytic solids | Sphere, box, cylinder, cone and torus. Camera paths combine intervals for union, intersection and subtraction. Photon queries work on individual primitives. | [CSG showcase](../scenes/showcase/demo.scene) |
| Bézier data | Load bicubic patches and tessellate for rendering. Instances share mesh geometry. | [Teapots](../scenes/showcase/teapot.scene) |
| OBJ | Shared triangle meshes with optional bounded [smoothing](scene-format.md#smoothing-a-mesh). Very detailed glass can alias. | [Dragon comparison](dragon.md) |
| Patterns | Checker, noise, granite, marble and stripes use local coordinates. OBJ meshes can use base-color images and cutout masks from their material library. Diffuse materials can name a [texture set](scene-format.md#texture-sets-on-walls) with color, relief and roughness. | [Material library](../scenes/materials/material-library.scene) |
| Direct illumination | Sun, point sources, analytic emitters and projectors. Spotlights shine in landscapes with haze only. The loader also reads gobos, which no scene shows. | [Lighting](../scenes/showcase/lighting.scene) |
| Sun shadows | Geometry queries with approximate visibility. Small all-glass sphere sets can use a smooth solar limb. General blockers can retain a fixed fraction of direct sunlight. | [Glass spheres](../scenes/optics/glass-sphere.scene) |
| Reflection and refraction | Eight camera iterations plus one reserved hit for a pending glass reflection. Pinhole views can [approximate fringing](light-field.md#a-glint-and-a-colored-edge) on glass meshes and analytic shapes. | [IOR scale](../scenes/optics/ior-scale.scene) |
| Rough metal | Directional collectors retain paths outside changed regions. Angular change and apparent size prioritize refreshes. | [Moving light](examples/reflection-change.scene), [three distances](examples/reflection-priority.scene) and [four fixed metals](examples/rough-metal.scene) |
| Diffuse bounce | One sampled bounce on the general static field. Fixed meshes also reflect it. Meshes that move only receive it. | [Radiosity box](../scenes/showcase/radiosity.scene) |
| Sun caustics | Progressive light sheets. [Glass meshes](dragon.md#why-the-floor-can-also-lose-detail) sample broken triangles internally and check nearby paths against the solar disk. | [Caustics](../scenes/optics/caustics.scene) |
| Projector caustics | Bounded projectors retain light paths. Dense area-source sheets can [check gaps in reverse](light-field.md#can-the-wall-see-the-lamp) through faceted and smooth glass meshes onto box faces and floors. | [Gem Drop](../scenes/physics/gem-drop.scene), [Gem Spectrum](../scenes/optics/gem-spectrum.scene) |
| Analytic room | Five wall charts, a square panel and two spheres under a checked scene contract. | [Radiance field](../scenes/showcase/radiance-field.scene) |

## Interaction and motion

| Feature | Current behavior and limits | Example |
| --- | --- | --- |
| Camera | Orbit, pan, zoom, authored poses and Gaussian depth of field with physical pupil samples at silhouettes and on glass. Selective sampling can produce blur boundaries. | [Focus pull](examples/focus.scene) and [lens study](../scenes/optics/lens-study.scene) |
| Directional pinhole cache | Reuse transmission and sharp metal paths at compatible surface hits. | [Camera paths](light-field.md#directional-camera-paths) |
| Settled antialiasing | Adaptive pinhole samples at silhouettes, texture and reflection edges, and divergent glass paths. | [Dragon comparison](dragon.md#antialiasing-when-the-camera-settles) |
| Animation | Scalar and XYZ tracks with linear or smooth easing. Counts and topology stay fixed. | [Tracks](../scenes/materials/tracks.scene) |
| Gaussian environments | One compatible PLY, depth-tested projection, local probes, one planar mirror and sparse collision patches. Added caustics need registered support. | [Pipeline](splats/pipeline.md) · [Park](splats/park.md) |
| Gaussian export | Bake one view or sweep the camera to collect surfaces, directional color and sky. Imported records retain their harmonic order. | [Round trip](splats/round-trip.md) |
| Physics | Bullet bodies, grab and release, impulses, timed actions and buffers. The world holds up to 48 bodies. | [Collision](../scenes/physics/collision.scene) |
| Collision geometry | Explicit bounds, an opted-in floor or [invisible boxes](physics.md#manipulating-bodies). Decorative CSG alone cannot catch a falling body. | [Outdoor dispenser](../scenes/physics/gumballs-outdoors.scene) |
| Pendulum | A constrained bob with damping and a visual chain. Individual chain links have no independent simulation. | [Tour](../scenes/physics/pendant-tour.scene) |
| Editor | Source tabs, dependency and relationship trees, checks, preview, commands and live controls. A new preview resets the simulation. | [Controls](scene-controls.md) |
| Capture | PNG capture from a visible Vulkan viewer. The CLI can wait for a frame count. Animated scenes use elapsed time, so captures can differ between machines. | [Run and capture](../README.md#run-and-capture) |

## Landscapes

A landscape is a scene of 32 or more mesh instances without physics or caustics, or one with `land` or `planet`. The [planet page](planet.md) explains these features.

| Feature | Current behavior and limits | Example |
| --- | --- | --- |
| Planet | Ground, forest and clouds from a seed, on a ball with the size and air of the Earth, which are fixed. There is no ocean, lake, river or puddle, and no climate. Physics and meshes moved by tracks are refused. | [Planet](../scenes/planet/planet.scene), [tour to 400 km](../scenes/planet/tour.scene) |
| Splat levels | Plants change from triangles to ever fewer Gaussians with distance, without a fade. The middle of the picture keeps more detail. Mirrors and glass show triangles only, so distant trees are missing there. | [Ridge](../scenes/planet/ridge.scene), [spheres](../scenes/planet/spheres.scene) |
| Landscape light | Remembered rays to the sun nearby, maps of the shadows of plants, hills and clouds further away. Light from tree to tree and slope to slope is estimated. | [Forest](../scenes/planet/forest.scene), [snow at noon](../scenes/planet/noon.scene) |
| Lamps | Up to 4,096 sources with light in lumens, beams and shadows. Those close together merge with distance. Lit ground gives light back, trees do not. Lamps light clouds from below, and leave the haze dark. Needs `haze` on the sun. | [Town](../scenes/planet/town.scene), [village](../scenes/planet/village.scene) |
| Exposure | An eye that adapts to the last frame, or a fixed exposure, with a correction in stops. Only with `haze`. | [Snow at night](../scenes/planet/snow.scene) |
| Walking and flying | Walk on the ground or fly at a speed that grows with the height, out into space. Trees do not stop you. A scene with solids, meshes, a floor, point lights or spotlights of its own stays at the start, and far from it up is wrong. | [Forest](../scenes/planet/forest.scene), [keys](scene-controls.md#walk-through-a-scene) |

## Diagnose an image

| Observation | First check |
| --- | --- |
| Visible patches at startup | Use F8 and F9 to distinguish missing coverage from an uneven bounce estimate. |
| Moving sparks appear blurred | Check source extent, photon landing cell size and camera aperture separately. |
| Speckles remain through glass | Compare with `(render (caustics off))`. See the [controlled dragon test](dragon.md). |
| A modified Cornell scene behaves differently | Check the startup message for room projection versus world-space surfaces. |
| A loaded light has no visible effect | Check its type, intensity, direction and whether the renderer evaluates that type. |

See [what converges in Ray](light-field.md) for the actual budgets and
[scene format](scene-format.md) for settings.
