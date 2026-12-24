"""Vulkan checks for OBJ base-color images and texture sets. Run from the project root with Pillow."""
from pathlib import Path
import struct
import subprocess
import tempfile
import time

from PIL import Image, ImageStat

import gpu

# Quadrants of the test image, as (right half, top half).
COLORS = {(0, 1): (230, 40, 40), (1, 1): (40, 200, 60), (0, 0): (50, 70, 220), (1, 0): (220, 210, 60)}
KD = .5
# Texture coordinates at the left, bottom, right and top of the panel. They
# repeat, start below zero and differ per axis.
LEFT, BOTTOM, RIGHT, TOP = -.25, -.75, 1.75, .75


def linear(rgb):
    return [(c / 255) ** 2.2 for c in rgb]


def display(rgb, kd=KD):
    return [255 * (kd * c) ** (1 / 2.2) for c in rgb]


def coordinates(x, y):
    # The panel spans -1 to 1 in X and Y.
    return LEFT + (x + 1) / 2 * (RIGHT - LEFT), BOTTOM + (y + 1) / 2 * (TOP - BOTTOM)


def expected(x, y):
    u, v = coordinates(x, y)
    return display(linear(COLORS[int(u % 1 >= .5), int(v % 1 >= .5)]))


def write_panel(directory, statement, kd=(KD, KD, KD)):
    quarters = Image.new("RGB", (8, 8))
    for (right, top), color in COLORS.items():
        quarters.paste(color, (4 * right, 4 * (1 - top), 4 * right + 4, 4 * (1 - top) + 4))
    (directory / "images").mkdir(exist_ok=True)
    quarters.save(directory / "images" / "four quarters.png")
    Image.new("RGB", (3, 5), (230, 30, 30)).save(directory / "images" / "red.png")
    (directory / "panel.mtl").write_text(f"newmtl panel\n\tKd {kd[0]} {kd[1]} {kd[2]}\n\t{statement}\n")
    (directory / "panel.obj").write_text(
        "mtllib panel.mtl\nv -2 -2 0\nv 2 -2 0\nv 2 2 0\nv -2 2 0\n"
        f"vt {LEFT} {BOTTOM}\nvt {RIGHT} {BOTTOM}\nvt {RIGHT} {TOP}\nvt {LEFT} {TOP}\n"
        "usemtl panel\nf 1/1 2/2 3/3 4/4\n")


def run(directory, scene, output, frames=60, **env):
    source = directory / "panel.scene"
    source.write_text(scene)
    output.unlink(missing_ok=True)
    env = gpu.environment(**env)
    option = "--splat-out" if output.suffix == ".ply" else "--screenshot"
    result = subprocess.run(["./build/ray", "--debug", "--scene", str(source), "--frames", str(frames),
                             option, str(output)], stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                            env=env, text=True, timeout=180)
    gpu.check(result, output)
    return result.stdout


# Even light from every direction, so a surface shows its own color. One unit
# at distance 4 covers a quarter of the image height.
EVEN = """(physics off)
(background 0 0 0)
(sun (intensity 0) (ambient 1))
(render (focal-length 24))
(obj-mesh panel "panel.obj")
"""
FRONT = EVEN + "(camera (at 0 0 4) (target 0 0 0))\n(instance panel (at 0 0 0) (scale 0.5) file-materials)\n"
MAP = "map_Kd -s 1 1 1 -clamp off images\\four quarters.png  "


def pixel(frame, x, y, scale=1.):
    w, h = frame.size
    return frame.getpixel((round(w / 2 + x * scale * h / 4 - .5), round(h / 2 - y * scale * h / 4 - .5)))


def near(actual, wanted, tolerance, where):
    assert all(abs(a - b) <= tolerance for a, b in zip(actual, wanted)), (where, actual, wanted)


# Points in every quadrant the panel repeats, on both sides of the diagonal
# between its triangles.
POINTS = [(x, y) for x in (-.875, -.5, 0., .5, .875) for y in (-.84, -.33, .33, .84)]


