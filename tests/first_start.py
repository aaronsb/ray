"""GPU regression test for the pipelines that Ray keeps from start to start.

With an empty cache the first start shows its scene and lets a second process build the rest. After that no scene that comes with Ray may build one, and none may ask for one that pipeline_list.cpp does not name."""
from pathlib import Path
import json
import re
import tempfile
import time

from live_splats import Viewer

FIRST = Path("scenes/showcase/cornell.scene")  # has one large pipeline
SCENES = sorted(p for p in Path("scenes").glob("*/*.scene") if p.parts[1] not in ("assets", "lib"))
# It copies the picture into the window, whose format the desktop chooses, and takes a few milliseconds.
WINDOW = {"present_vertex present_color 0"}


class Quiet(Viewer):
    layers = []  # they need longer for the shaders than a driver that has them. Other tests use them

    def start(self, scene):
        self.wait(lambda: "Pipelines of the scene:" in self.output(), 900)

    def counted(self):
        """How far the second process is, as another program hears it."""
        said = [json.loads(line) for line in self.output().splitlines() if line.startswith('["preparing-shaders"')]
        return said[-1][1:] if said else None


def counts(text, what):
    """How many came from the cache and how many were built, for each time that Ray said so."""
    return [tuple(map(int, found)) for found in re.findall(what + r": (\d+) from the cache, (\d+) built", text)]


def environment(cache, **more):
    # The driver's own cache would hide what Ray's is worth.
    return dict(XDG_CACHE_HOME=str(cache), RAY_LOG_SHADERS="1", RAY_PREPARE_SHADERS="1",
                MESA_SHADER_CACHE_DISABLE="1", __GL_SHADER_DISK_CACHE="0") | more


def copy(folder, scene):
    path = folder / f"{scene.parent.name}-{scene.name}"
    path.write_text(f'(include "{scene.resolve()}")\n')
    return path


def test_broken_off(folder, cache):
    """Ray may end at any moment, and the next one goes on from there. Returns what the scene has asked for."""
    began = time.monotonic()
    with Quiet(copy(folder, FIRST), **environment(cache)) as viewer:
        shown = time.monotonic() - began
        found, built = counts(viewer.output(), "Pipelines of the scene")[0]
        assert not found and built, f"With an empty cache {found} pipelines came from it, and {built} were built"
        viewer.wait(lambda: (viewer.counted() or [0])[0] >= 25, 600)
        viewer.save(folder / "meanwhile.png")
        text = viewer.output()
        ends = time.monotonic()
    ended = time.monotonic() - ends
    print(f"First start: the pipelines of the scene after {shown:.0f} s, closed in {ended:.1f} s in the middle of the others.")
    return text


def test_goes_on(folder, cache):
    began = time.monotonic()
    with Quiet(copy(folder, FIRST), **environment(cache)) as viewer:
        shown = time.monotonic() - began
        assert not counts(viewer.output(), "Pipelines of the scene")[0][1], "the second start builds what the first has built"
        viewer.wait(lambda: "Preparing shaders is over" in viewer.output(), 1500)
        text = viewer.output()
        assert "Preparing shaders is over, exit 0" in text, text[-2000:]
        assert viewer.counted() == [], "nobody hears that it is over"
        done, of = re.findall(r'^\["preparing-shaders",(\d+),(\d+)\]', text, re.M)[-1]
        assert done == of, f"It stops at {done} of {of}"
    prepared = dict(re.findall(r"^Preparing shaders, Pipeline (.*): (built|from the cache)", text, re.M))
    assert len(prepared) == int(of), f"{len(prepared)} names for {of} pipelines"
    kept = sum(how != "built" for how in prepared.values())
    assert kept >= 15, f"Only {kept} are left from the one that was broken off"
    files = list((cache / "ray").glob("pipelines-*.bin"))
    assert len(files) == 1, files
    print(f"Second start: the scene after {shown:.1f} s, {kept} of {of} were there, all of them after {time.monotonic() - began:.0f} s, in {files[0].stat().st_size / 1e6:.1f} MB.")
    return set(prepared)


def asked_for(text):
    return set(re.findall(r"^Pipeline (.*): (?:built|from the cache)", text, re.M))


def test_no_scene_builds(folder, cache, prepared):
    """All in one window, one after the other, as with Ctrl+PgDown."""
    slowest = 0, ""
    with Quiet(copy(folder, SCENES[0]), **environment(cache)) as viewer:
        for number, scene in enumerate(SCENES[1:], 2):
            began = time.monotonic()
            viewer.send("scene", str(scene))
            viewer.wait(lambda: len(counts(viewer.output(), "Pipelines of the scene")) >= number, 300)
            slowest = max(slowest, (time.monotonic() - began, str(scene)))
            viewer.save(folder / "scene.png")
        assert viewer.counted() is None, "it prepares them once more"
        viewer.send("scene", str(SCENES[0]))
        viewer.wait(lambda: len(counts(viewer.output(), "Pipelines in the end")) >= len(SCENES), 300)
        text = viewer.output()
    parts = text.split("Kind of scene: ")[1:]
    assert len(parts) >= len(SCENES), f"{len(parts)} kinds of scenes in the log"
    built, unknown = {}, {}
    for scene, part in zip(SCENES, parts):
        # A driver may call a pipeline found and work on it all the same.
        made = re.findall(r"^Pipeline (.*): (built|from the cache), ([\d.]+) s", part, re.M)
        if names := {f"{name}, {how}, {took} s" for name, how, took in made if name not in WINDOW and (how == "built" or float(took) > 2)}:
            built[str(scene)] = names
        if names := asked_for(part) - prepared - WINDOW:
            unknown[str(scene)] = names
    assert not unknown, "Not in pipeline_list.cpp:\n" + "\n".join(f"{s}: {n}" for s, n in unknown.items())
    assert not built, "Built once more:\n" + "\n".join(f"{s}: {n}" for s, n in built.items())
    print(f"{len(SCENES)} scenes build no pipeline. The slowest change took {slowest[0]:.1f} s, to {slowest[1]}.")


def test_damaged(folder, cache):
    """A damaged file is as good as none, and nobody hears of it."""
    file = next((cache / "ray").glob("pipelines-*.bin"))
    good = file.read_bytes()
    middle = len(good) // 2
    file.write_bytes(good[:middle] + bytes(1000) + good[middle + 1000:])
    with Quiet(copy(folder, Path("scenes/showcase/cornell.scene")), **environment(cache, RAY_PREPARE_SHADERS="0")) as viewer:
        assert not counts(viewer.output(), "Pipelines of the scene")[0][0], "a damaged file is used"
        viewer.save(folder / "damaged.png")
    file.write_bytes(good)
    print("A damaged file does no harm.")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as name:
        folder = Path(name)
        cache = folder / "cache"
        first = test_broken_off(folder, cache)
        prepared = test_goes_on(folder, cache)
        assert not (missing := asked_for(first) - prepared - WINDOW), f"Not in pipeline_list.cpp: {missing}"
        test_no_scene_builds(folder, cache, prepared)
        test_damaged(folder, cache)
