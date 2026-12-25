"""Vulkan image checks for shapes, glass and light on a planet. Run from the project root with Pillow."""
from pathlib import Path
import math
import os
import random
import re
import shutil
import subprocess
import tempfile
import time

from PIL import Image, ImageChops, ImageStat

from images import capture
import gpu
from live_splats import Viewer

MEADOW = Path("scenes/planet/cornell-meadow.scene")
BLOCK = 16  # pixels, as wide as the blocks that the shaders share out


def meadow(directory, *, camera=None, still=True):
    """The box in the meadow, seen from another place, without wind."""
    shutil.copy(MEADOW.with_name("brilliant.obj"), directory)
    world = MEADOW.with_name("world.inc").resolve()
    # Models are named relative to the file that includes them.
    scene = MEADOW.read_text().replace('"world.inc"', f'"{world}"')
    scene = re.sub(r"\(viewpoint .*\)\n", "", scene)
    if camera:
        scene = re.sub(r"\(camera .*\)", camera, scene)
    return scene + ("(wind (speed 0) (azimuth 115))\n" if still else "")


def blocks(a, b):
    """How much the means of blocks differ, in order, on a scale of 0 to 255."""
    size = a.width // BLOCK, a.height // BLOCK
    box = (0, 0, size[0] * BLOCK, size[1] * BLOCK)
    small = [i.crop(box).resize(size, Image.Resampling.BOX) for i in (a, b)]
    return sorted(max(p) for p in ImageChops.difference(*small).getdata())


def cast(on, off):
    """The share of pixels where caustics add clear green light."""
    more = ImageChops.subtract(on, off).getdata()
    return 100 * sum(g > 40 and g > 1.5 * r and g > 1.5 * b for r, g, b in more) / len(more)