def test_orientation(directory):
    write_panel(directory, MAP)
    run(directory, FRONT, directory / "panel.png")
    with Image.open(directory / "panel.png") as image:
        frame = image.convert("RGB")
    for x, y in POINTS:
        near(pixel(frame, x, y), expected(x, y), 3, (x, y))
    # u = 1 at x = 0.25 joins two copies: half the right edge of the image
    # and half its left edge, mixed before the display curve.
    for y in (-.84, -.33, .33, .84):
        top = int(coordinates(0, y)[1] % 1 >= .5)
        mixed = [(a + b) / 2 for a, b in zip(linear(COLORS[1, top]), linear(COLORS[0, top]))]
        between = [(a + b) / 2 for a, b in zip(pixel(frame, .249, y), pixel(frame, .251, y))]
        near(between, display(mixed), 10, ("seam", y))
    print("orientation, wrapping and filtering match at", len(POINTS) + 4, "points")


def test_mirror(directory):
    # Look away from the panel into a mirror too small to dim it.
    write_panel(directory, MAP)
    scene = EVEN + """
    (camera (at 0 0 1) (target 0 0 0))
    (material mirror (type metal) (rgb 1 1 1) (roughness 0))
    (shape (box (at 0 0 -0.1) (half 0.3 0.3 0.1)) mirror)
    (instance panel (at 0 0 3) (scale 0.5) file-materials)
    """
    run(directory, scene, directory / "mirror.png")
    with Image.open(directory / "mirror.png") as image:
        frame = image.convert("RGB")
    # The light travels 1 + 3 units, and X is the same on both sides.
    for x, y in POINTS:
        near(pixel(frame, x, y), expected(x, y), 4, ("mirror", x, y))
    print("reflected colors match at", len(POINTS), "points")


def test_far(directory):
    # Every pixel sees many squares of a fine pattern, straight and in a mirror.
    # It has to show their mean light, without a grain of its own.
    write_panel(directory, "map_Kd images/fine.png", (1, 1, 1))
    fine = Image.new("RGB", (64, 64), (60, 60, 60))
    for y in range(64):
        for x in range(y % 2, 64, 2):
            fine.putpixel((x, y), (250, 250, 250))
    fine.save(directory / "images" / "fine.png")
    wanted = display([(a + b) / 2 for a, b in zip(linear((60,) * 3), linear((250,) * 3))], 1)
    mirror = """(material mirror (type metal) (rgb 1 1 1) (roughness 0))
(shape (box (at 0 0 -0.1) (half 3 3 0.1)) mirror)
"""
    for name, view in (("straight", "(camera (at 0 0 40) (target 0 0 0))\n(instance panel (at 0 0 0) (scale 0.5) file-materials)\n"),
                       ("mirror", mirror + "(camera (at 0 0 10) (target 0 0 0))\n(instance panel (at 0 0 30) (scale 0.5) file-materials)\n")):
        run(directory, EVEN + view, directory / "far.png")
        with Image.open(directory / "far.png") as image:
            frame = image.convert("RGB")
        w, h = frame.size
        box = frame.crop((round(w/2 - .015*h), round(h/2 - .015*h), round(w/2 + .015*h), round(h/2 + .015*h)))
        stat = ImageStat.Stat(box)
        print("a fine pattern far away,", name, stat.mean, "wanted", wanted, "grain", max(stat.stddev))
        near(stat.mean, wanted, 3, name)
        assert max(stat.stddev) < 2, "a far pattern shows grain"


def srgb(rgb):
    return [c / 255 / 12.92 if c <= 10 else ((c / 255 + .055) / 1.055) ** 2.4 for c in rgb]


def write_set(directory, color=None, height=None, rough=None):
    for name, image in (("color", color), ("height", height), ("rough", rough)):
        if image:
            image.save(directory / f"small-{name}.png")


