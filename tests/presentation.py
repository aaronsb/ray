"""No display or GPU required. A commit can answer several requests."""
from pathlib import Path
import runpy

summarize = runpy.run_path(str(Path(__file__).resolve().parents[1] / "tools/presentation.py"))["summarize"]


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
