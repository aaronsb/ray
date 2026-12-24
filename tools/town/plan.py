"""Where the buildings stand: the streets follow from the lamps of
town-streets.inc, and houses line them.
"""
import re
from dataclasses import dataclass

import numpy as np

from cathedral import Z0


ROAD = 5.      # from the middle of a street to its edge
SEED = 11      # which houses stand where
HEAD = 7.      # height of a street lamp above the ground
FLOOR = .15    # a floor lies this far above the highest ground below the house
HALLS = "market", "town-hall", "cathedral"  # one walks in, so their floors lie above the grass too
TALL = {"grass": .75, "fern": .47, "bush": 2.35}  # of the models of small plants
SPARE = .4     # and a foundation reaches this far below the lowest
COPIES = 7     # of one mesh. Ray draws a mesh with eight copies as a plant.
WEST, NORTH, STEP = 680., -1340., 2.  # of the grid of heights
EAST, SOUTH = 1720., -320.


class Ground:
    """Heights that tools/town/ground.cpp prints, and the plants on them."""

    def __init__(self, path):
        with open(path) as f:
            nx, nz = map(int, f.readline().split()[1:])
            self.grid = np.array([f.readline().split() for _ in range(nz)], float)
            rows = [line.split() for line in f]
        assert self.grid.shape == (nz, nx)
        # x, y, z and size of the trees. Of small plants, y is the top.
        self.trees = np.array([[float(k) for k in r[1:]] for r in rows if r[0][:-1] not in TALL])
        self.small = np.array([(float(r[1]), float(r[2]) + TALL[r[0][:-1]] * float(r[4]), float(r[3])) for r in rows if r[0][:-1] in TALL])

    def at(self, x, z):
        a, b = (np.asarray(x, float) - WEST) / STEP, (np.asarray(z, float) - NORTH) / STEP
        i, j = np.floor(a).astype(int), np.floor(b).astype(int)
        a, b, g = a - i, b - j, self.grid
        return (g[j, i] * (1 - a) + g[j, i + 1] * a) * (1 - b) + (g[j + 1, i] * (1 - a) + g[j + 1, i + 1] * a) * b

    def under(self, box, step=1.):
        """All heights below a box of x and z."""
        x, z = np.meshgrid(*(np.linspace(box[k], box[k + 2], max(2, int((box[k + 2] - box[k]) / step) + 2)) for k in (0, 1)))
        return self.at(x, z)

    def grass(self, box):
        """The top of the highest small plant in a box."""
        p = self.small
        p = p[(p[:, 0] > box[0]) & (p[:, 0] < box[2]) & (p[:, 2] > box[1]) & (p[:, 2] < box[3])]
        return float(p[:, 1].max()) if len(p) else -1e9


@dataclass
class Lamp:
    at: tuple
    lumens: float
    line: str


def read_lamps(*paths):
    out = []
    for path in paths:
        for line in open(path):
            m = re.match(r"\(lamp \(at (\S+) (\S+) ([^)]+)\) \(lumens (\d+)\)", line)
            if m:
                out.append(Lamp(tuple(float(k) for k in m.groups()[:3]), float(m[4]), line.strip()))
    return out


@dataclass
class Street:
    along: str     # "x" or "z"
    middle: float  # the other coordinate
    start: float
    end: float
    lamps: list

    def box(self, half=ROAD):
        a, b = self.start - 6, self.end + 6
        return (a, self.middle - half, b, self.middle + half) if self.along == "x" else (self.middle - half, a, self.middle + half, b)


def find_streets(lamps):
    """Street lamps stand 26 m apart along their street, in the order of the
    file. A larger step begins another street or the other side of a gap."""
    out, chain = [], []

    def close():
        if chain:
            p = np.array([l.at for l in chain])
            k = 0 if np.ptp(p[:, 0]) > np.ptp(p[:, 2]) or (len(p) == 1 and out and out[-1].along == "x") else 2
            out.append(Street("x" if k == 0 else "z", float(p[:, 2 - k].mean()), float(p[:, k].min()), float(p[:, k].max()), list(chain)))
        chain.clear()

    way = None
    for l in lamps:
        if chain:
            d = np.array(l.at) - chain[-1].at
            now = "x" if abs(abs(d[0]) - 26) < .2 and abs(d[2]) < 5 else "z" if abs(abs(d[2]) - 26) < .2 and abs(d[0]) < 5 else None
            if now is None or (way and now != way):
                close()
                way = None
            else:
                way = now
        chain.append(l)
    close()
    # Pieces of one street share their middle.
    found = [(s.along, s.middle) for s in out]
    for s in out:
        s.middle = round(float(np.mean([m for a, m in found if a == s.along and abs(m - s.middle) < 5])), 1)
    return out


