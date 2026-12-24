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
| [016 · Good enough now, exact when there is time](ADR-016-good-enough-now-exact-later.md) | Working draft with measurements. Remember answers about light, estimate new ones, and trace the open questions in full packs. |
| [017 · Land in tiles around the camera](ADR-017-land-in-tiles-around-the-camera.md) | Working draft with measurements. A world made from a seed while the camera moves, finest close by. |
| [018 · A planet of tiles](ADR-018-a-planet-of-tiles.md) | Working draft with measurements. A ball as big as the Earth with weather, day and night, and a scene that follows the camera. |
| [022 · One scheduler for what is kept where](ADR-022-one-scheduler-for-what-is-kept-where.md) | Working draft, not built. The priorities that decide what is drawn also decide what lies in system memory and on the graphics card, in both directions, after the model of paging. Only changed parts are sent. |

The repository has no record numbered 007.
