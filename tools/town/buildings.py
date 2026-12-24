"""The houses of the town and what stands between them, in meters.

Every model stands with its floor at y = 0 and its front toward +z. It goes
down below the floor by its depth, so that it reaches the ground on a slope.
Houses are hollow: walls have a thickness, windows are open, and a lamp in a
room shines out of them.
"""
import numpy as np

from solids import (Model, arch, area, box, circle, column, extrude, lathe, lay, loft, mirror, move, opening, rect, sheet, sweep, turn, unrolled)

# The share of light that comes back, in red, green and blue. The names are those
# of the materials in the OBJ files, and a texture can go by them. Four surfaces
# keep one name everywhere: limestone, plaster, roof-tile and cobbles. After a dash,
# plaster and roof tiles have their color, as a file has one color for each name.
# Limestone and footings tell masonry with joints, the wall, from a single stone,
# such as a sill, a column or a step. A pier is built of large blocks, and the
# slabs of a floor have a pattern of their own.
COLORS = {"limestone-wall": (.56, .52, .44), "limestone-stone": (.56, .52, .44), "limestone-pier": (.56, .52, .44), "limestone-floor": (.56, .52, .44), "cobbles": (.30, .29, .27),
          "plaster-white": (.72, .69, .62), "plaster-rib": (.60, .54, .44), "plaster-ochre": (.66, .50, .28), "plaster-rose": (.62, .40, .32), "plaster-green": (.42, .47, .36),
          "roof-tile-red": (.42, .16, .09), "roof-tile-brown": (.28, .15, .09), "slate": (.13, .15, .18),
          "footing-wall": (.34, .32, .29), "footing-stone": (.34, .32, .29), "flagstones": (.30, .29, .27), "concrete": (.46, .46, .44), "terracotta": (.42, .16, .09),
          "wood": (.30, .19, .10), "wood-pew": (.30, .19, .10), "timber": (.17, .10, .06), "frame": (.09, .06, .045), "iron": (.05, .055, .06), "straw": (.66, .50, .28),
          "paint-green": (.42, .47, .36), "cloth-red": (.50, .09, .07), "cloth-green": (.42, .47, .36), "cloth-white": (.72, .69, .62),
          "gold": (.65, .45, .12), "water": (.06, .13, .15), "white": (.78, .78, .76)}

WALL = .4
SLAB = .25


class Building(Model):
    """A model with what the plan needs to know of it."""

    def __init__(self, depth=4., door=None):
        super().__init__()
        self.depth = depth  # how far it goes down below its floor
        self.door = door    # x and z of the foot of its stairs, if it has a door
        self.doors = []     # x, z and floor of each door of a house
        self.parts = []     # lowest and highest x and z of each house in a row, and its floor
        self.rooms = []     # where a lamp may hang
        self.lanterns = []  # and those beside the doors
        self.inside = []    # and in a hall that one walks through
        self.size = None

    def footprint(self):
        """The lowest x and z, then the highest, of all that stands there."""
        if self.size is None:
            lo, hi = self.bounds()
            self.size = lo[0], lo[2], hi[0], hi[2]
        return self.size


def ring(x0, z0, x1, z1, y):
    """A rectangle in space, for lofts that go up."""
    return np.array([(x0, y, z1), (x1, y, z1), (x1, y, z0), (x0, y, z0)], float)


def window(m, x, y, w, h, place, shutters=None, bars=(2, 2), cross=.07):
    """A frame with open panes and a sill, set back in a wall whose outer face
    is z = 0 before place moves it. Returns the hole for the wall."""
    nx, ny = bars
    xs, ys = np.linspace(-w / 2 - .02, w / 2 + .02, nx + 1), np.linspace(-.02, h + .02, ny + 1)
    panes = [rect(xs[i] + cross / 2 + (i == 0) * .03, ys[j] + cross / 2 + (j == 0) * .03, xs[i + 1] - cross / 2 - (i == nx - 1) * .03,
                  ys[j + 1] - cross / 2 - (j == ny - 1) * .03) for i in range(nx) for j in range(ny)]
    m.add("frame", place(move(extrude([rect(xs[0], ys[0], xs[-1], ys[-1])] + panes, .06, -.24), x, y)))
    m.add("limestone-stone", place(box(x - w / 2 - .1, y - .12, -.2, x + w / 2 + .1, y - .001, .09)))
    if shutters:
        for s in (-1, 1):
            at = x + s * (w / 2 + w / 4 + .04)
            m.add(shutters, place(box(at - w / 4, y, -.02, at + w / 4, y + h, .05)))
    return rect(x - w / 2, y, x + w / 2, y + h)


def door(m, x, y, w, h, place, material="wood"):
    m.add(material, place(box(x - w / 2 - .02, y - .02, -.3, x + w / 2 + .02, y + h + .02, -.22)))
    for s in (-1, 1):  # two raised panels
        m.add(material, place(box(x - w * .36, y + .15 + (s > 0) * h * .48, -.23, x + w * .36, y + (h * .46 if s < 0 else h - .15), -.19)))
    m.add("limestone-stone", place(box(x - w / 2 - .18, y + h, -.1, x + w / 2 + .18, y + h + .18, .06)))
    return rect(x - w / 2, y - .03, x + w / 2, y + h)


