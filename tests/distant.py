"""GPU test of the balls and lights beyond the planet. Run from the project root with Pillow.

All bodies and lights here are invented. What a pixel should show is worked out
here again from the numbers in the scene, without any code of Ray."""
from pathlib import Path
import colorsys
import math
import re
import tempfile
import time

from PIL import Image, ImageChops, ImageStat

from live_splats import Viewer

RADIUS = 6371000
START = (-803315, 4401634, 4535646)  # Planet::start, below which the scene has its origin
FILM = .8  # height of the film over the focal length
SUN = "(sun (azimuth {}) (elevation {}) (color 1 1 1) (intensity 3.6) (ambient 0.34) (radius 0.27) (haze 0.000025))\n"


def add(a, b, by=1):
    return tuple(x + by * y for x, y in zip(a, b))


def dot(a, b):
    return sum(x * y for x, y in zip(a, b))


def cross(a, b):
    return a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]


def unit(a):
    return tuple(x / math.sqrt(dot(a, a)) for x in a)


UP = unit(START)
EAST = unit(cross((0, 1, 0), UP))
SOUTH = cross(EAST, UP)


def turned(v):
    """A direction of the scene along the axes of the planet."""
    return tuple(v[0] * e + v[1] * u + v[2] * s for e, u, s in zip(EAST, UP, SOUTH))


def way(azimuth, elevation):
    """In the scene, from +z toward +x as for the sun."""
    a, e = math.radians(azimuth), math.radians(elevation)
    return math.sin(a) * math.cos(e), math.sin(e), math.cos(a) * math.cos(e)


class View:
    """A camera in the scene, and where its rays go."""

    def __init__(self, at, forward):
        self.at, self.forward = at, unit(forward)
        self.right = unit(cross(self.forward, (0, 1, 0)))
        self.down = cross(self.forward, self.right)
        self.world = add(tuple(RADIUS * u for u in UP), turned(at))

    def text(self):
        target = add(self.at, self.forward, 1000 + math.sqrt(dot(self.at, self.at)))
        return "(camera (at {:.6f} {:.6f} {:.6f}) (target {:.6f} {:.6f} {:.6f}))\n".format(*self.at, *target)

    def ray(self, size, x, y):
        a, b = (x - size[0] / 2) * FILM / size[1], (y - size[1] / 2) * FILM / size[1]
        return unit(add(add(self.forward, self.right, a), self.down, b))

    def pixel(self, size, d):
        ahead = dot(d, self.forward)
        return size[0] / 2 + dot(d, self.right) / ahead * size[1] / FILM, size[1] / 2 + dot(d, self.down) / ahead * size[1] / FILM


def scene(folder, name, view, sun, more=""):
    world = Path("scenes/planet/world.inc").resolve()
    path = folder / f"{name}.scene"
    path.write_text(f'(include "{world}")\n' + SUN.format(*sun) + view.text() + "(wind (speed 0) (azimuth 115))\n" + more)
    return path


def settled(viewer, path):
    """The view with all tiles there, however busy the machine is. The viewer needs --stats log."""
    def complete():
        # Views of space or of bare ground have no forest, which gpu.land_complete() asks for.
        told = re.findall(r"^stats .* waiting (\d+) busy (\d+)", viewer.output(), re.M)
        return len(told) > 2 and all(pair == ("0", "0") for pair in told[-3:])

    viewer.wait(complete, 300)
    return viewer.image(path)


def body(name, at, radius, more=""):
    return "(distant {} (at {:.3f} {:.3f} {:.3f}) (r {:.3f}) {})\n".format(name, *at, radius, more)


def linear(v):
    """Light of a display color below the part of the curve that presses it together."""
    return (v / 255) ** 2.2


HUES = {(-180, -90): (.2, .3, 1), (-90, 0): (.2, 1, .3), (0, 90): (1, .2, .2), (90, 180): (1, .9, .2)}


