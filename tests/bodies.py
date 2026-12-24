"""GPU regression test for bodies on a land: their shadows come and go with them, they stay where they are when the scene moves, and the walker can be thrown."""
import math
from pathlib import Path
import tempfile
import time

import numpy as np
from PIL import Image

from live_splats import Viewer, written
from places import address, here


def pixels(viewer, path):
    return np.asarray(viewer.image(path)).astype(int)


def at_once(viewer, path):
    """The very next frame. pixels() waits until nothing changes any more, and by then an old shadow has faded."""
    path.unlink(missing_ok=True)
    viewer.send("save-image", str(path))
    viewer.wait(lambda: written(path))
    with Image.open(path) as shot:
        return np.asarray(shot.convert("RGB")).astype(int)


def meadow(folder):
    scene = folder / "meadow.scene"
    # Clouds that stand still, so that pictures can be compared.
    scene.write_text(f'(include "{Path("scenes/planet/drop.scene").resolve()}")\n(wind (speed 0) (azimuth 0))\n')
    return scene


def shadow(now, before):
    """Where sunlit grass has lost its sunlight. What the sky adds is less yellow, and the box is browner than both."""
    red, green = now[..., 0], now[..., 1]
    return (before[..., 0] > 180) & (red < .75 * before[..., 0]) & (red < 1.15 * green)


def grow(mask, pixels):
    """The mask and about so many pixels around it."""
    step = max(1, pixels // 3)
    return np.max([np.roll(mask, (y, x), (0, 1)) for y in range(-pixels, pixels + 1, step) for x in range(-pixels, pixels + 1, step)], axis=0)


def test_rest_of_picture(viewer, folder):
    """A ball that rolls must leave alone what neither it nor its shadow touches."""
    picture = folder / "rest.png"
    time.sleep(8)  # tiles, and the exposure
    before = pixels(viewer, picture)
    viewer.send("drop", "ball")
    dropped = time.monotonic()
    time.sleep(.6)
    # Behind a fast ball its outline must not stay. That is thin, and lies
    # apart from what the ball and its shadow cover.
    changed = np.abs(at_once(viewer, picture) - before).max(2) > 25
    core = ~grow(~changed, 3)
    ring = grow(core, 40)
    left = (changed & ring & ~grow(core, 6)).sum() / ring.sum()
    assert core.sum() > 500 and left < .001, f"Behind a fast ball {left:.2%} of the pixels keep something of it"
    # The pictures take a while on a busy machine, and the ball rolls away.
    time.sleep(max(0, dropped + 2 - time.monotonic()))
    off = np.abs(at_once(viewer, picture) - before).max(2)
    near = off > 40
    assert near.sum() > 500, f"The ball does not show, only {near.sum()} pixels change {time.monotonic() - dropped:.1f} s after it is dropped"
    near = grow(near, 48)  # shadow included
    rest = off[~near]
    assert near.mean() < .04 and rest.mean() < .85, f"Around a rolling ball {near.mean():.0%} changes, and of the rest {(rest > 12).mean():.2%}, by {rest.mean():.2f} of 255 on average"
    print(f"A fast ball leaves {left:.2%} behind. While it rolls, {(rest > 12).mean():.3%} of the pixels away from it change, by {rest.mean():.2f} of 255 on average.")
    viewer.send("drop", "nothing")


def test_trail(viewer, folder):
    """A ball that passes boxes must leave no red on them, also where they lie in its shadow."""
    picture = folder / "trail.png"
    for _ in range(12):
        viewer.send("drop", "box")
        time.sleep(.1)
    time.sleep(5)

    def red():
        now = at_once(viewer, picture)
        return (now[..., 0] > 60) & (now[..., 0] > 1.9 * now[..., 1])

    assert red().sum() == 0, "Something is red before the ball comes"
    viewer.send("drop", "ball")
    seen, left = 0, 0
    for _ in range(8):
        now = red()
        core = ~grow(~now, 3)
        seen, left = max(seen, core.sum()), max(left, (now & ~grow(core, 9)).sum() if core.any() else 0)
    assert seen > 500, "The ball does not show"
    assert left < 12, f"Behind the ball {left} pixels stay red"
    print(f"Behind a ball that passes boxes at most {left} pixels are red.")
    viewer.send("drop", "nothing")


def test_shadow(viewer, folder):
    picture = folder / "shadow.png"
    time.sleep(8)  # tiles, and the exposure
    before = pixels(viewer, picture)
    viewer.send("drop", "box")
    time.sleep(1)
    dark = shadow(at_once(viewer, picture), before)
    assert .0015 < dark.mean() < .05, f"A second after the box is dropped, its shadow takes {dark.mean():.2%} of the picture"
    time.sleep(3)
    with_box = pixels(viewer, picture)
    dark = shadow(with_box, before)
    changed = np.abs(with_box - before).max(2) > 40

    # Seen from the other end of a trip of 60 km, for which the scene moves.
    home = here(viewer, picture)
    viewer.send("goto", address((43.2, -10.4, 3000, 0, -20)))
    time.sleep(3)
    viewer.send("goto", address(home))
    time.sleep(6)
    again = pixels(viewer, picture)
    # A pixel at the edge of the box is .3 cm wide there.
    off = np.abs(again - with_box).max(2) > 40
    assert off[changed].mean() < .2, f"After the trip {off[changed].mean():.1%} of the box and its shadow look different"

    viewer.send("drop", "nothing")
    time.sleep(.3)
    left = shadow(at_once(viewer, picture), before)[dark].mean()
    assert left < .05, f"{left:.0%} of the shadow is still there without the box"
    print(f"The shadow of a box takes {dark.mean():.1%} of the picture. Both stay in place over a trip, {off[changed].mean():.1%} of their pixels differ. Of the shadow, {left:.1%} is left right after the box is gone.")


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
            test_rest_of_picture(viewer, folder)
            test_trail(viewer, folder)
            test_shadow(viewer, folder)
            test_throw(viewer, folder)
