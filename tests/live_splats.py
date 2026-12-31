"""GPU regression test for a live scene shown as splats, and for moving meshes."""
from pathlib import Path
import json
import random
import subprocess
import tempfile
import time

from PIL import Image, ImageChops, ImageDraw, ImageStat

import gpu

ROOM = """
v -3 0 -3\nv 3 0 -3\nv 3 0 3\nv -3 0 3
v -3 4 -3\nv 3 4 -3\nv 3 4 3\nv -3 4 3
v -.2 0 -1.5\nv .2 0 -1.5\nv .2 2 -1.5\nv -.2 2 -1.5
vt 0 0\nvt 1 0\nvt 1 1\nvt 0 1
usemtl tiles
f 4/1 3/2 2/3 1/4
f 1/1 2/2 6/3 5/4
usemtl plain
f 4 1 5 8\nf 2 3 7 6\nf 5 6 7 8\nf 9 10 11 12
"""
CUBE = """
v -1 -1 -1\nv 1 -1 -1\nv 1 1 -1\nv -1 1 -1\nv -1 -1 1\nv 1 -1 1\nv 1 1 1\nv -1 1 1
f 1 4 3 2\nf 5 6 7 8\nf 1 2 6 5\nf 2 3 7 6\nf 3 4 8 7\nf 4 1 5 8
"""


def write_room(folder):
    tiles = Image.new("RGB", (64, 64), (230, 60, 40))
    draw = ImageDraw.Draw(tiles)
    for x in range(4):
        for y in range(4):
            if (x + y) % 2:
                draw.rectangle((16*x, 16*y, 16*x + 15, 16*y + 15), fill=(60, 90, 220))
    tiles.save(folder / "tiles.png")
    (folder / "room.mtl").write_text("newmtl tiles\nKd 1 1 1\nmap_Kd tiles.png\nnewmtl plain\nKd .7 .7 .7\n")
    (folder / "room.obj").write_text("mtllib room.mtl\n" + ROOM)
    (folder / "cube.obj").write_text(CUBE)


class Viewer:
    """Ray in its own window, driven by the commands of the editor."""
    # The optional Qt framebuffer grab has two known memory-type diagnostics.
    grab_reports = {"VUID-vkAllocateMemory-deviceCoherentMemory-02790", "VUID-vkBindImageMemory-memory-01047"}

    def __init__(self, scene, *options, **more):
        self.expected = self.grab_reports if "RAY_GRAB_WINDOW" in more else set()
        self.log = open(scene.with_suffix(".log"), "w+")
        self.run = subprocess.Popen([gpu.RAY, "--view", "--debug", "--control-stdin", *options, "--scene", str(scene)],
                                    env=gpu.environment(QT_SCALE_FACTOR="0.6", **more), stdin=subprocess.PIPE,
                                    stdout=self.log, stderr=subprocess.STDOUT, text=True)
        try:
            self.start(scene)
        except BaseException:
            self.stop()
            raise

    def start(self, scene):
        # With a new driver or new shaders the first picture has taken 146 s.
        self.save(scene.with_suffix(".started.png"), 300)

    def send(self, *command):
        self.run.stdin.write(json.dumps(command) + "\n")
        self.run.stdin.flush()

    def output(self):
        assert self.run.poll() is None, "Ray stopped"
        return Path(self.log.name).read_text()

    def wait(self, ready, seconds=60):
        end = time.monotonic() + seconds
        while not ready():
            text = self.output()  # Ray may have stopped
            assert time.monotonic() < end, f"Nothing after {seconds} s:\n{text}"
            time.sleep(.05)

    def save(self, path, seconds=60):
        """The view with all that the commands before have changed. Ray saves the
        frame it drew last, and marks it when a command has come since."""
        end = time.monotonic() + seconds
        while True:
            path.unlink(missing_ok=True)
            self.send("save-image", str(path))
            self.wait(path.exists, seconds)
            with Image.open(path) as shot:
                shot.load()
                if "Outdated" not in shot.info:
                    return shot.convert("RGB")
            assert time.monotonic() < end, f"No frame since the last command for {seconds} s"
            time.sleep(.02)

    def image(self, path, unlike=None):
        """Save the view once it has stopped changing. Splats take a while to
        show after their command, so unlike is the picture that they must change."""
        last = None
        for _ in range(40):
            time.sleep(.25)
            shot = self.save(path)
            if last is not None and difference(last, shot) < .05 and (unlike is None or difference(unlike, shot) > .05):
                return shot
            last = shot
        return last

    def stop(self):
        self.run.terminate()
        self.run.wait(20)
        self.log.close()

    def __enter__(self):
        return self

    def __exit__(self, kind, *_):
        alive = self.run.poll() is None
        text = Path(self.log.name).read_text()
        self.stop()
        if kind is None:
            assert alive, "Ray stopped early:\n" + text
            found = set(gpu.reports(text)) - self.expected
            assert not found, found