def globe(path):
    """A color for each quarter by longitude, and the south half as dark."""
    image = Image.new("RGB", (720, 360))
    for (first, last), color in HUES.items():
        for south in (False, True):
            image.paste(tuple(round(255 * c ** (1 / 2.2) * (.7 if south else 1)) for c in color),
                        (2 * (first + 180), 180 * south, 2 * (last + 180), 180 * south + 180))
    image.save(path)


def test_ball(folder):
    # Far out, where no air is in the way, straight away from the planet.
    globe(folder / "globe.png")
    view = View((0, 6e6, 0), way(20, 60))
    toward, far, radius = turned(way(23, 62)), 3e7, 2e6
    # A star of its own lights it from the side, so one part of it is dark. The
    # sun of the scene stands elsewhere.
    sun, star = (-60, 30), (100, 30)
    middle = add(view.world, toward, far)
    ball = body("ball", middle, radius, '(picture "globe.png") (light (toward {} {} {}) (strength 2))'.format(*turned(way(*star))))
    with Viewer(scene(folder, "ball", view, sun, ball), "--stats", "log") as viewer:
        viewer.send("exposure", "fixed", -3.5)
        time.sleep(3)
        shot = viewer.save(folder / "ball.png")
    size, light = shot.size, turned(way(*star))
    seen, wrong, dark = 0, [], 0
    cx, cy = view.pixel(size, way(23, 62))
    reach = 1.3 * radius / far * size[1] / FILM
    for y in range(round(cy - reach), round(cy + reach)):
        for x in range(round(cx - reach), round(cx + reach)):
            d = turned(view.ray(size, x + .5, y + .5))
            off = add(view.world, middle, -1)
            b = dot(off, d)
            inside = b * b - dot(off, off) + radius * radius
            shown = shot.getpixel((x, y))
            edge = abs(math.sqrt(max(0, dot(off, off) - b * b)) - radius) / (far * FILM / size[1])
            if edge < 2:
                continue
            if inside < 0:
                assert max(shown) < 8, f"light beside the ball at {x}, {y}: {shown}"
                continue
            n = unit(add(off, d, -b - math.sqrt(inside)))
            lit = dot(n, light)
            if lit < -.02:
                dark += 1
                assert max(shown) < 8, f"the far side of the ball is lit at {x}, {y}: {shown}"
            if lit < .15:
                continue
            latitude, longitude = math.degrees(math.asin(n[1])), math.degrees(math.atan2(n[0], n[2]))
            if min(abs(longitude - k) for k in (-180, -90, 0, 90, 180)) < 4 or abs(latitude) < 4 or abs(latitude) > 80:
                continue
            color = next(c for (first, last), c in HUES.items() if first <= longitude < last)
            hue = colorsys.rgb_to_hsv(*color)[0]
            found = colorsys.rgb_to_hsv(*(linear(v) for v in shown))[0]
            seen += 1
            wrong.append(abs((found - hue + .5) % 1 - .5) > .04)
    print(f"ball: {seen} lit pixels, {sum(wrong)} of the wrong color, {dark} dark ones")
    whole = math.pi * (radius / far * size[1] / FILM) ** 2  # its pixels, whatever the size of the window
    assert whole > 1000 and seen > .05 * whole and dark > .4 * whole, "the test sees too little of the ball"
    assert sum(wrong) < .01 * seen, "the picture does not lie on the ball as its longitudes say"


