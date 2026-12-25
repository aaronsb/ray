"""Vulkan image checks for shapes, glass and light on a planet. Run from the project root with Pillow."""
from pathlib import Path
import math
import os
import random
import re
import shutil
import tempfile

from PIL import Image, ImageChops

from images import capture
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


PLANET = Path("scenes/planet/continents.scene")


def from_space(away):
    """The planet with continents from so many meters above the start, on its day side."""
    plants = PLANET.with_name("plants.inc").resolve()
    scene = re.sub(r"\(viewpoint .*\)\n", "", PLANET.read_text().replace('"plants.inc"', f'"{plants}"'))
    # Toward the sun and up. The target is the middle of the ball.
    eye = [away * k for k in (-.295, .869, -.397)]
    return re.sub(r"\(camera .*\)", "(camera (at %.0f %.0f %.0f) (target 0 -6371000 0))" % tuple(eye), scene)


def disc(picture):
    """The pixels well inside of the ball, whose middle is that of the picture."""
    lit = picture.convert("L").point(lambda v: 255 if v > 12 else 0).getbbox()
    side = min(lit[2] - lit[0], lit[3] - lit[1]) * .6 / 2
    x, y = picture.width / 2, picture.height / 2
    return list(picture.crop((round(x - side), round(y - side), max(round(x + side), round(x - side) + 1), max(round(y + side), round(y - side) + 1))).getdata())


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


def test_ground_from_space(directory):
    # Rays once ended at 100,000 km, and beyond that the ball lost its seas and
    # its land. From twice as far away it has the same colors.
    seen = []
    for away in (8.5e7, 1.7e8, 6e8):
        inside = disc(capture(directory, from_space(away), 200))
        mean = [sum(p[k] for p in inside) / len(inside) for k in range(3)]
        seen.append((mean[2] - mean[0]) / sum(mean))
        print("from %.0f km: mean color %.0f %.0f %.0f of %d pixels, blue against red %.3f" % (away / 1000, *mean, len(inside), seen[-1]))
    assert seen[0] > .02, "the picture has no sea to look for"
    assert abs(seen[1] - seen[0]) < .02 and abs(seen[2] - seen[0]) < .03, "the ground loses its color with the distance"


def test_exposure_from_space(directory):
    # Few of the places where the eye measures light once lay on a small ball,
    # and none on a smaller one, so it got brighter in jumps on the way out.
    seen = []
    for away in (6e7, 1.4e8, 2.2e8, 4e8, 9e8):
        inside = disc(capture(directory, from_space(away), 200))
        seen.append(sum(sum(p) for p in inside) / 3 / len(inside))
        print("from %.0f km: mean brightness %.0f of %d pixels" % (away / 1000, seen[-1], len(inside)))
    assert max(seen) - min(seen) < 16, "the ball changes its brightness with the distance"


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


def test_sun_behind_cloud(directory):
    # A cloud lets a few in a thousand of the light by near its edge. The sun is
    # bright enough for that. It was pressed to white first, and lost there.
    source = Path("scenes/planet/weather-fair.scene")
    scene = source.read_text().replace('"world.inc"', '"%s"' % source.with_name("world.inc").resolve())
    turn, up = (math.radians(float(k)) for k in re.search(r"azimuth ([\d.]+)\) \(elevation ([\d.]+)", scene).groups())
    sun = math.cos(up) * math.sin(turn), math.sin(up), math.cos(up) * math.cos(turn)
    scene += "(render (focal-length 200))\n(wind (speed 0) (azimuth 115))\n"
    seen = []
    for name, eye in (("open sky", (1500, 890, 900)), ("behind the edge", (1500, 850, 900)), ("deep in the cloud", (1500, 600, 900))):
        target = "%.2f %.2f %.2f" % tuple(e + 1000 * k for e, k in zip(eye, sun))
        picture = capture(directory, re.sub(r"\(camera .*\)", "(camera (at %g %g %g) (target %s))" % (*eye, target), scene), 60)
        middle, side = (picture.width // 2, picture.height // 2), picture.height // 10
        disc = picture.getpixel(middle)[1]
        beside = [picture.getpixel((middle[0] + k * side, middle[1]))[1] for k in (-1, 1)]
        seen.append(disc - sum(beside) / 2)
        print("sun, %s: %d against %s beside it" % (name, disc, beside))
    assert seen[0] > 15, "the sun is missing from the sky"
    assert seen[1] > 25, "a thin cloud swallows the sun"
    assert abs(seen[2]) < 4, "the sun shows through a thick cloud"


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
        for test in (test_shared_picture, test_emerald, test_night, test_far_out, test_ground_from_space, test_exposure_from_space, test_mesh_under_roof,
                     test_cloud_before_glass, test_sun_behind_cloud, test_cover_at_edge):
            test(Path(temp))
