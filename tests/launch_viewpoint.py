"""Check --viewpoint before rendering. Pass --display to exercise the GPU too."""
import argparse
import base64
import json
import math
from pathlib import Path
import subprocess
import tempfile

import gpu


def check(scene):
    forms = subprocess.check_output([gpu.RAY, "--forms"], text=True).splitlines()
    assert "viewpoint launch" in forms and "camera launch-restore" in forms

    def refuse(message, *args):
        result = subprocess.run([gpu.RAY, *args, scene], text=True, capture_output=True, timeout=10,
                                env=gpu.environment(QT_QPA_PLATFORM="offscreen"))
        assert result.returncode == 2 and message in result.stderr, result

    refuse("Unknown --viewpoint", "--viewpoint", "missing")
    refuse("Use --viewpoint", "--viewpoint", "close", "--viewpoint", "home")
    refuse("Use --viewpoint", "--viewpoint", "close", "--orbit")
    refuse("Use --viewpoint", "--viewpoint", "close", "--screenshot", scene.with_suffix(".png"))
    refuse("Use --restore-view", "--restore-view", "token", "--viewpoint", "close")
    refuse("Use --restore-view", "--restore-view", "token", "--restore-view", "again")
    refuse("Use --restore-view", "--restore-view", "token", "--orbit")
    refuse("Use --restore-view", "--restore-view", "token", "--screenshot", scene.with_suffix(".png"))
    still = scene.read_text()
    scene.write_text(still.replace("(camera (at 0", "(track dolly (key 0 1) (key 1 2))\n(camera (at $dolly"))
    refuse("camera or focal-length track", "--viewpoint", "close")
    scene.write_text(still)


def view(scene):
    from live_splats import Viewer
    with Viewer(scene, "--viewpoint", "close") as ray:
        def sample():
            def responses():
                return [json.loads(s) for s in ray.output().splitlines()
                        if s.startswith("{") and '"sample":"rendered"' in s]
            count = len(responses())
            ray.send("view-sample")
            ray.wait(lambda: len(responses()) > count)
            return responses()[count]

        first = sample()
        assert math.dist(first["position"], [2, 1, 0]) < .001
        assert abs(first["focalLengthMm"] - 42) < .001
        ray.send("viewpoint", "home")
        ray.save(scene.with_suffix(".home.png"))
        home = sample()
        assert math.dist(home["position"], [0, 1, 3]) < .001
        assert abs(home["focalLengthMm"] - 30) < .001
        ray.send("viewpoint", "close")
        ray.save(scene.with_suffix(".close.png"))
        assert sample()["position"] == first["position"]
        ray.send("reload")
        ray.save(scene.with_suffix(".reload.png"))
        loaded = sample()
        assert loaded["sceneSerial"] != first["sceneSerial"]
        assert loaded["position"] == home["position"]

    token = base64.urlsafe_b64encode(json.dumps(first).encode()).decode().rstrip("=")
    with Viewer(scene, "--restore-view", token) as ray:
        restored = sample()
        assert ray.output().count("Ray restored view") == 1
        assert math.dist(restored["position"], first["position"]) < .001
        assert abs(restored["focalLengthMm"] - first["focalLengthMm"]) < .001
        ray.send("reload")
        ray.save(scene.with_suffix(".fresh.png"))
        assert sample()["position"] == home["position"]


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--display", action="store_true")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as folder:
        scene = Path(folder) / "camera.scene"
        scene.write_text("""(camera (at 0 1 3) (target 0 0 0))
(viewpoint close (at 2 1 0) (target 0 0 0) (focal-length 42) (key x))
(light (at 0 3 2) (intensity 6))
(material white (type diffuse) (rgb .7 .7 .7))
(shape (sphere (at 0 0 0) (r .5)) white)
""")
        check(scene)
        if args.display:
            view(scene)
