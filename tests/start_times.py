"""A measurement, not a test: from the start of Ray to the first picture, and from one scene to the next, with and without Ray's own file of pipelines and with and without the store of the driver. Arguments: a folder to keep and the steps, or nothing for all."""
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
import time

sys.path.insert(0, "tests")
from live_splats import Viewer

SCENES = ["planet/ridge", "showcase/cornell", "optics/gem-spectrum", "physics/pendant", "planet/town", "planet/forest"]


class Quiet(Viewer):
    def start(self, scene):
        pass


def run(folder, ray, driver, prepare=False, scenes=SCENES):
    env = dict(XDG_CACHE_HOME=str(folder / ray), RAY_LOG_SHADERS="1", RAY_PREPARE_SHADERS="1" if prepare else "0")
    if driver:
        env |= dict(MESA_SHADER_CACHE_DIR=str(folder / driver), __GL_SHADER_DISK_CACHE="1", __GL_SHADER_DISK_CACHE_PATH=str(folder / driver), __GL_SHADER_DISK_CACHE_SKIP_CLEANUP="1")
        (folder / driver).mkdir(exist_ok=True)
    else:
        env |= dict(MESA_SHADER_CACHE_DISABLE="1", __GL_SHADER_DISK_CACHE="0")
    first = folder / (scenes[0].replace("/", "-") + ".scene")
    first.write_text(f'(include "{Path("scenes", scenes[0] + ".scene").resolve()}")\n')
    said, details = [], []
    began = time.monotonic()
    with Quiet(first, **env) as viewer:
        for number, scene in enumerate(scenes, 1):
            if number > 1:
                began = time.monotonic()
                viewer.send("scene", str(Path("scenes", scene + ".scene")))
            viewer.wait(lambda: viewer.output().count("Pipelines of the scene:") >= number, 900)
            made = time.monotonic() - began
            viewer.save(folder / "shot.png", 300)
            found, built = re.findall(r"Pipelines of the scene: (\d+) from the cache, (\d+) built", viewer.output())[number - 1]
            part = viewer.output().split("Kind of scene: ")[number]
            slow = sorted(((float(s), n, how) for n, how, s in re.findall(r"^Pipeline (.*): (built|from the cache), ([\d.]+) s", part, re.M)), reverse=True)
            details.append("   " + scene + ": " + "; ".join(f"{s:.1f} s {n} {'found' if how != 'built' else 'built'}" for s, n, how in slow if s > .3))
            said.append(f"{scene.split('/')[1]} {made:.1f}/{time.monotonic() - began:.1f} s ({built} built)")
        if prepare:
            viewer.wait(lambda: "Preparing shaders is over" in viewer.output(), 2400)
            said.append(f"all others after {time.monotonic() - began:.0f} s")
    size = sum(f.stat().st_size for f in (folder / ray).glob("ray/*.bin")) / 1e6
    return ", ".join(said) + f"; file {size:.1f} MB, load {os.getloadavg()[0]:.0f}\n" + "\n".join(details)


def prepare(folder, ray):
    """The second process alone, and what of it takes time."""
    began = time.monotonic()
    env = {**os.environ, "XDG_CACHE_HOME": str(folder / ray), "RAY_LOG_SHADERS": "1", "MESA_SHADER_CACHE_DISABLE": "1", "__GL_SHADER_DISK_CACHE": "0"}
    out = subprocess.run(["./build/ray", "--prepare-shaders", ""], env=env, capture_output=True, text=True).stdout
    slow = sorted(((float(s), n, how) for n, how, s in re.findall(r"^Pipeline (.*): (built|from the cache), ([\d.]+) s", out, re.M)), reverse=True)
    size = sum(f.stat().st_size for f in (folder / ray).glob("ray/*.bin")) / 1e6
    return f"{len(slow)} pipelines in {time.monotonic() - began:.0f} s, file {size:.1f} MB, load {os.getloadavg()[0]:.0f}\n" + "\n".join(f"   {s:.1f} s {n} {how}" for s, n, how in slow if s > .3)


GEM = ["optics/gem-spectrum"]
STEPS = {
    "g": ("one scene, first start", lambda f: run(f, "gem", None, False, GEM)),
    "h": ("the same again", lambda f: run(f, "gem", None, False, GEM)),
    "i": ("the second process, first time", lambda f: prepare(f, "alone")),
    "j": ("the same again", lambda f: prepare(f, "alone")),
    "k": ("scenes after the second process", lambda f: run(f, "alone", None)),
    "a": ("no store at all", lambda f: run(f, "empty-a", None)),
    "b": ("first start, then all others", lambda f: run(f, "full", None, True, SCENES[:1])),
    "c": ("Ray's file", lambda f: run(f, "full", None)),
    "d": ("the driver's store, filled here", lambda f: run(f, "empty-d", "driver")),
    "e": ("the driver's store", lambda f: run(f, "empty-e", "driver")),
    "f": ("both", lambda f: run(f, "full", "driver")),
}

if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as name:
        folder = Path(sys.argv[1] if len(sys.argv) > 1 else name)
        folder.mkdir(exist_ok=True)
        print("From the start or the change to the pipelines / to the picture.")
        for step in sys.argv[2] if len(sys.argv) > 2 else STEPS:
            what, go = STEPS[step]
            for old in ("empty-a", "empty-d", "empty-e"):
                shutil.rmtree(folder / old, ignore_errors=True)
            print(f"{step} {what}: {go(folder)}", flush=True)
