"""No display or GPU required. A commit can answer several requests."""
from pathlib import Path
import runpy

tool = runpy.run_path(str(Path(__file__).resolve().parents[1] / "tools/presentation.py"))
summarize, motion = tool["summarize"], tool["motion"]


def event(index, ms, kind="frame", scene="first"):
    return dict(request=index, recordedFrame=index, surface=1, clockId=1, scene=scene, kind=kind,
                status="presented" if ms else "discarded", presentedNs=ms * 1000000)


rows = [event(1, 1, "loading"), event(2, 10), event(3, 0), event(4, 30), event(5, 40), event(6, 40),
        event(7, 50), event(8, 60), event(9, 70, "held"), event(10, 80), event(11, 120, scene="second")]
report = summarize(reversed(rows))
assert report["presentedByKind"] == {"loading": 1, "held": 1, "frame": 8}
assert report["status"] == {"presented": 10, "discarded": 1}
assert report["ambiguousRequests"] == 2 and report["intervals"] == 2
assert report["surfaceIntervalMs"] == dict(median=15, p95=20, maximum=20)
missing = summarize([dict(status="unsupported", reason="not-wayland")])
assert missing["unsupported"] == ["not-wayland"] and "surfaceIntervalMs" not in missing

# GPU values arrive in later rows. The old five frame columns can be stale.
# The compositor clock has a different origin from the renderer clock.
def batch(frame, serial=1):
    return (f"frame 16 1 2 3 99.00 | at 112 | scene-serial {serial} recorded-frame {frame} "
            "pointer-events 3 pointer-first-ns 100000000 pointer-last-ns 104000000 "
            "pointer-sample-ns 110000000 handoff-ns 112000000")


frame_log = ["motion-probe synthetic backend wayland", "pointer frame 0 events 2 turns 0 reset 0 ageMs 15",
             batch(1), batch(2), batch(3), batch(4), batch(5),
             "frame 16 1 2 3 44.00 gpu-present 0.14 | at 120 | scene-serial 1 recorded-frame 6 "
             "gpu-frame 1 gpu-us 3625 gpu-mark-frame 1"]
feedback = [dict(event(i, stamp), sceneSerial=1, requestNs=20000000, requestMonoNs=115000000)
            for i, stamp in enumerate((29, 0, 30, 30, 17), 1)]
report = motion(reversed(feedback), frame_log)
assert report["events"] == 15 and report["origin"].endswith("synthetic backend wayland")
assert report["changedSpanMs"] == 4 and report["noTurnEvents"] == 2
assert report["surface"] == {"matched": 1, "discarded": 1, "ambiguous": 2, "invalidTiming": 1}
for name, ms in (("firstToSurfaceEstimate", 24), ("lastToSurfaceEstimate", 20), ("requestToSurface", 9),
                 ("gpuRender", 3.625), ("gpuSwapchainPass", .14)):
    assert report["ms"][name]["median"] == ms and report["ms"][name]["n"] == 1
# A reload can reuse the same path and frame number.
assert motion(feedback, [batch(1, 2)])["surface"] == {"missing": 1}
assert summarize([dict(event(i, i), sceneSerial=i) for i in (1, 2)])["intervals"] == 0
unsupported = motion([dict(status="unsupported", reason="not-wayland")], frame_log)
assert "firstToSurfaceEstimate" not in unsupported["ms"]
assert unsupported["ms"]["lastToSample"]["median"] == 6 and unsupported["ms"]["gpuRender"]["n"] == 1
