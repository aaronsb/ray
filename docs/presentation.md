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
