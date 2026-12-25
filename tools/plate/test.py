"""plate draws the same picture from the same data, and kinds of bodies differ as they should."""
import json, struct, subprocess, sys, zlib

STAR = {"id": "star", "kind": "star", "seed": 7, "age": 4.5, "color": "#fff0e9", "class": "G"}
EARTH = {"id": "a", "kind": "planet", "class": "rock", "radius": 1, "mass": 1, "gravity": 9.8, "day": 24, "period": 365, "tilt": 0,
         "ice": 2.3e-4, "iron": .3, "balance": 255, "air": "can stay"}
GIANT = {**EARTH, "class": "giant", "radius": 11, "mass": 318, "gravity": 25, "day": 10, "ice": .4, "balance": 110, "air": "hydrogen"}


def run(*bodies, name="a", size=96):
    # Half of the values as `system` prints them, half bare.
    lines = [json.dumps({k: {"value": v, "origin": "stated"} if i % 2 and k not in ("id", "kind", "seed") else v for i, (k, v) in enumerate(b.items())}) for b in bodies]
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
beside = {**EARTH, "mass": {"value": 1, "error": [-0.1, [0.2, "]\\"}"]], "source": "Doe {2020}, [1]", "at": "https://example.org/?a={b}"}, "names": ["x", {"y": [1]}]}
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
assert warm(cold) < .95 and warm(hot) < .95 and warm(giant) > 1.1, "%.2f %.2f %.2f" % (warm(cold), warm(hot), warm(giant))

# Water stands blue on the ball, frozen it is white, and without any the ground is brown.
dry, frozen = Picture(STAR, {**EARTH, "ice": 0}), Picture(STAR, {**EARTH, "balance": 190})
assert warm(earth) < warm(dry) - .25 and warm(dry) > 1.1, "%.2f %.2f" % (warm(earth), warm(dry))
assert .95 < warm(frozen) < 1.15 and sum(frozen.mean(0, 0, .4)[:3]) > sum(earth.mean(0, 0, .4)[:3])
# Where water boils there is none, whether the data says so or the warmth does.
for boils in ({"water": "boils away"}, {"balance": 499}):
    p = Picture(STAR, {**EARTH, **boils})
    assert warm(p) > 1.1 and p.said == "guessed: no clouds\n", "seas where water boils: %.2f" % warm(p)
# Under 90 bar of carbon dioxide lie clouds, and nothing below them shows. Thin air has a faint edge.
veiled = Picture(STAR, {**EARTH, "water": "boils away", "pressure": 90, "carbon-dioxide": .96})
assert veiled.said == "guessed: clouds\n" and min(veiled.mean(0, 0, .5)[:3]) > max(dry.mean(0, 0, .5)[:3]) - 20 and veiled.file != dry.file
assert Picture(STAR, {**EARTH, "pressure": 90, "carbon-dioxide": .01}).said != veiled.said, "it takes both"
rim = lambda p: sum(row[3::4].count(0) for row in p.rows)
assert rim(Picture(STAR, {**EARTH, "pressure": .0001})) > rim(earth), "the edge has to fade"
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

# Craters are rough where there is no air. Ice is paler than rock.
bare, ice = Picture(STAR, {**EARTH, "air": "lost"}), Picture(STAR, {**EARTH, "air": "lost", "class": "ice and rock", "ice": .5, "balance": 100})
assert sum(ice.mean(0, 0, .4)[:3]) > sum(bare.mean(0, 0, .4)[:3]) + 40
# A star is darker and redder at its edge.
star = Picture(STAR, name="star")
assert sum(star.mean(0, 0)[:3]) > sum(star.mean(.82, 0, .02)[:3]) + 60 and star.mean(.82, 0, .02)[0] > star.mean(.82, 0, .02)[2] + 15

# What is guessed is said, beside the picture and in it.
assert earth.said == "guessed: warmth from air, depth of the water, no clouds\n" and earth.text == "guessed\0" + earth.said[9:-1]
assert bare.said == bare.text == star.said == ""

# What cannot be drawn ends with a reason and no picture.
for out in (run(STAR, name="x"), run(STAR, {"id": "a", "kind": "planet"}), subprocess.run([sys.argv[1]], input=b"garbage {{{", capture_output=True)):
    assert out.returncode == 1 and out.stdout == b"" and out.stderr.startswith(b"plate: ")
print("all kinds as they should be")