def stoop(m, x, z, w=1.7, out=1.2, steps=10, side=1):
    """A landing before a door, with stairs that run down along the wall."""
    rise, run = .18, .28
    profile = [(-w / 2, -m.depth), (-w / 2, -.02), (w / 2, -.02)]
    for k in range(1, steps + 1):
        profile += [(w / 2 + (k - 1) * run, -k * rise), (w / 2 + k * run, -k * rise)]
    profile += [(w / 2 + steps * run, -m.depth)]
    s = extrude(np.array(profile)[::-1], out + .05, z - .05)
    if side < 0:
        s = mirror(s)
    m.add("footing-stone", move(s, x))
    m.door = (x + side * (w / 2 + steps * run / 2), z + out)
    m.doors.append((x, z + out / 2, 0.))


def steps_down(m, x, z, w=1.5, out=.45, steps=5):
    """A few steps from a door straight to the street."""
    rise, run = .17, .27
    profile = [(z - .05, -m.depth), (z - .05, -.02), (z + out, -.02)]
    for k in range(1, steps + 1):
        profile += [(z + out + (k - 1) * run, -.02 - k * rise), (z + out + k * run, -.02 - k * rise)]
    profile += [(z + out + steps * run, -m.depth)]
    m.add("footing-stone", turn(extrude(np.array(profile)[::-1], w, -x - w / 2), -90))
    m.door = (x, z + out + steps * run)
    m.doors.append((x, z + out / 2, 0.))


def lantern(m, x, z, y=2.45):
    """A small lamp on an arm, before a wall whose face is at z."""
    m.add("iron", box(x - .06, y - .1, z - .02, x + .06, y + .32, z + .03), box(x - .015, y + .2, z, x + .015, y + .24, z + .3),
          move(lathe([(0, .13), (.17, .13), (.04, .26), (0, .26)], 6), x, y, z + .3))
    m.lanterns.append((x, y, z + .3))


def gable_roof(m, w, d, y, pitch, material, over=.5, ends=.4, thick=.2, z=0., x=0., ridge=True):
    """Two slopes with the ridge along x, over walls that end at height y."""
    k = np.tan(np.radians(pitch))
    half, top = d / 2, y + d / 2 * k
    a, b = half + over, y - over * k
    profile = np.array([(-a, b), (0, top), (a, b), (a, b + thick), (0, top + thick / np.cos(np.radians(pitch))), (-a, b + thick)])
    m.add(material, move(turn(extrude(profile, w + 2 * ends, -w / 2 - ends), 90), x, 0, z))
    if ridge:
        m.add(material, move(turn(extrude(circle(0, top + thick / np.cos(np.radians(pitch)), .13, 6), w + 2 * ends + .06, -w / 2 - ends - .03), 90), x, 0, z))
    return top


def hip_roof(m, w, d, y, pitch, material, over=.5, thick=.2, x=0., z=0.):
    k = np.tan(np.radians(pitch))
    a, b, run = w / 2 + over, d / 2 + over, min(w, d) / 2 + over - .1
    low = y - over * k
    m.add(material, move(loft([ring(-a, -b, a, b, low), ring(-a, -b, a, b, low + thick), ring(-a + run, -b + run, a - run, b - run, low + thick + run * k)]), x, 0, z))
    m.add("frame", move(loft([ring(-a + .08, -b + .08, a - .08, b - .08, low - .12), ring(-a + .08, -b + .08, a - .08, b - .08, low + .02)]), x, 0, z))
    return low + thick + run * k


def chimney(m, x, z, low, top, w=.7, d=.6):
    m.add("limestone-wall", box(x - w / 2, low, z - d / 2, x + w / 2, top, z + d / 2), box(x - w / 2 - .08, top - .25, z - d / 2 - .08, x + w / 2 + .08, top - .08, z + d / 2 + .08))
    m.add("terracotta", *[move(lathe([(0, top - .02), (.12, top - .02), (.09, top + .35), (0, top + .35)], 8), x + s * w * .24, 0, z) for s in (-1, 1)])


def shell(m, w, d, heights, walls, plaster, split=None, gable=None):
    """Foundation, floors and four walls. walls holds, for front, right, back
    and left, a function that adds windows and doors and returns their holes.
    gable is the height of the peak of the side walls. Rooms are split at x."""
    top = heights[-1]
    m.parts = [(-w / 2 - .08, -d / 2 - .08, w / 2 + .08, d / 2 + .08, 0.)]
    m.add("footing-wall", box(-w / 2 - .08, -m.depth, -d / 2 - .08, w / 2 + .08, 0, d / 2 + .08))
    m.corner = -w / 2, d / 2
    for i in range(4):
        wide = w if i % 2 == 0 else d - 2 * WALL + .1
        out = d / 2 if i % 2 == 0 else w / 2
        place = lambda s, i=i, out=out: turn(move(s, 0, 0, out), 90 * i)
        shape = rect(-wide / 2, -.5, wide / 2, top)
        if gable and i % 2:
            lean = (gable - top) / (d / 2)
            shape = np.array([(-wide / 2, -.5), (wide / 2, -.5), (wide / 2, top + lean * (d - wide) / 2 + .03), (0, gable + .03), (-wide / 2, top + lean * (d - wide) / 2 + .03)])
        m.add(plaster, place(extrude([shape] + (walls[i](place) if walls[i] else []), WALL, -WALL)))
    if gable:  # the wedge between a long wall and the roof
        wedge = np.array([(d / 2 - WALL, top - .02), (d / 2, top - .02), (d / 2, top), (d / 2 - WALL, top + (gable - top) / (d / 2) * WALL)])
        for s in (90, -90):
            m.add(plaster, turn(extrude(wedge * (1, 1), w, -w / 2), s))
    a, b = w / 2 - WALL + .05, d / 2 - WALL + .05
    m.add("wood", box(-a, -.01, -b, a, .02, b))
    for h in heights:
        m.add("wood", box(-a, h - SLAB, -b, a, h - .002, b))
    low = 0
    for h in heights:
        if split is not None:
            m.add("plaster-white", box(split - .08, low + .02, -b, split + .08, h - SLAB, b))
        for lo, hi in ([(-a, split), (split, a)] if split is not None else [(-a, a)]):
            m.rooms.append(((lo + hi) / 2, h - SLAB - .55, 0.))
        low = h


