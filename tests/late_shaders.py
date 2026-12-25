"""GPU regression test for the shaders that know bodies on a land. They are made after the first picture shows. Until then a thing that is thrown has to wait, and closing Ray or loading a scene must do no harm."""
from pathlib import Path
import re
import subprocess
import tempfile

import gpu
from bodies import bodies, meadow
from live_splats import Viewer

# For each set of shaders, in milliseconds. The land has to grow within that.
SLOW = "25000"
MAKING = "The shaders for things are still being made."


def thrown(viewer):
    viewer.wait(lambda: len(found := bodies(viewer)) == 1 and found[0].kind == "ball", 400)
    viewer.send("drop", "nothing")
    viewer.wait(lambda: not bodies(viewer))


def test_early_throw(folder):
    with Viewer(meadow(folder), RAY_SHADER_DELAY=SLOW) as viewer:
        viewer.send("toss", "ball")
        viewer.wait(lambda: MAKING in viewer.output())
        thrown(viewer)
    print("A ball that was thrown too early follows.")


def test_load_meanwhile(folder):
    with Viewer(meadow(folder), RAY_SHADER_DELAY=SLOW) as viewer:
        viewer.send("toss", "ball")
        viewer.send("reload")
        viewer.wait(lambda: "The scene changes when the shaders are ready." in viewer.output())
        viewer.wait(lambda: viewer.output().count("Instance tree over") == 2, 400)
        viewer.save(folder / "again.png", 400)
        assert not bodies(viewer), "a ball of the old scene is in the new one"
        viewer.send("toss", "ball")
        thrown(viewer)
    print("A scene that is loaded meanwhile comes later, and one can throw in it.")


def test_close_meanwhile(folder):
    image = folder / "closed.png"
    run = subprocess.run(["./build/ray", "--debug", "--control-stdin", "--scene", str(meadow(folder)), "--frames", "4", "--screenshot", str(image)],
                         input='["toss","ball"]\n', stdout=subprocess.PIPE, stderr=subprocess.STDOUT, env=gpu.environment(RAY_SHADER_DELAY=SLOW), text=True, timeout=400)
    gpu.check(run, image)
    assert "The driver still compiles shaders. Ray ends when it is done." in run.stdout, run.stdout
    print("Ray ends without an error while the shaders are being made.")


if __name__ == "__main__":
    for test in (test_early_throw, test_load_meanwhile, test_close_meanwhile):
        with tempfile.TemporaryDirectory() as name:
            test(Path(name))
