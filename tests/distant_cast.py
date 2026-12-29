"""Check authored shadows on vacuum terrain with Vulkan and Pillow.

From Ray, run python3 tests/distant_cast.py OUTPUT. Set RAY_BIN for another
build. Give the original build a separate OUTPUT and --baseline to record
the distant primary shadow even if it is missing.
"""
import argparse
import json
import math
from pathlib import Path

from PIL import ImageStat

from live_splats import Viewer


def block(path):
    # Separate vertices give the OBJ the same flat faces as the analytic box.
    half = (7, 14, 9)
    turns = [(-1, -1), (1, -1), (1, 1), (-1, 1)]
    vertices = []
    for axis in range(3):
        for side in (-1, 1):
            for u, v in turns if side > 0 else turns[::-1]:
                p = [0, 0, 0]
                p[axis], p[(axis+1) % 3], p[(axis+2) % 3] = side, u, v
                vertices.append(tuple(a*b for a, b in zip(half, p)))
    path.write_text("".join("v %d %d %d\n" % v for v in vertices) +
                    "".join("f %d %d %d %d\n" % tuple(range(k, k+4)) for k in range(1, 25, 4)))


def capture(folder, name, distance, up=.6):
    # At 0 N, 0 E, world +X is east and +Z is up. The geometry uses local
    # X east, Y up, Z south. The primary casts east, the second light west.
    # Aim at the same point with 150 m of vertical coverage at that depth.
    scene = folder / f"{name}.scene"
    focal = 24 * distance / 150
    # A lower roof receives the mesh shadow across part of its top.
    roof = '(shape (box (at 28 28 -24) (half 16 5 9)) chalk)' if name == "roof" else ''
    def sample(x, y, z, radius=2):
        # Project an interior point with the actual aspect ratio. Ground is
        # around 24 m here. Stay clear of both the silhouette and penumbra.
        depth = distance - .8*(y-25) - .6*z
        scale = image.height * focal / (24 * depth)
        u = round(image.width/2 + scale*x)
        v = round(image.height/2 - scale*(.6*(y-25) - .8*z))
        r = max(1, round(radius*scale))
        assert r <= u < image.width-r and r <= v < image.height-r
        return ImageStat.Stat(image.crop((u-r, v-r, u+r+1, v+r+1))).median

    if name == "moving":
        casters = """(track slide (key 0 -24) (key 2 24) (key 4 -24))
(shape (box (at 0 35 $slide) (half 7 14 9)) chalk)"""
    else:
        casters = """(instance block (at 0 35 -24) chalk)
(shape (box (at 0 35 24) (half 7 14 9)) chalk)"""
    scene.write_text(f"""(include "{Path('scenes/planet/bare.inc').resolve()}")
(planet (seed 1) (height-map "{folder / 'dry.map'}" unit) (air 0) (cover 0) (bare .6 .6 .6))
(sun (toward -1 0 {up}) (color 1 0 0) (intensity .6) (ambient 0) (radius .27))
(directional (toward 1 0 .6) (color 0 0 1) (intensity .6) (shadow on))
(material chalk (type diffuse) (rgb .75 .75 .75))
(obj-mesh block "block.obj")
{casters}
{roof}
(render (focal-length {focal}))
(camera (at 0 {25 + .8*distance} {.6*distance}) (target 0 25 0))
""")
    with Viewer(scene) as viewer:
        if name == "moving":
            # The same two patches swap roles and return. The secondary
            # light independently confirms that the blocker actually moved.
            rows = {}
            for step, moment in (("start", 0), ("across", 2), ("back", 0)):
                viewer.send("seek-tracks", moment)
                image = viewer.image(folder / f"moving-{step}.png")
                z = 24 if moment else -24
                rows[step] = {"east": sample(21, 24, z, 1), "west": sample(-21, 24, z),
                              "vacated": sample(21, 24, -z, 1), "gap": sample(21, 24, 0)}
            return rows
        image = viewer.image(folder / f"{name}.png")

        def samples():
            return [json.loads(line) for line in viewer.output().splitlines()
                    if line.startswith('{"camera":') and '"terrain":' in line]

        before = len(samples())
        viewer.send("site-sample")
        viewer.wait(lambda: len(samples()) > before)
        report = samples()[-1]
        (folder / f"{name}.json").write_text(json.dumps(report, indent=2))
        camera = report["camera"]
        assert camera["exposureStops"] == 0 and "exposureMode" not in camera
        assert abs(camera["focalLengthMm"] - focal) < .01
        radius = report["terrain"]["referenceRadiusM"]
        assert camera["frame"] == "world" and camera["pixels"] == list(image.size)
        assert math.dist(camera["position"], (0, -.6*distance, radius+25+.8*distance)) < .1
        assert math.dist(camera["forward"], (0, .6, -.8)) < .001

    # At steep incidence the shadow only extends five metres past the
    # caster. A terrain-only horizon test sees the entire plain as sunlit.
    east = 9.5 if up > 1 else 21
    if roof:
        return {"covered": sample(20, 33, -24), "exposed": sample(40, 33, -24)}
    rows = {"gap": sample(east, 24, 0)}
    for kind, z in (("mesh", -24), ("csg", 24)):
        rows[kind] = {"top": sample(0, 49, z), "east": sample(east, 24, z, 1),
                      "west": sample(-21, 24, z), "open": sample(52, 24, z)}
    return rows


def check(folder, baseline):
    folder.mkdir(parents=True, exist_ok=True)
    block(folder / "block.obj")
    (folder / "dry.map").write_bytes(b"ray-map 1\nsize 360 180\nfrom -180 -90\nstep 1\n"
                                     b"fields height\nnote terrain unit\ndata\n" + bytes(360 * 180 * 4))
    views = {name: capture(folder, name, distance) for name, distance in (("near", 100), ("far", 2400))}
    views["high"] = capture(folder, "high", 2400, 5)
    views["roof"] = capture(folder, "roof", 2400)
    views["moving"] = capture(folder, "moving", 2400)
    (folder / "samples.json").write_text(json.dumps(views, indent=2))
    for name, rows in views.items():
        print(name, rows)
        if name == "moving":
            for step, row in rows.items():
                red, _, blue = row["gap"]
                assert min(red, blue) > 40 and row["west"][2] < .5*blue, (step, row)
                assert row["east"][2] > .65*blue and row["west"][0] > .65*red, (step, row)
                if not baseline:
                    assert row["east"][0] < .5*red and row["vacated"][0] > .65*red, (step, row)
            continue
        if name == "roof":
            assert rows["exposed"][0] > 50 and rows["covered"][0] < .5*rows["exposed"][0], rows
            continue
        assert min(rows["gap"][::2]) > 40, (name, "gap", rows)
        for kind in ("mesh", "csg"):
            row = rows[kind]
            red, _, blue = row["open"]
            assert min(red, blue) > 40, (name, kind, row)
            assert row["top"][0] > .65*red and row["top"][2] < .4*blue, (name, kind, row)
            assert row["east"][2] > .65*blue and row["west"][0] > .65*red, (name, kind, row)
            assert row["west"][2] < .5*blue, (name, kind, row)
            if name == "near" or not baseline:
                assert row["east"][0] < .5*red, (name, kind, row)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    parser.add_argument("--baseline", action="store_true")
    args = parser.parse_args()
    check(args.output.resolve(), args.baseline)
