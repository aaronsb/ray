"""Paving for the streets and the square, and a post for each street lamp. Both
follow the ground, so they come in pieces that stand in one place only.
"""
import numpy as np

from buildings import Building
from solids import box, lathe, move, sheet, turn

HALF = 4.       # of the width of the paving
CELL = 4.       # along a street
LIFT = .1       # above the ground, so that coarse ground in the distance stays below
PIECE = 230.    # side of the squares that share a mesh


def slab(ground, x, z):
    gx, gz = np.meshgrid(x, z)
    top = ground.at(gx, gz) + LIFT
    return sheet(x, z, top - .5, top)[:2]  # its texture lies flat


def post(away):
    """Holds a lamp at the origin, 7 m above the ground. The pole stands beside
    it, on the side that away tells."""
    head = lathe([(0, .17), (.3, .17), (.07, .34), (0, .34)], 6)
    arm = box(-.03, .3, -.03, 1.25, .36, .03)
    pole = lathe([(0, -7.7), (.15, -7.7), (.15, -6.5), (.075, -6.4), (.05, .5), (0, .5)], 6)
    return [turn(s, away) for s in (head, arm, move(pole, 1.25))]


def pieces(ground, streets, squares):
    """Meshes with paving and posts, as (name, x, y, z, model)."""
    made = {}

    def piece(x, z):
        key = int(x // PIECE), int(z // PIECE)
        if key not in made:
            px, pz = (key[0] + .5) * PIECE, (key[1] + .5) * PIECE
            m = Building()
            m.origin = px, pz  # paving of all pieces runs on, as its texture counts in the scene
            made[key] = (m, px, round(float(ground.at(np.clip(px, 700, 1700), np.clip(pz, -1320, -340)))), pz)
        return made[key]

    def add(material, solid, x, z):
        m, px, py, pz = piece(x, z)
        m.add(material, move(solid, -px, -py, -pz))

    for s in streets:
        a, b = s.start - 6, s.end + 6
        side = s.middle + HALF * np.array([-1, -1 / 3, 1 / 3, 1])
        cuts = np.linspace(a, b, max(2, int((b - a) / 100) + 2))
        for low, high in zip(cuts, cuts[1:]):
            way = np.linspace(low, high, max(2, int((high - low) / CELL) + 2))
            x, z = (way, side) if s.along == "x" else (side, way)
            add("cobbles", slab(ground, x, z), x.mean(), z.mean())
        for l in s.lamps:
            x, y, z = l.at
            off = (z if s.along == "x" else x) - s.middle
            away = (270 if off > 0 else 90) if s.along == "x" else (0 if off > 0 else 180)
            for part in post(away):
                add("iron", move(part, x, y, z), x, z)
    for x0, z0, x1, z1 in squares:
        x, z = (np.linspace(a, b, int((b - a) / 3) + 1) for a, b in ((x0, x1), (z0, z1)))
        add("cobbles", slab(ground, x, z), x.mean(), z.mean())
    return [(f"streets-{i}", x, y, z, m) for i, (_, (m, x, y, z)) in enumerate(sorted(made.items()))]