def difference(a, b):
    return sum(ImageStat.Stat(ImageChops.difference(a, b)).mean) / 3


def test_live_splats(folder):
    write_room(folder)
    scene = folder / "live.scene"
    # The lamp jumps between two places, one on each side of the post.
    scene.write_text("""(physics off)
(track lamp (loop on) (key 0 -1.6 2 -1) (key 1.2 -1.6 2 -1) (key 1.3 1.6 2 -1) (key 2.5 1.6 2 -1) (key 2.6 -1.6 2 -1))
(track glow (loop on) (key 0 40) (key 1.2 40) (key 1.3 90) (key 2.5 90) (key 2.6 40))
(obj-mesh room "room.obj") (instance room (at 0 0 0) file-materials)
(sun (intensity 0) (ambient 0)) (background 0 0 0)
(material lamp (type emissive) (rgb 1 0.8 0.6) (emissive $glow))
(material clear (type glass) (rgb 1 1 1) (ior 1.5))
(shape (sphere (at $lamp.x $lamp.y $lamp.z) (r 0.15)) lamp)
(shape (sphere (at 1.7 0.6 0.4) (r 0.6)) clear)
(render (caustics off) (focal-length 20))
(camera (at 0 1.8 2.9) (target 0 1.5 -3))
""")
    with Viewer(scene) as viewer:
        viewer.send("show-splats", True)
        viewer.wait(lambda: "Live splats:" in viewer.output(), 120)
        views = {}

        def both(turn):
            views[turn, "splats"] = viewer.image(folder / f"{turn}-splats.png")
            viewer.send("show-splats", False)
            views[turn, "traced"] = viewer.image(folder / f"{turn}-traced.png", unlike=views[turn, "splats"])
            viewer.send("show-splats", True)
            viewer.image(folder / "back.png", unlike=views[turn, "traced"])

        viewer.send("pause-tracks")
        both("first")
        for _ in range(20):  # play on until the lamp has changed sides
            viewer.send("pause-tracks")
            time.sleep(.4)
            viewer.send("pause-tracks")
            if difference(viewer.image(folder / "probe.png"), views["first", "splats"]) > 8:
                break
        both("second")
        # Few enough to leave gaps once they shrink.
        viewer.send("splat-count", 20000)
        viewer.wait(lambda: viewer.output().count("Live splats:") == 2)
        viewer.send("splat-size", .1)
        dots = viewer.image(folder / "dots.png")
        # An export takes the traced surfaces, glass included, whatever the view shows.
        counts = []
        for shown in (True, False):
            viewer.send("show-splats", shown)
            ply = folder / f"shown-{shown}.ply"
            viewer.send("export-ply", str(ply))
            viewer.wait(ply.exists)
            counts.append(int(ply.read_bytes()[:200].split(b"element vertex ")[1].split()[0]))
        # A count chosen while hidden applies once the splats return.
        viewer.send("splat-count", 40000)
        viewer.send("show-splats", True)
        viewer.wait(lambda: viewer.output().count("Live splats:") == 3)

    assert counts[0] == counts[1], f"The splat view changed an export: {counts}"
    for turn in ("first", "second"):
        error = difference(views[turn, "splats"], views[turn, "traced"])
        assert .05 < error < 4, f"{turn} view: splats differ from the traced picture by {error:.2f}"
    moved = difference(views["first", "traced"], views["second", "traced"])
    followed = difference(views["first", "splats"], views["second", "splats"])
    assert moved > 8 and abs(moved - followed) < 2, f"The lamp moved the picture {moved:.2f}, the splats {followed:.2f}"
    light = [sum(ImageStat.Stat(image).mean) for image in (dots, views["second", "splats"])]
    assert light[0] < .5 * light[1], "Small splats still cover the picture"
    print(f"Live splats follow the lamp ({moved:.1f} traced, {followed:.1f} splats).")


