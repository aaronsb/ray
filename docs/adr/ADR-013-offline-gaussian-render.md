# ADR-013: Render light into Gaussians offline

> Working draft, written before the experiments that decide it. Only the placement experiment exists in code, behind environment variables. See the [current architecture](../architecture.md) for what Ray does today.

Status: Draft
Date: 2026-12-22
Deciders: @aaron
Related: [ADR-012](ADR-012-gaussian-gi.md), an earlier proposal that used Gaussians only for indirect light
Reversibility: reversible while it is a separate mode, expensive once files in the companion format exist

## Context

Ray can already export a Gaussian PLY. The camera discovers surface points, then Ray traces light at each point and fits its directional color with a direct solve. No images or training are involved. Three limits remain:

- Placement follows the camera, so quality depends on the sweep path.
- The export stores 8-bit display color, so light cannot be accumulated, separated or changed afterward.
- The light it samples comes from interactive mode, with one diffuse bounce, clamped bright samples, meshes left out of the bounce and a fixed stopping point. More time does not remove these limits.

Interactive mode must answer immediately. Producing a Gaussian dataset can take minutes or hours. One set of limits cannot serve both.

## Proposed decision

Add an offline mode that computes light into Gaussians and exports the result. It shares Ray's intersection, material and photon code with interactive mode, which keeps its current behavior.

1. **Place from geometry.** Sample surfaces directly. Derive spacing from the closest intended viewing distance and resolution, then refine where the light changes quickly.
2. **Collect linear light.** Keep running averages in linear floating point. Store surface color separately from the light arriving at the surface.
3. **Solve directly.** Fit directional color and time curves by least squares. Use no neural network and no image-based training.
4. **Feed light back.** Let bounce rays read light already stored where they land, so successive passes add bounces.
5. **Keep each light separate** when asked, so a lamp can be dimmed or recolored after the render.
6. **Simplify last.** Merge similar neighbors on the same surface after the light has settled.
7. **Run as a job.** Save progress, resume, preview and export at any point.

Each Gaussian carries a permanent ID, a surface and material ID and a position relative to its object. Light samples can carry a time, and animation advances on a fixed clock. These fields are cheap to include now and hard to add once files exist.

Sharp reflections stay out of the stored color. Ray traces them live from the stored scene, and a plain export accepts softer ones.

### Output

- A standard file with final color for other viewers. PLY works today. glTF's `KHR_gaussian_splatting` extension is ratified and can declare linear color.
- A companion file for Ray with IDs, materials, normals, light layers and curves.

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

The scene has eight boxes and only matte or emissive surfaces. The sweep used its default path, which stays outside the room. Curved shapes, Boolean solids, meshes and infinite floors are untested. The live reference uses the same light cache, so these numbers do not measure whether the light itself is correct.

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
6. **Time.** Render the pendant over one swing with light curves. *Use keyframes if curves smear moving caustics.*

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

- Should Gaussians on glass store color at all, or only geometry and material?
- How should an infinite floor be sampled?
- How are light layers kept small in scenes with many lamps?
- Which scene becomes the fixed benchmark for all six experiments?
- Should a more mature library manage scenes and geometry? Placement needs only positions, normals, and surface and material IDs, so the source can change. This could also let Ray act as a renderer for Blender. Decide after the experiments show the approach works.
