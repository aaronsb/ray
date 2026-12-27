# From a Ray scene to a Gaussian PLY and back

Start with a scene made entirely of Ray objects. Bake its visible surfaces,
open the result with one line of scene source, add a new object and save a
second PLY. This example needs no downloaded assets.

## 1. Start with live geometry

Open [showcase/basic.scene](../../scenes/showcase/basic.scene) in the
Explorer. Leave the camera at its starting position for this comparison.
Give the reflections a moment to settle.

[![Original render of the teapot, primitives and checkerboard](../media/splat-original.png)](../media/splat-original.png)

Choose **Render → Save image…** for a PNG reference. Choose
**Render → Export Gaussian PLY…** and save as `basic.ply` in a new folder.
Ray finds visible surfaces from the current camera and traces additional
directions at glass and metal hits. Pause motion first if the exact instant
matters. The bake uses pinhole visibility, so use a pinhole for comparison.

The walkthrough images below illustrate the earlier camera-color bake.
See [the same scene with traced directional color](bake-notes.md) for a
comparison with the current exporter.

## 2. Open just the splats

Save a new file as `reload.scene` beside `basic.ply`, enter the following
line and press **Ctrl+B**. Relative paths start in the declaring file's folder.

```lisp
(splat-set "basic.ply")
```

[![The reloaded PLY alone recreates the teapot, primitives and checker floor](../media/splat-reloaded.png)](../media/splat-reloaded.png)

This 1400 × 1050 capture yielded **1,470,000 Gaussians**. Every camera ray
hit something, including the distant floor. The reload had zero native
primitives and zero meshes. Compare the distant checks and the teapot
silhouette. The Gaussian footprints soften the highest frequencies.

Ray writes a `comment ray_camera_v1` header line with the first eye
position, target and focal length. Ray uses it when the scene omits
`camera`. An explicit `render` focal length overrides the hint. Other PLY
readers can ignore the comment. Keep the viewport aspect ratio for the same
crop. With an external PLY you may need to frame the capture yourself.
Orbit far enough and the unobserved backs of objects become visible as holes.

## 3. Add a live object

Keep the first line and add a sun and a red sphere. The entire file now reads

```lisp
(splat-set "basic.ply")
(sun (azimuth 135) (elevation 45) (intensity 1) (ambient 0.35))
(material vermilion (type diffuse) (rgb 0.97 0.09 0.025))
(shape (sphere (at 2.3 0.95 5) (r 0.95)) vermilion)
```

Preview with **Ctrl+B**. Move the sphere or change its finish while it is
still a Ray shape. The sun lights the sphere. The floor and mirrored cube
already carry their original shading, so the new sphere has no shadow on
that floor or reflection in that cube.

## 4. Bake the addition

Export to **a different file**, `again.ply`. Open another scene containing
only `(splat-set "again.ply")`. Leaving the live sphere in the file would
draw it twice.

[![Second PLY reload with a red sphere in front of the checkerboard scene](../media/splat-refined.png)](../media/splat-refined.png)

In this capture the second file held **1,498,619 records**. The original
1,470,000 records matched byte for byte. Ray appended 28,619 samples of
the new sphere. Save the editable scene alongside each bake if you might
want to change that sphere later. The PLY contains appearance and spatial
extent, with no object IDs, physics, material definitions or edit history.

## Reproduce the first bake from the terminal

Run from the repository root with a graphical session. The viewport size
determines the number of possible samples.

```sh
mkdir -p build/roundtrip
./build/ray --scene scenes/showcase/basic.scene --frames 45 --splat-out build/roundtrip/basic.ply
printf '%s\n' '(splat-set "basic.ply")' > build/roundtrip/reload.scene
./build/ray --view --scene build/roundtrip/reload.scene
```

## Capture the back and the sky

Aim at the center of the subject. Choose **Render → Export Gaussian
sweep…**. Start with **24 views** and **64 frames per view**. The editor
holds the scene still, collects the current view first and restores your
camera on completion or cancellation. The command-line version lets a
moving scene advance until the first capture and then holds that pose.

```sh
./build/ray --scene scenes/showcase/basic.scene --splat-views 24 --frames 64 --splat-out build/sweep.ply
printf '%s\n' '(splat-set "sweep.ply")' > build/sweep.scene
./build/ray --view --scene build/sweep.scene
```

Increase **frames per view** if indirect lighting is still settling.
Increase **views** if turning the camera reveals holes. Each stop gives Ray
a chance to collect newly visible surfaces. Each sample gets its directional
fit when first discovered. At 16 views and above the path makes three turns around
the target while elevation oscillates five times and distance seven times.
Shorter sweeps make one turn. Check the starting distance in tight rooms.
The camera can pass through walls.

| Opposite the starting camera | Lowered to see the horizon |
| --- | --- |
| [![The teapot in the foreground from the far side of the bake](../media/splat-sweep-back.png)](../media/splat-sweep-back.png) | [![A low view of the same PLY with its blue sky and checker floor](../media/splat-sweep-sky.png)](../media/splat-sweep-sky.png) |

Both views come from **one PLY**, with no live shapes. At 800 × 600 the
24-view bake produced 1,612,979 surface Gaussians and 131,072 sky Gaussians
in the [original downloadable example](https://github.com/splativerse/ray/releases/tag/splat-basic-v1)
(173 MiB). Repeating the sweep with degree-three color gave the same count
in a 412.5 MiB PLY. The sky covers directions the camera never faced. Native
sweeps sample the procedural sky or nonblack background once, except in
the analytic room. An imported set keeps its own environment. Single-view
exports keep the background empty.

Look at the checks on the blue cube. The directional color fit captures
broad changes with angle, but sharp reflections soften. The distant floor
also loses detail at grazing angles. More time at each stop improves the
source render. It cannot recover surfaces that no camera saw.

Both native export commands use 248 bytes per record, including 16
harmonic coefficients per channel. Allow extra time for reflective scenes.
Ray holds up to 4,194,304 surface collectors during a sweep, reducing sampling
density as the budget fills. The file limit is 16,776,960 records, and the
GPU can have a lower limit.

With an imported PLY, Ray writes new samples in the original coordinate
system and keeps its harmonic order. With degree-zero input the new
records store only a weighted average color. Reuse the input's `at`, `scale` and
`basis` when loading the result. Omit the previous `cache` because its
associations refer to the old record count.

See [how the pipeline works](pipeline.md) and the
[automated round-trip check](../../tests/splats.py).
