"""Vulkan image checks for shapes, glass and light on a planet. Run from the project root with Pillow."""
from pathlib import Path
import math
import os
import random
import re
import shutil
import subprocess
import tempfile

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


def test_far_end_of_a_hall(directory):
    # The end of a long hall is as dark as its walls close by. It was lit by the
    # open sky from 60 m on. The hall floats above the meadow, and all its light
    # comes in by a slit along one side, away from the sun. Patches reach as far
    # as the picture is fine, so this takes the height that a window usually has.
    # In a window of 600 lines, or through a wider lens, the end is bright again.
    slabs = {"floor": (800, 419.85, -130, 60, .15, 4.3), "ceiling": (800, 428.15, -130, 60, .15, 4.3), "wall": (800, 424, -134.15, 60, 4, .15),
             "low": (800, 422.7, -125.85, 60, 2.7, .15), "high": (800, 427, -125.85, 60, 1, .15), "end": (740.15, 424, -130, .15, 4, 4), "back": (859.85, 424, -130, .15, 4, 4)}
    hall = "".join("(shape (box (at %g %g %g) (half %g %g %g)) plain)\n" % s for s in slabs.values())
    scene = f'(include "{MEADOW.with_name("world.inc").resolve()}")\n(sun (azimuth 180) (elevation 40) (color 1 0.83 0.58) (intensity 3.6) (ambient 0.34) (haze 0.000025))\n' \
            f"(wind (speed 0) (azimuth 115))\n(material plain (type diffuse) (rgb 0.6 0.6 0.6))\n{hall}(camera (at 855 424 -130) (target 740 424 -130))\n"
    os.environ["QT_SCALE_FACTOR"] = "1.662"
    try:
        seen = capture(directory, scene, 400).convert("L")
    finally:
        del os.environ["QT_SCALE_FACTOR"]
    assert 900 < seen.height < 1100, "the window is %d lines high" % seen.height
    w, h = seen.size
    mean = lambda x: ImageStat.Stat(seen.crop((int(x - .03 * h), int(.47 * h), int(x + .03 * h), int(.53 * h)))).mean[0]
    far, near = mean(w / 2), mean(w / 2 + .25 * h)  # the wall to the right, 20 m away
    print("a hall of 120 m: its end %.0f, the wall beside the camera %.0f" % (far, near))
    assert near > 20, "the hall is too dark to tell"
    assert far < 1.3 * near + 10, "the end of a hall is lit as if it had no roof"


def test_wall_between_rooms(directory):
    # Far away a patch of the light field is half a meter wide. None may take part through
    # a wall of 20 cm. Two rooms open toward the camera, and the sky lights the
    # left one through its open roof. Seen with a wall ten times as thick, which
    # takes its room from the bright side, the dark room has to look the same.
    seen = []
    for thick in (.2, 2):
        slabs = [(800, 419.8, -130, 6.2, .2, 4), (803.1, 424.2, -130, 3.1, .2, 4), (806.2, 422, -130, .2, 2.4, 4), (793.8, 422, -130, .2, 2.4, 4),
                 (800, 422, -134.2, 6.4, 2.4, .2), (800 - thick / 2, 422, -130, thick / 2, 2.2, 4), (803.1, 423, -126.1, 3.1, 1, .1)]
        rooms = "".join("(shape (box (at %g %g %g) (half %g %g %g)) plain)\n" % s for s in slabs)
        scene = f'(include "{MEADOW.with_name("world.inc").resolve()}")\n(sun (azimuth 180) (elevation 60) (color 1 0.83 0.58) (intensity 3.6) (ambient 0.34) (haze 0.000025))\n' \
                f"(wind (speed 0) (azimuth 115))\n(material plain (type diffuse) (rgb 0.6 0.6 0.6))\n{rooms}(camera (at 803 421.5 -70) (target 803 421.5 -130))\n(render (focal-length 30))\n"
        image = capture(directory, scene, 500).convert("L")
        w, h = image.size
        step = h * 30 / 24 / 64  # pixels in a meter at the back wall
        box = lambda x0, x1: ImageStat.Stat(image.crop((int(w / 2 + (x0 - 803) * step), int(h / 2 - 1), int(w / 2 + (x1 - 803) * step), int(h / 2 + 1.4 * step)))).mean[0]
        seen.append((box(800.2, 801.4), box(803, 805), box(795, 797)))
    (thin, middle, bright), (thick, deep, _) = seen
    print("a dark room beside a bright one of %.0f: near a wall of 20 cm %.1f, of 2 m %.1f, in the middle %.1f and %.1f" % (bright, thin, thick, middle, deep))
    assert bright > 1.5 * middle, "the rooms are not dark and bright"
    assert abs(thin - thick) < 3 and abs(middle - deep) < 3, "light goes through a wall"


