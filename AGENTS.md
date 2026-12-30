# Working on Ray

Ray owns local rendering and simulation. Preserve direct scene loading,
geometry, reflections, refraction and dynamics without a graph or UI host.
Keep entity classification and generation in providers. Accept geometry,
optical parameters and physical inputs. Report missing capabilities and
fallbacks to the caller.

- Start with [architecture](docs/architecture.md), [light field](docs/light-field.md)
  and [viewer controls](docs/spatial-controls.md). Under src/apps/ray,
  viewer_link.cpp handles session events, viewer.cpp owns the window,
  picture_stats.cpp reports camera and HUD state and movie.cpp records.
  Keep observation independent of command entry. Distinguish a request,
  the active renderer state, a recorded sample and presentation.
- Configure with cmake -S . -B build and build with cmake --build build
  --parallel. Select relevant checks from ctest --test-dir build -N.
  Try ./build/ray --view --scene scenes/physics/pendant.scene for a
  standalone view. Compare local tracing costs when changing shared paths.
- When changing pipeline layouts or specialization, check the source list
  for RAY_PIPELINE_ABI in CMake and the [cache contract](docs/shader-startup.md).
  Run the pipeline_file and shader_budget tests. Measure the first picture
  separately from steady frame cost and teardown. Keep driver and Ray cache
  directories separate for startup comparisons.
- For direct scene changes, compare the default with `RAY_RETAIN_DEVICE=0`.
  Check `test_reload` in tests/live_splats.py for device release, retention
  and fresh pixels. A held image cannot confirm the next camera pose.
  For orbital gain changes run `distant` and the application’s
  `tests/envelope_exposure.py` on a complete `./splat journey envelope`
  recording. Compare the transition as well as the settled clips.
- See [tools](tools/README.md) for standalone diagnostics including
  tools/liquid/fetch.py. Keep these available when adding session commands.
  Follow the [Splativerse programming guide](https://github.com/splativerse/splativerse/tree/main/programs)
  for automated journeys, recording and clip review. Use a fixed pose and
  light for comparisons. Keep the movie, camera log and clean image together
  outside Git. Update command help and the guide when behavior changes.

For Cartesian motion, test the groundless frame with `pose` and
`stop-flight`. Check both direction vectors, the lens and the held position
in the camera log. Keep route identity and persistence in the caller.
Use `site-sample` for local terrain measurements. Preserve direct scene
loading when no catalogue, application session or GUI controls are present.

For the crown-to-stand transition, run `forest_density` and the application
check `python3 tests/shadow_range.py --leg crowns --output OUTPUT` from
the application checkout. Review the ascent, descent and holds. Match
changes to `mapped 1` in the frame log. Track average brightness over a
patch separately from changes to individual pixels within it.

For landscape shadows run `ground_split` and compare a fixed-exposure
ascent and return. Use `RAY_LOG_LAND=1` to check shadow radius, casting
pages and worker times. Compare sunlight on the ground with ambient
light on crowns separately. Keep low cover, a clearing and standalone
geometry in the controls. Compare the same flight with
`RAY_LOCAL_SHADE_ONLY=1` and without. Verify that direct shadows cross
the inner grid without changing local ambient occlusion. Test a natural
ridge with an oblique light before and beyond the last hill grid.
Distinguish supported radius from actual objects casting inside it.
For low cover compare the application's `./splat journey fragments`
with `python3 tests/shadow_range.py --leg ice --output DIR`. Check
the same ground pattern at equal pixel scales, the 250 m handoff and
the cost of retaining compact pages as the camera rises.
For a return after eviction use the application’s
`python3 tests/shadow_range.py --leg revisit --output DIR`.
[Track the installed source](docs/scene-format.md#follow-one-page-into-the-shadow-maps)
on the same recorded frame as the visible page.
Compare `RAY_SHADE_BUDGET_MIB=1024` against an uncapped launch. Inspect
the startup event stream for the decision and both page counts in flight.
On a Vulkan display run `python3 tests/distant_cast.py OUTPUT` with Pillow
in a new evidence folder. Check the mesh, solid, lit tops, gap and lower
roof at both low and steep incidence where applicable. Preserve the second
light and the standalone Cornell reference. Check the moving solid on
both legs. Use `tests/crown_receiver.py OUTPUT` for grouped crowns and
`tests/shade_refusal.py OUTPUT` to check local shadow recovery during
resize and scene replacement. Use separate empty output directories.
A simulated staging failure exercises rollback without exhausting VRAM.

For surface inspection run the region_cache and region_worker tests.
Check explicit whereami and site-sample near a page boundary. Automatic
camera reports must skip the wider search. Keep distances in the stated
chart units and report partial coverage without fetching new regions.
Replay the mixed boundary walk with the application revisit journey.

For observer persistence compare `whereami` and `view-sample`. The latter
waits for the graphics queue only on request. Keep the GPU work out of
automatic per-frame telemetry. Run `test_view_sample` in tests/live_splats.py
for geometry, malformed input and paused or advancing tracks. Include an
interactive world-frame restore in the application journey. The host owns
scene identity, revisions and private saves. See docs/scene-controls.md.

For a rotating focus, run the `commands`, `distant` and `ray_camera` CPU
tests. Compare world pose and target relative to the applied basis in
the attachment journey. Check the loaded and applied epochs separately
and match the local light to the new orientation in one receipt. Keep
mapped textures, ring resources and other lights fixed until reload.

For a surface segment, compare the complete endpoint with the intermediate
frame count and maximum time step. Exercise reversal, wrapped spin and
interruption in the command and host clock tests. Keep the renderer
independent of provider lookup. Use `RAY_LOG_FRAMES=1` for timing.

For scatter prototypes use the scene palette for every model index,
including contact, coarse sketches and local tracing. Exercise mixed and
custom-only palettes with `scatter` and `distant`. Keep provider identity
and growth rules outside the renderer.

For streamed placements use the normal launcher. Scenes may identify data
only. The launcher selects the worker. Run `region_worker`, `tile_store`,
`scatter` and `distant` for boundary changes. Compare region generation and
renderer residency separately on `./splat journey regions`. Keep static
scatter, nonliving surfaces and standalone geometry working independently.

For terrain dynamics use `fall`, `land_solids` and `tests/local_solid.py OUTPUT`.
Run `python3 tests/body_receiver.py OUTPUT` for a moving physics shadow.
Check the detail and rays passes separately. Use `--review` to rescore
existing captures at 245, 250, 255 and 300 m without starting Ray.
Keep authoring coordinates anchored through shader loading and rebasing.
Report the liquid packet actually sampled by the fixed step. A clock
preview must wait for support at that epoch before confirming the frame.

For saved thermal profiles, run the `distant` CPU test and
`python3 tests/thermal_emission.py OUTPUT` on Vulkan. Compare emitted
radiance and camera gain against pixels on the ground and verify that
a bright background stays black. Keep profile selection in the caller.

For a distant layer, keep the upload layout in distant.h and
distant_ball.glsl aligned. Exercise both halves, rays starting inside
and oblique shadows with the distant test. Compare profile changes at
the same camera holds using the application deck journey. Preserve
unprofiled scenes, including the thin sheet. Providers supply optical
fractions. Keep composition, pressure and phase calculations outside Ray.
