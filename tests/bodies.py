"""GPU regression test for bodies on a land: their shadows come and go with them, they stay where they are when the scene moves, and the walker can be thrown."""
import collections
import math
import os
from pathlib import Path
import re
import shutil
import tempfile
import time

import numpy as np

from live_splats import Viewer
from places import address, here


Body = collections.namedtuple("Body", "kind far speed age rests")


def pixels(viewer, path):
    return np.asarray(viewer.image(path)).astype(int)


def at_once(viewer, path):
    """The very next frame. pixels() waits until nothing changes any more, and by then an old shadow has faded."""
    return np.asarray(viewer.save(path)).astype(int)


def settled(viewer, path):
    """A picture of a view that is complete. A tile that comes later starts the view anew, and its grass is grainy then."""
    def complete():
        figures = re.findall(r"^stats .* waiting (\d+) busy (\d+) ", viewer.output(), re.M)
        return len(figures) > 8 and all(f == ("0", "0") for f in figures[-8:])  # for 4 s

    viewer.wait(complete, 120)
    return pixels(viewer, path)


def bodies(viewer):
    """What Ray says of each body: how far away it is, how fast, how long since its drop, and whether it rests."""
    told = len(viewer.output())
    viewer.send("bodies")
    viewer.wait(lambda: re.search(r"^(\d+ bod(y|ies) in all|Nothing has been dropped|Throwing gets ready. Nothing is there yet)\.$", viewer.output()[told:], re.M))
    lines = re.findall(r"^\d+ (\w+), ([\d.]+) m from the camera, ([\d.]+) m/s, ([\d.]+) s after its drop(, at rest)?$", viewer.output()[told:], re.M)
    return [Body(kind, float(far), float(speed), float(age), bool(rests)) for kind, far, speed, age, rests in lines]


def shaders(viewer):
    """Wait for the shaders that know bodies. A driver that has not seen them takes a while."""
    viewer.send("drop", "ball")
    viewer.wait(lambda: bodies(viewer), 400)
    viewer.send("drop", "nothing")


def until_rest(viewer):
    viewer.wait(lambda: all(b.rests for b in bodies(viewer)))


def ball_beyond(viewer, picture, far):
    """A picture of a ball that has come so far, and where it was before and after. That does not depend on how busy the machine is."""
    def came():
        nonlocal before
        before = bodies(viewer)[-1]
        return before.far > far or before.rests

    before = None
    viewer.wait(came)
    assert before.far > far, f"The ball stops before it is {far} m away: {before}"
    now = at_once(viewer, picture)
    return now, before, bodies(viewer)[-1]


def disk_radius(far, lines):
    """Of a ball so far away, in pixels. The lens is 30 mm for 24 mm of height."""
    return .25 / far * 30 / 24 * lines


def meadow(folder, more=""):
    scene = folder / "meadow.scene"
    # Clouds that stand still, so that pictures can be compared.
    scene.write_text(f'(include "{Path("scenes/planet/drop.scene").resolve()}")\n(wind (speed 0) (azimuth 0))\n{more}')
    return scene


# Glass in front of the camera that splits colors, wider than the view.
PANE = """(material pane (type glass) (rgb 1 1 1) (ior 1.5) (dispersion 0.03))
(shape (box (at 804.6 223.3 -130.07) (half 0.03 1 1.6)) pane)
"""


def shadow(now, before):
    """Where sunlit grass has lost its sunlight. What the sky adds is less yellow, and the box is browner than both."""
    red, green = now[..., 0], now[..., 1]
    return (before[..., 0] > 180) & (red < .75 * before[..., 0]) & (red < 1.15 * green)


