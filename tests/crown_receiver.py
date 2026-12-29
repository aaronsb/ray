"""Check direct shadow on grouped splats from 8 km with Vulkan, NumPy and Pillow."""
import argparse
import json
from pathlib import Path

import numpy as np
from PIL import Image, ImageFilter

import gpu
from live_splats import Viewer


def capture(folder, detail):
    # Keep the terrain, illumination and camera fixed. Only the box travels.
    scene = folder / ("detail.scene" if detail else "stand.scene")
    scene.write_text(f"""(include "{Path('scenes/planet/plants.inc').resolve()}")
(planet (seed 1) (cover 0) (air 0))
(wind (speed 0) (azimuth 0))
(sun (toward -1 0 .6) (color 1 .8 .7) (intensity 3) (ambient .15) (radius .27))
(material chalk (type diffuse) (rgb .75 .75 .75))
(track slide (key 0 -720) (key 2 720) (key 4 -720))
(shape (box (at -1900 1300 $slide) (half 120 500 460)) chalk)
(render (focal-length 60))
(camera (at 0 8025 200) (target 0 170 0))
""")
    options = {"RAY_SHOW": "detail"} if detail else {}
    shots = []
    with Viewer(scene, "--stats", "log", **options) as viewer:
        def samples():
            return [json.loads(line) for line in viewer.output().splitlines()
                    if line.startswith("{") and '"timeSeconds":' in line]

        for name, moment in ([("mask", 0)] if detail else [("before", 0), ("across", 2), ("back", 0)]):
            viewer.send("seek-tracks", moment)
            if not shots:
                viewer.wait(lambda: gpu.land_complete(viewer.output()), 120)
            image = viewer.image(folder / f"{name}.png")
            n = len(samples())
            viewer.send("view-sample")
            viewer.wait(lambda: len(samples()) > n)
            camera = samples()[-1]
            (folder / f"{name}.json").write_text(json.dumps(camera, indent=2))
            assert camera["timeSeconds"] == moment and camera["paused"]
            assert camera["pixels"] == list(image.size) and camera["exposureStops"] == 0
            assert abs(camera["heightM"] - 8025) < .1 and abs(camera["focalLengthMm"] - 60) < .01
            shots.append(np.asarray(image, dtype=float))
    return shots


def check(folder):
    folder.mkdir(parents=True, exist_ok=True)
    detail, = capture(folder, True)
    # Level 3 is violet in hueOfSplat. Reject any 3x3 patch with mixed edges,
    # including ground, so a darkened clearing cannot pass for a shaded crown.
    rgb = detail / np.maximum(1, detail.max(axis=2, keepdims=True))
    violet = np.max(abs(rgb - np.array([.54, .36, .96])/.96), axis=2) < .03
    interior = np.asarray(Image.fromarray(violet.astype('uint8')).filter(ImageFilter.MinFilter(3))) != 0
    frames = np.stack(capture(folder, False))
    assert frames.shape[1:] == detail.shape
    luma = frames @ [.2126, .7152, .0722]
    h, w = interior.shape
    y, x = np.indices(interior.shape)

    def patch(dx, dy):
        mask = interior & (np.hypot(x - w/2 - dx*h/360, y - h/2 - dy*h/360) < 28*h/360)
        assert mask.sum() >= 40, "Too few grouped crowns in the detail pass"
        means = luma[:, mask].mean(axis=1)
        print(mask.sum(), "interior pixels, mean displayed luma", means.round(2))
        return means

    lit, covered, back = patch(-10, -45)
    assert lit > 30 and covered < .5*lit and abs(lit - back) < 5
    assert np.ptp(patch(56, 95)) < 5, "The control stand changed"


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    check(parser.parse_args().output.resolve())
