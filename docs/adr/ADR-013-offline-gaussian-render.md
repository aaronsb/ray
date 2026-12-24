# ADR-013: Render light into Gaussians offline

> Working draft, written before the experiments that decide it. The offline mode exists only as experiments behind environment variables. Its placement on meshes also serves the [live splat view](../scene-controls.md#show-a-live-scene-as-splats). See the [current architecture](../architecture.md) for what Ray does today.

Status: Draft
Date: 2026-12-22
Deciders: @aaron
Related: [ADR-012](ADR-012-gaussian-gi.md), an earlier proposal that used Gaussians only for indirect light
Reversibility: reversible while it is a separate mode, expensive once files in the companion format exist

## Context

Ray can already export a Gaussian PLY. The camera discovers surface points, then Ray traces light at each point and fits its directional color with a direct solve. No images or training are involved. Three limits remain:

- Placement follows the camera, so quality depends on the sweep path.
- The export stores 8-bit display color, so light cannot be accumulated, separated or changed afterward.
- The light it samples comes from interactive mode, with one diffuse bounce, clamped bright samples, moving meshes left out of the bounce and a fixed stopping point. More time does not remove these limits.

Interactive mode must respond immediately. Producing a Gaussian dataset can take minutes or hours. One set of limits cannot serve both.

## Proposed decision

Treat a splat dataset as the framebuffer: light is rendered into the scene, and a view is one way of reading it. Unlike a pixel grid, its resolution goes where it is chosen to go, and visibility is settled when it is read.

Add an offline mode that computes light into Gaussians and exports the result. It shares Ray's intersection, material and photon code with interactive mode, which keeps its current behavior.

1. **Place from geometry.** Sample surfaces directly. Derive spacing from the closest intended viewing distance and resolution, then refine where the light changes quickly. A short photon pass shows where that is.
2. **Collect linear light.** Keep running averages in linear floating point. Store surface color separately from the light arriving at the surface.
3. **Solve directly.** Fit directional color and time curves by least squares. Use no neural network and no image-based training.
4. **Feed light back.** Let bounce rays read light already stored where they land, so successive passes add bounces.
5. **Keep each light separate** when asked, so a lamp can be dimmed or recolored after the render.
6. **Simplify last.** Merge similar neighbors on the same surface after the light has settled.
7. **Run as a job.** Save progress, resume, preview and export at any point.

Each Gaussian carries a permanent ID, a surface and material ID and a position relative to its object. Light samples can carry a time, and animation advances on a fixed clock. These fields are cheap to include now and hard to add once files exist.

Sharp reflections stay out of the surface color. Ray traces them live from the stored scene. For other viewers, flat mirrors may be able to use mirrored Gaussians placed behind the surface, as trained captures often do. That is untested here.

The same work queue can serve both modes. Offline it orders Gaussians by remaining error. During interactive edits it can order them by distance and visibility, as Ray does for reflections today.

### Output

- A standard file with final color for other viewers. PLY works today. glTF's `KHR_gaussian_splatting` extension is ratified and can declare linear color.
- A companion file for Ray with IDs, materials, normals, light layers and curves.

### Splat assets

The proposal goes past whole scenes: ship objects as reusable assets. An asset would hold three parts.

- **Gaussians** for the look, in the object's own space. Copies share them and differ only in their transform.
- **A volume**, such as a distance field or a simplified mesh. Physics collides with it, and light rays use it for shadows and bounce, so nothing has to trace the Gaussians.
- **An optional rig.** Placement knows the triangle under each Gaussian, so each one can take its bone weights from there. Inverse kinematics then moves bones as it does for a mesh.

A whole-scene bake stores finished light, and that light is wrong as soon as an object moves or turns. An asset therefore has to store surface color, normal and roughness, and collect light where it stands. Ray already gathers light at arbitrary points for the bake. Whether it can do so for many moving copies in an interactive frame is unknown. Directional color has to turn with the object.

The purpose is larger scenes that keep ray-traced light: rays meet the volumes, and the eye sees the Gaussians. A tree grown from an L-system is a good first asset. It is costly as geometry, its leaves are masked cards, and one bake can serve a forest. Selecting a part with a distance field could also hand that part to physics, so a branch could sway or break off.

Timings of 22 December 2026 on a Radeon RX 7900 XTX, 800 × 600 with an orbiting camera, show where this can help:

| Scene | Time per frame |
| --- | ---: |
| 64 teapots, 1.0 million triangles in all | 5.5 ms |
| 1,024 teapots, 16.6 million triangles in all | 13.4 ms |
| 1.1 million Gaussians | 9.4 ms |
| 3.1 million Gaussians | 22.5 ms |

Copies of solid meshes are already cheap to trace, so Gaussians are not faster by default. Their advantage has to come from levels of detail: a distant copy must shrink to a few hundred Gaussians, which a mesh with masked leaves cannot do gracefully. Coarser versions of each asset are therefore part of the design. Ray also tests mesh instances one after another. Putting them in one ray tracing hierarchy would help large scenes with or without Gaussians.

#### First test, 22 December 2026

Six teapots stand, float and lean at different angles in a colored room with one lamp. `RAY_SPLAT_ASSET` places Gaussians once on the teapot, without looking at light, gives each instance a copy and then collects light at every copy. The alternative places the same total number on the whole scene, denser where the light changes. Numbers are mean error against live views from five places, on a 0–255 scale.

| Surface Gaussians | Placed per scene | Shared by copies |
| --- | ---: | ---: |
| 0.3 million | 5.7 | 4.4 |
| 1.0 million | 4.3 | 3.3 |

Sharing costs no quality here. Part of the difference comes from choosing a surface's outer side: an asset uses its own normals, while the scene version guesses from brightness and gets some pots wrong. Relighting takes 1.9 ms for 0.3 million Gaussians, 5.8 ms for 1.0 million and 17.5 ms for 3.0 million, measured from the CPU with one lamp and light already in the field. A moving copy also needs new measurements there, which this does not include.

This test does not cover several things. Rays still hit the real mesh and not a simpler volume. The teapot has one matte color, and all copies use the same detail at every distance.

Two faults remain. Shadow edges on a copy are as coarse as its Gaussians, because its placement cannot know where shadows fall. Bands of dark dots appear on the teapot where the Gaussian size changes. Pairing halves of curved quads and widening single triangles did not remove them, and their cause is unknown. Tiny triangles used to add such dots as well. They now join by position and direction, with one Gaussian fitted to each group, and the same grouping could make coarser versions.

#### Related work

Published work covers parts of this. [Relightable 3D Gaussians](https://arxiv.org/abs/2311.16043) stores normal, albedo and roughness on each Gaussian. [Gaussian Splatting with Discretized SDF for Relightable Assets](https://openaccess.thecvf.com/content/ICCV2025/supplemental/Zhu_Gaussian_Splatting_with_ICCV_2025_supplemental.pdf) (title and search result only, not read) pairs Gaussians with a distance field. A [2026 workshop paper](https://arxiv.org/abs/2612.27441) (search summary only) converts meshes with materials into relightable Gaussians.

## Evidence so far

These are small CPU studies outside the renderer. The scripts are in [tools/splats/experiments](../../tools/splats/experiments).

| Question | Result | Consequence |
| --- | --- | --- |
| Do more rays sharpen stored reflections? | Going from 256 to 16,384 rays at degree 3 lowered mean error from 22.7 to 22.3 on a chrome sphere and from 31.6 to 31.2 on a cube (0–255 scale). Degree 22 reached 15.6 and 21.2 with 33 times the coefficients. | Do not spend render time on mirrors through spherical harmonics. |
| Can an SDF cut drop splats by center alone? | In the bicycle capture, splats left poking into a spherical cut were typically 0.2–2% of those removed, and 19% in the worst case. | Cull by center, then clip the few that remain. |
| Does position separate objects? | Joining touching cells put 97.7% of splats in one group at 0.3 units and made 4,613 groups at 0.08. | Store IDs for native scenes. Captures need color, normals or a user selection as well. |

### Placement, 22 December 2026

The first experiment ran in Ray on the [radiosity box](../../scenes/showcase/radiosity.scene) with a Radeon RX 7900 XTX. Each bake was compared with live renders from 18 cameras outside the sweep. Numbers are mean absolute error on a 0–255 scale.

| Version | Surface Gaussians | Through the front | Inside the room | Close up |
| --- | ---: | ---: | ---: | ---: |
| Camera sweep, as exported today | 1.56 million | 2.41 | 11.61 | 12.46 |
| Same points, light settled at the points | 1.56 million | 2.34 | 11.54 | 12.39 |
| Placed from geometry | 1.56 million | 1.31 | 1.34 | 1.40 |
| Placed from geometry | 0.39 million | 1.76 | 2.27 | 2.13 |
| Placed from geometry | 0.16 million | 2.41 | 3.31 | 3.09 |

Placement passes its test. Much of the gain comes from surfaces the sweep never saw. On the pixels it did cover, equal counts give 1.24 against 1.02 through the front, 4.82 against 1.39 inside and 2.36 against 1.40 close up, and the 0.16 million version is worse than the sweep in two of the three groups. The second row shows that better light alone does not explain the result.

A later change makes the outermost Gaussians on a box face narrower across the edge, so half opacity falls on the edge itself. Error along edges fell from 19.6 to 10.3 inside the room, and the 0.16 million version then scored 1.51, 1.88 and 1.76, ahead of the sweep in all three groups.

The scene has eight boxes and only matte or emissive surfaces. The sweep used its default path, which stays outside the room. Curved shapes, Boolean solids, meshes and infinite floors are untested. The live reference uses the same light cache, so these numbers do not measure whether the light itself is correct.

### Render time, 22 December 2026

The second experiment uses the glass spheres and cube of [caustics-box](../../scenes/optics/caustics-box.scene). It stores linear light at the Gaussians and compares the caustics on the floor with [a separate photon tracer](../../tools/splats/experiments/caustic_reference.cpp) that shares no code with Ray and follows the same glass rules. Two reference runs of 8 billion photons average to about 1.7% noise.

| Passes | Error, 0.02 cells | Total light | Error, 0.01 cells | Total light | Error, 0.005 cells | Total light |
| ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 1 | 31.5% | −0.1% | 39.5% | −0.4% | 45.3% | −2.2% |
| 64 | 11.0% | −0.2% | 15.2% | −1.6% | 22.3% | −10.7% |
| 256 | 7.0% | −0.3% | 9.6% | −2.2% | 17.6% | −12.8% |
| 1,024 | 5.3% | −0.4% | 7.2% | −2.5% | 16.3% | −13.4% |
| 4,096 | 4.6% | −0.4% | 6.3% | −2.6% | not run | not run |

Longer renders keep improving, with most of the gain in the first 1,024 passes. Interactive mode stops at 128. Finer cells lose light because the photon table drops a cell when both of its slots are taken, and the lit floor needs about 3.9 of 4.2 million slots at 0.005. Depositing on the Gaussians would remove the table.

A pass of 200 million photons also shows where detail is needed. In a CPU study of the same floor, 16,384 patches placed by photon contrast lost 2.9% of the light's detail, against 3.2% for 65,536 evenly spaced patches.

### Placement by detail, 22 December 2026

With even spacing, shadow edges are ragged, because each Gaussian samples a hard shadow at one point. Splitting patches by their light contrast, weighted by area, fixes this in the same way an image codec keeps detail only where it exists. Numbers are mean error against live views of the caustics-box floor, on a 0–255 scale.

| Placement | 1.18 million | 0.29 million |
| --- | ---: | ---: |
| Camera sweep | 2.36 | not run |
| Even spacing | 2.29 | 3.61 |
| By detail | 1.61 | 2.06 |

A quarter of the Gaussians placed by detail beats the full count placed evenly. In the smooth radiosity box there is little detail to find, and the two placements score about the same at full count. At 0.16 million, detail placement is worse in two of the three view groups there. A large Gaussian beside finer ones needs a half width near 0.62 of its patch. Narrower ones left dark pinholes. A cutoff for invisible contrast made the caustic floor worse, because the unused budget went into hard shadow edges.

Stretching Gaussians along light edges helps a little more. Ray finds patches crossed by one straight edge, locates it by bisection, and lays a thin sample along each side with a wider one behind it. Following each edge into neighboring patches matters, because an edge that clips a corner slips between the first four test points.

| Placement by detail | 1.18 million | 0.29 million |
| --- | ---: | ---: |
| Round samples | 1.61 | 2.06 |
| Stretched along edges | 1.61 | 1.97 |

At 0.29 million, error near edges fell from 19.1 to 17.1 and the wavy shadow outlines disappeared. At the larger count the score did not change. The hoped-for match between the two counts was not reached.

Objects seen in the glass are blurred, as the first study predicts. This experiment covers sunlight through analytic glass. Bounce light, lamps and meshes are untested.

### A mesh scene, 22 December 2026

Sibenik Cathedral has 75,284 triangles, 46% of them smaller than one Gaussian at a budget of one million. The test used flat material colors, two point lights and mesh bounce light, which Ray left out by default at the time. Numbers are mean error against live views from five places inside, on a 0–255 scale.

| Version | Surface Gaussians | Error |
| --- | ---: | ---: |
| Camera sweep | 3.1 million | 37.9 |
| Placed from triangles | 1.0 million | 11.5 |
| Placed from triangles | 3.0 million | 10.5 |

Triangles are cut along their longest edge until each piece is worth one Gaussian, and further where the light changes. The smallest ones share samples. With image textures the bake takes 21 seconds. Tripling the count helps little, so the remaining error is not about density. Three causes were visible:

- Pieces at the outline of an arch or column spilled past the edge. Footprints now stop at open edges and convex creases, and slivers no longer reach far outside their triangle.
- Gaps between pieces showed as faint dots on large walls. Two pieces that share their longest edge now make one four-sided footprint, which leaves no thin spot where corners meet.
- Narrow curved surfaces had dark streaks where the light field had no measurement. The live view showed them too. Table size was not the cause: a cell of the field kept one face, so the other faces of a column or ledge stayed dark. A second slot per cell brings the unmeasured share of two test views from 8% to under 0.5%.

Walls modeled as a single sheet need a side to face. Choosing the brighter side works only once the ambient fallback is off, because an unmeasured side otherwise looks brighter than a dim real one. The sweep's path runs partly outside the building, which counts against it here.

With the model's own image textures and brighter lamps, the same comparison gives 35.0 for the sweep, 12.2 at one million and 11.2 at three million. Detail placement judges light and texture together, so stone joints and floor tiles draw samples too.

With footprints that stop at outlines and four-sided pieces, the textured scores become about 12.0 and 11.0. Two bakes with the same settings differ by up to 0.2, so the visible change is larger than the measured one: the dots and the dark spikes around the balustrade are gone.

The second slot also corrects the live reference, so later scores use new reference views. Against those, one million Gaussians go from 12.4 to 9.6 and three million reach 8.6. Repeated bakes now agree within 0.03. A field table four times larger improved the score by only 2%, so its size stays.

Two ideas to test later: fit one smooth curve along a light edge and lay Gaussians along it, which could carry a moving shadow through time, and place Gaussians directly on Bézier patches from their exact tangents and curvature.

The first study in the table models a mirror over a checkered floor and is not a measurement of Ray's exporter.

## What recent research offers

Depth of reading is noted because several of these were read only as abstracts.

| Source | Take | Leave |
| --- | --- | --- |
| [Mesh2GS](https://arxiv.org/abs/2606.21898), June 2026 (method, ablation and limitations) | Spacing `Δw = z_min Δv / f` from the closest view. Splitting surface color from light: removing the split cost 0.5 to 7.2 dB across its six ablation scenes. | Fitting color to rendered views. Its neural module for highlights. |
| [Gaussian Light Transport](https://arxiv.org/abs/2609.11430), September 2026 (partial) | A view-independent solution is practical, and tracing one more bounce at view time improves it. It also traces through perfect mirrors and softens near-mirror reflections, which supports keeping those out of storage. | Optimizing a 13-dimensional mixture. |
| [NanoGS](https://arxiv.org/abs/2603.16103), March 2026 (method, skimmed) | Merging neighbors by matching mass, center and spread. It needs no images, runs on the CPU and keeps the standard format. | Merging across surfaces. IDs can forbid that. |
| [Per-texel SH textures](https://arxiv.org/abs/2612.32675), December 2026 (skimmed) | Measure which directions are poorly supported. Ray can aim new rays there. | Photo-specific regularization weights. |
| [GaussianSpline](https://arxiv.org/abs/2610.35224), October 2026 (abstract) | Curves whose time segments adapt to each Gaussian, for light as well as motion. | Learning the curves from video. |
| [DAMN-GS](https://arxiv.org/abs/2612.22321), December 2026 (abstract) | Many detailed Gaussians sharing the motion of one parent. | Its learned deformation field. |
| [Geometry Gaussians](https://arxiv.org/abs/2606.05124), June 2026 (abstract) | A second opacity for geometry, so glass can be selected and collided with even though its color comes from behind. | Its training losses. |
| [Editable reflections](https://arxiv.org/abs/2606.30861), June 2026 (abstract) | Diffuse light stored in Gaussians with reflections path traced over it. | Recovering materials from photos. |
| [GeoTexGS](https://arxiv.org/abs/2612.32084), December 2026 (abstract) | Small textured disks for the exposed face of a cut. | Learned textures. |
| [LuxRemix](https://arxiv.org/abs/2601.15283), January 2026 (abstract) | Evidence that per-lamp control is useful in splat scenes. Ray can compute the layers exactly. | Generative light separation. |

## Experiments before acceptance

Run these in order. Each has a result that would change the proposal.

1. **Placement.** Place Gaussians from geometry on a matte scene and compare with the 24-view sweep at equal count, using cameras outside the sweep. *Rethink placement if it does not match the sweep.*
2. **Render time.** Accumulate linear light with caustics and plot error against time. *Drop the long-render premise if the curve flattens at today's quality.*
3. **Feedback.** Compare stored-light bounces with a path-traced reference in a closed colored room. *Fall back to traced bounces if light leaks or gains energy.*
4. **Light layers.** Render two lamps separately and compare their sum with a joint render. *Differences beyond noise mean something in the pipeline is not linear.*
5. **Simplify.** Merge to a half and a tenth of the count and measure the loss. *Prefer smarter placement if merging erases caustic edges.*
6. **Mirrors.** Place mirrored Gaussians behind a flat mirror and compare a plain export with the live view. *Keep reflections out of plain exports if they show from the wrong side or cost too many Gaussians.*
7. **Time.** Render the pendant over one swing with light curves. *Use keyframes if curves smear moving caustics.* For characters, also try carrying each Gaussian along with the triangle it was placed on while a skeleton moves the mesh, as [Instant Skinned Gaussian Avatars](https://arxiv.org/abs/2510.13978) does for scanned people. Placement already knows the triangle, so nothing has to be learned, but light and contact shadows must be refreshed as the pose changes.
8. **Assets.** Turn one mesh into a Gaussian asset with its own simple volume, then place it several times in a room, turned different ways, and compare with the live meshes. Next, let one copy fall and rest on another through the volumes. Include a masked tree at several distances, with coarser versions. *Keep to meshes if relit copies cost more than tracing them at equal quality.*

## Consequences

### Positive

- Quality can grow with render time, and the result does not depend on a camera path.
- Edits, relighting and 4D output share one stored representation.
- Interactive mode is not put at risk.

### Negative

- A second mode, a job format and a companion file to maintain.
- Uniform placement can need more Gaussians than a trained set of similar quality.
- Mirrors and clear glass look better in Ray than in other viewers.
- Each separate light adds storage.

### Neutral

- Captured scenes keep the lighting they were photographed with. Relighting them is a separate problem.

## Alternatives considered

- **Extend the camera sweep.** Least work, but placement stays tied to the path and hidden surfaces stay missing.
- **Render images and train.** Mature and compact. It discards geometry, motion and light that Ray already knows, and edits need retraining. It remains the quality reference.
- **Store light in a neural network.** Handles highlights better, but the output is harder to edit and does not fit standard splat files.
- **Make interactive mode do both.** One code path, but its response time and the offline mode's completeness pull the same settings in opposite directions.

## Open questions

- Would a short optional training step, starting from the direct solve and changing only shape and opacity, be worth its time as a finishing pass?
- Can Ray's refresh scheduler, which sets priorities by distance and visible change, also order updates when someone edits a Gaussian scene interactively?
- Should Gaussians on glass store color at all, or only geometry and material?
- How should an infinite floor be sampled?
- How are light layers kept small in scenes with many lamps?
- Which scenes become the fixed benchmark for the experiments?
- Should a more mature library manage scenes and geometry? Placement needs only positions, normals, and surface and material IDs, so the source can change. This could also let Ray act as a renderer for Blender. Decide after the experiments show the approach works.
