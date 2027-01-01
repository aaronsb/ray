"""GPU regression test for places on the planet: goto, the address in a picture, and arriving on foot."""
import json
from pathlib import Path
import re
import tempfile
import time

from PIL import Image

from live_splats import Viewer

FIELDS = ("latitude", "longitude", "height", "heading", "pitch")
# About 20 cm on the ground, 10 cm in height, and a twentieth of a degree.
TOLERANCE = (2e-6, 3e-6, .1, .05, .05)
VALLEY = (43.6907387, -10.0435876, 500.06, 7.59, -5.67)


def planet_text(source):
    """Keep planet resources relative to the original file when moving a test camera."""
    text = source.read_text()
    if '(include "continents.inc")' in text:
        # Turn tests remove the stock viewpoints before adding their own.
        text = text.replace('(include "continents.inc")', source.with_name("continents.inc").read_text())
    return re.sub(r'\((include|planet \(cloud-field) "([^"]+)"',
                  lambda m: f'({m[1]} "{(source.parent / m[2]).resolve()}"', text)


def address(place):
    return "1@" + ",".join(f"{v:.7f}" for v in place)


def told(viewer, *commands):
    """Send several commands in one write, so that no frame comes between them."""
    viewer.run.stdin.write("".join(json.dumps(c) + "\n" for c in commands))
    viewer.run.stdin.flush()


def shown(picture):
    """The address in a picture."""
    body, numbers = picture.info["Place"].split("@")
    assert body == "1", picture.info
    return tuple(map(float, numbers.split(",")))


def here(viewer, path):
    return shown(viewer.save(path))


def check(found, wanted, what):
    for name, a, b, most in zip(FIELDS, found, wanted, TOLERANCE, strict=True):
        off = abs(a - b)
        if name in ("longitude", "heading"):
            off = min(off % 360, 360 - off % 360)
        assert off <= most, f"{what}: {name} is {a} instead of {b}"


def planet(folder, name):
    """The scene in a file of its own, so that the log does not end up beside it."""
    scene = folder / f"{name}.scene"
    scene.write_text(f'(include "{Path(f"scenes/planet/{name}.scene").resolve()}")\n')
    return scene


def test_goto(folder):
    with Viewer(planet(folder, "planet")) as viewer:
        picture = folder / "goto.png"
        places = [VALLEY, (43.70, -10.05, 900, 200, -30), (-12.5, 151.25, 9000, 359.5, 10), (70, -179.9, 200000, 90, -45), VALLEY]
        for place in places:
            viewer.send("goto", address(place))
            check(here(viewer, picture), place, "The first frame there")
            time.sleep(2)
            check(here(viewer, picture), place, "Two seconds later")

        # Commands in the same write must wait for the arrival. The picture shows
        # the frame before the turn, and has to say so.
        start = (43.71, -10.06, 1500, 100, -20)
        turned = start[:3] + (10,) + start[4:]
        picture.unlink()
        told(viewer, ("goto", address(start)), ("turn", 90), ("save-image", str(picture)))
        viewer.wait(picture.exists)
        with Image.open(picture) as before:
            before.load()
            check(shown(before), start, "A picture of the frame before a turn")
            assert "Outdated" in before.info, before.info
        time.sleep(.5)
        check(here(viewer, picture), turned, "A turn right after goto")

        # An address that is refused holds nothing up.
        picture.unlink()
        told(viewer, ("goto", "2" + address(VALLEY)[1:]), ("turn", 90))
        time.sleep(.5)
        check(here(viewer, picture), start[:3] + (280,) + start[4:], "A turn after a refused goto")
        assert "This planet is not the one in the address" in viewer.output(), viewer.output()

        # Below the ground is allowed, with a word about it.
        assert "below the ground" not in viewer.output(), viewer.output()
        viewer.send("goto", address((43.6907387, -10.0435876, -500, 0, 0)))
        viewer.wait(lambda: "below the ground" in viewer.output(), 10)
    print(f"goto reaches {len(places)} places, and pictures name the place that they show.")