def house(w, d, storeys, front, plaster, roof, pitch=42, style="gable", back=(), sides=(), shutters=None, split=None, tall=2.75, attic=True, depth=4., entry=None):
    """front lists, for each floor, windows as x and the door as "d" and x."""
    m = Building(depth)
    heights = [tall * (k + 1) + .1 for k in range(storeys)]
    top = heights[-1]
    low = [0] + heights[:-1]
    peak = top + d / 2 * np.tan(np.radians(pitch)) if style != "hip" else None

    def openings(rows, at):
        def make(place):
            out = []
            for y, row in zip(low, rows):
                for x in row:
                    if isinstance(x, tuple):
                        out.append(door(m, x[1], .02, 1.05, 2.1, place))
                    else:
                        out.append(window(m, x, y + .9, 1., 1.35, place, shutters if at == "front" else None, (2, 2) if at == "front" else (2, 1)))
            if at == "side" and peak and attic:
                out.append(window(m, 0, top + .55, .7, .9, place, None, (2, 1)))
            return out
        return make

    side = openings(sides, "side")
    shell(m, w, d, heights, [openings(front, "front"), side, openings(back, "back"), side], plaster, split, peak)
    if style == "hip":
        ridge = hip_roof(m, w, d, top, pitch, roof)
    else:
        ridge = gable_roof(m, w, d, top, pitch, roof)
    for x in front[0]:
        if isinstance(x, tuple):
            stoop(m, x[1], d / 2, side=entry or (1 if x[1] <= 0 else -1))
            if attic:  # below the eaves, and beside the columns of a villa
                off = 1.45 if style == "hip" else .95
                lantern(m, x[1] + (-off if x[1] <= 0 else off), d / 2, 2.45 if storeys > 1 else 1.8)
    m.ridge = ridge
    return m


def cottage(plaster="plaster-white", roof="roof-tile-red"):
    m = house(9, 7, 1, [[-3, ("d", -.6), 1.3, 3.2]], plaster, roof, 46, back=[[-2.6, 2.6]], split=.35, shutters="paint-green")
    chimney(m, 2.6, -.9, m.rooms[0][1], m.ridge + .7)
    return m


def gabled(plaster="plaster-ochre", roof="roof-tile-red"):
    m = house(10.5, 8.5, 2, [[-3.6, -1.5, ("d", .7), 3.4], [-3.6, -1.5, .7, 3.4]], plaster, roof, 42, back=[[-3, 3], [-3, 0, 3]], sides=[[-1.6], [-1.6, 1.6]], split=-.4, shutters="wood")
    chimney(m, -3.2, -1.2, 5.4, m.ridge + .8)
    chimney(m, 3.9, .8, 5.4, m.ridge + .8)
    return m


def tall(plaster="plaster-rose", roof="roof-tile-brown"):
    """Its gable looks to the street, with a hoist below the peak."""
    m = Building(4.)
    w, d = 7.6, 11.
    heights = [2.85, 5.6, 8.35]
    peak = heights[-1] + w / 2 * np.tan(np.radians(52))
    body = Building(4.)

    def front(place):
        out = [door(body, -2.2, .02, 1.05, 2.1, place), window(body, 1.1, .8, 2.3, 1.5, place, None, (4, 2))]
        out += [window(body, x, y + .85, 1.05, 1.45, place, "paint-green") for y in heights[:2] for x in (-2., 1.6)]
        return out + [window(body, 0, heights[2] + .7, 1.1, 1.5, place)]

    def rear(place):
        return [window(body, x, y + .9, 1., 1.35, place, None, (2, 1)) for y in [0] + heights[:2] for x in (-1.8, 1.8)] + [window(body, 0, heights[2] + .8, .8, 1.1, place)]

    def flank(place):
        return [window(body, x, y + .9, .9, 1.35, place, None, (2, 1)) for y in heights[:2] for x in (-2.8, 2.8)]

    # Built with the ridge along x, then turned to the street.
    shell(body, d, w, heights, [flank, front, flank, rear], plaster, 0., peak)
    ridge = gable_roof(body, d, w, heights[-1], 52, roof)
    chimney(body, -2.6, 1.4, 8., ridge + .6)
    body.add("timber", box(d / 2 - .5, ridge - .75, -.09, d / 2 + 1.1, ridge - .55, .09))
    m.join(body, lambda s: turn(s, -90))
    m.rooms = [(-z, y, x) for x, y, z in body.rooms]
    m.parts = [(-w / 2 - .08, -d / 2 - .08, w / 2 + .08, d / 2 + .08, 0.)]
    stoop(m, -2.2, d / 2, side=1)
    lantern(m, -3.2, d / 2)
    return m


