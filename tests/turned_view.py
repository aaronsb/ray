"""Vulkan check that nothing of the last view shows in the first frame after a turn.

Run it from the project root with Pillow. A folder as argument keeps the pictures,
and names after it choose among the moves; "lens" is the change of the lens.
Run it in two sizes: about 2280 x 1167, as people use it, and 960 x 540, where
the moves among the crowns find the fault. In the large one they do not.
"""
from pathlib import Path
import contextlib
import json
import math
import os
import pty
import re
import subprocess
import sys
import tempfile
import threading
import time

from PIL import Image, ImageChops, ImageFilter

import gpu

HIGH, AMONG = Path("scenes/planet/continents.scene"), Path("scenes/planet/forest.scene")
EYES = {HIGH: (0, 900, 0), AMONG: (0, 200, 40)}  # over the forest, and between its crowns
LOOKS = {HIGH: (0, 0), AMONG: (8, 20)}  # up and right in degrees, there at crowns before the sky
QUARTER = 11  # degrees, about a quarter of the height of the picture
WALK, FLY = 5 / 120, 270 / 120  # meters in one frame
# From the first view to the second: up and right in degrees, forward and to the side in meters.
MOVES = {"up": (QUARTER, 0, 0, 0), "down": (-QUARTER, 0, 0, 0), "left": (QUARTER, -QUARTER, 0, 0), "right": (QUARTER, QUARTER, 0, 0),
         "up-walking": (QUARTER, 0, WALK, 0), "up-flying": (QUARTER, 0, FLY, 0), "flying": (0, 0, FLY, 0), "small": (1, 1, 0, 0),
         "among-beside": (0, 0, 0, -2 * FLY), "among-ahead": (0, 0, 2 * FLY, 0), "among-walking": (0, 0, WALK, 0)}  # 60 frames a second
MOST = 4_000_000  # splats that fit in a frame, as LevelPass::capacity
LOW = {"up", "left", "right", "up-walking", "up-flying"}  # these begin with a view down, the others level


def place(name):
    return AMONG if name.startswith("among") else HIGH


def camera(scene, up, right, forward, beside):
    a, b = math.radians(up), math.radians(right)
    way = math.cos(a) * math.sin(b), math.sin(a), -math.cos(a) * math.cos(b)
    x, y, z = EYES[scene]
    eye = x + beside, y, z - forward
    return "(at {} {} {}) (target {} {} {})".format(*eye, *(e + 1000 * w for e, w in zip(eye, way)))


class Viewer:
    """Ray in its own window. A terminal takes its log, so each line comes at once."""

    def __init__(self, scene, first):
        self.first = first
        ours, its = pty.openpty()
        self.lines = []
        self.run = subprocess.Popen(["./build/ray", "--view", "--control-stdin", "--stats", "log", "--scene", str(scene)],
                                    env=gpu.environment(RAY_LOG_LEVELS="1", RAY_LOG_FRAMES="1", RAY_SAVE_FIRST=str(first)), stdin=subprocess.PIPE, stdout=its, stderr=its, text=True)
        os.close(its)
        threading.Thread(target=self.read, args=(ours,), daemon=True).start()

    def read(self, log):
        try:
            with open(log, errors="replace") as lines:
                for line in lines:
                    self.lines.append(line)
        except OSError:  # the end of a terminal
            pass

    def send(self, *command):
        self.run.stdin.write(json.dumps(command) + "\n")
        self.run.stdin.flush()

    def wait(self, ready, seconds=30):
        end = time.monotonic() + seconds
        while not ready():
            assert self.run.poll() is None, "Ray stopped:\n" + "".join(self.lines[-20:])
            assert time.monotonic() < end, "nothing happened:\n" + "".join(self.lines[-5:])
            time.sleep(.0005)

    def levels(self, start=0):
        """Splats drawn some frames ago, and groups asked for, of each frame since a line of the log."""
        return [(int(m[1]), int(m[2])) for line in self.lines[start:] if (m := re.match(r"levels used \S+ splats (\d+) groups \d+ tested (\d+)", line))]

    def frames(self, start):
        return sum(line.startswith("frame ") for line in self.lines[start:])

    def settle(self, start):
        """Until the forest is complete and the last frames since a line of the log ask for the same groups, or no more come."""
        seen, since = 0, time.monotonic()
        def rests():
            nonlocal seen, since
            groups = [g for _, g in self.levels(start)]
            if len(groups) != seen:
                seen, since = len(groups), time.monotonic()
            time.sleep(.02)
            figures = sum(line.startswith("stats ") for line in self.lines[start:]) > 1  # the first may come before the view asks for its tiles
            return seen > 60 and (len(set(groups[-40:])) == 1 or time.monotonic() - since > 3) and figures and gpu.land_complete("".join(self.lines))
        self.wait(rests, 300)

    def save(self, path):
        path.unlink(missing_ok=True)
        self.send("save-image", str(path))
        self.wait(path.exists)

    def picture(self, path):
        self.save(path)
        return self.load(path)

    def load(self, path):
        """The file is there before all of it is."""
        for _ in range(100):
            with contextlib.suppress(OSError, SyntaxError), Image.open(path) as shot:
                return shot.convert("RGB")
            time.sleep(.1)
        raise AssertionError(f"{path} was never whole")

    def first_after(self, name):
        """Jump to a view. Returns its first frame, and where it begins in the log."""
        start = len(self.lines)
        self.first.unlink(missing_ok=True)
        self.send("viewpoint", name)
        self.wait(self.first.exists)
        return self.load(self.first), start