def test_shared_picture(directory):
    # Three shaders draw one picture. A block that none of them draws stays
    # black, and one that the wrong one draws loses glass or light.
    views = {"front": "(camera (at 813 224.54 -130.6) (target 800 223.14 -130.35))",
             "far": "(camera (at 826 228.34 -113) (target 800 223.34 -130))"}
    for name, camera in views.items():
        scene = meadow(directory, camera=camera)
        shared = capture(directory, scene, 150)
        os.environ["RAY_ONE_SHADER"] = "1"
        try:
            whole = capture(directory, scene, 150)
        finally:
            del os.environ["RAY_ONE_SHADER"]
        found = blocks(shared, whole)
        high = found[len(found) * 99 // 100]
        print(f"shared picture, {name}: mean %.2f, one in 100 above %.1f, worst %.1f" % (sum(found) / len(found), high, found[-1]))
        assert high < 10 and found[-1] < 60, "the shaders disagree about a block"


def test_emerald(directory):
    # The gem casts the same light in the meadow as in a room. Plants and
    # ground that its rays wrongly met took most of it. After 62 seconds of
    # wind no cloud stands between the box and the sun.
    camera = "(camera (at 806.4 223.54 -130) (target 800 223.54 -130))"
    scene = meadow(directory, camera=camera, still=False)
    room = re.sub(r"\(include .*\)", "(physics off)\n(background 0.45 0.62 0.85)\n(render (focal-length 30))", scene)
    room = room.replace(" (haze 0.000025)", "")
    # Rooms lie around the origin.
    room = re.sub(r"\((at|target) ([\d.]+) ([\d.]+) (-[\d.]+)\)",
                  lambda m: "(%s %.3f %.3f %.3f)" % (m[1], float(m[2]) - 800, float(m[3]) - 221.34, float(m[4]) + 130), room)
    os.environ["RAY_SKY_START"] = "62"
    try:
        found = [cast(*(capture(directory, text.replace("(caustics on)", f"(caustics {how})"), 200) for how in ("on", "off")))
                 for text in (scene, room)]
    finally:
        del os.environ["RAY_SKY_START"]
    print("light of the emerald: on %.2f%% of the picture in the meadow, %.2f%% in a room" % tuple(found))
    assert found[1] > .3, "the reference shows no light of the gem"
    assert found[0] > .6 * found[1], "the gem loses its light on a land"


def test_night(directory):
    # Below the horizon the sun lights nothing through the ground. It stands
    # before the open side, so its rays would come up through the grass.
    scene = re.sub(r"\(azimuth [\d.]+\) \(elevation [\d.]+\)", "(azimuth 90) (elevation -8)", meadow(directory), count=1)
    on = capture(directory, scene, 120)
    off = capture(directory, scene.replace("(caustics on)", "(caustics off)"), 120)
    found = blocks(on, off)
    print("caustics at night: worst block %.1f" % found[-1])
    assert found[-1] < 12, "the sun casts caustics from below the ground"


def test_far_out(directory):
    # 22,000 km out, a target a few meters ahead still gives the direction.
    # The clouds came apart from the ground when it did not.
    eye, look = (11.23e6, 3.84e6, 13.27e6), (-.5571, -.5065, -.6583)
    size = sum(k * k for k in look) ** .5
    seen = []
    for ahead in (6.4, 4e6):
        target = " ".join("%.3f" % (e + ahead * k / size) for e, k in zip(eye, look))
        seen.append(capture(directory, meadow(directory, camera="(camera (at %.1f %.1f %.1f) (target %s))" % (*eye, target)), 200))
    found = blocks(*seen)
    lit = sum(max(p) > 30 for p in seen[1].getdata()) / (seen[1].width * seen[1].height)
    print("far out: planet covers %.0f%%, mean %.2f, worst %.1f" % (100 * lit, sum(found) / len(found), found[-1]))
    assert lit > .05, "the planet is not in the picture"
    assert sum(found) / len(found) < 1.5, "the view turns with the distance of its target"


def test_mesh_under_roof(directory):
    # A mesh in a room on a land gets the light of the room, as a shape does.
    shape = "(shape (box (at 800.45 222.14 -131.15) (half 0.8 0.8 0.8) (rotate 0 18 0)) white)"
    # Each side has corners of its own, or the block would be shaded as if round.
    vertices, turns = [], [(-1, -1), (1, -1), (1, 1), (-1, 1)]
    for axis in range(3):
        for side in (-.8, .8):
            for u, v in turns if side > 0 else turns[::-1]:
                corner = [0, 0, 0]
                corner[axis], corner[(axis + 1) % 3], corner[(axis + 2) % 3] = side, .8 * u, .8 * v
                vertices.append(corner)
    (directory / "block.obj").write_text("".join("v %g %g %g\n" % tuple(c) for c in vertices) +
                                         "".join("f %d %d %d %d\n" % tuple(range(k, k + 4)) for k in range(1, 25, 4)))
    scene = meadow(directory).replace("(shape (sphere (at 800.45 223.5 -131.05) (r 0.56)) clear)\n", "")
    assert shape in scene
    mesh = scene.replace(shape, '(obj-mesh block "block.obj")\n(instance block (at 800.45 222.14 -131.15) (rotate 0 18 0) white)')
    found = blocks(capture(directory, scene, 240), capture(directory, mesh, 240))
    high = found[len(found) * 99 // 100]
    print("block as a shape and as a mesh: mean %.2f, one in 100 above %.1f" % (sum(found) / len(found), high))
    assert high < 8, "a mesh under a roof is lit as if it stood outdoors"


def test_cloud_before_glass(directory):
    # Glass that splits colors goes through one more pass than clear glass. It
    # has to keep its depth there, or it shows through clouds in front of it.
    source = Path("scenes/planet/crystals.scene")
    shutil.copy(source.with_name("shard.obj"), directory)
    scene = source.read_text().replace('"world.inc"', '"%s"' % source.with_name("world.inc").resolve())
    scene = re.sub(r"\(viewpoint .*\)\n", "", scene)
    # Above the clouds, with one of them in front of all three crystals.
    scene = re.sub(r"\(camera .*\)", "(camera (at -1476 3300 -1116) (target 1650 400 60))", scene)
    scene += "(wind (speed 0) (azimuth 115))\n"
    assert "(dispersion 0.03)" in scene and "(instance shard" in scene
    clear, split, bare = (capture(directory, s, 200) for s in (
        scene.replace("(dispersion 0.03)", "(dispersion 0)"), scene.replace("(dispersion 0.03)", "(dispersion 0.0001)"),
        re.sub(r"\(instance shard .*\)\n", "", scene)))
    found, seen = blocks(clear, split), blocks(clear, bare)
    print("cloud before glass: worst block %.1f, with and without crystals %.1f" % (found[-1], seen[-1]))
    # The largest one shimmers through a thin place by 6. In the open it would be more than 100.
    assert 3 < seen[-1] < 12, "no cloud stands before the crystals, or they are not there"
    assert found[-1] < 3, "glass that splits colors shows through a cloud"


def test_traced_depth(directory):
    # The depth buffer drops splats that the comparison in splat_color.frag would
    # drop too, and no others: under trees, from orbit, in a storm with wide
    # clouds, and where rays hit nothing.
    world = MEADOW.with_name("world.inc").resolve()
    views = {name: MEADOW.with_name(f"{name}.scene").read_text().replace('"world.inc"', f'"{world}"')
             for name in ("forest", "orbit", "weather-storm")}
    views["sky"] = re.sub(r"\(camera .*\)", "(camera (at 0 1200 40) (target -30 2200 -120))", views["forest"])
    for name, count in [(name, "1") for name in views] + [("forest", "planted")]:
        scene = directory / f"{name}.scene"
        scene.write_text(views[name])
        run = subprocess.run(["./build/ray", "--scene", str(scene), "--debug", "--frames", "180", "--screenshot", str(directory / f"{name}.png")],
                             env=gpu.environment(QT_SCALE_FACTOR="0.6", RAY_COUNT_WRONG=count), stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, timeout=120)
        gpu.check(run, directory / f"{name}.png")
        found = re.findall(r"wrong drops in (\d+) of (\d+) frames", run.stdout)
        assert found, "Nothing was counted"
        wrong, frames = map(int, found[-1])
        print(f"{name}{' with a planted fault' if count == 'planted' else ''}: wrong drops in {wrong} of {frames} frames")
        if count == "planted":
            assert wrong == frames, "The count does not find splats that show"
        else:
            assert wrong == 0, "The depth buffer drops splats that show"


def test_batches(directory):
    # Clouds drawn from near to far, without what lies behind closed pixels, must
    # look like the one draw from far to near: in a storm, over snow so bright that
    # the colors reach 1, and where many thin sheets lie in a night sky. The eye
    # would hide a difference in brightness, so the exposure is fixed.
    world = MEADOW.with_name("world.inc").resolve()
    for name, stops, sun in (("weather-storm", 0, None), ("noon", 3, None), ("weather-wisps", 4, -9)):
        text = MEADOW.with_name(f"{name}.scene").read_text().replace('"world.inc"', f'"{world}"') + "(wind (speed 0) (azimuth 115))\n"
        scene = directory / f"{name}.scene"
        scene.write_text(re.sub(r"\(elevation [-\d.]+\)", f"(elevation {sun})", text) if sun else text)
        pictures, shaded, took = {}, {}, {}
        for batches in ("1", "16"):
            with Viewer(scene, RAY_SPLAT_BATCHES=batches, RAY_LOG_BATCHES="1", RAY_LOG_TITLE="1") as viewer:
                if "rounds half floats to the nearest" in viewer.output():
                    return print("This card keeps to the one draw, see createPipelines in splat.cpp.")
                viewer.send("exposure", stops, False)
                time.sleep(10)  # the light in the clouds takes that long to settle within .02 of 255
                pictures[batches] = viewer.image(directory / f"{name}-{batches}.png")
                viewer.wait(lambda: "\nbatches " in viewer.output(), 10)
                counts = [line.split()[1:] for line in viewer.output().splitlines() if line.startswith("batches ")][-1]
                took[batches] = float(re.findall(r"([\d.]+) ms GPU", viewer.output())[-1])  # only to be read, the computer may be busy
            assert len(counts) == int(batches), f"{name} is drawn in {len(counts)} batches instead of {batches}"
            # Each count tells what was marked before the batch, what passed and what was shaded, in layers over the picture.
            shaded[batches] = sum(float(batch.split("/")[2]) for batch in counts)
        # Light on the land still settles, a little differently in each run. It
        # changes some pixels in both directions, but not the mean of all, nor most.
        one, many = (ImageStat.Stat(pictures[batches]).mean for batches in ("1", "16"))
        brighter = sum(many) / 3 - sum(one) / 3
        usual = max(ImageStat.Stat(ImageChops.difference(pictures["1"], pictures["16"])).median)
        print(f"{name}: one draw shades {shaded['1']:.0f} layers in frames of {took['1']:.1f} ms, 16 batches {shaded['16']:.0f} in {took['16']:.1f} ms. The second picture is {brighter:+.2f} of 255 brighter, and half of its pixels differ by {usual} at most.")
        assert abs(brighter) < .3 and usual <= 1, "Batches change the picture"
        if name == "weather-storm":
            assert shaded["16"] < .7 * shaded["1"], "The marks drop little"


def cover(picture, lens):
    """The light in a picture, by how much of the view each pixel sees."""
    focal, light = picture.height * lens / 24, 0
    for k, (r, g, b) in enumerate(picture.getdata()):
        if g:
            x, y = (k % picture.width + .5 - picture.width / 2) / focal, (k // picture.width + .5 - picture.height / 2) / focal
            light += g / (1 + x * x + y * y) ** 1.5
    return light


def test_cover_at_edge(directory):
    # A turn of the camera must not thin out a tree. The same tree stands in
    # the middle of the picture and far to the side, at the same distance
    # from the eye, so it fills the same part of the view.
    random.seed(4)
    vertices = []
    # Leaves that face any way, in a ball. Splats drop what is fainter than a
    # step of 255, and of leaves half as large that takes 6 % more in the middle
    # than at the side.
    for _ in range(2000):
        while True:
            at = [random.uniform(-10, 10) for _ in range(3)]
            if sum(k * k for k in at) < 100:
                break
        vertices += [[k + random.gauss(0, .25) for k in at] for _ in range(3)]
    (directory / "ball.obj").write_text("".join("v %.4f %.4f %.4f\n" % tuple(v) for v in vertices) +
                                        "".join("f %d %d %d\n" % (k, k + 1, k + 2) for k in range(1, len(vertices), 3)))
    lens, turn = 12, 45
    # Levels need 32 meshes and 8 copies. All but one are behind the camera.
    scene = directory / "cover.scene"
    scene.write_text("""(physics off)
(background 0 0 0)
(sun (intensity 0) (ambient 1))
(render (caustics off) (focal-length %g))
(material leaf (type diffuse) (rgb 0.8 0.8 0.8))
(obj-mesh ball "ball.obj")
(camera (at 0 0 0) (target 0.2 0.3 -10))
(instance ball (at 0 0 -75) leaf)
""" % lens + "".join("(instance ball (at %d 0 900) leaf)\n" % (40 * k - 620) for k in range(31)))
    with Viewer(scene) as viewer:
        traced = viewer.image(directory / "cover.png")
        viewer.send("splat-levels", True)
        viewer.wait(lambda: "Splat levels:" in viewer.output())
        # Single leaves, which are flat, and then pieces that stand for many.
        for name, width in (("leaves", .6), ("merged", 6)):
            viewer.send("level-pixels", 1, width)
            middle = viewer.image(directory / "cover.png")
            assert max(p[1] for p in ImageChops.difference(traced, middle).getextrema()) > 20, "the tree is still made of triangles"
            viewer.send("turn", turn)
            side = viewer.image(directory / "cover.png")
            viewer.send("turn", -turn)
            left, top, right, bottom = side.getbbox()
            assert 0 < left and right < side.width and 0 < top and bottom < side.height, "the tree is cut off"
            share = cover(side, lens) / cover(middle, lens)
            print("%s at the edge cover %.1f%% of what they cover in the middle" % (name, 100 * share))
            # Without the range in projected_area.glsl the leaves keep about 76 %.
            assert abs(share - 1) < .06, "the cover of a tree depends on its place in the picture"


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as temp:
        for test in (test_shared_picture, test_emerald, test_night, test_far_out, test_mesh_under_roof,
                     test_cloud_before_glass, test_cover_at_edge, test_traced_depth, test_batches):
            test(Path(temp))
