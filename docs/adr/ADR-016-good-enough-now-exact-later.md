# ADR-016: Good enough now, exact when there is time

> Working draft. The rule already runs in several places. This record names it, so that new parts of the renderer follow it from the start.

Status: Draft
Date: 2026-12-23
Deciders: @aaron
Related: [ADR-014](ADR-014-remember-light-by-lamp-position.md), [ADR-015](ADR-015-splat-levels-for-distant-copies.md)
Reversibility: reversible, each use can be switched to tracing everything

## Context

Most of the light and visibility that a frame needs was already found a frame ago. Tracing it again costs the same each time, and a few rays scattered among many lanes cost as much as one for every lane, since lanes of a workgroup wait for the slowest.

## Proposed decision

Every costly query for light or visibility follows this order:

1. **Look up.** If a result is cached and nothing it depends on has changed, use it.
2. **Estimate.** If not, use the best cheap estimate: a coarser map, a neighbor, or an older result. No pixel or splat waits for a ray.
3. **Queue.** Put the query on a list. A later pass traces the list in full workgroups, up to a fixed budget, and stores the results.
4. **Refresh.** Trace again now and then, more often while a result is new or its neighbors differ.

Still pictures and exports may trace everything, as they do now for lamps.

## Where it applies

| Query | Stored | Estimate | State |
| --- | --- | --- | --- |
| Which lamps reach a surface | Per surface cell | None, new cells are traced before drawing | On main |
| Bounce light of moving lamps | Per lamp place | Blend of older places | On main, off by default |
| Does a place see the sun, up to 250 m away | Per splat, or per cell as wide as a pixel, in a four-way set-associative cache that replaces entries out of use first | The map of plant shadows below | On main |
| The same, further away | The maps of plant shadows and of hills. Rays find the edges of hill shadows on the ground | | On main |
| Sunlit air between clouds | None, lit once per block of 8 x 8 pixels | | On main |
| What a widened ray meets, such as in a mirror | | Merged splats or a coarser world | Planned |

## Evidence

The opening view of the landscape at 1833 x 997 on a Radeon RX 7900 XTX, with splats on. One view, one or two samples of the GPU clock per run.

| Sunlight of splats | GPU time |
| --- | ---: |
| A ray for each splat in each frame | 90 ms |
| No rays, as the limit | 48 ms |
| Cached, with repeat rays spread at random | 85 ms |
| Cached, with repeat rays for whole workgroups | 68 ms |
| Cached, estimated and queued | 54 to 56 ms |
| Queued nearby only, and from a map of shadows further away. Trees turn to splats at twice the leaf size | 30 to 42 ms |

The view barely moved, so few splats were new. A fast camera needs more rays, and the budget caps that. It was 262,144 rays per frame then and is 524,288 now. How close the pictures are has not been measured yet.

## The sun as a directional light

The sun is so far away that its rays are parallel, so one map seen from it serves the whole landscape. Every plant is a few hundred merged Gaussians, and the shadow of a Gaussian is a Gaussian. The map adds them up in cells of 0.8 m: how much leaf each ray of light crosses, and where along the ray. The soft edge of a shadow comes with the shape and needs no ray. Clouds use the same kind of map.

Threads draw it again when the camera has traveled or the sun has moved. Trees that sway do not change it. Hills have a map of their own. Close to the camera, rays still show single twigs.

## Open questions

- What invalidates a cached result? Splats drop all cached results when a mesh moves, which suits a landscape without moving plants. Wind needs a finer rule.
- How should the budget be shared between lamps, splats, mirrors and air, and who measures the time that is left?
- Where do estimates show, for example as light that changes a frame late?