def test_bounce_light_catches_up(folder):
    """A lamp that moved and stopped must light the room like one that never moved."""
    write_room(folder)
    shots, scenes = [], []
    for name, keys in (("moved", "(key 0 1.6 2 -1) (key 2 1.6 2 -1) (key 2.4 -1.6 2 -1)"),
                       ("resting", "(key 0 -1.6 2 -1) (key 1 -1.6 2 -1)")):
        scene = folder / f"{name}.scene"
        scene.write_text(f"""(physics off)
(track lamp {keys})
(obj-mesh room "room.obj") (instance room (at 0 0 0) file-materials)
(sun (intensity 0) (ambient 0)) (background 0 0 0)
(material lamp (type emissive) (rgb 1 0.8 0.6) (emissive 60))
(shape (sphere (at $lamp.x $lamp.y $lamp.z) (r 0.15)) lamp)
(render (focal-length 20)) (camera (at 0 1.8 2.9) (target 0 1.5 -3))
""")
        scenes.append(scene)
    with Viewer(scenes[0]) as moved, Viewer(scenes[1]) as resting:
        time.sleep(6)
        shots = [viewer.image(folder / f"{name}.png") for viewer, name in ((moved, "moved"), (resting, "resting"))]
    error = difference(*shots)
    assert error < .6, f"Old bounce light stayed behind, {error:.2f} from a lamp at rest"
    print(f"Bounce light catches up with a moved lamp, {error:.2f} apart.")


