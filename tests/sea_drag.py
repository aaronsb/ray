"""Observe drag on a floating box in a live, wind-driven sea. Run from Ray."""
import json
import math
from pathlib import Path
import sys
import time

from live_splats import Viewer


def verify(body):
    waves, drag = body["waves"], body["drag"]
    assert drag["current"] is None
    assert waves["status"] == "available" and waves["clock"] == "wind"
    assert 0 < body["submergedFraction"] < 1 and 0 < drag["clockRate"] <= 6
    assert drag["stepSeconds"] == 1/120 and drag["coefficient"] == .5
    assert math.isclose(waves["densityKgM3"], 998.2, rel_tol=1e-6)
    radius = (3*body["volumeM3"]/(4*math.pi))**(1/3)
    area = math.pi*radius**2*body["submergedFraction"]
    assert math.isclose(waves["sigmaM"], radius/2)
    assert math.isclose(drag["areaM2"], area)
    # The velocity at immersion precedes buoyancy, gravity and contacts.
    slip = drag["hullNormalMps"] - drag["surfaceNormalMps"]
    assert math.isclose(drag["relativeNormalMps"], slip)
    cap = body["massKg"]*abs(slip)
    magnitude = .25*waves["densityKgM3"]*area*slip**2/120
    impulse = drag["impulseNs"]
    assert math.isfinite(impulse) and slip*impulse <= 0 and abs(impulse) <= cap*(1+1e-6)
    assert math.isclose(abs(impulse), min(magnitude, cap), rel_tol=1e-6)


def check(folder):
    folder.mkdir(parents=True, exist_ok=False)
    scene = folder / "drag.scene"
    scene.write_text(f"""(include "{Path('scenes/planet/bare.inc').resolve()}")
(material fluid (type liquid) (density 998.2) (tension .0727361) (ior 1.333))
(material marker (type diffuse) (rgb .75 .015 .01))
(planet (seed 1) (bare .2 .2 .2) (sea 1 fluid) (cover 0))
(surface-gravity 20.7124)
(sun (toward 0 -.6 .8) (intensity 2) (ambient .4))
(wind (speed 4) (azimuth 115) (blown 62))
(local-solid sample (box (half .3 .06 .3)) (density 500) (at 0 0 0) marker)
(camera (at 0 .95 1.5) (target 0 0 0))
""")
    with Viewer(scene) as viewer, (folder / "drag.jsonl").open("x") as log:
        def reports():
            return [line for line in viewer.output().splitlines()
                    if line.startswith('{"camera":') and line.endswith("}") and '"dynamics":' in line]

        end = time.monotonic()+180
        times = set()
        peak = speed = 0.
        while time.monotonic() < end:
            n = len(reports())
            viewer.send("site-sample")
            viewer.wait(lambda: len(reports()) > n)
            line = reports()[-1]
            print(line, file=log, flush=True)
            for body in json.loads(line)["terrain"]["dynamics"]["bodies"]:
                if body["drag"]["method"] != "surface-normal":
                    continue
                assert body["solidId"] == "sample"
                verify(body)
                times.add(body["waves"]["seconds"])
                peak = max(peak, abs(body["drag"]["impulseNs"]))
                speed = max(speed, abs(body["drag"]["surfaceNormalMps"]))
            if len(times) >= 6 and peak > 0 and speed > 0:
                viewer.save(folder / "floating.png")
                print(f"{len(times)} moving samples, peak speed {speed:.5g} m/s, impulse {peak:.5g} N s")
                return
            time.sleep(.15)
        raise AssertionError(f"Only {len(times)} moving samples, speed {speed}, impulse {peak}")


if __name__ == "__main__":
    check(Path(sys.argv[1]).resolve())