def times(a, b):
    return [[sum(a[i][k] * b[k][j] for k in range(3)) for j in range(3)] for i in range(3)]


def turned(before, old, new):
    """The last picture as the new view would show it, and where it shows something. A step of the eye is left out."""
    width, height = before.size
    focal = height * 30 / 24
    lens = [[1 / focal, 0, -width / 2 / focal], [0, 1 / focal, -height / 2 / focal], [0, 0, 1]]
    back = [[focal, 0, width / 2], [0, focal, height / 2], [0, 0, 1]]

    def axes(up, right):  # right, down and forward of a view, as rows
        a, b = math.radians(up), math.radians(right)
        return [[math.cos(b), 0, math.sin(b)], [math.sin(a) * math.sin(b), -math.cos(a), -math.sin(a) * math.cos(b)],
                [math.cos(a) * math.sin(b), math.sin(a), -math.cos(a) * math.cos(b)]]
    m = times(back, times(times(axes(*old), list(zip(*axes(*new)))), lens))
    way = [v / m[2][2] for row in m for v in row][:8]
    moved = [image.transform(before.size, Image.Transform.PERSPECTIVE, way, Image.Resampling.BILINEAR) for image in (before.convert("L"), Image.new("L", before.size, 255))]
    return moved[0], moved[1].point(lambda v: 255 * (v == 255))


def in_sky(rest):
    """Where the sky or a cloud is at rest, not too close to anything else."""
    return rest.convert("L").filter(ImageFilter.MinFilter(9)).point(lambda v: 255 * (v > 100))


def dark_sky(first, rest, last, seen):
    """Pixels of the sky that are darker by more than 40 in the first frame.

    First those in patches of 5 x 5 that are darker than in the last picture and
    than the darkest sky nearby at rest, then those darker than that where the
    last picture cannot tell, then all of the sky. The edge of a cloud on a
    coarser level lets the sky behind it through, so it is never darker than that."""
    def count(*masks):
        out = masks[0]
        for mask in masks[1:]:
            out = ImageChops.multiply(out, mask)
        return out.histogram()[255]
    first, gray = first.convert("L"), rest.convert("L")
    sky = in_sky(rest)
    nearby = ImageChops.lighter(gray, ImageChops.invert(sky)).filter(ImageFilter.MinFilter(31))
    than_rest, than_last = (ImageChops.subtract(image, first).point(lambda v: 255 * (v > 40)) for image in (nearby, last))
    patches = ImageChops.multiply(ImageChops.multiply(than_rest, than_last), seen).filter(ImageFilter.MinFilter(5))
    return count(sky, patches), count(sky, ImageChops.invert(seen), than_rest), count(sky)


def dark_spots(first, rest):
    """Pixels between crowns that are darker by more than 20, over 7 x 7 of them, than all within 9 x 9 at rest.

    The mean takes out single leaves. Coarser splats mix what is side by side, so
    they are never darker than the darkest nearby, as a hole is. Small clouds do
    change their shape with their level, so the sky is left to dark_sky(). Among
    crowns there is no telling what the last picture knew about a place."""
    a, b = (image.convert("L").filter(ImageFilter.BoxBlur(3)) for image in (first, rest))
    dark = ImageChops.subtract(b.filter(ImageFilter.MinFilter(9)), a).point(lambda v: 255 * (v > 20))
    return ImageChops.multiply(dark, ImageChops.invert(in_sky(rest))).histogram()[255]


def test_first_frame(folder, moves=tuple(MOVES)):
    for scene in EYES:
        if mine := [name for name in moves if place(name) == scene]:
            check(folder, scene, mine)


def too_many(viewer, start):
    """The most splats that a frame asked for since a line of the log, if they do not all fit. The rest was missing."""
    most = max((n for n, _ in viewer.levels(start)), default=0)
    return most if most > MOST else 0