def test_set(directory):
    # One copy of the quarters covers two units from the origin, on a wall that
    # faces the camera and on one that faces away and shows in a mirror.
    quarters = Image.new("RGB", (64, 64))
    for (right, top), color in COLORS.items():
        quarters.paste(color, (32 * right, 32 * (1 - top), 32 * right + 32, 32 * (1 - top) + 32))
    write_set(directory, quarters)
    mean = [sum(srgb(c)[k] for c in COLORS.values()) / 4 for k in range(3)]
    wall = "(shape (box (at 0 0 {z}) (half 3 3 0.1)) wall)\n"
    material = '(material wall (type diffuse) {rgb} (surface "small" (repeat 2)))\n'
    even = EVEN.replace('(obj-mesh panel "panel.obj")\n', "")
    mirror = "(camera (at 0 0 1) (target 0 0 0))\n(material mirror (type metal) (rgb 1 1 1) (roughness 0))\n" \
             "(shape (box (at 0 0 -0.1) (half 0.3 0.3 0.1)) mirror)\n"
    front = "(camera (at 0 0 4) (target 0 0 0))\n"
    for name, rgb, view, side, times in (("own colors", "", front + wall.format(z=-.1), 1, 1),
                                         ("half as bright", "(rgb %f %f %f)" % tuple(m / 2 for m in mean), front + wall.format(z=-.1), 1, .5),
                                         ("mirror", "", mirror + wall.format(z=3.1), -1, 1)):
        log = run(directory, even + material.format(rgb=rgb) + view, directory / "set.png")
        assert "small-height.png" in log and "small-rough.png" in log, "no warning about missing maps"
        with Image.open(directory / "set.png") as image:
            frame = image.convert("RGB")
        for x in (-.8, -.3, .3, .8):
            for y in (-.8, -.3, .3, .8):
                # A viewer before the far wall has +x on the left.
                u, v = side * x / 2 % 1, y / 2 % 1
                near(pixel(frame, x, y), display(srgb(COLORS[int(u >= .5), int(v >= .5)]), times), 5, (name, x, y))
    (directory / "small-color.png").unlink()
    log = run(directory, even + material.format(rgb="(rgb 0.2 0.4 0.6)") + front + wall.format(z=-.1), directory / "set.png")
    assert "small-color.png" in log, "no warning about a missing color"
    with Image.open(directory / "set.png") as image:
        near(pixel(image.convert("RGB"), .1, .2), display((.2, .4, .6), 1), 3, "a missing set")
    print("texture sets lie where they should, tinted, mirrored and missing")


def test_relief(directory):
    # Ridges along y, one in two units, 0.3 high. The sun stands to the right,
    # so their right sides are brighter by the angle, near and far.
    ridge = Image.new("I;16", (64, 64))
    for x in range(64):
        for y in range(64):
            ridge.putpixel((x, y), round(65535 * (1 - abs((x + .5) / 32 - 1))))
    write_set(directory, Image.new("RGB", (64, 64), (150, 150, 150)), ridge, Image.new("L", (64, 64), 255))
    scene = """(physics off)
(background 0 0 0)
(sun (azimuth 60) (elevation 10) (intensity 1) (ambient 0))
(render (focal-length 24))
(material wall (type diffuse) (rgb 0.3 0.3 0.3) (surface "small" (repeat 2) (depth 0.3)))
(shape (box (at 0 0 -0.1) (half 40 40 0.1)) wall)
"""
    run(directory, scene + "(camera (at 0 0 4) (target 0 0 0))\n", directory / "relief.png")
    with Image.open(directory / "relief.png") as image:
        frame = image.convert("RGB")
    left, right = ((pixel(frame, x, .1)[1] / 255) ** 2.2 for x in (.5, 1.5))
    print("the left side of a ridge %.4f, the right side %.4f" % (left, right))
    assert 2.6 < right / left < 3.8, "a ridge does not face both ways" # 0.716 to 0.226 without the glint
    # Ridges as steep but finer than a pixel leave the wall as bright as both
    # sides together.
    fine = scene.replace("(half 40 40 0.1)", "(half 900 900 0.1)").replace("(repeat 2) (depth 0.3)", "(repeat 0.2) (depth 0.03)")
    run(directory, fine + "(camera (at 0 0 900) (target 0 0 0))\n", directory / "far.png")
    with Image.open(directory / "far.png") as image:
        frame = image.convert("RGB")
    w, h = frame.size
    box = frame.crop((round(w/2 - .1*h), round(h/2 - .1*h), round(w/2 + .1*h), round(h/2 + .1*h)))
    far, grain = (ImageStat.Stat(box).mean[1] / 255) ** 2.2, ImageStat.Stat(box).stddev[1]
    print("from far away %.4f, grain %.2f" % (far, grain))
    assert abs(far / ((left + right) / 2) - 1) < .1 and grain < 2, "ridges change their brightness with distance"


