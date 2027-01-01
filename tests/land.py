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
from unittest.mock import patch

from PIL import Image, ImageChops, ImageStat

from images import capture
import gpu
from live_splats import Viewer, difference
from places import planet

MEADOW = Path("scenes/planet/cornell-meadow.scene")
FRONT = "(camera (at 813 224.54 -130.6) (target 800 223.14 -130.35))"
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


def test_repeated_finish(directory):
    """Extra copies outside the view must not give a flat panel bark."""
    (directory / "panel.obj").write_text(
        "v -2 0 2\nv 2 0 2\nv 2 0 -2\nv -2 0 -2\nf 1 2 3 4\n")
    scene = f"""(include "{Path('scenes/planet/plants.inc').resolve()}")
(planet (seed 1) (cover 0) (air 0))
(wind (speed 0) (azimuth 0))
(sun (toward 0 1 .1) (intensity 2) (ambient .2) (haze .000025))
(material clay (type diffuse) (rgb .36 .18 .12))
(obj-mesh plate "panel.obj")
(instance plate (at 800 230 -130) clay)
(camera (at 800 233 -129.7) (target 800 230 -130))
"""
    extra = "".join(f"(instance plate (at {800+10*i} 230 -130) clay)\n" for i in range(1, 8))
    a, b = [capture(directory, source, 12) for source in (scene, scene + extra)]
    box = a.width//4, a.height//4, 3*a.width//4, 3*a.height//4
    a, b = a.crop(box), b.crop(box)
    mean = ImageStat.Stat(a).mean
    change = difference(a, b)
    print("repeated panel, mean RGB", mean, "change", change)
    assert mean[0] > mean[2] + 10, "camera missed the lit clay"
    assert change < 2, "copy count changed an authored finish"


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


def balls(directory, views):
    """The planet with continents from so many meters up through lenses of so many millimeters, looking down on its
    day side, with an exposure that stays. Yields the picture."""
    with Viewer(planet(directory, "continents")) as viewer:
        shot = directory / "ball.png"
        viewer.send("exposure", -1, False)
        for away, lens in views:
            viewer.send("lens", lens, 100, 0)
            viewer.send("goto", f"1-plates@29.3,28,{away:.0f},0,-90")
            last, end = None, time.monotonic() + 120
            while True:  # until no finer tiles come any more. The wind goes on
                time.sleep(2)
                picture = viewer.save(shot)
                with Image.open(shot) as saved:
                    there = float(saved.info["Place"].split(",")[2])
                assert abs(there / away - 1) < 1e-3, f"the camera is at {there:.0f} m instead of {away:.0f} m"
                if last is not None and max(ImageStat.Stat(ImageChops.difference(last, picture)).mean) < .5:
                    break
                assert time.monotonic() < end, "the picture does not come to rest"
                last = picture
            yield picture


def disc(picture, size=None, like=None):
    """The pixels well inside of the ball, whose middle is that of the picture. With a size, as so many in a row, and
    cut out as from another picture."""
    lit = (like or picture).convert("L").point(lambda v: 255 if v > 12 else 0).getbbox()
    side = min(lit[2] - lit[0], lit[3] - lit[1]) * .6 / 2
    x, y = picture.width / 2, picture.height / 2
    inside = picture.crop((round(x - side), round(y - side), max(round(x + side), round(x - side) + 1), max(round(y + side), round(y - side) + 1)))
    return list((inside.resize((size, size), Image.Resampling.BOX) if size else inside).getdata())


def test_terrain_pipelines(directory):
    """Use a projected pupil as well as the primary view on the same terrain."""
    source = directory / "terrain.scene"
    source.write_text(f'(include "{MEADOW.with_name("planet.scene").resolve()}")\n'
                      '(wind (speed 0) (azimuth 115))\n'
                      '(render (aperture 0.02) (focus-distance 500))\n')
    compare_pipelines(source, "terrain", [-1, 0, 2, 6, 9, 25, 26, 29, 30, 31, 35], 48)