def grow(mask, pixels, least=1):
    """The mask and about so many pixels around it, in a picture 1,000 pixels high. The size of the window depends on the display.
    A smooth edge is as wide in a small picture, so what goes around one needs a least number."""
    pixels = max(least, round(pixels * len(mask) / 1000))
    half = sorted({*range(0, pixels, max(1, pixels // 3)), pixels})
    offsets = [-k for k in half[:0:-1]] + half
    return np.max([np.roll(mask, (y, x), (0, 1)) for y in offsets for x in offsets], axis=0)


def test_rest_of_picture(viewer, folder):
    """A ball that rolls must leave alone what neither it nor its shadow touches."""
    picture = folder / "rest.png"
    before = settled(viewer, folder / "rest-before.png")
    viewer.send("drop", "ball")
    # Behind a fast ball its outline must not stay. That is thin, and lies
    # apart from what the ball and its shadow cover.
    now, _, _ = ball_beyond(viewer, picture, 5)
    changed = np.abs(now - before).max(2) > 25
    core = ~grow(~changed, 3)
    ring = grow(core, 40)
    left = (changed & ring & ~grow(core, 6, least=4)).sum() / ring.sum()
    assert core.mean() > .0003 and left < .001, f"Behind a fast ball {left:.2%} of the pixels keep something of it"
    now, start, end = ball_beyond(viewer, picture, 9)
    off = np.abs(now - before).max(2)
    near = off > 40
    disk = math.pi * disk_radius(end.far, len(near)) ** 2 # half of it at least
    assert near.sum() > disk / 2, f"The ball does not show. Only {near.sum()} pixels change, and it covers about {disk:.0f}. Before: {start}, after: {end}"
    near = grow(near, 48)  # shadow included
    rest = off[~near]
    assert near.mean() < .04 and rest.mean() < .85, f"Around a rolling ball {near.mean():.0%} changes, and of the rest {(rest > 12).mean():.2%}, by {rest.mean():.2f} of 255 on average"
    print(f"A fast ball leaves {left:.2%} behind. While it rolls, {(rest > 12).mean():.3%} of the pixels away from it change, by {rest.mean():.2f} of 255 on average. It was {start.far:.1f} to {end.far:.1f} m away, {start.age:.1f} to {end.age:.1f} s after its drop.")
    viewer.send("drop", "nothing")


def beside_disk(mask, radius):
    """How many pixels lie outside the disk of that radius that holds the most of them."""
    y, x = np.nonzero(mask)
    middle, step, least = (np.median(y), np.median(x)), max(1, radius / 8), len(y)
    for _ in range(3):
        places = [(middle[0] + i * step, middle[1] + j * step) for i in range(-8, 9) for j in range(-8, 9)]
        counts = [int(((y - py) ** 2 + (x - px) ** 2 > radius ** 2).sum()) for py, px in places]
        least, middle, step = min(counts), places[int(np.argmin(counts))], step / 3
    return least


def test_trail(viewer, folder, how="", lens=()):
    """A ball that passes boxes must leave no red on them, also where they lie in its shadow. Other passes finish the picture through an open lens and behind glass."""
    picture = folder / "trail.png"
    for _ in range(12):
        viewer.send("drop", "box")
        time.sleep(.1)
    until_rest(viewer)
    if lens:
        viewer.send("lens", *lens)

    def red():
        now = at_once(viewer, picture)
        return (now[..., 0] > 60) & (now[..., 0] > 1.9 * now[..., 1])

    assert red().sum() == 0, "Something is red before the ball comes"
    viewer.send("drop", "ball")
    seen, worst = 0, 0
    for k in range(12):
        start = bodies(viewer)[-1]
        now = red()
        end = bodies(viewer)[-1]
        # All red has to lie on the ball, as large as it is at the nearer place.
        # Away from the middle of the view a ball looks larger, by up to this.
        radius = disk_radius(min(start.far, end.far), len(now))
        if now.any():
            y, x = np.nonzero(now)
            off = math.hypot(np.median(y) - len(now) / 2, np.median(x) - now.shape[1] / 2) / (30 / 24 * len(now))
            radius *= 1 + off ** 2
        left = beside_disk(now, 1.06 * radius + 2) if now.any() else 0
        seen = max(seen, now.sum() / (math.pi * radius ** 2))
        if left > worst:
            worst = left
            shutil.copy(picture, folder / f"trail-worst{how.replace(' ', '-')}.png")
        if end.rests:
            break
    assert seen > .2, f"The ball does not show{how}, at most {seen:.0%} of it"
    assert worst < max(3, 7e-6 * now.size), f"Beside the ball {worst} of {now.size} pixels stay red{how}"
    print(f"Beside a ball that passes boxes{how} at most {worst} pixels are red.")
    viewer.send("drop", "nothing")
    if lens:
        viewer.send("lens", 30, 6, 0)


def test_shadow(viewer, folder):
    picture = folder / "shadow.png"
    before = settled(viewer, folder / "shadow-before.png")
    viewer.send("drop", "box")
    until_rest(viewer)
    dark = shadow(at_once(viewer, picture), before)
    assert .0015 < dark.mean() < .05, f"As soon as the box lies still, its shadow takes {dark.mean():.2%} of the picture"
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


def test_behind(viewer, folder):
    """A box behind the camera must not change the picture, though other shaders draw it."""
    before = settled(viewer, folder / "behind-before.png")
    viewer.send("turn", 180)
    viewer.send("drop", "box")
    viewer.send("turn", 180)
    viewer.wait(lambda: len(bodies(viewer)) == 1)
    first = at_once(viewer, folder / "behind-first.png")
    until_rest(viewer)
    during = settled(viewer, folder / "behind.png")
    viewer.send("drop", "nothing")
    gone = at_once(viewer, folder / "behind-gone.png")
    after = settled(viewer, folder / "behind-after.png")
    off = [np.abs(a - before).mean() for a in (first, during, gone, after)]
    print("With a box behind the camera the picture is off by %.2f of 255 in the first frame and %.2f at rest, and %.2f and %.2f without it again." % tuple(off))
    # The first frames are not smoothed yet. The light in them has to be there.
    assert max(off[1], off[3]) < 1 and max(off[0], off[2]) < 4, off


def test_throw(viewer, folder):
    picture = folder / "throw.png"
    viewer.send("walk", True)
    time.sleep(2)
    start = here(viewer, picture)
    viewer.send("throw")
    heights = []
    while len(heights) < 4 or max(heights[-3:]) - min(heights[-3:]) > .005:  # until it stands
        assert len(heights) < 200, f"The walker does not land: {heights[-5:]}"
        time.sleep(.1)  # or three pictures could show the same frame
        heights.append(here(viewer, picture)[2] - start[2])
    # 9 m/s up make 4.1 m.
    assert 2.5 < max(heights) < 4.6, f"Thrown {max(heights):.1f} m high"
    end, later = here(viewer, picture), here(viewer, picture)
    far = math.hypot(end[0] - start[0], (end[1] - start[1]) * math.cos(math.radians(start[0]))) * math.pi / 180 * 6371000
    assert abs(end[2] - later[2]) < .02 and 10 < far < 40, f"{far:.0f} m away, at {end[2]} and then {later[2]}"
    print(f"The walker flies {max(heights):.1f} m high and lands {far:.0f} m away.")


def run(scene, folder, tests):
    with Viewer(scene, ["--stats", "log"]) as viewer:
        try:
            shaders(viewer)
            for test in tests:
                test(viewer, folder)
        except AssertionError:
            if keep := os.environ.get("RAY_KEEP"): # a folder for the pictures of a failure
                shutil.copytree(folder, keep, dirs_exist_ok=True)
            raise


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as name:
        folder = Path(name)
        open_lens = lambda viewer, folder: test_trail(viewer, folder, " through an open lens", (30, 5, .02))
        run(meadow(folder), folder, (test_rest_of_picture, test_trail, open_lens, test_shadow, test_behind, test_throw))
        run(meadow(folder, PANE), folder, (lambda viewer, folder: test_trail(viewer, folder, " behind glass"),))