def test_missing(directory):
    write_panel(directory, "map_Kd images/absent.png")
    log = run(directory, FRONT, directory / "missing.png")
    assert "absent.png" in log and "material color" in log, log
    with Image.open(directory / "missing.png") as image:
        near(pixel(image.convert("RGB"), .1, .2), display((1, 1, 1)), 2, "missing image")
    print("a missing image leaves the material color")


def test_bounce(directory):
    # A lit panel stands on a white block. RAY_FIELD_BOUNCE shows only bounced
    # light, so the block takes the color of the panel's image. The same color
    # in Kd must look alike.
    scene = """(physics off)
    (background 0 0 0)
    (sun (intensity 0) (ambient 0))
    (render (focal-length 24))
    (light (at 0.4 0 2) (rgb 1 1 1) (intensity 6))
    (obj-mesh panel "panel.obj")
    (material white (rgb 0.9 0.9 0.9))
    (shape (box (at 0 -1.1 0.6) (half 1.2 0.1 1.2)) white)
    (camera (at 0 1.5 4) (target 0 -0.8 0.5))
    (instance panel (at 0 0 -0.5) (scale 0.5) file-materials)
    """
    red = linear((230, 30, 30))
    tint = {}
    for name, statement, kd in (("image", "map_Kd images/red.png", (1, 1, 1)), ("color", "", red),
                                ("white", "", (1, 1, 1))):
        write_panel(directory, statement, kd)
        run(directory, scene, directory / f"bounce-{name}.png", 200, RAY_FIELD_BOUNCE="1")
        with Image.open(directory / f"bounce-{name}.png") as image:
            frame = image.convert("RGB")
        w, h = frame.size
        box = frame.crop((round(w/2 - .08*h), round(.52*h), round(w/2 + .08*h), round(.58*h)))
        tint[name] = ImageStat.Stat(box).mean
    print("bounced light from image, equal Kd and white", tint)
    near(tint["image"], tint["color"], 4, "bounce")
    assert tint["image"][0] - tint["image"][1] > 30 > abs(tint["white"][0] - tint["white"][1]) + 25


BOUNCE = """(physics off)
(background 0 0 0)
(sun (intensity 0) (ambient 0))
(render (focal-length 24))
(light (at 0.4 0 2) (rgb 1 1 1) (intensity 6))
(obj-mesh panel "panel.obj")
(material white (rgb 0.9 0.9 0.9))
"""


def patch(path, left, top, right, bottom):
    # Mean color of a box, in image heights from the center of the top edge.
    with Image.open(path) as image:
        w, h = image.size
        box = (w/2 + left*h, top*h, w/2 + right*h, bottom*h)
        return ImageStat.Stat(image.convert("RGB").crop([round(v) for v in box])).mean


def wait(ray, directory, pattern):
    deadline = time.monotonic() + 60
    while not (found := list(directory.glob(pattern))):
        assert ray.poll() is None and time.monotonic() < deadline, "no screenshot"
        time.sleep(.05)
    time.sleep(.3)
    return found[0]


def test_moved(directory):
    # Move the lit panel away after its light has settled on the block.
    write_panel(directory, "", linear((230, 30, 30)))
    source, first = directory / "moved.scene", directory / "moved.png"
    source.write_text(BOUNCE + """(shape (box (at 0 -1.1 0.6) (half 1.2 0.1 1.2)) white)
(camera (at 0 1.5 4) (target 0 -0.8 0.5))
(instance panel (at 0 0 -0.5) (scale 0.5) file-materials)
""")
    command = [str(Path("build/ray").resolve()), "--scene", str(source), "--no-exit", "--control-stdin",
               "--frames", "200", "--screenshot", str(first)]
    with subprocess.Popen(command, cwd=directory, stdin=subprocess.PIPE, text=True,
                          env=gpu.environment(RAY_FIELD_BOUNCE="1")) as ray:
        try:
            before = patch(wait(ray, directory, first.name), -.08, .52, .08, .58)
            print('["move",0,0,50,0]', file=ray.stdin, flush=True)
            time.sleep(2)
            print('["screenshot"]', file=ray.stdin, flush=True)
            after = patch(wait(ray, directory, "raytrace_*.png"), -.08, .52, .08, .58)
        finally:
            ray.terminate()
    print("bounced light before and after the panel moves away", before, after)
    assert before[0] > 100 and max(after) < 5, "a moved mesh left its light behind"


