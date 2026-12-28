"""Standalone GPU proof of a free solid. Run from Ray with a Vulkan display and Pillow."""
import json
import math
from pathlib import Path
import sys
import time

from live_splats import Viewer


def check(folder):
    folder.mkdir(exist_ok=True)
    palette = Path("scenes/planet/bare.inc").resolve()
    scene = folder / "solid.scene"
    scene.write_text(f"""(include "{palette}")
(material fluid (type liquid) (density 1000) (tension .072) (ior 1.333))
(material pale (type diffuse) (rgb .8 .88 .96))
(planet (seed 1) (bare .2 .2 .2) (sea 1 fluid) (cover 0))
(sun (azimuth 105) (elevation 44) (intensity 3.6) (ambient .34))
(wind (speed 0) (azimuth 0))
(local-solid sample-1 (box (half .30 .06 .30)) (density 917) (at .125 .25 0) pale)
(camera (at .125 .95 1.5) (target .125 0 0))
""")
    with Viewer(scene) as viewer, (folder / "samples.jsonl").open("x") as log:
        def reports():
            return [line for line in viewer.output().splitlines()
                    if line.startswith('{"camera":') and '"terrain":' in line]

        def sample():
            n = len(reports())
            viewer.send("site-sample")
            viewer.wait(lambda: len(reports()) > n)
            line = reports()[-1]
            print(line, file=log, flush=True)
            return json.loads(line)["terrain"]["dynamics"]

        end = time.monotonic()+300
        settled = []
        seen = False
        while time.monotonic() < end:
            t = sample()
            assert "error" not in t, t
            if t["bodies"]:
                b, = t["bodies"]
                assert b["solidId"] == "sample-1" and b["kind"] == "box"
                if not seen:
                    viewer.save(folder / "released.png")
                    seen = True
                # A 25 cm release dips well below the surface and bobs
                # for many cycles. Compare a late window or a sleeping hull.
                if b["rests"]:
                    settled = [b]
                    break
                if b["ageSeconds"] >= 10:
                    settled.append(b)
                if b["ageSeconds"] >= 20:
                    break
            time.sleep(.3)
        else:
            raise AssertionError("Scene solid did not settle")
        viewer.save(folder / "floating.png")
        assert b["material"] == "pale" and b["halfM"] == [.30,.06,.30]
        assert b["densityKgM3"] == 917 and abs(b["massKg"] - 39.6144) < .001
        assert abs(b["volumeM3"] - .0432) < 1e-6
        def mean(values):
            return sum(values) / len(settled)
        x, y, z = [mean(s["positionSceneM"][i] for s in settled) for i in range(3)]
        assert math.dist([x, y, z], [.125, -.05004, 0]) < .01
        assert math.isclose(math.hypot(*b["rotationWorldXYZW"]), 1., abs_tol=1e-5)
        assert math.hypot(*(mean(s["velocityWorldMps"][i] for s in settled) for i in range(3))) < .03
        w = b["waves"]
        assert w["status"] == "available" and w["densityKgM3"] == 1000
        assert w["clock"] == "wind" and w["heightM"] == 0 and not w["contactPlane"]
        fraction = mean(s["submergedFraction"] for s in settled)
        assert abs(fraction-.917) < .025
        print("Mean immersed", fraction, "mean centre in original scene", [x, y, z])
        viewer.send("drop", "nothing")
        assert not sample()["bodies"]


if __name__ == "__main__":
    check(Path(sys.argv[1]).resolve())
