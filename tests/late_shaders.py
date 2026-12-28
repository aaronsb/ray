"""GPU regression test for the shaders that know bodies on a land. They are made when the land has settled, or at the first throw. Until then the last thing that is thrown waits, and neither closing Ray nor loading a scene does. When the graphics card is lost and comes back, they are made anew, and what lies on the land is still there."""
from pathlib import Path
import subprocess
import tempfile

import numpy as np

import gpu
from bodies import at_once, bodies, meadow, settled, shaders, until_rest
from live_splats import Viewer

# For each set of shaders, in milliseconds. The land has to grow within that.
SLOW = "25000"
MAKING = "Throwing gets ready."


def thrown(viewer):
    viewer.wait(lambda: len(found := bodies(viewer)) == 1 and found[0].kind == "ball", 400)
    viewer.send("drop", "nothing")
    viewer.wait(lambda: not bodies(viewer))


def test_early_throw(folder):
    with Viewer(meadow(folder), RAY_SHADER_DELAY=SLOW) as viewer:
        viewer.send("toss", "box")
        viewer.send("toss", "ball")
        viewer.wait(lambda: viewer.output().count(MAKING) >= 2)
        thrown(viewer)
    print("Of two things that were thrown too early the last one follows.")


def test_load_meanwhile(folder):
    with Viewer(meadow(folder), RAY_SHADER_DELAY=SLOW) as viewer:
        viewer.send("toss", "ball")
        viewer.send("reload")
        viewer.wait(lambda: viewer.output().count("Instance tree over") == 2, 400)
        assert "The scene changes when the shaders are ready." not in viewer.output(), "the new scene waits for shaders that nobody needs"
        viewer.save(folder / "again.png", 400)
        assert not bodies(viewer), "a ball of the old scene is in the new one"
        viewer.send("toss", "ball")
        thrown(viewer)
    print("A scene that is loaded meanwhile does not wait for them, and one can throw in it.")


def test_close_meanwhile(folder):
    image = folder / "closed.png"
    run = subprocess.run([gpu.RAY, "--debug", "--control-stdin", "--scene", str(meadow(folder)), "--frames", "4", "--screenshot", str(image)],
                         input='["toss","ball"]\n', stdout=subprocess.PIPE, stderr=subprocess.STDOUT, env=gpu.environment(RAY_SHADER_DELAY=SLOW), text=True, timeout=400)
    gpu.check(run, image)
    assert MAKING in run.stdout and "The driver still compiles shaders." not in run.stdout, run.stdout
    print("Ray ends without an error while the shaders are being made.")


def lose(viewer, file):
    """Take everything off the graphics card and wait until it is there again."""
    file.touch()
    viewer.send("turn", 0)
    viewer.wait(lambda: "Vulkan device released" in viewer.output())


def test_lost_card(folder):
    """With bodies on the land, whose shaders are ready."""
    file = folder / "lost"
    with Viewer(meadow(folder), "--stats", "log", RAY_TEST_RELEASE=str(file), RAY_LOG_DEVICE="1") as viewer:
        shaders(viewer)
        empty = settled(viewer, folder / "empty.png")
        for _ in range(3):
            viewer.send("drop", "box")
        until_rest(viewer)
        before = settled(viewer, folder / "before.png")
        there = np.abs(before - empty).max(2) > 40
        assert there.mean() > .002, f"The boxes do not show, only {there.mean():.2%} of the picture changes"
        lose(viewer, file)
        off = lambda now: np.abs(now - before)[there].mean()
        viewer.wait(lambda: off(at_once(viewer, folder / "again.png")) < 15, 400)
        assert len(bodies(viewer)) == 3
        left = off(settled(viewer, folder / "after.png"))
        assert left < 4, f"Where the boxes and their shadows are, the picture is off by {left:.1f} of 255"
        viewer.send("toss", "ball")
        viewer.wait(lambda: len(bodies(viewer)) == 4)
    print(f"After the loss of the card the boxes are there again. Where they show, the picture is off by {left:.1f} of 255.")


def test_lost_card_meanwhile(folder):
    """While the shaders are still being made and a ball waits for them."""
    file = folder / "lost"
    with Viewer(meadow(folder), RAY_SHADER_DELAY=SLOW, RAY_TEST_RELEASE=str(file), RAY_LOG_DEVICE="1") as viewer:
        viewer.send("toss", "ball")
        viewer.wait(lambda: MAKING in viewer.output())
        lose(viewer, file)
        thrown(viewer)
    print("A ball that waits while the card is lost follows when it is back.")


def test_pressure(folder):
    """Exercise real pipelines under the conservative scheduler, even on a large GPU."""
    released = "Shaders: released "
    building = "Shaders: building "
    snapshot = "Shaders: cache snapshot"
    options = dict(RAY_LOG_SHADERS="1", RAY_PIPELINE_CACHE="1", RAY_SHADER_BUDGET_MIB="4096",
                   XDG_CACHE_HOME=str(folder.resolve() / "cache"))
    with Viewer(meadow(folder), **options) as viewer:
        assert "0 optional" in viewer.output() and building not in viewer.output()
        for i, kind in enumerate(("ball", "box")):
            viewer.send("drop", kind)
            viewer.wait(lambda: any(b.kind == kind for b in bodies(viewer)), 600)
            viewer.save(folder / f"{kind}.png")
            report = viewer.output()
            assert report.count(building) == i + 1 and "body pipelines in background" not in report
            assert report.count(released) == i, "evicted a live pipeline"
            viewer.send("drop", "nothing")
            viewer.wait(lambda: viewer.output().count(released) == i + 1)
            assert not bodies(viewer)
        viewer.wait(lambda: viewer.output().count(snapshot) == 2)
    print("Released two idle batches and rebuilt on demand. Saved foreground and body shaders once each.")


if __name__ == "__main__":
    for test in (test_early_throw, test_load_meanwhile, test_close_meanwhile, test_lost_card, test_lost_card_meanwhile, test_pressure):
        with tempfile.TemporaryDirectory() as name:
            test(Path(name))
