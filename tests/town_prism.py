"""Vulkan smoke check for sunlight split before it reaches a moving pendant."""
import os
from pathlib import Path
import tempfile
import time

from live_splats import Viewer


def spectrum(image):
    # The neutral card fills the centre of viewpoint B. Avoid the coloured
    # floor gems above it and compare only strongly coloured highlights.
    w, h = image.size
    region = image.crop((w // 4, 3 * h // 8, 3 * w // 4, 5 * h // 8))
    bands = [[], [], []]
    for y in range(region.height):
        for x in range(region.width):
            rgb = region.getpixel((x, y))
            peak = max(rgb)
            if peak > 180 and peak - sorted(rgb)[1] > 32:
                bands[rgb.index(peak)].append(x)
    return bands


def check(clear, crossing):
    bands = spectrum(clear)
    assert min(map(len, bands)) > clear.width * clear.height * .001, list(map(len, bands))
    red, green, blue = (sum(xs) / len(xs) for xs in bands)
    assert blue < green < red, (red, green, blue)
    before = sum(map(len, bands))
    after = sum(map(len, spectrum(crossing)))
    assert after < .75 * before, (before, after)
    print(f"Coloured pixels on the card: {before} open, {after} behind the stone")


if __name__ == "__main__":
    source = Path(__file__).resolve().parents[1] / "scenes/planet/town-pendant-prism.scene"
    with tempfile.TemporaryDirectory() as tmp:
        folder = Path(tmp)
        scene = folder / "prism.scene"
        scene.write_text(f'(include "{os.path.relpath(source, folder)}")\n')
        with Viewer(scene, "--walk", RAY_SUN_SPECTRUM="continuous", SPLATIVERSE_SETTINGS=tmp) as viewer:
            viewer.send("viewpoint", "spectrum")

            def pose(seconds):
                viewer.send("seek-tracks", seconds)
                time.sleep(1.2)
                return viewer.save(folder / f"pose-{seconds}.png")

            check(pose(.7375), pose(0))
            assert "Animation stopped" not in viewer.output()
