"""plate draws the same picture from the same data, and kinds of bodies differ as they should."""
import json, pathlib, struct, subprocess, sys, tempfile, zlib

STAR = {"id": "star", "kind": "star", "seed": 7, "age": 4.5, "color": "#fff0e9", "class": "G"}
EARTH = {"id": "a", "kind": "planet", "class": "rock", "radius": 1, "mass": 1, "gravity": 9.8, "day": 24, "period": 365, "tilt": 0,
         "ice": 2.3e-4, "iron": .3, "balance": 255, "air": "can stay"}
GIANT = {**EARTH, "class": "giant", "radius": 11, "mass": 318, "gravity": 25, "day": 10, "ice": .4, "balance": 110, "air": "hydrogen"}


def run(*bodies, name="a", size=96):
    # Half of the values as `system` prints them, half bare.
    lines = [json.dumps({k: {"value": v, "origin": "stated"} if i % 2 and k not in ("id", "kind", "seed") and not isinstance(v, dict) else v for i, (k, v) in enumerate(b.items())}) for b in bodies]
    return subprocess.run([sys.argv[1], name, str(size)], input="\n".join(lines).encode(), capture_output=True)


class Picture:
    def __init__(self, *bodies, **more):
        out = run(*bodies, **more)
        assert out.returncode == 0, out.stderr.decode()
        self.file, self.said, at, data, self.text = out.stdout, out.stderr.decode(), 8, b"", ""
        while at < len(self.file):
            length, name = struct.unpack(">I4s", self.file[at:at + 8])
            body = self.file[at + 8:at + 8 + length]
            assert zlib.crc32(name + body) == struct.unpack(">I", self.file[at + 8 + length:at + 12 + length])[0], "a chunk is broken"
            if name == b"IHDR": self.size = struct.unpack(">I", body[:4])[0]
            if name == b"IDAT": data += body
            if name == b"tEXt": self.text = body.decode()
            at += 12 + length
        raw, wide = zlib.decompress(data), 4 * self.size + 1
        self.rows = [raw[y * wide + 1:(y + 1) * wide] for y in range(self.size)]

    def at(self, x, y):  # from -1 to 1, y up
        i, j = round((x + 1) / 2 * (self.size - 1)), round((1 - y) / 2 * (self.size - 1))
        return self.rows[j][4 * i:4 * i + 4]

    def mean(self, x, y, wide=.12):
        spots = [self.at(x + wide * a, y + wide * b) for a in (-1, -.5, 0, .5, 1) for b in (-1, -.5, 0, .5, 1)]
        return [sum(s[k] for s in spots) / len(spots) for k in range(4)]

    def height(self):
        return sum(row[4 * (self.size // 2) + 3] for row in self.rows) / 255

    def width(self):
        return sum(self.rows[self.size // 2][3::4]) / 255


earth, giant = Picture(STAR, EARTH), Picture(STAR, GIANT)
assert earth.size == 96 and earth.at(0, 0)[3] == 255 and earth.at(-1, 1)[3] == 0, "a ball on a transparent ground"

# The same data gives the same file, wherever the line stands. Another seed or name gives another.
assert run(STAR, EARTH).stdout == earth.file
assert run({**EARTH, "id": "b"}, EARTH, STAR).stdout == earth.file, "the order of the lines must not count"
assert run({**STAR, "seed": 8}, EARTH).stdout != earth.file
assert run(STAR, {**EARTH, "id": "b"}, name="b").stdout != earth.file

# What stands beside a value does not disturb, lists and nested things least of all.
beside = {**EARTH, "mass": {"value": 1, "error": [-0.1, [0.2, ']"}']], "source": "Doe {2020}, [1]", "at": "https://example.org/?a={b}"}, "names": ["x", {"y": [1]}]}
out = subprocess.run([sys.argv[1], "a", "96"], input=(json.dumps(STAR) + "\n" + json.dumps(beside)).encode(), capture_output=True)
assert out.stdout == earth.file, out.stderr

# A giant that turns in 10 hours is flat by about 7 %, and one that hardly turns is round.
flat = 1 - giant.height() / giant.width()
assert .05 < flat < .09, "flattened by %.3f" % flat
still = Picture(STAR, {**GIANT, "day": 500})
assert abs(1 - still.height() / still.width()) < .02
# With a tilt of 90 degrees it is narrow from side to side, and its bands stand up.
lying = Picture(STAR, {**GIANT, "tilt": 90})
assert .05 < 1 - lying.width() / lying.height() < .09, "the axis has to lie"

# Colors by warmth: blue far out, sand like Jupiter, dark blue without clouds.
cold, hot = Picture(STAR, {**GIANT, "balance": 50}), Picture(STAR, {**GIANT, "balance": 500})
warm = lambda p: p.mean(0, 0, .4)[0] / p.mean(0, 0, .4)[2]
saturn, uranus = Picture(STAR, {**GIANT, "balance": 81}), Picture(STAR, {**GIANT, "class": "hulled", "balance": 58})
sand = saturn.mean(0, 0, .4)[0] / saturn.mean(0, 0, .4)[1]
assert sand > 1.09 and warm(uranus) < .95, "sand and pale blue, not green: %.3f %.2f" % (sand, warm(uranus))
assert warm(cold) < .95 and warm(hot) < .95 and warm(giant) > 1.1, "%.2f %.2f %.2f" % (warm(cold), warm(hot), warm(giant))

# Water stands blue on the ball, frozen it is white, and without any the ground is brown.
dry, frozen = Picture(STAR, {**EARTH, "ice": 0}), Picture(STAR, {**EARTH, "balance": 190})
assert warm(earth) < warm(dry) - .25 and warm(dry) > 1.1, "%.2f %.2f" % (warm(earth), warm(dry))
assert .95 < warm(frozen) < 1.15 and sum(frozen.mean(0, 0, .4)[:3]) > sum(earth.mean(0, 0, .4)[:3])
# Where water boils there is none, whether the data says so or the warmth does.
for boils in ({"water": "boils away"}, {"balance": 499}):
    p = Picture(STAR, {**EARTH, **boils})
    assert warm(p) > 1.1 and p.said == "guessed: clouds\n", "seas where water boils: %.2f" % warm(p)
# Under 90 bar of carbon dioxide lie clouds, and nothing below them shows. Thin air has a faint edge.
veiled = Picture(STAR, {**EARTH, "water": "boils away", "pressure": 90, "carbon-dioxide": .96})
assert veiled.said == "guessed: clouds\n" and min(veiled.mean(0, 0, .5)[:3]) > max(dry.mean(0, 0, .5)[:3]) - 20 and veiled.file != dry.file
assert Picture(STAR, {**EARTH, "pressure": 90, "carbon-dioxide": .01}).said != veiled.said, "it takes both"
rim = lambda p: sum(row[3::4].count(0) for row in p.rows)
assert rim(Picture(STAR, {**EARTH, "pressure": .0001})) > rim(earth), "the edge has to fade"
# Above clouds all around little air is left, however thick it is below them.
assert rim(veiled) > rim(Picture(STAR, {**EARTH, "pressure": 90})), "the edge of the air above clouds"
# The edge of the air follows a ball that is flat from turning fast: as wide at the pole as at the equator.
fast = Picture(STAR, {**EARTH, "day": 4}, size=384)
edge = lambda cells: sum(0 < c < 250 for c in cells)
pole, equator = edge([row[4 * 192 + 3] for row in fast.rows[:192]]), edge(fast.rows[192][3:4 * 192:4])
assert abs(pole - equator) <= 3, f"{pole} pixels of air at the pole, {equator} at the equator"
assert fast.height() < fast.width() - 20, "the air must not fill up the ball to a round one"
# The word of the data goes before the guess.
said = Picture(STAR, {**EARTH, "water": "frozen"})
assert warm(said) > warm(earth) + .1 and "warmth" not in said.said, "%.2f %.2f" % (warm(said), warm(earth))
assert Picture(STAR, {**EARTH, "water": "may be liquid"}).file == earth.file

# Ice lies at the poles, but at the equator if the axis lies in the plane of the orbit.
# Ice is told by its color, since the ball is darker toward its edge anyway.
hue = lambda p, x, y: (lambda c: c[0] / c[2])(p.mean(x, y, .04))
upright, tipped = Picture(STAR, {**EARTH, "balance": 245}), Picture(STAR, {**EARTH, "balance": 235, "tilt": 90})
assert hue(upright, 0, .82) > .95 > .85 > hue(upright, -.3, 0), "ice at the poles: %.2f %.2f" % (hue(upright, 0, .82), hue(upright, -.3, 0))
assert hue(tipped, -.1, 0) > .95 > .85 > hue(tipped, .8, 0), "ice at the equator: %.2f %.2f" % (hue(tipped, -.1, 0), hue(tipped, .8, 0))

# A climate in the data takes the place of the guesses: ice and cloud cover the
# share that it gives them, ice where its latitudes are cold.
def share(p, test):  # of the middle of the disc, where the ground shows plainly
    spots = [p.at(x / 20, y / 20) for x in range(-14, 15) for y in range(-14, 15) if x * x + y * y < 200]
    return sum(map(test, spots)) / len(spots)
pale = lambda c: .9 < c[0] / c[2] < 1.15
POLES = [230 + 70 * (1 - abs(k - 9) / 9) for k in range(19)]
CLIMATE = {**EARTH, "ice": 0, "warmth": 288, "latitudes": POLES, "white": 0, "cloud": 0, "settled": True, "note": "a mean of day and night"}
plain, white, capped = (Picture(STAR, {**CLIMATE, "white": w}) for w in (0, 1, .15))
assert share(plain, pale) < .05 and share(white, pale) > .95, "%.2f %.2f" % (share(plain, pale), share(white, pale))
assert hue(capped, 0, .82) < 1.15 and hue(capped, 0, 0) > 1.25, "caps of ice: %.2f, middle %.2f" % (hue(capped, 0, .82), hue(capped, 0, 0))
belt = Picture(STAR, {**CLIMATE, "white": .3, "latitudes": [530 - t for t in POLES]})
assert hue(belt, 0, 0) < 1.15 and hue(belt, 0, .75) > 1.25, "a belt of ice: %.2f, at the pole %.2f" % (hue(belt, 0, 0), hue(belt, 0, .75))
north = Picture(STAR, {**CLIMATE, "white": .15, "latitudes": [300 - 3 * k for k in range(19)]})
assert hue(north, 0, .82) < 1.15 and hue(north, 0, -.75) > hue(plain, 0, -.75) - .02, "the list begins in the south: %.2f %.2f" % (hue(north, 0, .82), hue(north, 0, -.75))
half, full = (share(Picture(STAR, {**CLIMATE, "cloud": c}), pale) for c in (.5, 1))
assert .3 < half < .7 and full > .95, "cloud covers %.2f and %.2f" % (half, full)
# What the climate gives is no guess. Where it does not hold, the old guess stays, and says so.
wet = {**CLIMATE, "ice": EARTH["ice"]}
assert plain.said == "" and Picture(STAR, wet).said == "guessed: depth of the water\n" and Picture(STAR, {**wet, "sea": .7}).said == ""
assert Picture(STAR, {**wet, "latitudes": None, "white": None, "cloud": None}).file == earth.file
assert "climate" in Picture(STAR, {**wet, "settled": False}).said
# The climate goes before a word that rests on the light alone.
assert Picture(STAR, {**wet, "water": "frozen"}).file == Picture(STAR, wet).file
# No sea is open in a mean of 217 K, even if the climate leaves some ground bare.
white = Picture(STAR, {**wet, "sea": .5, "white": .8, "latitudes": [t - 60 for t in POLES]})
assert share(white, lambda c: c[2] > 1.3 * c[0]) < .02 < .2 < share(Picture(STAR, {**wet, "sea": .5, "white": .1}), lambda c: c[2] > 1.3 * c[0])
# Under a red star ice is still pale and no desert.
red = Picture({**STAR, "color": "#ffbb7b"}, {**CLIMATE, "white": 1})
assert 1.1 < warm(red) < 1.45, "ice under a red star: %.2f" % warm(red)
# A sea covers the share that the data gives it.
seas = [share(Picture(STAR, {**wet, "sea": s}), lambda c: c[2] > c[0]) for s in (0, .5, 1)]
assert seas[0] < .02 and .25 < seas[1] < .75 and seas[2] > .95, seas

# Sunlight makes orange haze from methane, but not where carbon dioxide outweighs it.
titan = {**EARTH, "class": "ice and rock", "ice": .5, "balance": 85, "water": "frozen", "pressure": 1.5, "methane": .05, "nitrogen": .95}
orange, clear = Picture(STAR, titan), Picture(STAR, {**titan, "carbon-dioxide": .9})
assert warm(orange) > 1.6 > 1.3 > warm(clear), "%.2f %.2f" % (warm(orange), warm(clear))
assert "haze" in orange.said and "haze" not in clear.said
side = lambda p: next(c for c in (p.rows[48][4 * x:4 * x + 4] for x in range(96)) if c[3] > 40)  # the first of the edge
assert side(orange)[0] > side(orange)[2] and side(clear)[0] < side(clear)[2], "the edge has the color of the air"

# A ring lies in the plane of the equator. The ball gets smaller, so that both
# fit, and the file says how much.
EQUATOR = 11 * 6371 / (1 - flat) ** (1 / 3)
def ring(name, inner, outer, lets, **more):
    return {"id": name, "kind": "ring", "parent": "a", "class": "ice and rock", "lets-through": lets, **more,
            "inner": {"value": inner * EQUATOR, "unit": "km"}, "outer": {"value": outer * EQUATOR, "unit": "km"}}
B, A = ring("b", 1.5, 1.8, .1), ring("c", 2, 2.3, .1)
two = Picture(STAR, GIANT, B, A, size=192)
place = .92 / 2.3  # one radius of the ball in the picture
assert two.text[:5] == "ball\0" and abs(float(two.text[5:]) - place) < .01 and Picture(STAR, GIANT, B, A).said == giant.said
ringed = lambda p, r: p.at(-r * place, 0)  # on its left arm, where no shadow falls
assert ringed(two, 1.65)[3] > 250 and ringed(two, 2.15)[3] > 250 and ringed(two, 1.9)[3] < 5 and ringed(two, 1.25)[3] < 5, "two rings and the gap between"
bright = lambda c: sum(c[:3])
# The ball throws its shadow on the ring behind it, and the ring its own on the ball.
behind = [bright(two.at(x * place, y * place)) for x in (-1.2, 1.2) for y in (.25,)]
assert behind[0] > 2 * behind[1] > 0, "shadow of the ball on the ring: %s" % behind
alone = Picture(STAR, GIANT, ring("b", 1.5, 1.8, .96), ring("c", 2, 2.3, .96), size=192)  # lets nearly all light through
assert ringed(alone, 1.65)[3] < 80 and bright(two.at(0, -.8 * place)) < .5 * bright(alone.at(0, -.8 * place)), "shadow of the ring on the ball"
# With the other side to the star a dense ring is dark. Balls send light back, dust sends it on.
turned = Picture(STAR, {**GIANT, "tilt": 150}, B, A, size=192)
arm = float(turned.text[5:]) * 1.65
assert bright(turned.at(-.866 * arm, -.5 * arm)) < .5 * bright(ringed(two, 1.65)), "the side without light"
fine = Picture(STAR, GIANT, *({**r, "smallest": 1e-7, "largest": 1e-5} for r in (B, A)), size=192)
assert bright(ringed(fine, 1.65)) < .5 * bright(ringed(two, 1.65)) and ringed(fine, 1.65)[3] > 250, "dust with the star behind the viewer"
# One that nobody would see is left out, and the ball keeps its size.
assert run(STAR, GIANT, ring("b", 1.5, 2.3, .99)).stdout == giant.file
# A narrow one shows all the same, and one of another planet does not.
assert ringed(Picture(STAR, GIANT, ring("b", 1.65, 1.6501, .1), A, size=192), 1.65)[3] > 40
assert run(STAR, GIANT, {**A, "parent": "b"}).stdout == giant.file
# With a single ring in the data its bands are drawn, and that is said. A gap
# that the data name is there in any case.
one = lambda **more: Picture(STAR, GIANT, ring("b", 1.5, 2.3, .1, **more), size=192)
assert one().said == "guessed: wind, bands of the ring\n"
least = lambda p: min(ringed(p, 1.9 + d / 100)[3] for d in range(-3, 4))
gap = one(gaps={"value": [1.9 * EQUATOR], "unit": "km"})
assert least(gap) < .7 * least(one()), "a gap by a moon: %d %d" % (least(gap), least(one()))
assert one(gaps=None).file == one().file
wrong = run(STAR, GIANT, {**A, "outer": {"value": 2, "unit": "au"}})
assert wrong.returncode == 1 and b"has to be in km" in wrong.stderr and wrong.stdout == b""

# Craters are rough where there is no air. Ice is paler than rock.
bare, ice = Picture(STAR, {**EARTH, "air": "lost"}), Picture(STAR, {**EARTH, "air": "lost", "class": "ice and rock", "ice": .5, "balance": 100})
assert sum(ice.mean(0, 0, .4)[:3]) > sum(bare.mean(0, 0, .4)[:3]) + 40
# A star is darker and redder at its edge.
star = Picture(STAR, name="star")
assert sum(star.mean(0, 0)[:3]) > sum(star.mean(.82, 0, .02)[:3]) + 60 and star.mean(.82, 0, .02)[0] > star.mean(.82, 0, .02)[2] + 15

# What is guessed is said, beside the picture and in it.
assert earth.said == "guessed: warmth from air, depth of the water, clouds\n" and earth.text == "guessed\0" + earth.said[9:-1]
assert bare.said == bare.text == star.said == ""

# Many at once: each gets its file, whole, in the order asked for, and one that
# cannot be drawn does not stop the others.
with tempfile.TemporaryDirectory() as folder:
    out = subprocess.run([sys.argv[1], "--fill", folder, "b", "x", "a", "star"], input="\n".join(map(json.dumps, (STAR, EARTH, {**EARTH, "id": "b"}))).encode(), capture_output=True)
    assert out.stdout == b"b\na\nstar\n" and out.returncode == 1 and out.stderr == b"plate: no body with the id x\n", out
    files = {f.name: f.read_bytes() for f in pathlib.Path(folder).iterdir()}
    assert set(files) == {"a.png", "b.png", "star.png"}
    assert files["a.png"] == Picture(STAR, EARTH, size=192).file and files["star.png"] == Picture(STAR, name="star", size=192).file
out = subprocess.run([sys.argv[1], "--fill", "/nowhere", "a"], input=json.dumps(EARTH).encode(), capture_output=True)
assert out.returncode == 1 and b"cannot be written" in out.stderr and out.stdout == b""

# A map shows all sides: the same bands as the ball, whose mean is the albedo of the data.
class Map(Picture):
    def __init__(self, *bodies, name="a", wide=256):
        lines = "\n".join(map(json.dumps, bodies)).encode()
        out = subprocess.run([sys.argv[1], "--map", name, str(wide)], input=lines, capture_output=True)
        assert out.returncode == 0, out.stderr.decode()
        self.said, self.wide, self.high = out.stderr.decode(), *struct.unpack(">II", out.stdout[16:24])
        at, data = 8, b""
        while at < len(out.stdout):
            length, kind = struct.unpack(">I4s", out.stdout[at:at + 8])
            data += out.stdout[at + 8:at + 8 + length] if kind == b"IDAT" else b""
            at += 12 + length
        raw, row = zlib.decompress(data), 4 * self.wide + 1
        self.rows = [raw[y * row + 1:(y + 1) * row] for y in range(self.high)]

    def share(self, x, y):
        return [(c / 255) ** 2.2 for c in self.rows[y][4 * x:4 * x + 3]]


import math
bands, crust = Map(STAR, {**GIANT, "albedo": .37}), Map(STAR, {**EARTH, "air": "lost", "albedo": .12})
for m, albedo in ((bands, .37), (crust, .12)):
    assert (m.wide, m.high) == (256, 128) and all(row[3::4] == b"\xff" * 256 for row in m.rows)
    weights = [math.cos(math.pi * (.5 - (y + .5) / 128)) for y in range(128)]
    mean = sum(w * sum(m.share(x, y)) / 3 for y, w in enumerate(weights) for x in range(256)) / 256 / sum(weights)
    assert abs(mean - albedo) < .02 * albedo + .003, "a mean of %.4f, and the data say %.2f" % (mean, albedo)
    # The left edge goes on where the right one ends.
    jump = lambda a, b: sum(abs(p - q) for y in range(128) for p, q in zip(m.share(a, y), m.share(b, y)))
    assert jump(0, 255) < 2 * max(jump(x, x + 1) for x in range(255)), "a seam at 180 degrees"
line = [sum(bands.share(x, y)) for y in range(20, 108) for x in range(256)]
along = sum(abs(line[k + 1] - line[k]) for k in range(len(line) - 1) if (k + 1) % 256) / 88
across = sum(abs(line[k + 256] - line[k]) for k in range(len(line) - 256)) / 256
assert across > 1.5 * along, "bands go around: %.2f across, %.2f along" % (across, along)
# The same places as on the ball: with no tilt its middle is longitude 0, a little north of the equator.
face = Picture(STAR, {**GIANT, "albedo": .37}, size=256)
def alike(sign):
    pairs = []
    for x in range(-14, 15):
        for y in range(-14, 15):
            u, v = x / 22, y / 22
            z = math.sqrt(1 - u * u - v * v)
            up, ahead = v * math.cos(.22) + z * math.sin(.22), z * math.cos(.22) - v * math.sin(.22)
            i, j = int((math.atan2(sign * u, ahead) / 2 / math.pi + .5) * 256), int((.5 - math.asin(up) / math.pi) * 128)
            a = face.at(u * .92, v * .92 * (1 - flat))
            b = bands.share(i, j)
            pairs.append((a[0] / a[2], (b[0] / b[2]) ** (1 / 2.2)))
    ma, mb = (sum(p[k] for p in pairs) / len(pairs) for k in (0, 1))
    return sum((a - ma) * (b - mb) for a, b in pairs) / math.sqrt(sum((a - ma) ** 2 for a, _ in pairs) * sum((b - mb) ** 2 for _, b in pairs))
assert alike(1) > .8 and alike(1) > alike(-1) + .02, "the map against the ball: %.3f, mirrored %.3f" % (alike(1), alike(-1))
# A ring comes as a strip, from the inner edge, and alpha is what it holds back.
strip = Map(STAR, GIANT, B, A, name="b", wide=64)
assert strip.high == 4 and strip.said == "" and .8 < sum(strip.rows[0][3::4]) / 64 / 255 < 1, sum(strip.rows[0][3::4]) / 64 / 255
gone = subprocess.run([sys.argv[1], "--map", "star", "64"], input=json.dumps(STAR).encode(), capture_output=True)
assert gone.returncode == 1 and gone.stdout == b"" and b"no map" in gone.stderr

# What cannot be drawn ends with a reason and no picture.
for out in (run(STAR, name="x"), run(STAR, {"id": "a", "kind": "planet"}), subprocess.run([sys.argv[1]], input=b"garbage {{{", capture_output=True)):
    assert out.returncode == 1 and out.stdout == b"" and out.stderr.startswith(b"plate: ")
print("all kinds as they should be")
