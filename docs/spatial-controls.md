# Inspecting a view

The title reports **render fps** over half-second intervals. It counts
rendered frames per elapsed second. A brief pause followed by quick
frames still counts toward the elapsed time. An ellipsis means there
is no full measurement yet. The GPU time covers work on the device.
Neither measurement tells how often the compositor showed a new image.
During continuous rendering Ray updates the title every quarter second.
For uneven motion set `RAY_LOG_FRAMES=1`. The first five numbers after
`frame` are the frame interval, preparation, recording, submission and GPU
times in milliseconds. The GPU measurement is for an earlier frame.
A long submission or a long wait between frames can affect motion even
when GPU work is short.
On native Wayland the optional [presentation probe](presentation.md)
can also report when the compositor presented or discarded surface updates.

For live terrain, `mapped 1` means Ray published new visibility maps.
This restarts image refinement. `replanted 1` means the land pass requested
a new ray tree, including the first frame. `moved 1` marks a local frame
change. `tlas 1` records a top-level acceleration structure build from
any source, including mesh or level changes. On a stationary view after
tile streaming settles, look for `mapped 1 replanted 0 moved 0 tlas 0`.
Match `recorded-frame` to the later `gpu-mark-frame` for `gpu-trees` in
milliseconds. That interval includes map copies and other work. Match
`gpu-frame` for whole-frame `gpu-us`.

For captured mouse motion the same log includes a `pointer` line with the
upcoming frame number, accepted movement events, camera turns, and whether
mouse input restarted refinement. `ageMs` runs from the first accepted event
in that batch to the camera update. A frame settling [optional easing](scene-controls.md)
alone has zero events and reports zero age. Display latency is separate.

Walking and flight use elapsed time on the camera clock. A key pressed
and released between two frames contributes its actual held duration.
Ray integrates each change in direction and speed, keeping gravity and
collisions on foot at 120 Hz. After a stall Ray uses only the last
100 ms of movement to limit the distance travelled in a single frame.

Build the `input_replay_test` target and run `ctest --test-dir build -V
-R '^input_replay$'` to see angle, radius and displacement. The headless
test feeds a timed tap, reversal and stop through the input queues with
and without easing. It varies frame and event rates and moves the camera
frame on a separate synthetic clock, including pause and reverse.
Check the presentation probe separately for visible latency.

In a Splativerse session, try `go giant moons` in the `kinds` system.
Use `ray hud maximum` to see the paths. Press Esc to release mouse look,
then click a moon or its label. The orange brackets identify the selection.
Its diameter describes the object. Range measures from the eye. Neither
changes where you stand. Click empty space to resume mouse look. Your
selection remains the pivot for right drag. Holding on empty space still
switches modes once. The HUD shows the current mode as **Mouse look**
or **Free pointer** above the available actions.

In mouse look, hold the right button and drag to orbit the selected body.
Without a selection Ray uses the body under the crosshair, the scene’s
reference body or, in flight above terrain, the local planet. The target
stays at the same point in the view. Release to look around again. In an
ordinary geometry scene the pivot is the camera target.