def test_buried(directory):
    # A red panel under the floor must not color the white wall above it.
    write_panel(directory, "", linear((230, 30, 30)))
    run(directory, BOUNCE + """(material ground (rgb 0.5 0.5 0.5))
(floor (y -1) ground)
(shape (box (at 0 0 -1) (half 2 1 0.1)) white)
(camera (at 0 0.5 4) (target 0 0 -1))
(instance panel (at 0 -1.3 1) (scale 1.5) (rotate -90 0 0) file-materials)
""", directory / "buried.png", 200, RAY_FIELD_BOUNCE="1")
    wall = patch(directory / "buried.png", -.1, .5, .1, .6)
    print("wall above a buried panel", wall)
    assert wall[1] > 20 and wall[0] - wall[1] < 3, "light came through the floor"


def test_cutout(directory):
    # The left half of the panel is cut away. The wall behind it must show
    # there. The panel's shadow falls below it, and only the right half casts one.
    write_panel(directory, "map_Kd images/red.png\n\tmap_d images/half.png", (1, 1, 1))
    obj = (directory / "panel.obj").read_text()
    for old, new in ((LEFT, 0), (RIGHT, 1)):
        obj = obj.replace(f"vt {old} ", f"vt {new} ")
    (directory / "panel.obj").write_text(obj)
    half = Image.new("L", (64, 64), 0)
    half.paste(255, (32, 0, 64, 64))
    alpha = Image.new("RGBA", half.size, (255, 255, 255, 0))
    alpha.putalpha(half)
    scene = """(physics off)
(background 0 0 0)
(sun (intensity 0) (ambient 0))
(render (focal-length 24))
(light (at 0 30 30) (rgb 1 1 1) (intensity 1800))
(material wall (rgb 0.2 0.8 0.2))
(material plain (rgb 0.8 0.1 0.1))
(obj-mesh panel "panel.obj")
(shape (box (at 0 0 -1) (half 4 4 0.1)) wall)
(camera (at 0 0 4) (target 0 0 0))
(instance panel (at 0 0 0) (scale 0.5) file-materials)
"""
    small = Image.new("RGBA", (2, 2), (230, 30, 30, 0))  # its own alpha means nothing
    large = Image.new("RGB", (3, 5), (230, 30, 30))
    whole = scene.replace("(scale 0.5) file-materials", "(scale 0.5) plain") + \
        "(instance panel (at 0 0 30) (scale 0.5) file-materials)\n"
    # Brightness, alpha, brightness in an opaque RGBA file, a mask larger than
    # its color image, and an instance whose own material has no mask.
    for name, mask, color, text in (("gray", half, large, scene), ("alpha", alpha, large, scene),
                                    ("opaque alpha", half.convert("RGBA"), large, scene),
                                    ("small color", half, small, scene), ("own material", half, large, whole)):
        mask.save(directory / "images" / "half.png")
        color.save(directory / "images" / "red.png")
        run(directory, text, directory / "cutout.png", 120)
        with Image.open(directory / "cutout.png") as image:
            frame = image.convert("RGB")
        w, h = frame.size
        pixel = lambda x, y: frame.getpixel((round(w/2 + x*h), round(h/2 + y*h)))
        hole, solid, lit, shadow = pixel(-.12, 0), pixel(.12, 0), pixel(-.12, .3), pixel(.12, .3)
        print(name, "mask: hole", hole, "panel", solid, "wall below the hole", lit, "and below the panel", shadow)
        assert solid[0] > 1.5*solid[1], "the mask removed the solid half"
        if text is whole:
            assert hole[0] > 1.5*hole[1], "a mask cut a material that has none"
            continue
        assert hole[1] > 1.5*hole[0] and hole[1] > 60, "the hole does not show the wall"
        assert lit[1] > 1.5*shadow[1], "light does not pass through the hole"


