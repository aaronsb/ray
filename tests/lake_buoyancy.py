"""Check the live lake packet and the buoyancy plane on a private or regular display."""
import json
import sys
import time
from pathlib import Path
from live_splats import Viewer


def check(folder):
    folder.mkdir(exist_ok=True)
    scene = folder / "lake.scene"
    palette = Path("scenes/planet/bare.inc").resolve()
    scene.write_text(f"""(include "{palette}")
(planet (seed 1) (cover 0) (bare .3 .3 .3))
(sun (azimuth 218) (elevation 31) (color 1 .83 .58) (intensity 3.6) (ambient .34) (radius .27))
(material pond (type liquid) (ior 1.333) (density 1050) (absorb .395 .085 .0565) (scatter .28 .28 .205))
(lake (at 0 0) (r 450) (depth 25) (level 150) pond)
(wind (speed 9) (azimuth 115))
(camera (at 0 153 0) (target 0 150 -12))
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
            return json.loads(line)["terrain"]

        def resolved(w):
            assert w["status"] == "available" and w["method"] == "resolved-lake-modes/1"
            assert w["lakeIndex"] == 0 and w["clock"] == "wind"

        start = sample()["center"]["waves"]
        resolved(start)
        assert start["count"] > 0
        viewer.send("drop", "ball")
        end = time.monotonic() + 300
        samples = []
        while time.monotonic() < end:
            time.sleep(.4)
            t = sample()
            bodies = t.get("dynamics", {}).get("bodies", [])
            if not bodies or bodies[0]["ageSeconds"] < 4:
                continue
            b = bodies[0]
            if not 0 < (b["submergedFraction"] or 0) < 1:
                continue
            site, hull = t["center"]["waves"], b["waves"]
            resolved(site)
            resolved(hull)
            assert hull["densityKgM3"] == 1050 and abs(hull["sigmaM"] - .125) < 1e-5
            assert abs(hull["seconds"] - site["seconds"]) < .21
            samples.append(hull)
            if len(samples) >= 4:
                break
        viewer.save(folder / "float.png")
        assert len(samples) == 4
        assert samples[-1]["seconds"] > samples[0]["seconds"]
        assert len({s["heightM"] for s in samples}) > 1
        print("Hull heights (m)", [s["heightM"] for s in samples])


if __name__ == "__main__":
    check(Path(sys.argv[1]).resolve())
