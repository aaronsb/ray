# Measuring Wayland presentation

To investigate a stutter, compare the intervals between Ray's renders
with the intervals between compositor updates on the same surface.
Ray's `gpu-present` counter times drawing into the swapchain. Wayland
supplies a separate timestamp for a surface update.

## Collect a short trace

The probe is off by default. Build it separately on Linux with Qt 6.10
or later, the matching private Qt Gui headers, the Wayland client
development files, wayland-scanner, wayland-protocols and pkg-config.
Use a native Wayland session whose compositor advertises `wp_presentation`.

```sh
cmake -S . -B build-feedback -DRAY_WAYLAND_FEEDBACK=ON
cmake --build build-feedback --target ray --parallel
QT_QPA_PLATFORM=wayland RAY_LOG_PRESENTATION=1 RAY_LOG_FRAMES=1 \
  ./build-feedback/ray --view --scene scenes/physics/pendant.scene \
  >frames.log 2>surface.log
python3 tools/presentation.py surface.log
```

Use one trace per process. Record a turn, a reversal and a pause. Keep
the resolution and initial camera fixed across comparisons. Writing a
trace adds work, so repeat the motion with diagnostics switched off
before drawing conclusions about pacing.

## Read the evidence

Each `presentation` line on stderr carries a JSON object. The probe
requests feedback just before Qt's `frameReady()`. The reply applies
to the **next commit on that Wayland surface**. Ray does not wait for
replies. It allows up to 16 pending requests per renderer.

| Field | Meaning |
| --- | --- |
| `request` | Order of requests in this process. Replies can arrive out of order. |
| `kind` | `frame` records a new picture. `held` displays a previous picture during a switch. `loading` shows a notice. |
| `scene`, `recordedFrame` | The current scene and recorded frame counter. For frames, match with `recorded-frame` in the frame log. The counter can restart on a scene change. |
| `position`, `forward`, `up`, `frame` | Camera and reference frame at the request. A held or loading request carries no new camera. |
| `surface`, `output` | Connection-local Wayland IDs. Output is optional. |
| `clockId`, `requestNs`, `presentedNs` | Compositor clock and timestamps in nanoseconds. Ray samples that clock when available. The time of an input event may use a different clock. |
| `sequence`, `refreshNs`, `flags` | Compositor sequence as a decimal string, predicted refresh interval and protocol flags. A zero refresh interval means unknown. |

**Presented** and **discarded** describe the surface update. The
summary counts them separately. It computes intervals between distinct
presentations during continuous scene rendering, keeping gaps across
discarded updates. It skips repeated timestamps and breaks the series
at ambiguous samples, scene changes, output changes and loading screens.
Idle periods can still appear as long gaps.

An unsupported platform, build or compositor reports `unsupported`.
`starting`, `no-surface` and `backlog` mark requests without feedback.
`unresolved` means the renderer closed before the reply. Abrupt process
termination can leave requests unreported.

Qt and the Vulkan driver control swapchain submission. They can commit
the surface between the request and the intended image or combine
requests for one commit. Even a unique timestamp cannot certify which
Vulkan image reached the screen. Use these events to study surface
cadence. Image identity, physical display latency and input-to-photon
delay require independent evidence.

## Match a pointer turn to a surface update

For an interactive run, take both logs from the same process and add
`--frames frames.log` to the summary command. Use a short trace. Record
the approach to a reversal, the turn itself and the following pause.
Keep the pointer motion and camera pose comparable between runs.

A separate test target provides a repeatable turn on a private display.
It sends 200 one-pixel deltas in each direction to Ray's camera input
queue at a requested 4 ms interval, then waits 700 ms. The test prints
`motion-probe synthetic` with the Qt backend. It uses a temporary settings
directory and leaves the desktop pointer alone. Input delivery through
the mouse, compositor and Qt precedes the start of this measurement.

```sh
cmake --build build-feedback --target motion_probe --parallel
QT_QPA_PLATFORM=wayland RAY_LOG_PRESENTATION=1 RAY_LOG_FRAMES=1 \
  ./build-feedback/motion_probe scenes/showcase/basic.scene \
  >frames.log 2>surface.log
python3 tools/presentation.py surface.log --frames frames.log
```

Optionally pass a second filename containing a single rendered
`view-sample` JSON object in walk or flight mode for that scene.
For an X11 or Xwayland comparison run the same command with
`QT_QPA_PLATFORM=xcb`. Ray still reports pointer and GPU measurements.
The surface measurement will be marked unsupported.

The `motion` section counts fresh input batches that changed the camera.
It skips easing-only frames. A reversal can cancel out in one batch.
The summary counts those deltas separately in `noTurnEvents`.
Check `changedSpanMs`, the elapsed time from first to last input across
the changed batches, including pauses. GUI thread scheduling can delay
the test timer and stretch the sweep. Compare the observed duration and
batch count before comparing latency. Read the sample count `n` for each duration.
Only unique presentations with valid timing contribute to surface estimates.

| Duration in milliseconds | Measurement |
| --- | --- |
| `firstToSample`, `lastToSample` | From the oldest and newest accepted deltas in a batch to the camera update |
| `sampleToHandoff` | From the update through command recording to the point just before the presentation probe and Qt submission |
| `gpuRender` | GPU timestamp span through scene rendering, excluding the swapchain draw |
| `gpuSwapchainPass` | GPU interval from smoothing through feedback copies and the swapchain draw, before any stats plate |
| `requestToSurface` | Compositor time from feedback request to surface presentation |
| `firstToSurfaceEstimate`, `lastToSurfaceEstimate` | Local input-to-request interval plus the compositor interval for the matching request |

The join uses `scene-serial` and `recorded-frame` in the frame log and
`sceneSerial` and `recordedFrame` in the surface log. GPU queries return
several frames later. Only successful reads carry `gpu-frame` and
`gpu-us`, or `gpu-mark-frame` for the pass breakdown. The original
five timing columns remain available. An unavailable query contributes no
new identified measurement. The local monotonic timestamp `requestMonoNs`
pairs with `requestNs` on the compositor clock. The surface estimates
include the GPU work, so adding GPU time would double count it.