def without_views(source):
    """A scene without its viewpoints and without wind."""
    text = re.sub(r"\(viewpoint .*\n", "", source.read_text())
    return re.sub(r'include "(.*)"', lambda m: f'include "{source.with_name(m[1]).resolve()}"', text) + "(wind (speed 0) (azimuth 115))\n"


def test_lens(folder):
    """With another lens nothing is known to be hidden, so all splats have to fit.

    A long lens in the forest leaves most of them hidden, and then comes a wide one."""
    scene = folder / "lens.scene"
    scene.write_text(without_views(AMONG) + "".join(f"(viewpoint {name} {camera(AMONG, *LOOKS[AMONG], 0, 0)} (focal-length {lens}) (key {key}))\n"
                                                    for name, lens, key in (("long", 60, "a"), ("wide", 24, "b"))))
    viewer = Viewer(scene, folder / "first.png")
    try:
        viewer.wait(lambda: viewer.frames(0) > 10, 300)
        viewer.send("exposure", 0, False)
        _, start = viewer.first_after("long")
        viewer.settle(start)
        first, begin = viewer.first_after("wide")
        first.save(folder / "lens-first.png")
        viewer.settle(begin)
        viewer.picture(folder / "lens-rest.png")
        many = too_many(viewer, begin)
        print(f"lens: splats of the frames after it {[n for n, _ in viewer.levels(begin)][:10]}", flush=True)
    finally:
        viewer.run.terminate()
        viewer.run.wait(20)
    assert not many, f"a change of the lens asked for {many} splats, and {MOST} fit"
    assert not gpu.reports("".join(viewer.lines))


def check(folder, source, moves):
    text = without_views(source)
    # No two views are the same, or going from one to the other would be no change.
    views = {"level": (.5, 0, 0, 0), "low": (-QUARTER - .5, 0, 0, 0)} if source == HIGH else {"level": (*LOOKS[AMONG], 0, 0)}
    for name in moves:
        up, right, forward, beside = MOVES[name]
        views[name] = up - QUARTER * (name in LOW) + LOOKS[source][0], right + LOOKS[source][1], forward, beside
    for key, (name, view) in zip("abcdefhilm", views.items()):
        text += f"(viewpoint {name} {camera(source, *view)} (focal-length 30) (key {key}))\n"
    scene = folder / "turned.scene"
    scene.write_text(text)
    viewer, bad = Viewer(scene, folder / "first.png"), []
    try:
        viewer.wait(lambda: viewer.frames(0) > 10, 300)  # a new build compiles its shaders first
        viewer.send("exposure", 0, False)
        for name in moves:
            _, start = viewer.first_after("low" if name in LOW else "level")
            viewer.settle(start)
            before = viewer.picture(folder / f"{name}-before.png")
            first, begin = viewer.first_after(name)
            first.save(folder / f"{name}-first.png")
            assert first.size == before.size and ImageChops.difference(first, before).getbbox(), "the view did not change"
            viewer.settle(begin)  # the first frame takes a while to fade
            rest = viewer.picture(folder / f"{name}-rest.png")
            splats = [n for n, _ in viewer.levels(begin)]
            last, seen = turned(before, views["low" if name in LOW else "level"][:2], views[name][:2])
            if any(MOVES[name][2:]):  # sky beside a tree that the step has moved away was dark in the last picture
                seen = Image.new("L", first.size)
            dark, new, sky = dark_sky(first, rest, last, seen)
            print(f"{name}: {dark} dark pixels where the last view had sky, {new} that it cannot tell, {sky} in the sky, splats of the frames after it {splats[:10]}", flush=True)
            if place(name) == AMONG:
                spots = dark_spots(first, rest)
                print(f"{name}: {spots} pixels in dark spots", flush=True)
                if spots + new > first.width * first.height / 50000:  # a hole at the edge of the sky counts partly in each
                    bad.append(f"{name} leaves dark spots of {spots} pixels, and {new} in the sky")
            if many := too_many(viewer, begin):
                bad.append(f"{name} asked for {many} splats, and {MOST} fit")
            if place(name) == HIGH and (dark or new > sky / 200):
                bad.append(f"{name} leaves {dark} and {new} dark pixels in the sky")
            assert sky > .02 * rest.width * rest.height or name == "down", f"{name} shows no sky"
    finally:
        viewer.run.terminate()
        viewer.run.wait(20)
        (folder / "log.txt").write_text("".join(viewer.lines))
    assert not bad, "; ".join(bad)
    assert not gpu.reports("".join(viewer.lines))


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as directory:
        folder, names = Path(sys.argv[1] if len(sys.argv) > 1 else directory), sys.argv[2:] or [*MOVES, "lens"]
        if moves := [name for name in names if name != "lens"]:
            test_first_frame(folder, moves)
            print("ok test_first_frame")
        if "lens" in names:
            test_lens(folder)
            print("ok test_lens")
