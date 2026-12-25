"""Vulkan check that small turns of the view keep the detail of clouds and forest.

Run it from the project root, with the graphics card to itself, on a display of
about 2500 by 1200 pixels. It ends with 77 when the card is too slow to tell.
"""
from pathlib import Path
import re
import statistics
import sys
import tempfile
import time

import gpu
from live_splats import Viewer

SCENE = Path("scenes/planet/continents.scene")
DEGREES, SECONDS, STEPS = 6, .4, 48
SWITCHES = 1500  # in all six turns: about 400 where things keep their level, over 4,000 where they do not
FRAMES = 100  # that the turns have to show at least, of about 400, or 150 at 28 ms
REFRESH = 1000 / 120  # ms, where the log does not name it


def frames(text):
    """Width of the splats in pixels and their number, for each frame."""
    return [(float(w), int(n)) for w, n in re.findall(r"^levels used ([\d.]+) splats (\d+) ", text, re.M)]


def switched(text):
    """How often a tree or cloud changed its level, in all frames together."""
    return sum(int(n) for n in re.findall(r"^levels used .* switched (\d+)$", text, re.M))


def times(text):
    """Milliseconds on the GPU, for each frame."""
    return [float(m) for m in re.findall(r"^frame(?: [\d.]+){4} ([\d.]+) ", text, re.M)]


def turn(viewer, degrees):
    begun = time.monotonic()
    for step in range(STEPS):
        viewer.send("turn", degrees / STEPS)
        time.sleep(max(0, begun + (step + 1) * SECONDS / STEPS - time.monotonic()))


def settle(viewer, seconds=300):
    """Wait until the forest is complete and the width of the splats has not changed for two seconds with frames in them.

    Their number swings by 3 % at rest, as the camera shifts by parts of a pixel."""
    end, last, since, begun = time.monotonic() + seconds, None, 0, 0
    while time.monotonic() < end:
        log = viewer.output()
        seen = frames(log)
        if not seen or not last or seen[-1][0] != last or not gpu.land_complete(log):
            last, since, begun = seen and seen[-1][0], time.monotonic(), len(seen)
        elif time.monotonic() - since > 2 and len(seen) > begun + 60:
            return
        time.sleep(.1)
    raise AssertionError("the view did not come to rest")


def test_small_turns_keep_detail(folder):
    scene = folder / SCENE.name
    scene.write_text(SCENE.read_text().replace('"plants.inc"', f'"{SCENE.with_name("plants.inc").resolve()}"'))
    with Viewer(scene, "--stats", "log", RAY_LOG_LEVELS="1", RAY_LOG_FRAMES="1") as viewer:
        settle(viewer)
        for _ in range(4):  # a display may take no picture for some seconds, and then the turns are over
            still = viewer.output()
            width, splats = frames(still)[-1]
            for back in (False, True) * 3:
                turn(viewer, DEGREES if back else -DEGREES)
                time.sleep(.3)
            text = viewer.output()[len(still):]
            if len(frames(text)) >= FRAMES:
                break
            settle(viewer)
    assert times(text), "no frame came in the turns"
    refresh = float((re.findall(r" ms [\d.]+ of ([\d.]+)", text) or [REFRESH])[0])
    spent, before = statistics.median(times(text)), statistics.median(times(still)[-60:])
    widths = [w for w, _ in frames(text)]
    print(f"at rest {splats} splats of {width} px, in turns {min(widths)} to {max(widths)} px, {before:.2f} ms at rest and {spent:.2f} in turns of {refresh:.2f}, {switched(text)} changes of level")
    # As in SplatRoom::step(), for an eye that stays in its place. A card that is
    # too slow at rest has given up detail before the turns, and is quick in them.
    if max(before, spent) > 28:
        print("not tested: this card has no time left in this view", flush=True)
        sys.exit(77)  # skipped, neither passed nor failed
    assert len(widths) >= FRAMES, f"only {len(widths)} frames came in the turns"
    assert splats > 2.2e6, "the window is too small for the limit to matter"
    assert max(widths) <= 1.05 * width, f"splats grew from {width} to {max(widths)} px in a turn on the spot"
    assert min(widths) >= width / 1.05, f"splats shrank from {width} to {min(widths)} px in a turn on the spot, and may have to grow again"
    assert switched(text) <= SWITCHES, f"trees and clouds changed their level {switched(text)} times"


if __name__ == "__main__":
    for test in (test_small_turns_keep_detail,):
        with tempfile.TemporaryDirectory() as directory:
            test(Path(directory))
        print("ok", test.__name__)