![The first moon picked among the giant's orbit tracks](media/guide-selection.png)

With the HUD visible, press Esc to release mouse look. Right-click in
the flying or walking view to copy a camera report or resume mouse look.
In a connected session the menu also offers Standpoint on mapped ground
and actions supplied for the object under the pointer. A right button
assigned to the hold gesture retains that role.

Open the command line with the grave accent key. Shift and grave opens
a taller panel on a US keyboard. Tab offers completions, the arrows
recall commands from the session and Down returns to your draft. Ctrl+C
copies selected text. With no selection it clears the draft and cancels a
pending question. Esc also closes the panel. In a shared session, `quit`
gives a reminder and `quit yes` closes the session. Use `whereami` to capture
the current position, forward and up vectors, field of view and lens.
When a guide is selected, `picked` names Ray's local highlight. The
reference `body` and the session's `$selection` can differ from it.
A surface address omits roll and the lens, so keep the full report for
a rendering problem. The scene path can be temporary.
The report samples the live camera. Its `lastRecordedFrame` counts completed
command recordings for this renderer. Clean PNG files carry `RecordedFrame`
for the frame saved, which may differ as the scene continues to refine.
Neither counter confirms desktop presentation.

When launched by Splativerse, the viewer connects to the local session
through `SPLATIVERSE_CONTROL`. The session supplies shortcuts, resolves
`$selection` and runs commands. The standalone viewer uses Ray commands
only. The editor retains its own command bar.

Navigator's **Follow Ray** setting asks the viewer for live position and
heading. The viewer checks for a changed pose every 160 ms while following
is enabled. Closing the command panel leaves this connection running.
The session filters observations by scene. This stream describes the
camera and provides no guarantee of frame presentation.

## Surface guides

In system 190, try `go p12 orbit`, then `ray overlay standpoint on`.
Use `ray overlay standpoint off` to remove this layer alone. F11 cycles
HUD visibility. Saved images stay clean.

![At longitude 179.9 east, night hatching stops at the limb](media/guide-standpoint.png)

The supplier can put a JSON file next to a scene. For `p12.scene` its name
is `p12.scene.standpoint.json`. Each path contains longitude and latitude
pairs in degrees, east and north positive. Each light points toward a star in
the same geographic frame. The sphere has north along +Y and the prime
meridian on +Z. The shader reconstructs each camera ray from the lens and
the rotated basis. Each star contributes a hatch where its direction has
negative dot product with the visible surface normal.

```json
{"paths":[[[179,5],[-179,6]]],"lights":[{"id":"star","toward":[1,0,0]}]}
```

An optional `regions` object supplies `width` 720, `height` 360, a
`palette` of up to 256 RGB hex strings and `indices` encoded as Base64.
One byte per half-degree cell indexes the palette. Rows run south to
north, and each row runs east from longitude −180°. A malformed raster
leaves the paths and lighting available. Ray applies a faint wash and
diagonal strokes to the display. The clean frame retains its original
materials. Navigator supplies its dark palette independently of the
desktop theme, so changing a window preference preserves scene identity.

The overlay uses a reference sphere and a snapshot of up to eight lights.
It ignores local relief, buildings, clouds and eclipses. A space portrait
or a studio scene has no mapped ground. The command reports that limitation.

## Inspect nearby ground

While walking, `ray hud maximum` shows the last eleven characters of
the nearest accepted placement ID within the current region. It includes
form and height when supplied. Match the suffix to the full ID in
`whereami` or the session's `survey` report. This measures from your
position within the region. An entity across the edge may be closer.
The HUD omits these rows while the page or its measurements are unavailable.

For a search across region edges use `whereami` or `site-sample` (the
session's `survey`). Look at `terrain.surfaceStream.nearby`. The existing
`surfaceStream.nearest`, `groups` and digest still describe the current
region. Automatic camera logs and the HUD skip the wider search.

* `nearby.nominalXZ` gives the observer's position from the current
  region corner. The search covers a disc of radius `radiusNominalM`
  (16 inclusive) in this angular chart. Distances use nominal metres on
  the unfolded cube faces, ignoring height. They can differ from physical
  ground distances.
* `nearby.nearest` gives the closest accepted placement found.
  `nearby.groups` gives one closest placement for each distinct provider
  label and revision, sorted by `distanceNominalM` then ID. Each record
  has its own `home` (face, tile x, tile z) and `nominalXZ` measured
  along increasing x and z from **that tile's** corner. The provider
  supplies the ID, labels, measurements and any parent ID.
* Compare `searched` with `required`. Only cached full-detail pages count.
  Missing or loading pages and pages with unidentified accepted placements
  make the search incomplete. The search never loads a missing page.
  A disc touching a cube vertex reports `cubeVertex` and requires the three
  incident pages. For each centre on another face, Ray compares the direct
  path with the path unfolded through the third face and keeps the shorter
  distance. At most 16 groups are returned. `groupsOmitted` counts the rest.
* `complete` requires full coverage and no omitted groups. An empty
  `groups` array has no accompanying `nearest`. It rules out accepted
  placements in the disc only when complete. The search cannot account
  for placements withheld by a provider or rejected during acceptance.
  Renderer residency and visibility are separate observations.

The cache protects the landing region and the immediate neighbours
that share its edges and corners. This includes neighbours whose axes
turn at a cube face boundary. When a landing changes, the old pages
outside that area become eligible for eviction. Protection does not
cause a page to load. Check `searched` even when no jobs are pending.

### Inspect the submitted representation

Set `RAY_SURFACE_SELECTION=1` before launching a streamed scene. In a
camera log, compare `terrain.surfaceStream.selection.frame` to
`lastRecordedFrame` and `selection.home` to `surfaceStream.home`.
Ray reports selection only for a matching camera and a displayed L0
page with identified records. A missing report leaves the counts unknown.
Coarse pages can combine many inputs into a single field.

Each `selection.groups` entry uses the provider's properties and gives
counts of accepted records, meshes submitted to the ray tree whose bounds
intersect the view (`meshes`), and individual records submitted to the
Gaussian pass after level selection (`splats`). The separate `rayTree`
count includes instances kept for secondary rays and potential shadows.
It can overlap both counts and include instances outside the view.

`selection.nearest` identifies the nearest accepted centre in this page.
`representation` is `mesh`, `splats` (with a zero-based `level`) or
`none`. When its bounding sphere centre lies ahead of the camera,
`centerPx` projects that centre from the upper left of the camera image.
`radiusPx` scales its radius at the centre depth. Use these estimates
to choose a crop. Occlusion, wind and the footprint of the actual
geometry can change the visible pixels. Check a matched image pair for
visibility and cast shade. This diagnostic adds no GPU readback.

## Navigation overlay and movie capture

`overlay navigation on` shows the address or local XYZ, navigation mode,
horizontal field of view and timecode. A surface view includes roll.
The clock starts at activation and follows the playback timeline during
recording. `overlay navigation off` removes it. `hud off` hides all the
guides, including this one.

With a visible view, use `record NAME`, `record status` and `record stop`.
Choose a short name with letters, digits, underscores or hyphens. Ray
writes a UTC-stamped H.264 MP4 and a JSONL camera log in
`SPLATIVERSE_OUTPUT`, defaulting to `output` in its working directory.
Use the `ray` prefix in a shared session. See the [command file
guide](https://github.com/splativerse/splativerse/blob/main/programs/README.md)
for automatic cleanup and offline review.

FFmpeg probes VA-API and NVENC before falling back to libx264. The
viewer reads back the composited Vulkan window, including the visible
HUD. Encoding and camera log writes run on a worker thread. Resizing
preserves the starting output size. The worker holds at most one pending
sample and repeats earlier frames to cover missed time slots at 25 fps.
In the log, `timeMs` is movie time and `sourceTimeMs` identifies the captured
sample. The live camera report accompanies the readback. It cannot verify
what a compositor presented. Keep the window visible and wait for the
saved paths before shutting down.

## Spectral status

The HUD shows the mapping Ray actually draws. The default is `eye`.
On bare thermal ground a saved profile can select
[three emission bands](scene-controls.md#measure-thermal-emission).
The HUD then identifies the source as **Thermal emission only**.
**Requested** and **Reason** explain a fallback. Unsaved drafts in
Navigator leave the viewer request unchanged.

Use `whereami` or the JSONL beside a movie to compare `spectralMapping`
with `requestedSpectralMapping` when present. Check `exposureMode`,
`exposureStops` and the lens at the same pose before comparing colors.
A request alone supplies no evidence of an infrared or ultraviolet image.

## Instant travel into daylight

On a geographic `goto`, Ray checks the primary light against the local
horizontal plane at each position. If its disc moves from fully below
that plane to fully above it, the first adaptive frame starts from the
requested exposure compensation. Metering then continues normally.
This prevents a bright flash from carrying night gain into daylight.

The test uses radial up and the angular radius of the primary. It
does not predict local shade, eclipses, other lights or the horizon
seen from high altitude. Fixed exposure, continuous flight, position
rebasing and restoring an observer keep their existing behaviour.

## Fly through an empty frame

A scene with a planet frame and ground turned off can also carry a free
Cartesian camera. In Ray's console, try the following sequence one line at
a time. Issue the stop while the camera is moving.

```text
pose 0 90000000 0 1 0 0 0 1 0 30
pose 0 90000000 -1000000000 0 0 -1 0 1 0 30 10
stop-flight
whereami
```

The arguments are world XYZ, the forward vector, the up vector, focal
length in millimetres and an optional duration in camera seconds. Omit
the duration to restore a pose immediately. A timed move follows a
straight line with eased speed, turns to face the path and blends into
the requested orientation and lens at arrival. Escape stops in place.
Forward and up must be independent. A timed path must stay at least one
scene unit from the frame origin because the local drawing frame still
requires a radial direction.

Use `position`, `forward`, `up` and `focalLengthMm` from `whereami` to
restore the same view in this scene, including roll. These vectors use
world axes even as Ray shifts its drawing origin. The host owns the
conversion to physical coordinates and persistence across scenes. The
live report marks this frame with `cartesian` and omits the geographic
address. At the end of a timed move Ray emits `Ray coast` followed by
that JSON report and an `arrived` flag, false on interruption. The
ordinary recording and barrier commands observe this same camera.

## Inspect the local ground

On spherical terrain, `site-sample` returns one JSON object containing
`camera` (the live `whereami` reading) and `terrain`. The center lies
below the camera. The four other points are 100 metres away along the
local north, east, south and west directions. Each point carries ground
height above the reference sphere (`groundM`) and static water depth
(`depthM`). The terrain record also gives the sampling radius, detail
scale, reference radius in metres and simulated gravity in m/s². This
reads the procedural surface once per command with no image readback.
For a scene without spherical ground, `terrain.none` explains why the
sample is unavailable.

On a curved flight across a surface the cruise pitch follows the visible
horizon. In orbit the horizon is well below the local horizontal. Ray aims
up to 12 degrees inside the disc on an orbital approach, with a minimum
cruise depression of 24 degrees. If both endpoint sightlines hit the body,
the route interpolates the offset from straight down as a fraction of its
apparent angular radius. This keeps the centre of the view on a small moon
while its disc grows during descent. A vertical trip skips the cruise turn.
The requested attitudes at departure and arrival are preserved.