def villa(plaster="plaster-white", roof="slate"):
    m = house(13, 10, 2, [[-4.8, -2.6, ("d", 0), 2.6, 4.8], [-4.8, -2.6, 0, 2.6, 4.8]], plaster, roof, 34, "hip",
              back=[[-4, 0, 4], [-4, 0, 4]], sides=[[-2.4, 2.4], [-2.4, 2.4]], split=1.3, tall=3.1)
    for s in (-1, 1):
        chimney(m, s * 3.4, -.6, 6., m.ridge + .9, .9)
    m.add("limestone-stone", box(-6.58, 3.05, -5.08, 6.58, 3.2, 5.08))  # a band around the house
    for s in (-1, 1):
        m.add("limestone-stone", move(lathe([(0, -.05), (.2, -.05), (.2, .12), (.14, .2), (.12, 2.35), (.2, 2.45), (.2, 2.55), (0, 2.55)], 6), s * .75, 0, 5.95))
    m.add("limestone-stone", box(-1.05, 2.53, 4.95, 1.05, 2.75, 6.2))
    return m


def unit(w, d, heights, plaster, roof, shop=None, pitch=40):
    """A narrow house of a row, with blind side walls."""
    m = Building(4.5)
    top = heights[-1]
    peak = top + d / 2 * np.tan(np.radians(pitch))

    def front(place):
        out = []
        if shop:
            at, wide = w / 2 - .85, w - 2.7
            out += [door(m, at, .02, 1., 2.3, place), window(m, -.75, .55, wide, 2.05, place, None, (4, 1))]
            m.add("frame", place(box(-w / 2 + .25, 2.75, -.05, w / 2 - .25, 3.2, .1)))
            blind = np.array([(0, 2.72), (1.25, 2.2), (1.25, 2.14), (0, 2.6)])[::-1]
            m.add(shop, place(turn(extrude(blind, wide + .3, .75 - wide / 2 - .15), -90)))
        else:
            out += [door(m, -w / 2 + 1.05, .02, 1., 2.15, place), window(m, .8, .85, 1.5, 1.45, place, None, (3, 2))]
        for y in heights[:-1]:
            out += [window(m, x, y + .85, .95, 1.5, place) for x in ([-w / 4, w / 4] if w < 7 else [-w * .31, 0, w * .31])]
        return out

    def rear(place):
        return [window(m, x, y + .9, .95, 1.35, place, None, (2, 1)) for y in [0] + heights[:-1] for x in (-w / 4, w / 4)]

    shell(m, w, d, heights, [front, None, rear, None], plaster, None, peak)
    ridge = gable_roof(m, w, d, top, pitch, roof, ends=.02 if shop else .05, over=.35)
    chimney(m, w / 2 - .5, -1.2, top - .5, ridge + .7)
    at = w / 2 - .85 if shop else -w / 2 + 1.05
    steps_down(m, at, d / 2)
    lantern(m, at + (-.85 if shop else .9), d / 2, 2.35)
    return m


