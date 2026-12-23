# ADR-014: Remember light by lamp position

> Working draft, written before the experiments that decide it. Nothing here is implemented. See [light field](../light-field.md) for what Ray does today.

Status: Draft
Date: 2026-12-22
Deciders: @aaron
Related: [ADR-013](ADR-013-offline-gaussian-render.md), which treats Gaussians as the store of light
Reversibility: reversible, the present light field stays as the fallback

## Context

Ray keeps bounce light in 65,536 patches of 0.24 units, about 6 MB. Each frame measures 192 of them with new rays. Two things follow.

- **Moving lamps leave old light behind.** After a turn away and back in Sponza, still lamps leave nothing to recompute. Moving lamps leave bounce light that is out of date and takes one to three seconds to renew.
- **The store is small.** One side of every surface in Sponza needs about 220,000 patches. An outdoor scene needs far more.

A larger store alone fixes only the second. It would remember more light that is already wrong.

## Proposed decision

Remember what a lamp does from a place, not what the room looks like now.

Light adds up. The bounce light of many lamps is the sum of the bounce light of each, and a lamp's brightness and color only scale its part. So the stored state is the bounce light of one white lamp at one position. It stays true until geometry or surface colors change, whatever the lamps do.

1. **Look up.** Each frame, find the stored positions around every lamp and blend them, weighted by distance and scaled by the lamp's brightness and color. Sum the lamps. This gives a complete, approximate answer at once.
2. **Refine.** The scheduler spends its rays on real lamps, where a state is missing, old or doubtful, and writes the result back. A few test rays per frame compare stored with measured light. A large difference marks the state for renewal.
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

## Experiments

1. **States on a line.** Fill states for one track in system memory, blend them live, and compare with a settled view. Several lamps share the track. Measure the error, the time per lamp and the memory. Stop here if the blend is not clearly better than today's delay.
2. **The tree.** Cells that split by error, away from any track.
3. **Blocks and paging.** Fetch by view and lamp, with a budget per frame.
4. **Patch size by angle.** In the first outdoor scene.
5. **Sunlight.** States by direction instead of position.

## Open questions

- A moving object changes the light around it. Can only the blocks it reaches be renewed?
- Reflections and glass need light by direction. Does the same store hold it, or do they stay as they are?
- A second bounce is a sum too. Does feeding the stored light back give it for free?
- How are states filled quickly in a new scene? Remembering which patches light each other would replace most rays with additions.

## Alternatives

- **A larger light field.** Simple, and worth doing in any case. It does not help moving lamps.
- **More rays per frame.** Shortens the delay in proportion to its cost.
- **Baked light.** Fast, and wrong as soon as a lamp moves.