def bright(path):
    with Image.open(path) as image:
        gray = list(image.convert("L").getdata())
    return sum(v > 20 for v in gray) / len(gray)


def test_settled_edges(directory):
    # No light enters this box, but a patch counts as ambient until it is
    # measured. Subpixel samples from that time must not stay on the pattern.
    # A pending capture keeps Ray drawing, so also look at a view that was
    # left alone until it went idle.
    write_panel(directory, "map_Kd images/fine.png", (1, 1, 1))
    fine = Image.new("RGB", (64, 64), (60, 60, 60))
    for y in range(64):
        for x in range(y % 2, 64, 2):
            fine.putpixel((x, y), (250, 250, 250))
    fine.save(directory / "images" / "fine.png")
    walls = "".join(f"(shape (box (at {x} {y} {z}) (half {a} {b} {c})) white)\n" for x, y, z, a, b, c in (
        (0, 0, -3.1, 3.2, 3.2, .1), (0, 0, 3.1, 3.2, 3.2, .1), (-3.1, 0, 0, .1, 3.2, 3.2),
        (3.1, 0, 0, .1, 3.2, 3.2), (0, -3.1, 0, 3.2, .1, 3.2), (0, 3.1, 0, 3.2, .1, 3.2)))
    run(directory, EVEN + "(material white (rgb 0.9 0.9 0.9))\n" + walls +
        "(camera (at 0 0 2.5) (target 0 0 0))\n(instance panel (at 0 0 -1) (scale 0.5) file-materials)\n",
        directory / "dark.png", 600)
    first = directory / "early.png"
    command = [str(Path("build/ray").resolve()), "--scene", str(directory / "panel.scene"), "--no-exit",
               "--control-stdin", "--frames", "2", "--screenshot", str(first)]
    with subprocess.Popen(command, cwd=directory, stdin=subprocess.PIPE, text=True, env=gpu.environment()) as ray:
        try:
            wait(ray, directory, first.name)
            time.sleep(20)
            print('["screenshot"]', file=ray.stdin, flush=True)
            idle = bright(wait(ray, directory, "raytrace_*.png"))
        finally:
            ray.terminate()
    captured = bright(directory / "dark.png")
    print("pixels that keep early light: %.2f%% in a capture, %.2f%% when idle" % (100 * captured, 100 * idle))
    assert max(captured, idle) < .01, "antialiasing kept light from before the field settled"


def test_baked(directory):
    write_panel(directory, MAP)
    run(directory, FRONT, directory / "panel.ply")
    header, data = (directory / "panel.ply").read_bytes().split(b"end_header\n", 1)
    names = [line.split()[-1].decode() for line in header.splitlines() if line.startswith(b"property")]
    at = [names.index(n) for n in ("x", "y", "z", "f_dc_0", "f_dc_1", "f_dc_2")]
    checked = 0
    for row in struct.iter_unpack(f"<{len(names)}f", data):
        x, y, z, *color = (row[i] for i in at)
        u, v = coordinates(x, y)
        # Skip the sky and samples on the soft edge between two colors.
        if abs(z) > .01 or max(abs(x), abs(y)) > 1 or min(abs((2*c + .5) % 1 - .5) for c in (u, v)) < .15:
            continue
        near([255 * (.5 + .28209479 * c) for c in color], expected(x, y), 3, ("baked", x, y))
        checked += 1
    assert checked > 500, checked
    print("baked colors match at", checked, "Gaussians")


if __name__ == "__main__":
    # Each test waits for its own screenshots, so none may see another's.
    for test in (test_orientation, test_mirror, test_far, test_set, test_relief, test_missing, test_bounce, test_moved, test_buried,
                 test_settled_edges, test_cutout, test_baked):
        with tempfile.TemporaryDirectory() as temp:
            test(Path(temp))