@dataclass
class Placed:
    model: str
    x: float
    y: float      # of its floor
    z: float
    turn: int     # degrees around y, in quarters
    box: tuple    # lowest x and z, highest x and z
    ground: tuple # lowest and highest below it


def turned(point, turn):
    """x and z of a point of a model after a turn in quarters."""
    x, z = point
    for _ in range(turn // 90 % 4):
        x, z = z, -x
    return x, z


def overlap(a, b, gap=0.):
    return a[0] < b[2] + gap and b[0] < a[2] + gap and a[1] < b[3] + gap and b[1] < a[3] + gap


class Plan:
    def __init__(self, ground, lamps, models, seed):
        self.ground, self.lamps, self.models = ground, lamps, models
        self.streets = find_streets([l for l in lamps if l.lumens == 5500])
        self.floods = [l for l in lamps if l.lumens > 1e5]
        self.placed = []
        self.keep = []  # boxes where no house may stand
        self.rng = np.random.default_rng(seed)

    def spot(self, name, x, z, turn, reach=None):
        """A building at a place, with its floor above the ground, or None if
        the slope is too steep for its foundation or its stairs."""
        m = self.models[name]
        lo_x, lo_z, hi_x, hi_z = m.footprint()
        corners = np.array([turned(p, turn) for p in ((lo_x, lo_z), (hi_x, hi_z))])
        lo, hi = corners.min(0) + (x, z), corners.max(0) + (x, z)
        box = (*lo, *hi)
        if lo[0] < WEST + 4 or lo[1] < NORTH + 4 or hi[0] > EAST - 4 or hi[1] > SOUTH - 4:
            return None
        h = self.ground.under(box)
        # The lowest floor that no ground comes through, below any of its houses
        # or before any of its doors.
        floors = []
        for part in m.parts or [(lo_x, lo_z, hi_x, hi_z, 0.)]:
            a = np.array([turned(p, turn) for p in (part[:2], part[2:4])])
            floors.append(self.ground.under((*(a.min(0) + (x, z)), *(a.max(0) + (x, z)))).max() + FLOOR - part[4])
        foot = []
        for dx, dz, y in m.doors:
            a, b = turned((dx, dz), turn)
            foot.append(float(self.ground.at(x + a, z + b)) - y)
        if name in HALLS:
            floors.append(self.ground.grass(box) + .04)
        floor = round(float(max(floors + foot)), 2)
        if floor + min([p[4] for p in m.parts], default=0.) - h.min() > m.depth - SPARE:
            return None
        p = Placed(name, round(x, 2), floor, round(z, 2), turn % 360, box, (float(h.min()), float(h.max())))
        p.climb = [floor - f for f in foot] or [0.]  # from the ground to each door
        if reach is not None and max(p.climb) > reach:
            return None
        return p

    def free(self, p, gap=1.2, trees=2.2):
        if any(overlap(p.box, q.box, gap) for q in self.placed) or any(overlap(p.box, k) for k in self.keep):
            return False
        if any(overlap(p.box, s.box()) for s in self.streets):
            return False
        for l in self.lamps:
            if l.lumens == 5500 and p.box[0] - 1 < l.at[0] < p.box[2] + 1 and p.box[1] - 1 < l.at[2] < p.box[3] + 1:
                return False
        t = self.ground.trees
        return not np.any((t[:, 0] > p.box[0] - trees) & (t[:, 0] < p.box[2] + trees) & (t[:, 2] > p.box[1] - trees) & (t[:, 2] < p.box[3] + trees))

    def put(self, name, x, z, turn=0):
        """For landmarks, whose place is given."""
        p = self.spot(name, x, z, turn)
        if p is None or not self.free(p, 0.):
            raise ValueError(f"No room for {name} at {x} {z}" if p else f"The ground is too steep for {name} at {x} {z}")
        self.placed.append(p)
        return p

    # ---- The middle of the town

    def landmarks(self):
        """The square lies west of the street at x = 992, the sports field
        between the floodlights, and the cathedral north of it."""
        self.square = (938.6, -1007., 987.4, -941.)
        self.court = (986., -995., 1001., -956.)  # before the cathedral
        self.put("town-hall", 948.5, -974., 90)
        self.put("market", 970.5, -997.5, 0)
        rows = [p for p in (self.spot(n, 973., -949.8, 180) for n in self.models if n.startswith("shops")) if p]
        self.put(min(rows, key=lambda p: np.mean(p.climb)).model, 973., -949.8, 180)
        self.put("fountain", 974., -973.5)
        self.put("cathedral", 1050.7, -975.4, 270)
        p = np.array([l.at for l in self.floods])
        west, east, north, south = p[:, 0].min(), p[:, 0].max(), p[:, 2].min(), p[:, 2].max()
        x, z = (west + east) / 2, (north + south) / 2
        self.field = (x - 52.5, z - 34, x + 52.5, z + 34)
        for k in (-1.5, -.5, .5, 1.5):
            self.put("stand", x + k * 24.2, z - 41.5, 0)
            self.put("stand", x + k * 24.2, z + 41.5, 180)
        for k in (-.5, .5):
            self.put("stand", x - 60.5, z + k * 24.2, 90)
            self.put("stand", x + 60.5, z + k * 24.2, 270)
        for s in (-1, 1):
            self.put("goal", x + s * 52.6, z, 90 if s < 0 else 270)
        for px in (west + 1.5, east - 1.5):
            for pz in (north, south):
                self.put_mast(px, pz, 1 if pz < z else -1)
        self.put("windmill", 1371., -520., 270)
        for x, z in ((966.5, -987.), (983., -987.), (961., -958.6), (981., -958.6), (984.5, -973.5), (965.5, -981.), (965.5, -967.), (998., -989.), (998., -962.)):
            self.put("square-lamp", x, z, 0 if x < 990 else 90)
        for z in (-984., -967.):
            self.put("uplight", 997.4, z, 270)
        self.keep += [self.square, (west - 8, north - 5, east + 8, south + 5)]

    def put_mast(self, x, z, s):
        p = self.spot("mast", x, z - s * 1.4, 0 if s > 0 else 180)
        p.y = round(float(self.ground.at(x, z - s * 1.4)), 2)
        self.placed.append(p)

    # ---- Houses along the streets

    def houses(self, most):
        middle = np.array([(self.square[0] + self.square[2]) / 2, (self.square[1] + self.square[3]) / 2])
        xs = sorted({s.middle for s in self.streets if s.along == "z"})
        zs = sorted({s.middle for s in self.streets if s.along == "x"})
        blocks = [(a, c, b, d) for a, b in zip(xs, xs[1:]) for c, d in zip(zs, zs[1:])]
        far = lambda b: np.hypot((b[0] + b[2]) / 2 - middle[0], (b[1] + b[3]) / 2 - middle[1])
        for block in sorted(blocks, key=far):
            r = far(block)
            sides = [("N", block[1], block[0], block[2], 180), ("S", block[3], block[0], block[2], 0),
                     ("W", block[0], block[1], block[3], 270), ("E", block[2], block[1], block[3], 90)]
            for k in self.rng.permutation(4):
                self.line(*sides[k], r)
            if r > 260 and self.rng.uniform() < .3:
                self.yard(block)
            if len(self.placed) >= most:
                break
        del self.placed[most:]

    def kinds(self, r):
        """What may stand at a distance from the square, and how likely."""
        rows = {"shops": 9., "terrace": 8., "tall": 4., "gabled": 1.}
        town = {"terrace": 3., "tall": 2., "gabled": 4., "villa": 2.5, "cottage": 2.}
        edge = {"gabled": 2., "villa": 1.5, "cottage": 4., "barn": 1.2}
        pick = rows if r < 150 else town if r < 235 else edge
        w = np.array(list(pick.values()))
        return list(pick), w / w.sum()

    def fitted(self, kind, at, end, street, side, turn, gap, reach):
        """A building of a kind for a lot that starts at a place along a street.
        Of the rows, it takes the one that follows the slope best."""
        same = [n for n in self.models if n.split("-")[0] == kind]
        if kind not in ("shops", "terrace"):
            same = [same[self.rng.integers(len(same))]]
        found = []
        for name in same:
            lo_x, _, hi_x, hi_z = self.models[name].footprint()
            if at + hi_x - lo_x > end - ROAD - 1.5:
                continue
            along, back = at - (lo_x if turn in (0, 270) else -hi_x), street + street_side(side) * (ROAD + .4 + hi_z + gap)
            p = self.spot(name, *((along, back) if side in "NS" else (back, along)), turn, reach)
            if p and self.free(p):
                p.wide = hi_x - lo_x
                found.append(p)
        return min(found, key=lambda p: np.mean(p.climb), default=None)

    def line(self, side, street, start, end, turn, r):
        """Fills one side of a block along a street from start to end."""
        kinds, weight = self.kinds(r)
        rng = self.rng
        at = start + ROAD + 1.5 + rng.uniform(0, 2 if r < 150 else 8 if r < 235 else 45)
        while at < end - ROAD - 5:
            gap = 0 if r < 150 else rng.uniform(0, 2.5 if r < 235 else 6)
            order = rng.choice(kinds, size=len(kinds), replace=False, p=weight)
            # First what stands low, and only then what needs many steps.
            for kind, reach in [(k, .6) for k in order] + [(k, .95 if k in ("shops", "terrace", "barn") else 1.25 if r < 235 else 1.8) for k in order]:
                p = self.fitted(kind, at, end, street, side, turn, gap, reach)
                if p:
                    self.placed.append(p)
                    at += p.wide + (rng.uniform(.9, 2.5) if r < 150 else rng.uniform(2, 13) if r < 235 else rng.uniform(22, 70))
                    break
            else:
                at += 2.

    def yard(self, block):
        """Something small behind the houses."""
        for _ in range(12):
            x, z = self.rng.uniform(block[0] + 20, block[2] - 20), self.rng.uniform(block[1] + 22, block[3] - 22)
            p = self.spot("barn" if self.rng.uniform() < .25 else "shed", x, z, 90 * int(self.rng.integers(4)), 1.4)
            if p and self.free(p, 3.):
                self.placed.append(p)
                return

    # ---- Light

    def world(self, p, point):
        a, b = turned((point[0], point[2]), p.turn)
        return p.x + a, p.y + point[1], p.z + b

    def room_lamps(self, most):
        """Weak lamps in some rooms, as (place, lumens, radius)."""
        rooms = [self.world(p, r) for p in self.placed for r in self.models[p.model].rooms]
        keep = self.rng.permutation(len(rooms))[:most]
        return [(rooms[k], int(self.rng.choice([400, 800, 1200, 2000], p=[.3, .3, .25, .15])), .1) for k in sorted(keep)]

    def lantern_lamps(self, near=190.):
        """Lamps beside the doors around the square, and beside a few others."""
        middle = (self.square[0] + self.square[2]) / 2, (self.square[1] + self.square[3]) / 2
        return [(self.world(p, l), 700, .07) for p in self.placed for l in self.models[p.model].lanterns
                if np.hypot(p.x - middle[0], p.z - middle[1]) < near or self.rng.uniform() < .08]

    def hall_lamps(self):
        """In halls and on the square. Some have a beam and a place to aim at."""
        return [(self.world(p, l), l[3] if len(l) > 3 else 2500, .1, *((l[4], self.world(p, l[5])) if len(l) > 4 else ()))
                for p in self.placed for l in self.models[p.model].inside]

    # ---- Views

    def views(self):
        """Name, key, eye, target and focal length. The first is the camera."""
        up = lambda x, z, h: (x, float(self.ground.at(x, z)) + h, z)
        first = {p.model: p for p in reversed(self.placed)}
        market, hall, church = first["market"], first["town-hall"], first["cathedral"]

        within = lambda p, x, y, z: self.world(p, (x, y, z))
        return [("home", None, up(838, -862, 74), up(1010, -985, 8), 30),
                ("street", "h", up(990.6, -1071., 1.7), up(995, -1012, 8), 24),
                ("square", "n", up(984.5, -961.5, 1.7), up(952, -986, 7), 22),
                ("arcade", "m", within(market, -12.9, 1.7, 3.1), within(market, 4, 2.4, .6), 22),
                ("front", "b", up(965, -959.5, 1.7), within(church, 0, 23, 45), 19),
                ("nave", "k", within(church, -.4, 1.75, -14.5), within(church, 0, 11, 45), 22),
                ("aisle", "o", within(church, 9, 1.7, 36), within(church, 5.5, 6, 0), 22),
                ("tower", "j", within(church, 7.2, 41., 46.9), within(church, -12, 6, 130), 26),
                ("hall", "u", within(hall, 0, 20, 10.7), within(hall, 0, 9, 60), 22),
                ("air", "l", up(790, -720, 175), up(985, -955, 0), 30)]

    def glass_views(self):
        """The rose from the crossing, its light on the floor and on a pillar,
        and the front. p counts from the west front, as in cathedral.py."""
        church = next(p for p in self.placed if p.model == "cathedral")
        nave = lambda x, y, p: self.world(church, (x, y, Z0 - p))
        rose = nave(.5, 1.75, 60.5), nave(0, 12.5, .75)
        front = next(v for v in self.views() if v[0] == "front")
        return [("home", None, *rose, 30), ("rose", "k", *rose, 45), ("patch", "n", nave(.4, 3.6, 37), nave(-1.7, 0, 27.5), 24),
                ("pillar", "o", nave(-.6, 1.75, 19.5), nave(-5.4, 3.3, 28.8), 32), front]


def street_side(side):
    return 1 if side in "NW" else -1
