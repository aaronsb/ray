"""GPU regression test for bodies on a land: their shadows come and go with them, they stay where they are when the scene moves, and the walker can be thrown."""
import math
from pathlib import Path
import tempfile
import time

import numpy as np

from live_splats import Viewer
from places import address, here


def pixels(viewer, path):
    return np.asarray(viewer.image(path)).astype(int)


def meadow(folder):
    scene = folder / "meadow.scene"
    # Clouds that stand still, so that pictures can be compared.
    scene.write_text(f'(include "{Path("scenes/planet/drop.scene").resolve()}")\n(wind (speed 0) (azimuth 0))\n')
    return scene


def test_shadow(viewer, folder):
    picture = folder / "shadow.png"
    time.sleep(8) # tiles, and the exposure
    before = pixels(viewer, picture)
    viewer.send("drop", "box")
    time.sleep(4)
    with_box = pixels(viewer, picture)
    # Light drops to less than half in the shadow, and the box is brown.
    changed = np.abs(with_box - before).max(2) > 40
    share = changed.mean()
    assert .005 < share < .1, f"The box and its shadow change {share:.2%} of the picture"
    ground = with_box[changed]
    gray = np.abs(ground[:, 0] - ground[:, 1] * 1.15) < 12
    assert gray.mean() > .15, f"Only {gray.mean():.0%} of that looks like ground in shadow"

    # Seen from the other end of a trip of 60 km, for which the scene moves.
    home = here(viewer, picture)
    viewer.send("goto", address((43.2, -10.4, 3000, 0, -20)))
    time.sleep(3)
    viewer.send("goto", address(home))
    time.sleep(6)
    again = pixels(viewer, picture)
    # A pixel at the edge of the box is .3 cm wide there.
    off = np.abs(again - with_box).max(2) > 40
    assert off[changed].mean() < .05, f"After the trip {off[changed].mean():.1%} of the box and its shadow look different"

    viewer.send("drop", "nothing")
    time.sleep(.3)
    after = pixels(viewer, picture)
    left = np.abs(after - before).max(2)[changed]
    assert left.mean() < 6, f"Where the box stood, the ground differs by {left.mean():.1f} of 255"
    print(f"A box and its shadow take {share:.1%} of the picture. They stay in place over a trip, {off[changed].mean():.1%} of them differ. Without the box the ground is as before, to {left.mean():.1f} of 255.")


def test_throw(viewer, folder):
    picture = folder / "throw.png"
    viewer.send("walk", True)
    time.sleep(2)
    start = here(viewer, picture)
    viewer.send("throw")
    heights = []
    for _ in range(12):
        time.sleep(.1)
        heights.append(here(viewer, picture)[2] - start[2])
    # 9 m/s up make 4.1 m.
    assert 2.5 < max(heights) < 4.6, f"Thrown {max(heights):.1f} m high"
    time.sleep(6)
    end, later = here(viewer, picture), here(viewer, picture)
    far = math.hypot(end[0] - start[0], (end[1] - start[1]) * math.cos(math.radians(start[0]))) * math.pi / 180 * 6371000
    assert abs(end[2] - later[2]) < .02 and 10 < far < 40, f"{far:.0f} m away, at {end[2]} and then {later[2]}"
    print(f"The walker flies {max(heights):.1f} m high and lands {far:.0f} m away.")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as name:
        folder = Path(name)
        with Viewer(meadow(folder)) as viewer:
            test_shadow(viewer, folder)
            test_throw(viewer, folder)
