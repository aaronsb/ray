# Architecture decision records

These records describe the designs, experiments and proposals at the time
they were written. Their original status lines belong to that history.
For today’s implementation see [architecture](../architecture.md),
[light transport](../light-field.md) and [the feature matrix](../feature-matrix.md).

| Record | How to read it today |
| --- | --- |
| [001 · Vulkan ray tracing](ADR-001-vulkan-rt-architecture.md) | Background on Qt and hardware ray queries. The current camera and photon passes use different traversal strategies. |
| [002 · Optimization log](ADR-002-path-tracer-optimizations.md) | Earlier path-tracing experiments and measurements. |
| [003 · Modular architecture](ADR-003-modular-architecture.md) | Earlier module boundaries. The current viewer lives in `src/apps/ray`. |
| [004 · Geometry primitives](ADR-004-geometry-primitives.md) | Candidate representations. See the feature matrix for shipped shapes. |
| [005 · Multi-target build](ADR-005-multi-target-build.md) | Historical build layout. The current user programs are `ray` and `scenecheck`. |
| [006 · Shape representation](ADR-006-shape-representation.md) | Design alternatives for curved geometry. |
| [008 · Parametric library](ADR-008-parametric-primitives-library.md) | Origins of patch support. The current renderer tessellates patches. |
| [009 · Engine API and scene language](ADR-009-engine-api-with-sdl.md) | Proposed interfaces. The [scene reference](../scene-format.md) covers the accepted syntax. |
| [010 · Denoising](ADR-010-denoising-strategy.md) | Earlier filtering options. The display path has no temporal image history. |
| [011 · Scattering model](ADR-011-path-scattering-model.md) | Earlier material and path design. See [materials](../materials.md) for current approximations. |
| [012 · Gaussian global illumination](ADR-012-gaussian-gi.md) | Historical proposal. Today Ray gathers surface measurements and tracks focused light separately. |
| [013 · Offline Gaussian render](ADR-013-offline-gaussian-render.md) | Working draft. Placement on meshes is in use for the live splat view, and the offline mode exists as experiments that decide whether it is accepted. |
| [014 · Remember light by lamp position](ADR-014-remember-light-by-lamp-position.md) | Working draft. The first experiment works behind a developer control. Keeps what a lamp does from a place in system memory, and blends it as lamps move. |
| [015 · Splat levels for distant copies](ADR-015-splat-levels-for-distant-copies.md) | Working draft with measurements. Triangles up close and merged Gaussians far away, for forests of copies. |
| [016 · Good enough now, exact when there is time](ADR-016-good-enough-now-exact-later.md) | Working draft with measurements. Cache light and visibility, estimate what is missing, and trace queued rays in full workgroups. |
| [017 · Land in tiles around the camera](ADR-017-land-in-tiles-around-the-camera.md) | Working draft with measurements. A world made from a seed while the camera moves, finest close by. |
| [018 · A planet of tiles](ADR-018-a-planet-of-tiles.md) | Working draft with measurements. A ball as big as the Earth with weather, day and night, and a scene that follows the camera. |
| [019 · Places in nested frames](ADR-019-places-in-nested-frames.md) | Working draft. How a spot on a planet gets an address, and how more bodies could fit in later. |
| [023 · Layers of a generated world](ADR-023-layers-of-a-generated-world.md) | Working draft, not built. Height, climate, water, ways, trees and litter as layers that read each other, and things with data on what they need, keep off and shed. Its [tables](../generated-world.md) are on a page of their own. |
| [024 · Worlds classified from where one stands, and stars](ADR-024-kinds-of-planets-and-stars.md) | Working draft, all of it later work. The standpoint classification, after Köppen: four questions about matter at each place give its class, with Köppen's classes inside it where water falls, and a world is the set of its classes with their shares. A star is a temperature, a radius and a distance |
| [025 · Clouds of all kinds](ADR-025-clouds-of-all-kinds.md) | Working draft. Fronts, highs and lows decide which kinds of clouds occur, in three sheets and towers. Built and measured. Storms cost more than the limit until hidden pieces are skipped. |
| [027 · Worlds as graphs of modules](ADR-027-worlds-as-graphs-of-modules.md) | Working draft, not built. A class of planet as modules joined by named fields, each with a seed of its own, changes stored as differences, and windows that modules bring along. Later, a star system above the body narrows which matter it has. |
| [028 · A view of the system](ADR-028-a-view-of-the-system.md) | Working draft, not built. Live line figures from the planet outward to the galaxy, each level a summary of the one inside it, as a light page or a dark star chart. They become the start of `./play`, from which one enters a world and to which one returns |
| [029 · Pages from outside](ADR-029-pages-from-outside.md) | Working draft, two parts of it built on a branch. Others bring pages for Ray's window as plain data, from a file first, with what such a file may do. Omar's page on clouds is the first |

The repository has no record numbered 007.

## Terms

Records, pages and comments use the established term where there is one. Some of our own words stay as names in code and scenes, or because they are plainer. Screen-space error, portal, potentially visible set, substance and fragments belong to records that are still in preparation. The column "Do not write" applies to new and edited text. Older passages stay as they are.

| Established term | Meaning here | Do not write |
| --- | --- | --- |
| Cache, cached result | A result kept from an earlier frame, as in [ADR-016](ADR-016-good-enough-now-exact-later.md). "Remembered" is fine where it is clear what is stored. | What a cell knows or believes |
| Invalidation | Dropping a cached result, or giving it less weight, when something it depends on changes. | Doubt |
| Query, queue | A test for light or visibility, and the list on which it waits for a later pass. | Question, ask, answer |
| Priority | The order in which work is done within a budget. | Rank |
| Screen-space error | How wrong a coarser version looks, in pixels. | |
| Fallback level | The coarser version drawn until the finer one is ready. A **proxy** is another object in its place, and a **placeholder** is code that is meant to be replaced. | Stand-in |
| [Fixed foveated rendering](https://docs.unity.com/en-us/engine/current/manual/xr/graphics/foveated-rendering/introduction) | More detail in the middle of the picture, without eye tracking. Usually the resolution falls toward the edges, in Ray the level of detail does. The code calls it the **focus**, see [ADR-015](ADR-015-splat-levels-for-distant-copies.md). | Spending detail |
| [Origin shift](https://en.wikipedia.org/wiki/Floating_origin) | The origin of the scene moves to the camera in steps, each time the camera has gone far enough. A floating origin stays at the camera all the time. See [ADR-018](ADR-018-a-planet-of-tiles.md). | |
| [Portal](https://en.wikipedia.org/wiki/Portal_rendering) | A door or window through which light and sight pass, called an **opening** in Ray. | |
| [Potentially visible set](https://en.wikipedia.org/wiki/Potentially_visible_set) | What might be seen from anywhere in a region, worked out ahead and stored for that region. | |
| Occlusion culling | Leaving out what is hidden behind something solid. | |
| Automatic exposure | The brightness of the picture follows the light, see [the planet page](../planet.md#automatic-exposure). | An eye that opens and closes |
| Linear light transport | The light of several lamps is the sum of the light of each, see [ADR-014](ADR-014-remember-light-by-lamp-position.md). | Light adds up |
| Substance | What a thing is made of. | Stuff |
| Fragments | Pieces of broken rock or ice. | Broken stuff |
