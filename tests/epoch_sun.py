"""Exercise in-place lighting and anchored waves. Run with RAY_BIN set and a Vulkan display."""
import base64
import json
import math
from pathlib import Path
import tempfile

from live_splats import Viewer


def exercise(folder):
    scene = folder / "preview.scene"
    plants = Path(__file__).resolve().parents[1] / "scenes/planet/plants.inc"
    scene.write_text(f"""(include "{plants}")
(epoch 5)
(material water (type liquid) (density 1000) (tension 0.073) (ior 1.333))
(planet (seed 1) (landforms plates) (sea 1 water) (cover 0))
(sea-wind (at 0 0) (toward 60) (speed 6))
(sun (toward 0 0 1) (intensity 3) (ambient 0.1))
(camera (at 0 12 0) (target 0 0 -50))
""")

    with Viewer(scene) as ray:
        def reply(command, prefix=""):
            def lines():
                return [line[len(prefix):] for line in ray.output().splitlines()
                        if line.startswith(prefix + "{") and line.endswith("}")]
            count = len(lines())
            ray.send(*command)
            ray.wait(lambda: len(lines()) > count)
            return json.loads(lines()[count])

        first = reply(["view-sample"])
        serial = first["sceneSerial"]
        assert first["epochSeconds"] == 5 and "epochScope" not in first

        def update(request, previous, now, x=1):
            result = reply(["epoch-sun", request, serial, previous, now, x, 0, 0,
                            1, .75, .5, 2, .125, .25], "Ray epoch ")
            assert result["requestId"] == request
            return result

        def restore(view):
            token = base64.urlsafe_b64encode(json.dumps(view).encode()).decode().rstrip("=")
            ray.send("restore-view", token)
            return reply(["view-sample"])

        # The scene has wind, but the anchored waves must stay on the epoch.
        assert "windTimeSeconds" in first
        old = dict(first)
        del old["windTimeSeconds"]
        for bad in [-1, "42", 1e16]:
            restore(dict(first, windTimeSeconds=bad))
            assert "Invalid view wind clock." in ray.output()
        assert ray.output().count("Invalid view wind clock.") == 3
        later = restore(dict(first, windTimeSeconds=1000002.25))
        assert 1000002.25 <= later["windTimeSeconds"] < 1000012.25
        assert restore(old)["windTimeSeconds"] >= later["windTimeSeconds"]
        reset = restore(dict(first, windTimeSeconds=0))
        assert 0 <= reset["windTimeSeconds"] < 10
        assert reset["terrain"]["waveTimeSeconds"] == 5

        assert not update(1, 5, 20, x=0)["ok"]
        probe = update(2, 5, 5)
        assert probe["ok"], probe
        next_view = update(3, 5, -12.25, x=-1)["view"]
        assert next_view["lastRecordedFrame"] > probe["view"]["lastRecordedFrame"]
        assert not update(4, 5, 80)["ok"]
        for sample in (next_view, reply(["whereami"]), reply(["view-sample"])):
            assert sample["sceneSerial"] == serial
            assert sample["sceneEpochSeconds"] == 5 and sample["epochSeconds"] == -12.25
            assert sample["epochScope"] == "primary-light-preview"
            assert sample["windTimeSeconds"] >= reset["windTimeSeconds"]
            t = sample["terrain"]
            assert t["waveClock"] == "epoch" and t["waveTimeSeconds"] == -12.25
            assert math.dist(t["primaryTowardWorld"], [-1, 0, 0]) < 1e-5
            assert t["primaryColor"] == [1, .75, .5] and t["primaryIntensity"] == 2
            assert t["primaryAmbient"] == .125 and t["primaryRadiusDeg"] == .25
        ray.send("reload")
        ray.save(folder / "reloaded.png")
        fresh = reply(["view-sample"])
        assert fresh["sceneSerial"] != serial and "epochScope" not in fresh
        assert fresh["epochSeconds"] == 5 and not update(5, 5, 0)["ok"]


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as folder:
        exercise(Path(folder))