def dark_room(directory):
    """How bright the pixels are, in order, in a closed room with three thin shafts and no light."""
    rings = [(.19, 0), (.19, 2.4), (.32, 2.8), (.32, 2.88), (.19, 2.9), (.19, 4)]
    vertices, corner = [], lambda r, y, k: (r * math.cos(k * math.pi / 5), y, r * math.sin(k * math.pi / 5))
    for (r, y), (r1, y1) in zip(rings, rings[1:]):
        for k in range(10):
            vertices += corner(r, y, k), corner(r1, y1, k), corner(r1, y1, k + 1), corner(r, y, k + 1)
    (directory / "shaft.obj").write_text("".join("v %.5f %.5f %.5f\n" % v for v in vertices) +
                                         "".join("f %d %d %d %d\n" % tuple(range(k, k + 4)) for k in range(1, len(vertices), 4)))
    slabs = [(800, 419.8, -130, 4, .2, 4), (800, 424.2, -130, 4, .2, 4), (796.2, 422, -130, .2, 2.2, 4), (803.8, 422, -130, .2, 2.2, 4),
             (800, 422, -133.8, 4, 2.2, .2), (800, 422, -126.2, 4, 2.2, .2)]
    room = "".join("(shape (box (at %g %g %g) (half %g %g %g)) plain)\n" % s for s in slabs)
    shafts = "".join(f"(instance shaft (at {x} 420 {z}) (rotate 0 {turn} 0) plain)\n" for x, z, turn in ((799.2, -131.6, 0), (800.4, -132.2, 11), (801.4, -131.4, 25)))
    scene = f'(include "{MEADOW.with_name("world.inc").resolve()}")\n(sun (azimuth 180) (elevation 40) (color 1 0.83 0.58) (intensity 3.6) (ambient 0.34) (haze 0.000025))\n' \
            f"(wind (speed 0) (azimuth 115))\n(material plain (type diffuse) (rgb 0.6 0.6 0.6))\n{room}(obj-mesh shaft \"shaft.obj\")\n{shafts}(camera (at 800.3 422.2 -127) (target 800.3 422.2 -131))\n"
    return sorted(max(p) for p in capture(directory, scene, 300).getdata())


def test_shaft_in_the_dark(directory):
    # Faces narrower than a patch of the light field took a part of the open
    # sky's light. This looks at the faces against the room, whatever that shows.
    seen = dark_room(directory)
    middle, high = seen[len(seen) // 2], seen[len(seen) * 999 // 1000]
    print("shafts in a dark room: half of the pixels above %d, one in 1000 above %d, the brightest %d" % (middle, high, seen[-1]))
    assert high < middle + 6, "narrow faces under a roof take light from the open sky"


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
        for test in (test_shared_picture, test_emerald, test_night, test_far_out, test_mesh_under_roof, test_far_end_of_a_hall,
                     test_wall_between_rooms, test_shaft_in_the_dark, test_cloud_before_glass, test_cover_at_edge, test_traced_depth):
            test(Path(temp))
