# ADR-015: Splat levels for distant copies

> Working draft of an experiment. It works behind the command `["splat-levels",true]` on the branch `explore/splat-levels`.

Status: Draft
Date: 2026-12-22
Deciders: @aaron
Related: [ADR-013](ADR-013-offline-gaussian-render.md), [ADR-014](ADR-014-remember-light-by-lamp-position.md)
Reversibility: reversible, tracing all triangles stays as the fallback

## Context

A landscape holds many copies of a few plants. Up close their triangles matter. Far away a leaf is smaller than a pixel, and one ray per pixel hits or misses it by chance, so the forest sparkles and shimmers.

## Proposed decision

1. **One hardware tree over all instances** replaces the loop over instances. It is on for scenes with 32 or more meshes, without physics or caustics.
2. **Levels per mesh.** Level 0 has a Gaussian per flat piece, such as a leaf. Each further level merges groups of four and keeps their area, place, spread and main direction. Opacity follows from the leaf area and the size on screen.
3. **Pick by size on screen.** An instance is drawn as triangles until its leaves shrink to about a pixel, then as the finest level that fits a budget. Far instances are hidden from camera rays only. They still cast shadows and show in reflections.
4. **Draw only what shows.** Groups of 64 splats are tested against the traced depth and against how deep the splats of the last frame let one see.

## Evidence, 22 December 2026

`tools/landscape/generate.py` writes a valley 1,000 units long with 50,000 trees of 25,000 triangles, 1.25 billion in all, from four models. Four models with all levels take 3.6 MB as splats. Window 1833 x 997, Radeon RX 7900 XTX. The reference has 16 rays per pixel.

| | Tracing, one ray per pixel | Triangles and splats |
| --- | ---: | ---: |
| Mean error per pixel, whole picture | 6.4 | 4.8 |
| Mean error, upper half, mostly far trees | 5.1 | 2.7 |
| Mean error of blocks of 16 pixels | 0.50 | 0.64 |
| Shimmer between two close views, whole picture | 9.2 | 6.8 |
| Shimmer, upper half | 6.8 | 3.1 |
| GPU time | 17 to 21 ms | 32 to 38 ms |
| GPU time without shadow rays for splats | | 23 ms |

Shimmer is the change between two frames beyond what the reference changes. Errors are on a scale of 0 to 255. Times are short runs with about 15% spread.

- The merged levels keep color and light. Mean colors match the reference within 0.4 of 255.
- Splats look too soft. Making them narrower and more opaque did not lower the error. A forest needs many see-through layers per pixel, so halving the width needs about four times as many.
- A shadow ray for each of about 1.3 million splats costs 13 ms, the largest single part.
- The hardware traces all triangles so fast that splats do not win on time yet. They win on steadiness and on error in the distance.

## Open questions

- Can groups of splats share sunlight between frames, as the shadow cache does for lamps, or read it from a coarse map of the canopy?
- Fade between levels and between triangles and splats. Trees now switch at slightly different distances, which hides the line but not the switch.
- Variety without new models: tint, stretch and mirror each copy, or build trees from shared branches.
- Bounce light. Landscapes use plain sky light, because patches of 0.24 units cannot fill them.
- The ground stays triangles. A distance field or a formula could give it detail at any scale.
- Grass and litter need placing around the camera instead of a list in the scene.

## Related work

Checked with a few searches on 22 December 2026. Only abstracts and summaries were read.

- **Loubet and Neyret, 2017, [Hybrid Mesh-volume LoDs for All-scale Pre-filtering of Complex 3D Assets](https://diglib.eg.org/handle/10.1111/cgf13138).** Meshes for what is larger than a pixel, a volume of small flakes for what is smaller. The nearest relative.
- **Bako and others, [Deep Appearance Prefiltering](https://arxiv.org/pdf/2211.05932).** Reports that the hybrid above can blur too much.
- **Epic Games, [Nanite Foliage](https://dev.epicgames.com/documentation/en-us/unreal-engine/nanite-foliage).** Triangles up close, voxels of about one pixel far away.
- **[FilterGS](https://arxiv.org/html/2603.23891v1), 2026.** Finds that walking the detail tree takes most of the time in large splat scenes, and filters in parallel.