def compare_pipelines(source, family, expected, frames):
    pictures = []
    for mode in ("1", "0"):
        image = source.with_name(f"{family}-{mode}.png")
        env = gpu.environment(RAY_TERRAIN_PIPELINES=mode, RAY_LOG_SHADER_TIMING="1", RAY_ONE_SHADER="0")
        run = subprocess.run([gpu.RAY, "--debug", "--scene", str(source), "--frames", str(frames),
                              "--screenshot", str(image)], env=env, stdout=subprocess.PIPE,
                             stderr=subprocess.STDOUT, text=True, timeout=240)
        gpu.check(run, image)
        passes = sorted(map(int, re.findall(rf"variant={family} pass=(-?\d+) .*result=0", run.stdout)))
        assert passes == (expected if mode == "1" else []), run.stdout
        with Image.open(image) as shot:
            pictures.append(shot.convert("RGB"))
    found = blocks(*pictures)
    mean = sum(found) / len(found)
    high = found[len(found) * 99 // 100]
    print(f"{family} pipelines, mean block difference {mean:.2f}, 99th percentile {high:.1f}")
    assert max(ImageStat.Stat(pictures[0]).mean) > 20, "empty terrain picture"
    assert mean < 1.5 and high < 10, "terrain and general shaders disagree"


def test_mixed_pipelines(directory):
    """CSG, mirror, glass and a placed mesh exercise all three primary partitions."""
    source = directory / "mixed.scene"
    source.write_text(meadow(directory, camera=FRONT) + "(render (aperture 0.01) (focus-distance 14))\n")
    compare_pipelines(source, "mixed", [-1, 0, 0, 0, 2, 6, 9, 13], 150)

    # A valid PLY file alone cannot prove that export rays ran. Pass 13
    # overwrites the requested distance with zero for a blocked probe and
    # packed RGBA otherwise. Both results must occur in this enclosed room.
    ply = directory / "mixed.ply"
    env = gpu.environment(RAY_TERRAIN_PIPELINES="1", RAY_ONE_SHADER="0", QT_SCALE_FACTOR="0.4")
    run = subprocess.run([gpu.RAY, "--debug", "--scene", str(source), "--frames", "60",
                          "--splat-out", str(ply), "--splat-views", "1"], env=env,
                         stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, timeout=240)
    gpu.check(run, ply)
    counts = re.search(r"Radiance: (\d+) probes, (\d+) occluded", run.stdout)
    assert counts and 0 < int(counts[2]) < int(counts[1]), run.stdout


def test_shared_picture(directory):
    # Three shaders draw one picture. A block that none of them draws stays
    # black, and one that the wrong one draws loses glass or light.
    views = {"front": FRONT,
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


def test_high_clouds_from_space(directory):
    # Thin clouds of ice are white from 12,700 km too. They lost their red and green
    # when the air between was taken for ozone, and stood there as violet specks. The
    # highest are those of the tropics, here at noon.
    scene = '(include "%s")\n(planet (weather fair))\n' % MEADOW.with_name("world.inc").resolve()
    scene += "(sun (azimuth 218) (elevation 31) (color 1.0 0.83 0.58) (intensity 3.6) (ambient 0.34) (radius 0.27) (haze 0.000025))\n"
    scene += "(wind (speed 0) (azimuth 115))\n(camera (at %s) (target 0 -6371000 0))\n"
    seen = capture(directory, scene % "-18629000 -6899000 -4181000", 60)
    ball = [p for p in seen.getdata() if max(p) > 30]
    violet = sum(b > g + 50 and r > g - 10 for r, g, b in ball)
    print("high clouds from space: %d of %d pixels of the planet are violet" % (violet, len(ball)))
    assert len(ball) > .1 * seen.width * seen.height, "the planet is not in the picture"
    assert violet < .0005 * len(ball), "the air colors the clouds"


def test_sea_from_space(directory):
    # Look into the sun's reflection over open water without clouds or air.
    # Coarse tiles make the sag between vertices larger than the height
    # tolerance that once broke the reflection into a grid of dots.
    scene = '(include "%s")\n' % MEADOW.with_name("plants.inc").resolve()
    scene += """(planet (seed 1) (landforms plates) (sea 0.95 water) (air 0))
(sun (direction -0.26 0.657 -0.707) (color 1 1 1) (intensity 3.6) (ambient 0.34) (radius 0.27))
(wind (speed 4) (azimuth 115))
(render (focal-length 55))
(camera (at -1200000 290000 405000) (target -1200000 -114000 0))
"""
    with patch.dict(os.environ, RAY_GROUND_FINE="0.5"):
        image = capture(directory, scene, 48).convert("L")
    w, h = image.size
    low, high = image.crop((w // 4, h // 4, 3 * w // 4, 3 * h // 4)).getextrema()
    print("centre of the sun's reflection on coarse sea tiles: %d to %d" % (low, high))
    assert high > 160, "the sun is missing from the water"
    assert high - low < 40, "the reflection breaks up between sea vertices"


def test_ground_from_space(directory):
    # An address goes out to a million kilometers. Two faults once showed on the
    # way: rays ended at 100,000 km, so the ball lost its seas and its land, and the
    # ground hid more and more of the clouds before it, which made the ball darker
    # and bluer. The exposure stays the same here.
    pictures = list(balls(directory, ((1e7, 30), (7.5e7, 60), (6e8, 480), (6e8, 30), (1e9, 30))))
    print("pictures of %d x %d pixels" % pictures[0].size)
    # From eight times as far through a lens eight times as long, it is the same
    # picture of the ground. Both places are so far away that the clouds come from
    # the coarsest tiles, which are chosen by the distance alone.
    near, far = pictures[1:3]
    found = [abs(p - q) for p, q in zip(*(sum(disc(i, 16, near), ()) for i in (near, far)))]
    print("from 600,000 km through a long lens: mean difference %.1f" % (sum(found) / len(found)))
    # The smaller the ball in the picture, the more each pixel holds. Its light stays.
    seen = []
    for name, picture in (("10,000", pictures[0]), ("75,000", pictures[1]), ("600,000", pictures[3]), ("1,000,000", pictures[4])):
        inside = disc(picture)
        mean = [sum(p[k] for p in inside) / len(inside) for k in range(3)]
        seen.append(((mean[2] - mean[0]) / sum(mean), sum(mean) / 3))
        print("from %s km: blue against red %.3f, brightness %.0f of %d pixels" % (name, *seen[-1], len(inside)))
    assert sum(found) / len(found) < 8, "the ground looks different from afar"
    assert all(-.03 < blue - seen[0][0] < .02 for blue, _ in seen[1:]), "the ball changes its color with the distance"
    assert all(bright > .9 * seen[0][1] for _, bright in seen[1:]), "the ball gets darker with the distance"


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
    # The largest one shimmers through a thin edge of the cloud, in about 210 pixels, whatever color the forest
    # behind has. Two equal pictures differ that much in up to 14. In the open a block would differ by more than 100.
    through = sum(max(p) > 8 for p in ImageChops.difference(clear, bare).getdata())
    print("cloud before glass: worst block %.1f, with and without crystals %.1f and %d pixels" % (found[-1], seen[-1], through))
    assert through > 100, "the crystals are not there"
    assert seen[-1] < 12, "no cloud stands before the crystals"
    assert found[-1] < 3, "glass that splits colors shows through a cloud"


def hall(camera, more=""):
    """Sunlight through an opening in the wall of a dark hall, high above the land."""
    walls = [((800, 599.5, -150), (9, .5, 21)), ((800, 624.5, -150), (9, .5, 21)), ((791.5, 612, -150), (.5, 12, 21)),
             ((808.5, 612, -150), (.5, 12, 21)), ((800, 612, -170.5), (8, 12, .5)), ((800, 606.3, -129.7), (8, 6.3, .3)),
             ((800, 622, -129.7), (8, 2, .3)), ((794.15, 616.3, -129.7), (2.15, 3.7, .3)), ((805.85, 616.3, -129.7), (2.15, 3.7, .3))]
    return (f'(include "{MEADOW.with_name("world.inc").resolve()}")\n(wind (speed 0) (azimuth 115))\n'
            "(sun (azimuth 0) (elevation 36) (color 1 0.93 0.84) (intensity 3.6) (ambient 0.34) (radius 0.27))\n"
            "(material stone (type diffuse) (rgb 0.55 0.52 0.46))\n" + more +
            "".join("(shape (box (at %g %g %g) (half %g %g %g)) stone)\n" % (*at, *half) for at, half in walls) +
            f"(camera {camera})\n(render (focal-length 24))\n")


def soft_edge(directory):
    """Dark dots in the edge of the light on the floor, 21 m from the sill."""
    # The edge runs across the picture, so a row of it has one brightness.
    picture = capture(directory, hall("(at 800.3 601.2 -146.4) (target 800.3 600 -146.7)"), 200).convert("L")
    w, h = picture.size
    rows = [sorted(row) for row in (picture.crop((w // 4, y, 3 * w // 4, y + 1)).tobytes() for y in range(h))]
    return sum(sum(v < row[len(row) // 2] - 16 for v in row) for row in rows), rows[0][w // 4], rows[-1][w // 4]


def small_shadow(directory):
    """The middle of the shadow of a ball that covers the middle of the sun, and the light beside it."""
    away = (0, 10 * math.sin(math.radians(36)), 10 * math.cos(math.radians(36)))
    ball = "(shape (sphere (at %g %g %g) (r 0.038)) stone)\n" % (800.3, 600 + away[1], -152 + away[2])
    picture = capture(directory, hall("(at 800.3 600.3 -151.93) (target 800.3 600 -152)", ball), 200).convert("L")
    w, h = picture.size
    middle, beside = (picture.crop((x - 5, h // 2 - 5, x + 5, h // 2 + 5)) for x in (w // 2, w // 2 - h * 2 // 5))
    return ImageStat.Stat(middle).mean[0], ImageStat.Stat(beside).mean[0]


def test_soft_shadows_of_shapes(directory):
    dots, *ends = soft_edge(directory)
    middle, beside = small_shadow(directory)
    print(f"edge of light: {dots} dark dots, from {ends[0]} to {ends[1]}; shadow of a ball: {middle:.0f} beside {beside:.0f}")
    assert abs(ends[0] - ends[1]) > 100, "the picture does not show the edge of the light"
    assert dots < 100, "places in the soft edge count as dark for certain" # 465 with rays spread evenly
    assert beside > 200 and middle < .8 * beside, "what covers only the middle of the sun casts no shadow"


def test_glass_in_the_open(directory):
    # The pass for glass that splits colors keeps them in the words that tell a
    # later pass of the sun. Colors left there lit the crystals from behind. The
    # cloud in the test above hides that.
    source = Path("scenes/planet/crystals.scene")
    shutil.copy(source.with_name("shard.obj"), directory)
    scene = source.read_text().replace('"world.inc"', '"%s"' % source.with_name("world.inc").resolve())
    scene = re.sub(r"\(viewpoint .*\)\n", "", scene) + "(wind (speed 0) (azimuth 115))\n"
    found = blocks(*(capture(directory, scene.replace("(dispersion 0.03)", "(dispersion %s)" % d), 80) for d in ("0", "0.0001")))
    high = found[len(found) * 99 // 100]
    print("glass in the open: mean %.2f, one in 100 above %.1f, worst %.1f" % (sum(found) / len(found), high, found[-1]))
    assert high < 5 and found[-1] < 8, "glass that splits colors has light of its own"


def test_sun_behind_cloud(directory):
    # A cloud lets a few in a thousand of the light by near its edge. The sun is
    # bright enough for that. It was pressed to white first, and lost there.
    source = Path("scenes/planet/weather-fair.scene")
    scene = source.read_text().replace('"world.inc"', '"%s"' % source.with_name("world.inc").resolve())
    scene = scene.replace('"sky/', f'"{source.parent.resolve()}/sky/')
    turn, up = (math.radians(float(k)) for k in re.search(r"azimuth ([\d.]+)\) \(elevation ([\d.]+)", scene).groups())
    sun = math.cos(up) * math.sin(turn), math.sin(up), math.cos(up) * math.cos(turn)
    scene += "(render (focal-length 200))\n(wind (speed 0) (azimuth 115))\n"
    seen = []
    # Cross the eastern edge of the prescribed fair-weather bank.
    for name, eye in (("open sky", (250, 700, 900)), ("behind the edge", (-55, 700, 900)), ("deep in the cloud", (-500, 700, 900))):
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


def test_sun_in_haze(directory):
    # A low sun is orange, and thick haze around it glows white. The disc lost
    # green and blue to fit the display, and came out darker than the glow.
    world = Path("scenes/planet/world.inc").resolve()
    eye = 0, 3000, 900  # above the hills, and next to no clouds
    for up in (2, 5, 10, 20):
        turn, lift = math.radians(218), math.radians(up)
        target = tuple(e + 1000 * k for e, k in zip(eye, (math.cos(lift) * math.sin(turn), math.sin(lift), math.cos(lift) * math.cos(turn))))
        picture = capture(directory, """(include "%s")
(planet (weather fair) (cover 0.05))
(sun (azimuth 218) (elevation %g) (color 1.0 0.83 0.58) (intensity 3.6) (ambient 0.34) (radius 0.27) (haze 0.0001))
(camera (at %g %g %g) (target %.3f %.3f %.3f))
(render (focal-length 200))
""" % (world, up, *eye, *target), 60)
        x, y, degree = picture.width // 2, picture.height // 2, picture.height * 200 / 24 * math.pi / 180
        disc, ring = [], []
        for j in range(-int(.6 * degree), int(.6 * degree) + 1):
            for i in range(-int(.6 * degree), int(.6 * degree) + 1):
                off = math.hypot(i, j) / degree
                if off < .23 or .33 < off < .5:
                    (disc if off < .23 else ring).append(picture.getpixel((x + i, y + j)))
        darkest = [min(p[k] for p in disc) for k in range(3)]
        beside = [sum(p[k] for p in ring) / len(ring) for k in range(3)]
        print("sun in haze, %d degrees up: darkest %s, its glow %.0f %.0f %.0f" % (up, darkest, *beside))
        assert all(d > b - 2 for d, b in zip(darkest, beside)), "the sun is darker than its own glow"


def test_traced_depth(directory):
    # The depth buffer drops splats that the comparison in splat_color.frag would
    # drop too, and no others: under trees, from orbit, in a storm with wide
    # clouds, and where rays hit nothing.
    world = MEADOW.with_name("world.inc").resolve()
    views = {name: MEADOW.with_name(f"{name}.scene").read_text().replace('"world.inc"', f'"{world}"')
             for name in ("forest", "orbit", "weather-storm")}
    views["weather-storm"] = views["weather-storm"].replace('"sky/', f'"{world.parent}/sky/')
    views["sky"] = re.sub(r"\(camera .*\)", "(camera (at 0 1200 40) (target -30 2200 -120))", views["forest"])
    for name, count in [(name, "1") for name in views] + [("forest", "planted")]:
        scene = directory / f"{name}.scene"
        scene.write_text(views[name])
        run = subprocess.run([gpu.RAY, "--scene", str(scene), "--debug", "--frames", "180", "--screenshot", str(directory / f"{name}.png")],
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


def test_control_reply(directory):
    """A host must see a whole reply even when terrain diagnostics share its pipe."""
    class Probe(Viewer):
        def start(self, scene):
            self.send("is-the-scene-there")
            super().start(scene)

    scene = directory / "control.scene"
    scene.write_text('(include "%s")\n' % MEADOW.with_name("forest.scene").resolve())
    with patch.dict(os.environ):
        os.environ.pop("RAY_LOG_FRAMES", None)
        with Probe(scene, RAY_LOG_LAND="1", QT_MESSAGE_PATTERN="%{message}") as viewer:
            viewer.wait(lambda: "land frame " in viewer.output() and "is-the-scene-there" in viewer.output())
            reply, = (line for line in viewer.output().splitlines() if "is-the-scene-there" in line)
            assert reply.startswith("Rejected scene command:"), reply


def test_trees_come_late(directory):
    # The view rests on bare ground for 40 frames, and the sun lights it. Rays
    # from that time must not count once the trees are there. In still air Ray
    # stops drawing, so what is wrong then stays wrong.
    scene = directory / "late.scene"
    scene.write_text(MEADOW.with_name("forest.scene").read_text()
                     .replace('"world.inc"', f'"{MEADOW.with_name("world.inc").resolve()}"') + "\n(wind (speed 0) (azimuth 115))\n")
    floors = []
    for more in ({"RAY_TREES_LATE": "40", "RAY_LAND_WAIT": "0"}, {"RAY_LAND_WAIT": "250000"}):
        with Viewer(scene, RAY_LOG_LAND="1", **more) as viewer:
            last, same = None, 0
            for _ in range(240):
                shot = viewer.save(directory / "late.png")
                same = same + 1 if last is not None and difference(last, shot) < .02 else 0
                last = shot
                if same == 8:
                    break
                time.sleep(1)
            assert same == 8, "the picture did not come to rest"
            late = viewer.output().count("tiles came late")
        assert bool(late) == (not floors), f"tiles came late in {late} frames"
        w, h = last.size
        floors.append(last.crop((int(.6 * w), int(.76 * h), int(.775 * w), int(.88 * h))))
    off = difference(*floors)
    print(f"forest floor where trees came late: {off:.1f} of 255 off")
    assert off < 2, "the floor remembers the sun from before the trees came"


def cover(picture, lens):
    """The light in a picture, by how much of the view each pixel sees."""
    focal, light = picture.height * lens / 24, 0
    for k, (r, g, b) in enumerate(picture.getdata()):
        if g:
            x, y = (k % picture.width + .5 - picture.width / 2) / focal, (k // picture.width + .5 - picture.height / 2) / focal
            light += g / (1 + x * x + y * y) ** 1.5
    return light


def toward_sun(view):
    """How much of the pattern below the sun runs along lines through it, and how much is left over."""
    gray = view.convert("L")
    small = gray.reduce(4)
    sky = list(gray.crop((0, 0, gray.width, gray.height // 5)).getdata())  # above the glow of the horizon
    y, x = divmod(sky.index(max(sky)), gray.width)
    x, y = x / 4, y / 4
    turns = [math.radians(85 + 40 * k / 60) for k in range(61)]
    lines = []
    for turn in turns:
        places = [small.height * (.45 + .4 * k / 59) for k in range(60)]
        lines.append([small.getpixel((int(x + r * math.cos(turn)), int(y + r * math.sin(turn)))) for r in places])
    # The haze changes slowly with the distance and to the sides. Shafts are what differs from that.
    across = [k / 30 - 1 for k in range(61)]
    middle = sum(x * x for x in across) / 61
    for k in range(60):
        column = [line[k] for line in lines]
        for shape in ([1] * 61, across, [x * x - middle for x in across]):
            part = sum(a * b for a, b in zip(column, shape)) / sum(b * b for b in shape)
            column = [a - part * b for a, b in zip(column, shape)]
        for line, value in zip(lines, column):
            line[k] = value
    means = [sum(line) / 60 for line in lines]
    along = (sum(m * m for m in means) / 61) ** .5
    rest = (sum((v - m) ** 2 for line, m in zip(lines, means) for v in line) / 3660) ** .5
    return along, rest


def shaft_view(directory, matte):
    scene = directory / ("shafts-matte.scene" if matte else "shafts.scene")
    # Hold the sea at the deep water color of planet.cpp to isolate the haze.
    surface = "(planet (ice 0.018 0.050 0.095))\n" if matte else ""
    scene.write_text('(include "%s")\n(wind (speed 0) (azimuth 115))\n' % Path("scenes/planet/continents.scene").resolve() + surface)
    with Viewer(scene, "--stats", "log", RAY_LOG_LAND="1") as viewer:
        viewer.send("goto", "1-plates@8.7606979,41.6627844,4873.18,314.47,-10.71")
        time.sleep(3)
        # Ray draws the map of cloud shadows again within 8 seconds as long as the
        # last one was begun with tiles missing. After 20 quiet ones it is complete.
        seen, quiet, end = 0, time.monotonic(), time.monotonic() + 300
        while time.monotonic() < quiet + 20:
            assert time.monotonic() < end, "the clouds and their shadows are not there"
            time.sleep(.5)
            text = viewer.output()
            maps, missing = text.count("land maps "), re.findall(r"^stats .* waiting (\d+)", text, re.M)
            if maps != seen or not missing or missing[-1] != "0":
                seen, quiet = maps, time.monotonic()
        assert seen, "Ray says nothing about its maps"
        return viewer.image(scene.with_suffix(".png"))


def test_shafts(directory):
    # The shadows of clouds in the haze run toward the sun. With one look at
    # the clouds every few kilometers they were puffs that moved with the eye.
    matte = shaft_view(directory, True)
    along, rest = toward_sun(matte)
    print("shafts below the sun: %.2f along lines through it, %.2f left over" % (along, rest))
    assert along > .8, "the haze shows no shadows of clouds"
    assert along > 1.3 * rest, "the shadows in the haze do not run toward the sun"
    # Sun glints between cloud shadows add a pattern of their own. The shafts
    # must still show, and the sea should gain light while the sky stays put.
    sea = shaft_view(directory, False)
    assert toward_sun(sea)[0] > .8, "the shafts disappear over open water"
    width, height = sea.size
    gain = ImageChops.subtract(sea.convert("L"), matte.convert("L"))
    water = ImageStat.Stat(gain.crop((0, 2 * height // 3, width, height))).mean[0]
    sky = (0, 0, width, height // 4)
    assert water > 2, "the sea shows no reflection"
    assert difference(sea.crop(sky), matte.crop(sky)) < 1, "the sea changes the sky"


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


def test_same_light_at_every_start(directory):
    # Trees get their numbers in the order in which their tiles arrive, and that
    # changes from start to start. More things in the scene move all numbers up,
    # which has the same effect every time. The light on merged leaves must not
    # follow the number. It shows best in the second frame, the first one with
    # shadows on them, before the rays of many frames are averaged.
    source = Path("scenes/planet/forest.scene")
    (directory / "speck.obj").write_text("v 0 0 0\nv 0 0 .01\nv 0 .01 0\nf 1 2 3\n")
    text = source.read_text().replace('"world.inc"', '"%s"' % source.with_name("world.inc").resolve())
    text += '(wind (speed 0) (azimuth 115))\n(obj-mesh speck "speck.obj")\n(material speck (type diffuse) (rgb 0.5 0.5 0.5))\n'
    shots = {"first": {}, "again": {}, "moved": {}}  # by the number of frames, as a window can draw one or two more than asked for
    for _ in range(8):
        for name, seen in shots.items():
            scene, output = directory / f"{name}.scene", directory / f"{name}.png"
            scene.write_text(text + "".join(f"(instance speck (at {k} -300 0) speck)\n" for k in range(4 if name == "moved" else 1)))  # below the ground
            run = subprocess.run([gpu.RAY, "--view", "--scene", str(scene), "--frames", "2", "--screenshot", str(output)],
                                 env=gpu.environment(QT_SCALE_FACTOR="0.6"), stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, timeout=300)
            gpu.check(run, output)
            with Image.open(output) as shot:
                seen[int(re.search(r"Frames: (\d+)", run.stdout)[1])] = shot.convert("RGB")
        both = set.intersection(*map(set, shots.values()))
        if both:
            break
    assert both, "no two starts draw the same number of frames"
    drawn = min(both)
    # Only the middle, where merged trees stand. Around it are ground and leaves
    # drawn as triangles, which differ from start to start by themselves, on an
    # RTX 4060 Ti by more than all that this test is about.
    # The limit: with the light tied to the number, the larger share is 24.1 or
    # more on that card and on AMD graphics. Without that tie it is 8.9 at most.
    wide, high = shots["first"][drawn].size
    shots = {name: seen[drawn].crop((wide // 5, high // 5, wide * 4 // 5, high * 3 // 5)) for name, seen in shots.items()}
    share = {name: 1000 * sum(max(p) > 8 for p in ImageChops.difference(shots["first"], shots[name]).getdata()) /
             (shots["first"].width * shots["first"].height) for name in ("again", "moved")}
    print("light at every start, after %d frames: %.1f of 1,000 pixels in the middle differ at a second start, %.1f with other numbers" % (drawn, share["again"], share["moved"]))
    assert max(share.values()) < 15, "the light on merged leaves depends on the number of their tree"


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as temp:
        for test in (test_terrain_pipelines, test_mixed_pipelines, test_shared_picture, test_emerald, test_night, test_far_out, test_ground_from_space,
                     test_high_clouds_from_space, test_sea_from_space, test_mesh_under_roof, test_repeated_finish,
                     test_cloud_before_glass, test_glass_in_the_open, test_sun_behind_cloud,
                     test_sun_in_haze, test_shafts, test_cover_at_edge, test_soft_shadows_of_shapes,
                     test_traced_depth, test_same_light_at_every_start, test_control_reply, test_trees_come_late):
            test(Path(temp))