def test_goto_on_foot(folder):
    with Viewer(planet(folder, "forest")) as viewer:
        picture = folder / "foot.png"

        def settle():
            """Wait until nobody falls any more."""
            last = here(viewer, picture)
            for _ in range(60):
                time.sleep(.5)
                now = here(viewer, picture)
                if abs(now[2] - last[2]) < .02:
                    return now
                last = now
            raise AssertionError(f"Still falling at {last}")

        viewer.send("walk", True)
        ground = settle()

        # From less than 30 m above the ground one comes down again, so this is on foot.
        low = ground[:2] + (ground[2] + 20,) + ground[3:]
        viewer.send("goto", address(low))
        time.sleep(1)
        landed = settle()
        assert abs(landed[2] - ground[2]) < .5, f"Fell from {low[2]} to {landed[2]} instead of {ground[2]}"

        # From the ground to a high place, and once more in the middle of a fall.
        high = ground[:2] + (ground[2] + 400,) + ground[3:]
        for falling in (False, True):
            if falling:
                viewer.send("walk", False)
                viewer.send("goto", address(low))
                viewer.send("walk", True)
                # One frame moves a walker by .1 s at most, so with few frames a
                # fall takes longer. Wait for its height and not for a time.
                end = time.monotonic() + 30
                while (fallen := here(viewer, picture))[2] >= low[2] - .5 and time.monotonic() < end:
                    time.sleep(.05)
                assert ground[2] + .5 < fallen[2] < low[2] - .5, f"Not falling at {fallen[2]}"
            viewer.send("goto", address(high))
            for wait in (0, 1, 3):
                time.sleep(wait)
                check(here(viewer, picture), high, "In flight after a goto on foot")
    print("A walker that goto takes 400 m up stays there.")


def test_no_camera_line(folder):
    # The camera that Ray starts with when a scene names none has its place on
    # the planet too, close to the point where the scene starts.
    scene = folder / "bare.scene"
    scene.write_text(f'(include "{Path("scenes/planet/world.inc").resolve()}")\n')
    with Viewer(scene) as viewer:
        picture = folder / "bare.png"
        found = here(viewer, picture)
        for name, a, b, most in zip(FIELDS, found, VALLEY, (.05, .05, 2000), strict=False):
            assert abs(a - b) < most, f"{name} is {a}, far from the start of the scene"
        low = VALLEY[:2] + (900,) + VALLEY[3:]
        viewer.send("goto", address(low))
        check(here(viewer, picture), low, "The first frame there without a camera line")
    print("A planet scene without a camera line starts at its start.")
def splats(viewer):
    """How many groups of splats the last title asks for, and how many splats were drawn."""
    seen = len(viewer.output())
    viewer.send("orbit", .0001)  # draw on until the next title
    viewer.wait(lambda: " trees as " in viewer.output()[seen:], 20)
    viewer.send("orbit", 0)
    return tuple(map(int, re.findall(r"(\d+) trees as (\d+) splats", viewer.output()[seen:])[-1]))


def test_empty_space(folder):
    """Splats that were in view must leave nothing behind in a view without any."""
    ground, space = ((43.6907387, -10.0435876, 180000, 7.59, pitch) for pitch in (-35, 25))
    path = folder / "space.png"
    with Viewer(planet(folder, "orbit"), RAY_LOG_TITLE="1") as viewer:
        # splats() moves the camera by up to a few meters, so the address is checked before it.
        viewer.send("goto", address(ground))
        check(here(viewer, path), ground, "Over the planet")
        end = time.monotonic() + 60
        while (drawn := splats(viewer))[1] < 50000:
            assert time.monotonic() < end, f"The forests of the planet never came, {drawn}"
        viewer.send("goto", address(space))
        check(here(viewer, path), space, "Looking into space")
        # What leaves the view goes over some frames, and a slow machine draws few of them in a second.
        left, end = [splats(viewer)], time.monotonic() + 30
        while left[-1][0]:
            assert time.monotonic() < end, f"Splats are still in view in space, trees and splats one title after the other: {left}"
            left.append(splats(viewer))
        here(viewer, path)
        with Image.open(path) as shot:
            brightest = max(high for low, high in shot.convert("RGB").getextrema())
    assert brightest < 4, f"Old splats show in empty space, up to {brightest} of 255"
    print(f"Empty space stays black after a look at {drawn[1]} splats, {brightest} at most. Trees and splats on the way there: {left}.")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as folder:
        test_goto(Path(folder))
        test_goto_on_foot(Path(folder))
        test_no_camera_line(Path(folder))
        test_empty_space(Path(folder))