def test_moving_mesh_keeps_bounce_light(folder):
    write_room(folder)
    shots, scenes = [], []
    for name, turn in (("still", "0"), ("spinning", "$turn")):
        scene = folder / f"{name}.scene"
        # A panel hides the lamp from the walls below it, so they show bounce light alone.
        scene.write_text(f"""(physics off)
(track turn (loop on) (key 0 0) (key 2 360))
(obj-mesh room "room.obj") (instance room (at 0 0 0) file-materials)
(obj-mesh cube "cube.obj") (material clay (type diffuse) (rgb 0.6 0.6 0.6))
(material dark (type diffuse) (rgb 0 0 0))
(instance cube (at 2.4 0.3 -2.4) (scale 0.2) (rotate 0 {turn} 0) clay)
(shape (box (at 0 2.6 0) (half 2.2 0.03 2.2)) dark)
(light (at 0 3.2 0) (rgb 1 1 1) (intensity 12))
(sun (intensity 0) (ambient 0)) (background 0 0 0) (render (focal-length 20))
(camera (at 0 1.4 2.9) (target 0 1.2 -3))
""")
        scenes.append(scene)
    with Viewer(scenes[0]) as first, Viewer(scenes[1]) as second:
        time.sleep(6)
        for viewer, name in ((first, "still"), (second, "spinning")):
            shot = viewer.save(folder / f"{name}.png")
            width, height = shot.size
            shots.append(ImageStat.Stat(shot.convert("L").crop((width//4, height//2, 3*width//4, height))).mean[0])
    still, spinning = shots
    assert still > 8, f"The test view has no bounce light ({still:.1f})"
    assert spinning > .85 * still, f"A small spinning mesh cut the bounce light from {still:.1f} to {spinning:.1f}"
    print(f"Bounce light with a still and a spinning mesh: {still:.1f}, {spinning:.1f}.")


def test_bodies_dropped_after_placing(folder):
    """A physics body that arrives later has no splats, so it must stay traced."""
    scene = folder / "drop.scene"
    source = Path("scenes/materials/pattern-lab.scene").resolve()
    scene.write_text(f'(include "{source}")\n')
    with Viewer(scene) as viewer:
        viewer.send("show-splats", True)
        viewer.wait(lambda: "Live splats:" in viewer.output(), 120)
        time.sleep(6)
        viewer.send("emit", "drop")
        time.sleep(7)
        viewer.send("pause")
        splats = viewer.image(folder / "drop-splats.png")
        viewer.send("show-splats", False)
        traced = viewer.image(folder / "drop-traced.png")
    error = difference(splats, traced)
    assert error < 2, f"Bodies dropped after placing differ from the traced picture by {error:.2f}"
    print(f"Bodies dropped after placing stay visible, {error:.2f} from the traced picture.")


def test_leaves_without_sun(folder):
    """Merged leaves get as much sky light as single ones, also in a scene that has no sun."""
    random.seed(4)
    corners = []
    for _ in range(4000):  # leaves that face any way, smaller than a pixel
        at = [random.gauss(0, 8) for _ in range(3)]
        corners += [[k + random.gauss(0, .25) for k in at] for _ in range(3)]
    (folder / "leaves.obj").write_text("".join("v %.4f %.4f %.4f\n" % tuple(v) for v in corners) +
                                       "".join(f"f {k} {k + 1} {k + 2}\n" for k in range(1, len(corners), 3)))
    # Levels need 32 meshes. All but one stand behind the camera.
    copies = "".join(f"(instance leaves (at {40*k - 620} 0 900) leaf)\n" for k in range(31))
    colors = {}
    for ground in (0, .8):
        scene = folder / f"leaves-{ground}.scene"
        scene.write_text(f"""(physics off)
(sun (intensity 0) (ambient 1)) (background {ground} {ground} {ground})
(render (caustics off) (focal-length 12)) (camera (at 0 0 0) (target 0 0 -10))
(material leaf (type diffuse) (rgb 0.5 0.5 0.5))
(obj-mesh leaves "leaves.obj") (instance leaves (at 0 0 -75) leaf)
{copies}""")
        with Viewer(scene) as viewer:
            traced = viewer.image(folder / "leaves-traced.png")
            viewer.send("splat-levels", True)
            viewer.wait(lambda: "Splat levels:" in viewer.output())
            viewer.send("level-pixels", 1, .6)
            time.sleep(2)  # on a busy machine, commands take a moment to show
            levels = viewer.image(folder / "leaves-levels.png")
            viewer.send("splat-levels", False)
            viewer.send("show-splats", True)
            viewer.wait(lambda: "Live splats:" in viewer.output(), 120)
            time.sleep(2)
            live = viewer.image(folder / "leaves-live.png")
        assert difference(traced, levels) > .05 and difference(levels, live) > .05, "The leaves were not drawn in three ways"
        colors[ground] = [ImageStat.Stat(shot).mean[1] for shot in (levels, live)]
        empty = traced.getpixel((2, 2))[1]
    # Of a bright background the leaves hide the share that they cover. Before
    # a black one they show their color on that share alone.
    levels, live = (dark / (1 - (bright - dark) / empty) for dark, bright in zip(*colors.values()))
    assert .9 * live < levels < 1.1 * live, f"Merged leaves have a color of {levels:.0f}, single ones {live:.0f}"
    print(f"Leaves without a sun: {levels:.0f} merged, {live:.0f} as live splats.")
def test_background_between_splats(folder):
    # Splats must dim the background by what they cover, both as live splats of
    # the meshes and as levels of a land. The same tree stands before a black and
    # before a bright one. Rooms and black backgrounds alone do not show a wrong
    # transmittance.
    random.seed(4)
    corners = []
    for _ in range(4000):  # leaves that face any way, smaller than a pixel, or they stay triangles
        at = [random.gauss(0, 8) for _ in range(3)]
        corners += [[k + random.gauss(0, .25) for k in at] for _ in range(3)]
    (folder / "ball.obj").write_text("".join("v %.4f %.4f %.4f\n" % tuple(v) for v in corners) +
                                     "".join("f %d %d %d\n" % (k, k + 1, k + 2) for k in range(1, len(corners), 3)))
    # Levels need 32 meshes and 8 copies. All but one are behind the camera.
    text = """(physics off)
(background %s)
(sun (intensity 0) (ambient 1))
(render (caustics off) (focal-length 12))
(material leaf (type diffuse) (rgb 0.5 0.5 0.5))
(obj-mesh ball "ball.obj")
(camera (at 0 0 0) (target 0 0 -10))
(instance ball (at 0 0 -75) leaf)
""" + "".join("(instance ball (at %d 0 900) leaf)\n" % (40*k - 620) for k in range(31))
    views = {}
    for ground, color in (("black", "0 0 0"), ("bright", "0.8 0.8 0.8")):
        scene = folder / f"{ground}.scene"
        scene.write_text(text.replace("%s", color))
        with Viewer(scene) as viewer:
            views[ground, "traced"] = viewer.image(folder / "traced.png")
            viewer.send("splat-levels", True)
            viewer.wait(lambda: "Splat levels:" in viewer.output())
            viewer.send("level-pixels", 1, .6)
            views[ground, "levels"] = viewer.image(folder / "levels.png", unlike=views[ground, "traced"])
            viewer.send("splat-levels", False)
            viewer.send("show-splats", True)
            viewer.wait(lambda: "Live splats:" in viewer.output(), 120)
            views[ground, "live"] = viewer.image(folder / "live.png", unlike=views[ground, "levels"])
    empty = views["bright", "traced"].getpixel((2, 2))[1]
    assert empty > 100 and views["black", "traced"].getpixel((2, 2))[1] == 0
    for name in ("levels", "live"):
        assert all(difference(views[ground, "traced"], views[ground, name]) > .05 for ground in ("black", "bright")), f"{name}: the tree is still traced"
        # Of the bright background, a pixel loses the share that the leaves cover,
        # and that share of their color it shows before the black one.
        dark, bright = (list(views[ground, name].getchannel("G").getdata()) for ground in ("black", "bright"))
        # The leaves have the same color where few and where many of them cover a
        # pixel. With a wrong transmittance it changes with the cover.
        tree = [(d, 1 - (b-d)/empty) for d, b in zip(dark, bright)]
        thin, thick = ([(d, c) for d, c in tree if low < c <= high] for low, high in ((.02, .2), (.4, .8)))
        assert min(len(thin), len(thick)) > 100 and len(thin) < .1*len(dark), f"{name}: {len(thin)} thin and {len(thick)} thick pixels"
        colors = [sum(d for d, _ in part) / sum(c for _, c in part) for part in (thin, thick)]
        print(f"{name}: leaves of {colors[0]:.0f} where thin and {colors[1]:.0f} where thick")
        assert min(colors) > 50 and max(colors) < 1.06*min(colors), f"{name}: splats dim the background by something else than they cover"


def test_resolution(folder):
    """Query actual pixels and resize the same camera at fractional UI scale."""
    scene = folder / "resize.scene"
    scene.write_text("""(physics off)
(camera (at 0 1 3) (target 0 0 0))
(material white (type diffuse) (rgb 0.7 0.7 0.7))
(shape (sphere (at 0 0 0) (r 0.5)) white)
""")
    shown = folder / "presented.png"
    settings = folder / "profile"
    settings.mkdir(exist_ok=True)
    shots = (folder / "test shots").resolve()
    (settings / "config.json").write_text(json.dumps({"ray": {"screenshotDirectory": str(shots)}}))
    with Viewer(scene, SPLATIVERSE_SETTINGS=str(settings), RAY_GRAB_WINDOW=str(shown)) as viewer:
        def ask(*args):
            def rows():
                return [json.loads(line) for line in viewer.output().splitlines()
                        if line.startswith('{') and '"pixels"' in line]
            n = len(rows())
            viewer.send(*args)
            viewer.wait(lambda: len(rows()) > n)
            return rows()[-1]

        before = ask("whereami")
        start = ask("resolution")
        assert start["pixels"] == before["pixels"] and start["alignedSizes"]
        for args, size in [((384, 240), [384, 240]), ((288,), [288, 180])]:
            assert ask("resolution", *args)["requestedPixels"] == size
            viewer.wait(lambda: ask("resolution")["pixels"] == size)
            assert viewer.save(folder / f"width-{size[0]}.png").size == tuple(size)
        # Three changes at constant output dimensions, including a return
        # to native rendering. Qt need not send any resize event here.
        for scale in (1.5, 2, 1):
            size = [int(576/scale), int(360/scale)]
            request = ask("resolution", *size, "2x" if scale == 2 else scale)
            assert request["requestedDisplayPixels"] == [576, 360]
            def applied():
                r = ask("resolution")
                return r["pixels"] == size and r["displayPixels"] == [576, 360] and r["scale"] == scale
            viewer.wait(applied)
            picture = folder / f"scale-{scale}.png"
            shown.unlink(missing_ok=True)
            shot = viewer.save(picture)
            assert shot.size == tuple(size)
            viewer.wait(lambda: shown.is_file() and shown.read_bytes().endswith(b'IEND\xaeB`\x82'))
            with Image.open(shown) as window:
                assert window.size == (576,360)
                a = shot.resize(window.size, Image.Resampling.BILINEAR)
                delta = ImageStat.Stat(ImageChops.difference(window.convert("RGB"),a))
                assert delta.mean[1] < 2, delta.mean  # Qt grab can swap R and B
            with Image.open(picture) as png:
                exif = png.getexif()
                meta = json.loads(exif[270])
                assert meta["pixels"] == size and meta["scale"] == scale
                assert meta["rayVersion"] == before["rayVersion"]
                assert exif[305] == "Ray " + before["rayVersion"]
                assert str(folder) not in exif[270] and "scene" not in meta
                assert int(png.info["RecordedFrame"]) == meta["frame"]
                assert "focalLengthMm" in meta and "position" in meta
        viewer.send("screenshot")
        viewer.wait(lambda: any(shots.glob("raytrace_*.png")))
        with Image.open(next(shots.glob("raytrace_*.png"))) as png:
            assert png.size == tuple(size) and png.getexif()[305].startswith("Ray ")
        with Image.open(next(shots.glob("raytrace_*.png"))) as png:
            png.verify()
        after = ask("whereami")
        assert after["pixels"] == size and after["position"] == before["position"]


def test_view_sample(folder):
    """Delayed rendering, reload and a malformed token must not mix camera poses."""
    import base64
    scene = folder / "observed.scene"
    scene.write_text("""(physics off)
(camera (at 0 1 3) (target 0 0 0))
(light (at 0 3 2) (intensity 6))
(material white (type diffuse) (rgb 0.7 0.7 0.7))
(shape (sphere (at 0 0 0) (r 0.5)) white)
""")

    def encode(sample):
        return base64.urlsafe_b64encode(json.dumps(sample).encode()).rstrip(b'=').decode()

    def samples():
        return [json.loads(s) for s in viewer.output().splitlines()
                if s.startswith('{') and '"sample":"rendered"' in s]

    with Viewer(scene) as viewer:
        viewer.send("lens", 38, 3, .01)
        viewer.send("turn", 7)
        before = viewer.save(folder / "before.png")
        viewer.send("view-sample")
        viewer.wait(lambda: samples())
        first = samples()[0]
        assert first["frame"] == "scene" and abs(first["focalLengthMm"] - 38) < .001
        viewer.send("reload")
        changed = viewer.save(folder / "changed.png")
        assert difference(before, changed) > 1
        viewer.send("restore-view", encode(dict(first, forward=[0, 0, 0])))
        viewer.wait(lambda: "Rejected scene command: Invalid view" in viewer.output())
        viewer.send("view-sample")
        viewer.wait(lambda: len(samples()) == 2)
        assert first["forward"] != samples()[1]["forward"]
        viewer.send("restore-view", encode(first))
        viewer.send("view-sample")  # held until the restored frame completes
        viewer.wait(lambda: len(samples()) == 3)
        assert "Ray restored view" in viewer.output()
        last = samples()[2]
        for key in ("position", "forward", "up", "target", "navigation", "timeSeconds",
                    "focalLengthMm", "aperture", "focusDistance"):
            assert first[key] == last[key], (key, first[key], last[key])
        assert difference(before, viewer.save(folder / "restored.png")) < 1
    print("The completed camera and lens survive a reload.")

    tracks = folder / "clock.scene"
    tracks.write_text(scene.read_text().replace("(camera (at 0 1 3)",
        "(track dolly (loop on) (key 0 -1) (key 5 1) (key 10 -1))\n(camera (at $dolly 1 3)"))
    with Viewer(tracks) as viewer:
        viewer.send("view-sample")
        viewer.wait(lambda: len(samples()) == 1)
        running = samples()[0]
        assert not running["paused"]
        viewer.send("seek-tracks", 2.5)
        viewer.save(folder / "paused.png")
        viewer.send("view-sample")
        viewer.wait(lambda: len(samples()) == 2)
        paused = samples()[1]
        assert paused["paused"] and paused["timeSeconds"] == 2.5
        viewer.send("restore-view", encode(running))
        viewer.send("view-sample")
        viewer.wait(lambda: len(samples()) == 3)
        assert not samples()[2]["paused"]
        viewer.send("restore-view", encode(paused))
        viewer.send("view-sample")
        viewer.wait(lambda: len(samples()) == 4)
        restored = samples()[3]
        assert restored["paused"] and restored["timeSeconds"] == 2.5
        assert restored["position"] == paused["position"]
    print("A restored track can continue or stay at its exact sample time.")


def test_reload(folder):
    """A window of its own has to let go of the graphics card before its surface.

    Wayland alone ends the program when it does not. On other platforms the
    count of releases is all that would tell.
    """
    scene = folder / "reload.scene"
    scene.write_text("""(physics off)
(camera (at 0 1 3) (target 0 0 0))
(light (at 0 3 2) (intensity 6))
(material white (type diffuse) (rgb 0.7 0.7 0.7))
(shape (sphere (at 0 0 0) (r 0.5)) white)
""")
    with Viewer(scene, RAY_LOG_DEVICE="1", RAY_RETAIN_DEVICE="0") as viewer:
        for turn in range(3):
            viewer.send("reload")
            viewer.save(scene.with_suffix(f".{turn}.png"))
            time.sleep(1)  # the compositor lets go of the old pictures a little later
        assert "still attached" not in viewer.output(), viewer.output()
        viewer.wait(lambda: viewer.output().count("Vulkan device released") == 3, 10)
    print("A scene loads again three times with a fresh surface.")

    # The default path keeps the surface. Change what fills the background
    # to verify that every save sees the new picture after the handoff.
    scene = folder / "retained.scene"
    original = (folder / "reload.scene").read_text() + "(sun (intensity 0) (ambient 0))\n"
    scene.write_text(original)
    with Viewer(scene, RAY_LOG_DEVICE="1", RAY_LOG_SHADERS="1", RAY_PIPELINE_CACHE="1", RAY_RETAIN_DEVICE="1") as viewer:
        for turn, rgb in enumerate(("1 0 0", "0 1 0", "0 0 1")):
            scene.write_text(original + f"(background {rgb})\n")
            viewer.send("reload")
            shot = viewer.save(scene.with_suffix(f".{turn}.png"))
            point = shot.getpixel((2, 2))
            assert point[turn] > max(point[(turn + 1) % 3], point[(turn + 2) % 3]), point
        text = viewer.output()
        assert text.count("Vulkan device retained") == 3 and "Vulkan device released" not in text, text
        assert text.count("Shaders: cache retained on device") == 3, text
    print("Three new views reuse one device and its live pipeline cache.")


def test_hidden_window(folder):
    """A hidden window draws no frame, and goes on when it shows again.

    Wayland ends the program at that moment if a frame has been drawn in between.
    """
    scene = folder / "hidden.scene"
    scene.write_text("""(physics off)
(camera (at 0 1 3) (target 0 0 0))
(sun (azimuth 40) (elevation 50) (intensity 1) (ambient 0.3))
(material white (type diffuse) (rgb 0.7 0.7 0.7))
(shape (box (at 0 0 0) (half 0.5 0.3 0.2)) white)
""")
    with Viewer(scene, RAY_TEST_HIDE="100") as viewer:
        viewer.send("orbit", 30)  # so that each frame asks for the next one
        viewer.wait(lambda: "Hidden for a second" in viewer.output())
        assert "Hidden for a second with 0 frames" in viewer.output(), viewer.output()
        first = viewer.save(folder / "hidden.first.png")
        time.sleep(1)
        assert difference(first, viewer.save(folder / "hidden.later.png")) > .5, "The camera stands still after the window was hidden"
    print("A window hides and shows again.")


def test_stats_on_the_window_alone(folder):
    """The figures stand in the upper right corner of the window, and in no file."""
    scene = folder / "stats.scene"
    # The sphere keeps to the left, since its light settles for a while.
    scene.write_text("""(physics off)
(camera (at 0 1 3) (target 0 0 0)) (background 0.6 0.7 0.8)
(sun (azimuth 40) (elevation 50) (intensity 1) (ambient 0.3))
(material white (type diffuse) (rgb 0.7 0.7 0.7))
(shape (sphere (at -0.9 0 0) (r 0.4)) white)
""")
    window = folder / "window.png"

    def corner(path):
        with Image.open(path) as shot:
            return shot.convert("RGB").crop((shot.width - 189, 0, shot.width, shot.height))

    with Viewer(scene, RAY_GRAB_WINDOW=str(window)) as viewer:

        def pair(name, there, *commands):
            """The corner of a saved picture, once the window has the figures or has none."""
            for command in commands:
                viewer.send(*command)
            path = folder / f"{name}.png"
            box = None
            for _ in range(40):  # they come up to a quarter of a second after the command, or later on a busy computer
                time.sleep(.5)
                window.unlink(missing_ok=True)
                viewer.send("save-image", str(path))
                viewer.wait(window.exists)
                time.sleep(.2)
                saved, shown = corner(path), corner(window)
                # Green alone, since Qt's grab of the window can have red and blue swapped.
                box = ImageChops.difference(saved, shown).getchannel("G").point(lambda v: 255 * (v > 24)).getbbox()
                if bool(box) == there:
                    return saved, box
            raise AssertionError(f"{name}: the window differs from the picture in {box}")

        plain, _ = pair("plain", False)
        for name, commands in {"on": [("stats", True)], "loaded again": [("reload",)], "toggled": [("stats",), ("stats",)]}.items():
            saved, box = pair(name, True, *commands)
            assert box[:2] == (12, 12) and box[2] == 177 and box[3] > 40, (name, box)
            assert max(high for _, high in ImageChops.difference(saved, plain).getextrema()) < 8, f"{name}: figures in a saved picture"
        pair("off", False, ("stats", False))
    print("The figures are on the window and in no saved picture.")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as folder:
        test_live_splats(Path(folder))
        test_bounce_light_catches_up(Path(folder))
        test_moving_mesh_keeps_bounce_light(Path(folder))
        test_bodies_dropped_after_placing(Path(folder))
        test_leaves_without_sun(Path(folder))
        test_background_between_splats(Path(folder))
        test_resolution(Path(folder))
        test_view_sample(Path(folder))
        test_reload(Path(folder))
        test_hidden_window(Path(folder))
        test_stats_on_the_window_alone(Path(folder))
