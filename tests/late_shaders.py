"""GPU regression test for the shaders that know bodies on a land. They are made when the land has settled, or at the first throw. Until then the last thing that is thrown waits, and neither closing Ray nor loading a scene does."""
from pathlib import Path
import re
import subprocess
import tempfile

import gpu
from bodies import bodies, meadow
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
    run = subprocess.run(["./build/ray", "--debug", "--control-stdin", "--scene", str(meadow(folder)), "--frames", "4", "--screenshot", str(image)],
                         input='["toss","ball"]\n', stdout=subprocess.PIPE, stderr=subprocess.STDOUT, env=gpu.environment(RAY_SHADER_DELAY=SLOW), text=True, timeout=400)
    gpu.check(run, image)
    assert MAKING in run.stdout and "The driver still compiles shaders." not in run.stdout, run.stdout
    print("Ray ends without an error while the shaders are being made.")


if __name__ == "__main__":
    for test in (test_early_throw, test_load_meanwhile, test_close_meanwhile):
        with tempfile.TemporaryDirectory() as name:
            test(Path(name))