def row(units, step):
    """Houses wall to wall. Each floor lies a step above the one to its left, so
    that a row can follow a street uphill or downhill."""
    m = Building(units[0].depth)
    x = -sum(u.wide for u in units) / 2
    for k, u in enumerate(units):
        at, y = x + u.wide / 2, (k - (len(units) - 1) / 2) * step
        m.join(u, lambda s: move(s, at, y))
        m.rooms += [(rx + at, ry + y, rz) for rx, ry, rz in u.rooms]
        m.lanterns += [(rx + at, ry + y, rz) for rx, ry, rz in u.lanterns]
        m.doors += [(dx + at, dz, y) for dx, dz, _ in u.doors]
        m.parts += [(x, u.parts[0][1], x + u.wide, u.parts[0][3], y)]
        x += u.wide
    m.door = m.doors[len(units) // 2][0], units[0].door[1]
    return m


def shops(step=0.):
    out = []
    for w, h, p, r, c in ((7.2, [3.3, 6.1, 8.7], "plaster-ochre", "roof-tile-red", "cloth-red"), (6.6, [3.3, 6.0], "plaster-white", "roof-tile-brown", "cloth-green"),
                          (7.4, [3.3, 6.2, 9.1], "plaster-rose", "roof-tile-red", "cloth-white")):
        u = unit(w, 9., h, p, r, c)
        u.wide = w
        out.append(u)
    return row(out, step)


def terrace(step=0.):
    out = []
    for w, h, p, r in ((5.6, [2.9, 5.6], "plaster-white", "roof-tile-red"), (5.6, [2.9, 5.6], "plaster-green", "roof-tile-red"), (6., [2.9, 5.6, 8.1], "plaster-ochre", "roof-tile-brown"), (5.6, [2.9, 5.6], "plaster-rose", "roof-tile-red")):
        u = unit(w, 8.4, h, p, r)
        u.wide = w
        out.append(u)
    return row(out, step)


def shed():
    m = house(4.2, 3.4, 1, [[("d", -.6)]], "wood", "roof-tile-brown", 38, sides=[], tall=2.35, attic=False)
    return m


def barn():
    """Open at both ends, with posts that carry the roof."""
    m = Building(4.5)
    w, d, top, pitch = 18., 11., 4.6, 44
    peak = top + d / 2 * np.tan(np.radians(pitch))
    body = Building(4.5)

    def gate(place):
        for s in (-1, 1):  # the leaves stand open against the wall
            leaf = box(s * 3. - 1., .05, .03, s * 3. + 1., 3.9, .1)
            brace = [np.array([(s * 3. - .95, .3), (s * 3. - .65, .3), (s * 3. + .95, 3.6), (s * 3. + .65, 3.6)])]
            body.add("wood", place(leaf))
            body.add("timber", place(extrude(brace, .04, .09)), place(box(s * 3. - 1., 3.4, .09, s * 3. + 1., 3.7, .14)), place(box(s * 3. - 1., .25, .09, s * 3. + 1., .55, .14)))
        return [rect(-1.95, -.01, 1.95, 3.9), rect(-.6, 6.2, .6, 7.6)]

    def slits(place):
        for x in np.linspace(-w / 2 + .15, w / 2 - .15, 7):
            body.add("timber", place(box(x - .13, 0, -.05, x + .13, top - .1, .07)))
        return [rect(x - .12, 1.6, x + .12, 3.4) for x in np.linspace(-7.3, 7.3, 6) + .001]

    body.add("footing-wall", box(-w / 2 - .1, -4.5, -d / 2 - .1, w / 2 + .1, 0, d / 2 + .1))
    for i, holes in enumerate((slits, gate, slits, gate)):
        wide = w if i % 2 == 0 else d - .3
        out = d / 2 if i % 2 == 0 else w / 2
        place = lambda s, i=i, out=out: turn(move(s, 0, 0, out), 90 * i)
        shape = rect(-wide / 2, -.5, wide / 2, top)
        if i % 2:
            lean = (peak - top) / (d / 2)
            shape = np.array([(-wide / 2, -.5), (wide / 2, -.5), (wide / 2, top + lean * .15 + .03), (0, peak + .03), (-wide / 2, top + lean * .15 + .03)])
        body.add("wood", place(extrude([shape] + holes(place), .2, -.2)))
    gable_roof(body, w, d, top, pitch, "roof-tile-brown", over=.8, ends=.7)
    for x in (-4.5, 0, 4.5):
        for z in (-2.6, 2.6):
            body.add("timber", box(x - .14, -.02, z - .14, x + .14, 7., z + .14))
            body.add("timber", sweep([(x, 4.2, z), (x, 5.2, z * .55)], (1, 0, 0), rect(-.08, -.08, .08, .08)))
        body.add("timber", box(x - .11, 4.9, -4.4, x + .11, 5.2, 4.4))
    for z in (-2.6, 2.6):
        body.add("timber", box(-w / 2 + .1, 6.7, z - .12, w / 2 - .1, 6.95, z + .12))
    for k, (x, z) in enumerate(((-6.5, -3.9), (-5.1, -3.9), (-5.8, -3.9), (6.6, 3.8))):  # bales
        body.add("straw", box(x - .6, .0 + (k == 2) * .8, z - .5, x + .6, .8 + (k == 2) * .8, z + .5))
    m.join(body, lambda s: turn(s, 90))
    m.rooms = [(0, 4.4, -4.5), (0, 4.4, 4.5)]
    m.door = (0, w / 2 + .5)
    m.doors = [(0, w / 2 + .5, 0.)]
    return m


ROUND = [(0, 0), (.42, 0), (.42, .22), (.34, .3), (.36, .4), (.27, .48), (.25, 1.6), (.23, 2.75), (.29, 2.8), (.24, 2.86), (.36, 3.08), (.4, 3.1), (.4, 3.3), (0, 3.3)]


def pillar(size=1., high=3.3, steps=14):
    """A round column with a base and a capital."""
    return lathe([(r * size, y if y < 2 else high - (3.3 - y)) for r, y in ROUND], steps)


def vault(half_x, half_z, spring, rise, thick, steps=6, pointed=True, back=None):
    """A cross vault over a bay around the origin, with its feet at height
    spring. Arches along both sides reach the same height, so the creases run
    straight from corner to corner."""
    profile = arch(1., rise / half_x if pointed else 1., steps)
    t = np.linspace(-1, 1, 2 * steps + 1)
    x = np.unique(np.round(profile[:, 0], 9))
    y = np.interp(np.abs(x), profile[steps:, 0], profile[steps:, 1])
    y = y / y.max() * rise
    high = np.maximum(y[None, :], y[:, None])
    gone = spring + high
    top = np.maximum(gone + thick, back if back is not None else -1e9)
    return unrolled(sheet(x * half_x, x * half_z, gone, top), len(x), len(x))


def long_arches(n, bay, spring, half, top, over=.28):
    """The outline of a wall over n round arches on columns a bay apart. It ends
    a little past the last ones."""
    end = n * bay / 2 + over
    out = [(-end, spring)]
    for i in range(n):
        out += [tuple(p) for p in arch(half, half, 7) + ((i - (n - 1) / 2) * bay, spring)]
    return np.array(out + [(end, spring), (end, top), (-end, top)])


def market():
    """A hall on columns with round arches, open on all sides, that one walks
    through, and a floor above it."""
    m = Building(4.)
    n, bay, d = 6, 4.6, 9.2
    w = n * bay
    spring, half = 3.3, 1.9
    top = spring + half + .75
    m.add("footing-wall", box(-w / 2 - .9, -4., -d / 2 - .9, w / 2 + .9, 0, d / 2 + .9))
    for k in range(1, 7):  # steps on the long sides
        for s in (-1, 1):
            z = d / 2 + .85 + k * .32
            m.add("footing-stone", box(-w / 2 - .9, -4., min(s * z, s * (z - .4)), w / 2 + .9, -.17 * k, max(s * z, s * (z - .4))))
    for i in range(n + 1):
        for j in range(3):
            m.add("limestone-stone", move(pillar(), -w / 2 + i * bay, 0, (j - 1) * bay))
    for j in range(3):
        m.add("limestone-wall", move(extrude(long_arches(n, bay, spring, half, top), .56, -.28), 0, 0, (j - 1) * bay))
    for i in range(n + 1):
        m.add("limestone-wall", move(turn(extrude(long_arches(2, bay, spring, half, top, -.28), .56, -.28), 90), -w / 2 + i * bay))
    for i in range(n):
        for j in range(2):
            m.add("plaster-white", move(vault(bay / 2, bay / 2, spring, half + .12, .12, 5, False), -w / 2 + (i + .5) * bay, 0, (j - .5) * bay))
    m.add("limestone-stone", box(-w / 2 - .45, top - .02, -d / 2 - .45, w / 2 + .45, top + .25, d / 2 + .45))
    upper = Building(0.)
    y = top + .25
    a, b = w / 2 + .28, d / 2 + .28
    peak = 3.1 + b * np.tan(np.radians(40))

    def long(place):
        return [window(upper, x, .8, 1.1, 1.6, place, "wood") for x in (np.arange(n) - (n - 1) / 2) * bay]

    def short(place):
        return [window(upper, x, .8, 1.1, 1.6, place) for x in (-2.3, 2.3)] + [window(upper, 0, 3.9, 1., 1.4, place)]

    upper.depth = .05
    shell(upper, 2 * a, 2 * b, [3.1], [long, short, long, short], "plaster-ochre", 0., peak)
    ridge = gable_roof(upper, 2 * a, 2 * b, 3.1, 40, "roof-tile-red", over=.7, ends=.5)
    m.join(upper, lambda s: move(s, 0, y), y)
    m.rooms = [(x, y + h, z) for x, h, z in upper.rooms]
    # A small tower on the ridge for the bell of the market.
    m.add("wood", box(-.8, y + ridge - 1.2, -.8, .8, y + ridge + .9, .8))
    for sx in (-1, 1):
        for sz in (-1, 1):
            m.add("wood", box(sx * .68 - .1, y + ridge + .85, sz * .68 - .1, sx * .68 + .1, y + ridge + 2.3, sz * .68 + .1))
    m.add("slate", loft([ring(-1.05, -1.05, 1.05, 1.05, y + ridge + 2.25), ring(-1.05, -1.05, 1.05, 1.05, y + ridge + 2.4), ring(-.05, -.05, .05, .05, y + ridge + 4.6)]))
    m.add("gold", move(lathe([(.1, 0), (.33, .05), (.25, .35), (.12, .6), (0, .65)], 10), 0, y + ridge + 1.5))
    m.door = (0, d / 2 + 2.8)
    m.inside = [((i - 2.5) * bay, 4.1, (j - .5) * bay) for i in (0, 2, 3, 5) for j in range(2)]
    return m


def town_hall():
    m = Building(5.)
    w, d, heights = 24., 13., [4.4, 8.6]
    f = d / 2

    def tall_window(x, y, place):
        hole = opening(x, y, y + 1.7, .65, .65, 4)
        m.add("frame", place(box(x - .035, y - .02, -.24, x + .035, y + 2.36, -.18)), place(box(x - .67, y + 1.05, -.24, x + .67, y + 1.12, -.18)))
        m.add("limestone-stone", place(box(x - .8, y - .14, -.2, x + .8, y - .001, .12)))
        return hole

    def front(place):
        out = [tall_window(x, y + .9, place) for y in (0, heights[0]) for x in (-10, -7.2, -4.4, 4.4, 7.2, 10)]
        return out + [opening(0, -.01, 2.2, 1.2, 1.2)]

    def rear(place):
        return [tall_window(x, y + .9, place) for y in (0, heights[0]) for x in (-9, -5.4, -1.8, 1.8, 5.4, 9)]

    def flank(place):
        return [tall_window(x, y + .9, place) for y in (0, heights[0]) for x in (-3.6, 0, 3.6)]

    shell(m, w, d, heights, [front, flank, rear, flank], "plaster-ochre", None)
    m.parts = []  # the tower belongs to it too
    m.rooms = [(x, y, z) for y in (3.4, 7.6) for x in (-8, 0, 8) for z in (0.,)]
    for y in (heights[0] - .12, heights[1] - .35):  # bands of stone
        m.add("limestone-stone", extruded_band(w, d, y, .3, .14))
    for x in (-w / 2, w / 2):
        for z in (-f, f):
            m.add("limestone-wall", box(x - .35 if x < 0 else x - .25, 0, z - .35 if z < 0 else z - .25, x + .25 if x < 0 else x + .35, heights[1], z + .25 if z < 0 else z + .35))
    ridge = hip_roof(m, w, d, heights[1], 45, "slate", over=.7)
    # The tower stands half in the front, on four piers. One enters below it.
    a, t = 2.9, .7
    z = f + 1.6
    m.corner = None
    m.add("footing-wall", box(-a - .1, -5., f - .5, a + .1, -.001, z + a + .1))
    m.corner = -a, z + a
    body, crown = 17.5, 23.
    for i in range(4):
        wide = 2 * a if i % 2 == 0 else 2 * a - 2 * t + .1
        place = lambda s, i=i: move(turn(move(s, 0, 0, a), 90 * i), 0, 0, z)
        holes = [opening(0, 18.4, 20.6, 1.05, 1.05), opening(0, 11.6, 13., .45, .45, 4)]
        if i != 2:
            holes.append(opening(0, -.01 if i == 0 else .9, 3., 1.3, 1.3))
            face = place(extrude(circle(0, 15.9, 1.15, 24), .12, -.02))
            m.add("white", face)
            m.add("iron", place(extrude([circle(0, 15.9, 1.3, 24), circle(0, 15.9, 1.12, 24)], .2, -.02)),
                  place(box(-.05, 15.9, .08, .05, 16.8, .13)), place(box(0, 15.85, .08, .65, 15.95, .13)))
        else:
            holes.append(rect(-1.25, -.01, 1.25, 4.1))
        shape = rect(-wide / 2, -.5, wide / 2, crown)
        m.add("limestone-wall", place(extrude([shape] + holes, t, -t)))
    for y in (5.2, 10.6, body, crown - .3):
        m.add("limestone-stone", move(extruded_band(2 * a, 2 * a, y, .35, .22), 0, 0, z))
    for y in (5.4, body + .2):
        m.add("wood", box(-a + .6, y, z - a + .6, a - .6, y + .25, z + a - .6))
    m.add("gold", move(lathe([(.35, 0), (1.05, .1), (.8, .5), (.55, 1.2), (.25, 1.5), (0, 1.55)], 14), 0, 19.6, z))
    m.add("timber", box(-a + .5, 21.1, z - .12, a - .5, 21.4, z + .12))
    top = crown + .3
    m.add("slate", move(loft([ring(-a - .5, -a - .5, a + .5, a + .5, top - .3), ring(-a - .5, -a - .5, a + .5, a + .5, top), ring(-1.9, -1.9, 1.9, 1.9, top + 2.1), ring(-.06, -.06, .06, .06, top + 9.5)]), 0, 0, z))
    m.add("gold", move(lathe([(0, 0), (.28, .15), (.28, .4), (.05, .6), (.03, 1.8), (0, 1.85)], 10), 0, top + 9.4, z))
    # Steps down from the gate.
    out = z + a
    for k in range(1, 11):
        m.add("footing-stone", box(-a + .3, -5., out + (k - 1) * .32 - .05, a - .3, -.17 * k, out + k * .32))
    m.door = (0, out + 3.3)
    m.rooms += [(0, 9.5, z)]
    m.inside = [(0, 4.6, z), (0, 21.9, z)]
    return m


def extruded_band(w, d, y, high, out):
    """A ledge around a building, as one ring."""
    a, b = w / 2, d / 2
    return move(lay(extrude([rect(-a - out, -b - out, a + out, b + out), rect(-a + .1, -b + .1, a - .1, b - .1)], high)), 0, y)


def fountain():
    m = Building(3.)
    eight = lambda r: circle(0, 0, r, 8, np.pi / 8)
    m.add("limestone-wall", column(eight(4.6), [(-3., 1), (0, 1)]))
    m.add("limestone-stone", column(eight(4.1), [(-.01, 1), (.17, 1)]))
    m.add("limestone-stone", lay(extrude([eight(3.4), eight(2.95)], .85, .1)))
    m.add("limestone-stone", lay(extrude([eight(3.55), eight(2.85)], .14, .94)))
    m.add("water", column(eight(3.), [(.15, 1), (.78, 1)]))
    m.add("limestone-stone", lathe([(0, .1), (.6, .1), (.6, .9), (.35, 1.1), (.28, 2.2), (.5, 2.35), (1.5, 2.75), (1.55, 2.9), (1.4, 2.88), (.3, 2.6), (.22, 3.6), (.6, 3.85), (.62, 3.95), (.2, 3.85), (.12, 4.4), (.25, 4.6), (.2, 4.85), (0, 4.95)], 16))
    m.door = (0, 4.6)
    return m


def windmill():
    m = Building(4.)
    twelve = circle(0, 0, 1, 12, np.pi / 12)
    m.add("footing-wall", column(twelve, [(-4., 4.), (.3, 4.)]))
    m.add("plaster-white", column(twelve, [(.25, 3.7), (10.6, 2.45)]))
    m.add("wood", lathe([(2.4, 10.5), (2.75, 10.55), (2.75, 10.8), (2.3, 12.), (1.3, 13.1), (0, 13.5)], 12))
    m.add("timber", move(turn(box(-.2, -.2, -2.8, .2, .2, 3.8), 0), 0, 11.6))
    for k in range(4):
        blade = [rect(-.25, .8, 1.25, 7.8)] + [rect(x, y, x + .6, y + .75) for x in (-.13, .55) for y in np.arange(1., 7.4, .95)]
        s = extrude(blade, .07, 3.3)
        spar = box(-.1, 0, 3.2, .1, 8., 3.42)
        c, n = np.cos(np.radians(90 * k + 20)), np.sin(np.radians(90 * k + 20))
        spin = lambda p: (np.stack([c * p[0][:, 0] - n * p[0][:, 1], n * p[0][:, 0] + c * p[0][:, 1] + 11.6, p[0][:, 2]], 1), p[1])
        m.add("timber", spin(s), spin(spar))
    m.add("wood", box(-.6, .3, 3.2, .6, 2.4, 3.75))
    for y, z in ((4.2, 3.1), (7.4, 2.75)):
        m.add("frame", box(-.4, y, z - .4, .4, y + 1., z + .16))
    for k in range(1, 9):
        m.add("footing-stone", box(-1., -4., 3.6 + .3 * (k - 1), 1., .3 - .18 * k, 3.7 + .3 * k))
    m.door = (0, 6.1)
    return m


def stand():
    """A piece of the tiers around the sports field, 24 m long. Its front looks
    to the field. Three stairs lead up between the benches."""
    m = Building(3.)
    rows, rise, run, foot = 6, .52, 1.2, .5
    front, back = rows * run / 2, -rows * run / 2
    tier = [(front - k * run, foot + k * rise) for k in range(rows)]  # front edge and height of each
    profile = [(back - .3, -3.), (front + .1, -3.), (front + .1, foot), (front - run, foot)]
    for z, y in tier[1:]:
        profile += [(z, y), (z - run, y)]
    profile[-1] = (back - .3, tier[-1][1])
    m.add("concrete", turn(extrude(np.array(profile), 24., -12.), -90))
    stairs, wide = (-8., 0., 8.), .7
    for (z, y), (_, above) in zip(tier, tier[1:]):
        for x in stairs:  # a tier is two steps high
            m.add("concrete", box(x - wide, y - .02, z - run - .02, x + wide, (y + above) / 2, z - run + .4))
    edges = [-11.9, *[s for x in stairs for s in (x - wide - .1, x + wide + .1)], 11.9]
    for z, y in tier:
        for a, b in zip(edges[::2], edges[1::2]):
            low, high = z - run + .12, z - run + .55
            m.add("wood", box(a, y + .36, low, b, y + .43, high))
            for x in (a + .3, (a + b) / 2, b - .3):
                m.add("iron", box(x - .04, y - .02, low + .1, x + .04, y + .37, high - .1))
    # The wall at the back has arches, and a rail runs along its top.
    top = tier[-1][1]
    holes = [opening(x, .3, 1.6, 1., .8, 5) for x in np.linspace(-10, 10, 8)]
    m.add("concrete", move(extrude([rect(-12., -3., 12., top + .12)] + holes, .45), 0, 0, back - .74))
    for x in np.linspace(-11.8, 11.8, 9):
        m.add("iron", box(x - .04, top, back - .6, x + .04, top + 1.2, back - .52))
    m.add("iron", box(-11.9, top + 1.15, back - .61, 11.9, top + 1.23, back - .51), box(-11.9, top + .65, back - .59, 11.9, top + .7, back - .53))
    m.door = (0, front + .2)
    return m


def mast():
    """For four floodlights 38 m above the ground at its foot, a meter apart,
    1.4 m before the mast."""
    m = Building(2.5)
    eight = circle(0, 0, 1, 8, np.pi / 8)
    m.add("footing-stone", column(eight, [(-2.5, 1.1), (.3, 1.1)]))
    m.add("iron", column(eight, [(.25, .42), (18, .3), (38.8, .17)]))
    for y in (36.9, 38.9):
        m.add("iron", box(-2.6, y, -.12, 2.6, y + .14, .12))
    for x in (-2.55, -1, 0, 1, 2.55):
        m.add("iron", box(x - .05, 36.95, -.06, x + .05, 39., .06))
    for x in (-1.5, -.5, .5, 1.5):
        m.add("iron", box(x - .06, 38.94, .0, x + .06, 39.02, 1.5))
    m.door = (0, .5)
    return m


def goal():
    m = Building(1.6)
    for x in (-3.72, 3.72):
        m.add("white", box(x - .06, -1.6, -.06, x + .06, 2.5, .06))
    m.add("white", box(-3.78, 2.44, -.06, 3.78, 2.56, .06))
    m.door = (0, .1)
    return m


def square_lamp():
    """A post with two lanterns for the square."""
    m = Building(1.5)
    m.add("iron", lathe([(0, -1.5), (.2, -1.5), (.2, .25), (.09, .4), (.05, 3.9), (.1, 4.), (0, 4.15)], 8), box(-.72, 3.62, -.03, .72, 3.68, .03))
    for x in (-.65, .65):
        m.add("iron", move(lathe([(0, .15), (.24, .15), (.05, .33), (0, .33)], 8), x, 3.3))
        m.inside.append((x, 3.3, 0, 1700))
    m.door = (0, .3)
    return m


def uplight():
    """A lamp in the ground that shines up at a front, 30 m away and 24 m high."""
    m = Building(1.)
    m.add("iron", lay(extrude([rect(-.35, -.35, .35, .35), rect(-.27, -.27, .27, .27)], 1.45, -1.)), box(-.3, -1., -.3, .3, .1, .3))
    m.inside.append((0, .3, 0, 9000, 75, (0, 26., -6.)))
    m.door = (0, .4)
    return m
