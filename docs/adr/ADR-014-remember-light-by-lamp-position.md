# ADR-014: Remember light by lamp position

> Working draft, written before the experiments that decide it. The first experiment works behind a developer control (F5). See [light field](../light-field.md) for what Ray does today.

Status: Draft
Date: 2026-12-22
Deciders: @aaron
Related: [ADR-013](ADR-013-offline-gaussian-render.md), which treats Gaussians as the store of light
Reversibility: reversible, the present light field stays as the fallback

## Context

When this record was started, Ray kept bounce light in 65,536 patches of 0.24 units, about 6 MB. Each frame measures 192 of them with new rays. Two things follow.

- **Moving lamps leave old light behind.** After a turn away and back in Sponza, still lamps leave nothing to recompute. Moving lamps leave bounce light that is out of date and takes one to three seconds to renew.
- **The store is small.** One side of every surface in Sponza needs about 220,000 patches. An outdoor scene needs far more. Ray has had 262,144 patches since 22 December 2026, see below.

A larger store alone fixes only the second. It would remember more light that is already wrong.

## Proposed decision

Remember what a lamp does from a place, not what the room looks like now.

Light transport is linear. The bounce light of many lamps is the sum of the bounce light of each, and a lamp's brightness and color only scale its part. So the stored state is the bounce light of one white lamp at one position. It stays valid until geometry or surface colors change, whatever the lamps do.

1. **Look up.** Each frame, find the stored positions around every lamp and blend them, weighted by distance and scaled by the lamp's brightness and color. Sum the lamps. This gives a complete, approximate result at once.
2. **Refine.** The scheduler sends its rays for real lamps, where a state is missing, out of date or uncertain, and writes the result back. A few test rays per frame compare stored with measured light. A large difference marks the state for renewal.
3. **Split where it matters.** Positions form a tree. A cell splits when its middle differs too much from the blend of its corners.

Direct light and its shadows stay traced for every frame. They have sharp edges, which a blend of positions would smear.

### Where the data lives

| In video memory | In system memory |
| --- | --- |
| Geometry, textures, the states next to a lamp, for surfaces near the view | Every other state |

Surfaces are grouped into blocks. A state holds only the blocks its lamp noticeably reaches. A lamp that enters a new cell brings in the blocks that are near the view.

Patches grow with distance, so that each covers about the same number of pixels. The number of patches near the view then follows the size of the screen, not of the scene.

Rough sizes, at 4 bytes for one color:

| Case | Size |
| --- | ---: |
| One state for 20,000 patches | 80 KB |
| The cathedral's hall, a state every 0.5 units, about 1,600 | 130 MB |
| All of Sponza, every state on every patch, about 29,000 states | 25 GB |

The last row is an upper bound that ignores blocks a lamp does not reach.

## Evidence so far

Sibenik Cathedral, bounce light alone, one lamp. The error is the mean difference from a lamp solved at the middle position, relative to the mean light. About 1.5% is noise of the test.

| Distance between states | Middle of the hall: blend of two | Nearest alone | Close to a wall: blend of two | Nearest alone |
| ---: | ---: | ---: | ---: | ---: |
| 0.25 | 1.5% | 3.5% | 2.2% | 5.7% |
| 0.5 | 1.7% | 6.4% | 3.3% | 11.0% |
| 1 | 3.1% | 12.1% | 8.0% | 21.2% |
| 2 | 8.1% | 22.7% | 17.3% | 36.0% |

Blending two neighbors is far better than taking the nearest. Open space tolerates coarse cells and walls need fine ones, which supports the tree. The test moved the lamp along one line. A lamp between eight corners is untested.

### First experiment, 22 December 2026

Sponza at night, seen from beside a fountain, while up to 16 lamps travel past on one track. The lamps stop at six moments. The picture at that instant is compared with an exact solution of the same moment, which has a state at every lamp. Pictures are averaged over blocks of 20 pixels, on a scale of 0 to 255, and their mean is 27.

| Version | Mean error |
| --- | ---: |
| Light memory, lamps moving | 0.41 |
| Light memory, lamps at rest | 0.26 |
| Present light field, after 4.5 seconds at rest | 0.76 |

The present light field was not compared with the exact solution while moving. Against its own settled picture it is off by 3.16 then, or 1.25 with ten times more patches per frame. The light memory is off by 0.31 from its own.

Places are 0.5 to 0.3 units apart and lie where lamps have been, not on a grid, so none falls inside a wall. A lamp blends up to four of them, with weights from a least-squares fit. One lap needed about 380 places.