def test_behind_planet(folder):
    # Half of a ball stands behind the edge of the planet, seen from 1,000 km.
    high = 1e6
    dip = math.degrees(math.acos(RADIUS / (RADIUS + high)))
    view, sun = View((0, high, 0), way(0, 2 - dip)), (0, 50)
    toward, far, radius = turned(way(0, -dip)), 5e7, 3e6
    shots = {}
    for name, more in (("bare", ""), ("ball", body("ball", add(view.world, toward, far), radius))):
        with Viewer(scene(folder, name, view, sun, more), "--stats", "log") as viewer:
            viewer.send("exposure", "fixed", -1)
            shots[name] = settled(viewer, folder / f"{name}.png")
    size = shots["bare"].size
    behind = above = 0
    change = ImageChops.difference(*shots.values())
    for y in range(0, size[1], 2):
        for x in range(size[0] // 4, size[0] * 3 // 4, 2):
            d = turned(view.ray(size, x + .5, y + .5))
            if dot(d, toward) < math.cos(math.asin(radius / far) * .9):
                continue
            b = dot(view.world, d)
            deep = b * b - dot(view.world, view.world)
            more = max(change.getpixel((x, y)))
            if b < 0 and deep + (RADIUS - 5000) ** 2 > 0:
                behind += 1
                assert more < 40, f"the ball shows through the planet at {x}, {y}: {more}"
            elif deep + (RADIUS + 60000) ** 2 < 0:
                above += 1
                assert more > 40, f"the ball is missing above the edge at {x}, {y}: {more}"
    print(f"behind the planet: {behind} pixels of it hide the ball, {above} show it")
    looked = math.pi * (radius / far * size[1] / FILM) ** 2 / 4  # places on the ball, whatever the size of the window
    assert looked > 300 and behind > .1 * looked and above > .1 * looked, "the test sees too little of the ball"


def test_behind_hills(folder):
    # A large ball low in the south, partly behind the mountains. By day the colors
    # tell land from sky, and by night nothing but the ball gives light.
    view = View((0, 500, 900), way(0, 10))
    ball = body("ball", add(view.world, turned(way(0, 4)), 1e8), 1.6e7)
    # Low banks can obscure the entire opening above this ridge. Keep
    # the high layer so the night view still exercises atmospheric light.
    few = "(planet (weather wisps) (cover 0.05))\n"
    shots = {}
    for name, sun, more in (("day", (218, 31), few), ("night", (180, -20), few + ball)):
        with Viewer(scene(folder, name, view, sun, more), "--stats", "log") as viewer:
            viewer.send("exposure", "fixed", 0)
            shots[name] = settled(viewer, folder / f"{name}.png")
    size = shots["day"].size
    land = sky = through = missing = 0
    for y in range(0, size[1], 2):
        for x in range(0, size[0], 2):
            if dot(view.ray(size, x + .5, y + .5), way(0, 4)) < math.cos(math.radians(8.5)):
                continue
            around = [shots["day"].getpixel((min(size[0] - 1, max(0, x + i)), min(size[1] - 1, max(0, y + j)))) for i in (-3, 0, 3) for j in (-3, 0, 3)]
            shines = max(shots["night"].getpixel((x, y))) > 60
            if all(b < g + 15 and max(r, g, b) < 150 for r, g, b in around):  # trees and bare rock
                land += 1
                through += shines
            elif all(b > g + 35 for r, g, b in around):
                sky += 1
                missing += not shines
    print(f"behind hills: the ball shows in {through} of {land} places with land, and is missing in {missing} of {sky} with sky")
    assert land > 300 and sky > 300, "the test sees too little of land or sky"
    assert through < .002 * land and missing < .02 * sky, "hills do not hide the ball"


def test_lights(folder):
    # Six lights as bright as their file says, wherever they fall between the pixels.
    view = View((0, 6e6, 0), way(20, 60))
    places = [(20, 60), (5, 50), (40, 66), (30, 45), (0, 65), (24, 72)]
    lux = 2.5e-6
    text = "".join("{:.9f} {:.9f} {:.9f} {} 1 1 1\n".format(*turned(way(*p)), lux) for p in places)
    (folder / "six.lights").write_text(text)
    with Viewer(scene(folder, "lights", view, (100, 30), '(far-lights "six.lights")\n'), "--stats", "log") as viewer:
        viewer.send("exposure", "fixed", 9)
        time.sleep(3)
        shares = {"moving": [], "at rest": []}
        for step in range(5):
            for state, light in shares.items():
                if state == "moving":
                    viewer.send("turn", .013)  # a part of a pixel
                else:
                    time.sleep(1.5)
                shot = viewer.save(folder / "lights.png")
                light.append(spots(view, shot, .85 * math.pi / 30000 * lux * 2 ** 9))
    for state, shots in shares.items():
        light = [share for shot in shots for share in shot]
        change = max(max(one) / min(one) for one in zip(*shots))  # of each by itself. They lie differently between the pixels
        print(f"lights, {state}: {min(light):.2f} to {max(light):.2f} of the light in their file, and one changes by a factor of up to {change:.2f}")
        # Ray smooths edges and adds frames up in the colors of the display, which
        # takes a part of the light from a spot of a few pixels.
        assert .7 < min(light) and max(light) < 1.15, "a light is not as bright as its file says"
        assert change < 1.25, "a light twinkles when the view turns"


def spots(view, shot, whole):
    """The light of each of the six spots in a picture, as a share of the whole."""
    lit = shot.convert("L").load()
    pixels = [(x, y) for y in range(shot.height) for x in range(shot.width) if lit[x, y] > 4]
    found = []
    while pixels:
        x0, y0 = pixels[0]
        group = [p for p in pixels if abs(p[0] - x0) < 9 and abs(p[1] - y0) < 9]
        pixels = [p for p in pixels if p not in group]
        cx, cy = (round(sum(p[k] for p in group) / len(group)) for k in (0, 1))
        light = 0
        for y in range(max(0, cy - 5), min(shot.height, cy + 6)):
            for x in range(max(0, cx - 5), min(shot.width, cx + 6)):
                ahead = dot(view.ray(shot.size, x + .5, y + .5), view.forward)
                light += linear(shot.getpixel((x, y))[1]) * (FILM / shot.height) ** 2 * ahead ** 3
        found.append(light / whole)
    assert len(found) == 6, f"{len(found)} lights instead of 6"
    return found


def test_sun(folder):
    # The sun by its direction along the axes of the planet is the one by its angles at the
    # start. Its light then counts for a height of 30 degrees, so here it stands there.
    view, sun = View((0, 500, 900), way(0, 10)), (-90, 30)
    shots = []
    for name, more in (("angles", ""), ("again", ""), ("toward", "(sun (toward {:.9f} {:.9f} {:.9f}))\n".format(*turned(way(*sun))))):
        # The last sun counts, so the angles before it must be wrong in the third scene.
        with Viewer(scene(folder, name, view, sun if not more else (40, 60), more), "--stats", "log") as viewer:
            viewer.send("exposure", "fixed", 0)
            shots.append(settled(viewer, folder / f"{name}.png"))
    again, other = (sum(max(p) > 8 for p in ImageChops.difference(shots[0], shot).getdata()) for shot in shots[1:])
    print(f"sun along the axes: {other} pixels differ, {again} at a second start")
    assert other < 2 * again + 300, "the sun stands somewhere else"


def test_night(folder):
    # Night land and stars show by themselves, and by day all is as with no exposure.
    view = View((0, 500, 900), way(0, 10))
    light = {}
    for name, sun in (("day", (218, 31)), ("night", (218, -20))):
        with Viewer(scene(folder, name, view, sun), "--stats", "log") as viewer:
            settled(viewer, folder / f"{name}.png")
            time.sleep(4)
            light[name] = mean(viewer.save(folder / f"{name}.png"))
            viewer.send("exposure", "fixed", 0 if name == "day" else 12)
            time.sleep(2)
            light[name + " fixed"] = mean(viewer.save(folder / f"{name}.png"))
    print("night:", {name: round(v, 2) for name, v in light.items()})
    assert abs(light["day"] / light["day fixed"] - 1) < .03, "the exposure by day has changed"
    assert light["night"] > 5 and abs(light["night"] / light["night fixed"] - 1) < .1, "the exposure at night does not open to 12 stops"


def test_out_of_the_dark(folder):
    # Whoever turns from the stars to something in the sun sees it as well as
    # whoever looked at it from the start.
    high = 1e7
    dark = View((0, high, 0), way(0, 30))
    planet = View((0, high, 0), way(0, -62))
    moon = View((0, high, 0), way(150, 40))
    ball = body("ball", add(moon.world, turned(way(150, 40)), 1e8), 1.2e7)
    seen = {}
    for name, view in (("planet", planet), ("ball", moon)):
        for start in ("at once", "from the dark"):
            with Viewer(scene(folder, "out", view if start == "at once" else dark, (0, 60), ball), "--stats", "log") as viewer:
                settled(viewer, folder / "out.png")
                if start == "at once":
                    time.sleep(2)
                    shot = viewer.save(folder / "out.png")
                    with Image.open(folder / "out.png") as saved:
                        place = saved.info["Place"]
                else:
                    time.sleep(3)  # until the eye is used to the dark
                    viewer.send("goto", place)
                    time.sleep(4)
                    shot = viewer.save(folder / "out.png")
                seen[name, start] = mean(shot), sum(max(p) > 250 for p in shot.getdata()) / (shot.width * shot.height)
    for name in ("planet", "ball"):
        (a, white), (b, burnt) = seen[name, "at once"], seen[name, "from the dark"]
        print(f"out of the dark, {name}: light {a:.1f} at once and {b:.1f} from the dark, white {100 * white:.1f} and {100 * burnt:.1f} %")
        assert abs(a - b) < .1 * a + .5 and burnt < white + .01, "what the sun lights stays burnt out after a look at the stars"


def test_no_air(folder):
    # Without air the sky is black by day, the ground stands in white light, and a
    # low sun is neither red nor makes the rest blue.
    view = View((0, 500, 900), way(0, 12))
    found = {}
    for name, sun, planet in (("air", (218, 31), ""), ("none", (218, 31), "(planet (air 0) (bare 0.3 0.3 0.3))\n"), ("low", (-60, 6), "(planet (air 0) (bare 0.3 0.3 0.3))\n")):
        with Viewer(scene(folder, name, view, sun, planet), "--stats", "log") as viewer:
            viewer.send("exposure", "fixed", -1)
            shot = settled(viewer, folder / f"{name}.png")
            # Tile rendering must survive the loss of all repeated plant meshes.
            assert "Splat levels:" in viewer.output(), f"{name} lost the terrain splat pass"
        sky, land = shot.crop((0, 0, shot.width, shot.height // 6)), shot.crop((0, shot.height * 3 // 4, shot.width, shot.height))
        light = [sum(linear(p[k]) for p in shot.getdata()) for k in range(3)]
        found[name] = mean(sky), mean(land), light[2] / light[0]
    print("no air:", {name: "sky %.1f land %.1f blue against red %.2f" % v for name, v in found.items()})
    assert found["air"][0] > 50 and found["none"][0] < .5 and found["low"][0] < .5, "the sky without air is not black"
    assert found["none"][1] > 40, "the sun does not light the ground"
    assert abs(found["none"][2] - found["low"][2]) < .15 * found["none"][2], "the light depends on how high the sun stands at the start"


def mean(shot):
    return sum(ImageStat.Stat(shot).mean) / 3


def test_no_ground(folder):
    # A scene without its planet: what stood behind it shows, and an orbit goes
    # around the target however far away that is.
    middle = (0, -3e8, 0)  # straight below, so the planet would hide it
    view = View((0, 2e6, 0), (0, -1, 1e-3))
    ball = body("ball", add(tuple(RADIUS * u for u in UP), turned(middle)), 5e7, "(color .5 .5 .5)")
    target = "(camera (at 0 -180000000 1000) (target 0 -300000000 0))"
    seen = {}
    for name, camera, planet in (("hidden", view.text(), ""), ("free", view.text(), "(planet (ground off))\n"), ("around", target, "(planet (ground off))\n")):
        path = scene(folder, name, view, (100, 30), planet + ball)
        path.write_text(path.read_text().replace(view.text().strip(), camera.strip()))
        with Viewer(path) as viewer:
            viewer.send("exposure", "fixed", 0)
            time.sleep(1)
            seen[name] = lit_part(viewer.save(folder / f"{name}.png"))
            if name == "around":
                places = [eye(folder / f"{name}.png")]
                viewer.send("orbit", 30)
                time.sleep(3)
                viewer.send("orbit", 0)
                time.sleep(1)
                viewer.save(folder / f"{name}.png")
                places.append(eye(folder / f"{name}.png"))
    print("no ground:", {name: "%.2f %% of the picture, %d lines high" % v for name, v in seen.items()})
    assert seen["free"][0] > 1 and seen["around"][1] > 200, "the ball is missing where no planet is"
    around = add(tuple(RADIUS * u for u in UP), turned(middle))
    ways = [add(p, around, -1) for p in places]
    far = [math.sqrt(dot(w, w)) for w in ways]
    turn = math.degrees(math.acos(dot(*ways) / far[0] / far[1]))
    print(f"no ground: an orbit by {turn:.0f} degrees changes the distance of {far[0]:.0f} m by {far[1] - far[0]:.0f} m")
    assert turn > 40 and abs(far[1] / far[0] - 1) < 1e-4, "the camera does not circle its target"


def eye(path):
    """Where the camera of a saved picture stands, from the middle of the planet."""
    with Image.open(path) as saved:
        latitude, longitude, height = map(float, saved.info["Place"].split("@")[1].split(",")[:3])
    a, b, r = math.radians(latitude), math.radians(longitude), RADIUS + height
    return r * math.cos(a) * math.sin(b), r * math.sin(a), r * math.cos(a) * math.cos(b)


def lit_part(shot):
    """How much of a picture is brighter than black, in percent, and how many lines high that is."""
    box = shot.convert("L").point(lambda v: 255 if v > 12 else 0).getbbox() or (0, 0, 0, 0)
    lit = sum(max(p) > 12 for p in shot.getdata())
    return 100 * lit / (shot.width * shot.height), box[3] - box[1]


def test_nothing_named(folder):
    # Without such things in the scene, or in view, no pass runs for them, and the picture is the same.
    view, sun = View((0, 500, 900), way(0, 10)), (218, 31)
    (folder / "none.lights").write_text("# no light\n")
    behind = body("ball", add(view.world, turned(way(180, 10)), 4e8), 2e6)
    shots = {}
    for name, more in (("without", ""), ("again", ""), ("behind", behind + '(far-lights "none.lights")\n'),
                       ("before", body("ball", add(view.world, turned(way(0, 20)), 4e7), 2e6))):
        with Viewer(scene(folder, name, view, sun, more), "--stats", "log") as viewer:
            viewer.send("exposure", "fixed", 0)
            shots[name] = settled(viewer, folder / f"{name}.png")
            timed = [line for line in viewer.output().splitlines() if line.startswith("stats ") and " gpu-camera " in line]
            assert timed, "no times of the passes"
            runs = [" gpu-distant " in line for line in timed]
            assert any(runs) == (name == "before"), f"{name}: the pass ran in {sum(runs)} of {len(runs)} lines"
    apart = {name: sum(max(p) > 8 for p in ImageChops.difference(shots["without"], shots[name]).getdata()) for name in shots}
    print("nothing named: pixels that differ from the picture without:", apart)
    assert apart["behind"] < 2 * apart["again"] + 200, "a body that nobody sees changes the picture"
    size = shots["before"].size
    whole = math.pi * (2e6 / 4e7 * size[1] / FILM) ** 2  # its pixels. By day most of them are only a little brighter than the sky
    assert apart["before"] > .05 * whole and apart["before"] > 10 * apart["again"], "the test would not notice a body"


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as temp:
        for test in (test_ball, test_behind_planet, test_behind_hills, test_lights, test_sun, test_night, test_out_of_the_dark, test_no_air, test_no_ground, test_nothing_named):
            test(Path(temp))