With room for only 90 states in video memory, the rest moved to system memory and back. The error stayed the same (0.29 against 0.26), and 245 MB crossed the bus in 55 seconds.

Not covered: scenes with physics, lamps without a track, places on both sides of a thin wall, moving objects that block bounce light, and reflections, which still start over when a lamp moves. The cost per frame was later measured alone on the card, at 800 x 600 in the first seconds of the scene: 10.4 ms without the memory and 11.5 ms with it.

### More patches, 22 December 2026

A tour of 88 stops through Sponza with still lamps ends where it began. Pictures are averaged over blocks of 20 pixels, on a scale of 0 to 255 with a mean of 38, and compared with the settled picture from before the tour.

| Patches | On return | 1.5 s later |
| ---: | ---: | ---: |
| 65,536 | 0.53 | 0.22 |
| 262,144 | 0.20 | 0.12 |

The frame took as long as before, within the noise of the measurement. A state of the light memory grows with the patches, from 0.5 to 2 MB. The pool in video memory therefore holds 128 states instead of 256. System memory holds up to 1,024, or 2 GB, after which a new place takes over the one unused for longest. States that skip patches out of a lamp's reach matter more now.

### Direct light

Direct light was the larger cost. With 16 lamps at 1833 x 997, Sponza took 101 to 115 ms from beside the fountain and 169 to 226 ms in front of the glass and mirrors. The [shadow cache](../light-field.md#shadows-of-many-lamps) stores whether a small piece of surface sees a lamp, not how much light arrives. With it and the light memory the same views take about 36 ms and 45 to 51 ms. Part of that gain comes from lighting the ends of a path in one place of the shader.

Compared with 256 rays per lamp, the mean error per pixel at three moments is 2.8, 0.2 and 1.4 with the cache and 1.6, 0.1 and 0.2 with full tracing. Averaged over blocks of 10 pixels it is 1.5, 0.1 and 0.4 against 1.0, 0.0 and 0.1, so most of the difference is grain.

## Experiments

1. **States on a line.** Fill states for one track in system memory, blend them live, and compare with a settled view. Several lamps share the track. Measure the error, the time per lamp and the memory. Stop here if the blend is not clearly better than today's delay.
2. **The tree.** Cells that split by error, away from any track.
3. **Blocks and paging.** Fetch by view and lamp, with a budget per frame.
4. **Patch size by angle.** In the first outdoor scene.
5. **Sunlight.** States by direction instead of position.

## Open questions

- A moving object changes the light around it. Can only the blocks it reaches be renewed?
- Reflections and glass need light by direction. Does the same store hold it, or do they stay as they are?
- A second bounce is a sum too. Does feeding the stored light back give it without extra rays?
- How are states filled quickly in a new scene? Remembering which patches light each other would replace most rays with additions.

## Alternatives

- **A larger light field.** Simple, and worth doing in any case. It does not help moving lamps.
- **More rays per frame.** Shortens the delay in proportion to its cost.
- **Baked light.** Fast, and wrong as soon as a lamp moves.

## Related work

Checked on 22 December 2026 with a few searches, so absence here proves little.

- **Kristensen, Akenine-Möller and Jensen, 2005, [Precomputed Local Radiance Transfer for Real-Time Lighting Design](https://lup.lub.lu.se/record/229458).** The nearest relative. It relights scenes from local lights through an "unstructured light cloud", and stores the indirect part in 8 to 16 coefficients per vertex after compression. Everything is computed beforehand. Read as an abstract only, because the paper's site did not answer. Its compression is worth trying here.
- **Boissé and others, 2023, [GI-1.0](https://arxiv.org/abs/2310.19855).** A cache of light in the world that blends new estimates in to limit lag. Known here from search results only.
- **Yang and others, 2025, [Virtualized 3D Gaussians](https://arxiv.org/abs/2505.06523).** Clusters of 4,096 Gaussians in levels, chosen by their footprint on screen, after Unreal's Nanite. Scenes hold about 0.1 billion. Streaming is named as future work.
- **Windisch and others, 2025, [A LoD of Gaussians](https://arxiv.org/abs/2507.01110).** Keeps all Gaussians in system memory and streams the visible ones.
- **Epic Games, [Nanite Foliage](https://dev.epicgames.com/documentation/unreal-engine/nanite-foliage).** Draws triangles up close and voxels of about one pixel far away, for trees in particular.
