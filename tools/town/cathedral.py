"""The cathedral of the town: a nave with aisles, a transept, a choir with an
apse, two towers and open doors.

It is made from arches, plates and turned profiles only. x goes across and p
counts from the west front to the east. The front looks to +z, as with all
models. Most is built for the right side and mirrored.
"""
import numpy as np

from buildings import Building, extruded_band
from solids import Solid, arch, box, circle, column, cut, extrude, lathe, lay, loft, mirror, move, opening, rect, sheet, sweep, turn, unrolled, woven

BAY = 6.6
TOWER = 9.6             # side of a tower
NAVE = TOWER - .6       # p where the bays begin
BAYS, CHOIR_BAYS = 7, 3
CROSS = NAVE + BAYS * BAY            # the crossing, from here
CHOIR = CROSS + 11.
APSE = CHOIR + CHOIR_BAYS * BAY      # the middle of the apse
Z0 = 47.                             # z of the west front

PIER, FACE, WALL = 5.6, 5.05, 1.1    # x of the piers, and of the inner face of the nave wall
AISLE = 11.2                         # x of the inner face of the outer wall
ARM = 15.9                           # and of the end of the transept
LOW, LOW_RISE = 6.2, 3.6             # where the arches and vaults of the aisles start, and their rise
HIGH, RISE = 14.5, 7.                # the same for the nave
TOP, RIDGE = 22.6, 31.6
# Walls have joints between their blocks. Sills, shafts, steps and tracery are
# single stones. The vaults are plastered, with ribs a shade darker.
WALLS, STONE, PIERS = "limestone-wall", "limestone-stone", "limestone-pier"
WEB, RIBS, ROOF = "plaster-white", "plaster-rib", "slate"


# ---- Plates in the axes of the church

def along(shape, x, thick=WALL):
    """A wall that runs east. Its shape is given in p and y."""
    return move(turn(extrude(shape, thick), 90), x, 0, Z0)


def across(shape, p, thick=WALL):
    """A wall that runs from side to side. Its shape is given in x and y."""
    return move(extrude(shape, thick), 0, 0, Z0 - p - thick)


def flat(shape, y, high):
    """A slab with its shape in x and p."""
    return move(lay(extrude(shape, high)), 0, y, Z0)


def block(x0, y0, p0, x1, y1, p1):
    return box(x0, y0, Z0 - p1, x1, y1, Z0 - p0)


def at(solid, x, p, y=0.):
    return move(solid, x, y, Z0 - p)


# ---- Parts

def cluster(core=.6, shaft=.21, off=.62, steps=40):
    """The outline of a pier: a drum with four shafts."""
    a = 2 * np.pi * np.arange(steps) / steps
    r = np.full(steps, core)
    for k in range(4):
        d = a - k * np.pi / 2
        inside = shaft ** 2 - (off * np.sin(d)) ** 2
        hit = (inside > 0) & (np.cos(d) > 0)
        r[hit] = np.maximum(r[hit], off * np.cos(d[hit]) + np.sqrt(inside[hit]))
    return np.stack([r * np.cos(a), r * np.sin(a)], 1)


def pier(high, size=1.):
    levels = [(-.05, 1.35), (.3, 1.35), (.36, 1.22), (.5, 1.22), (.62, 1.), (high - .95, 1.), (high - .9, 1.08), (high - .8, 1.08), (high - .75, 1.), (high - .2, 1.28), (high - .15, 1.36), (high + .02, 1.36)]
    return column(cluster(), [(y, s * size) for y, s in levels])


def shaft(low, high, r=.19):
    """A slender column on a wall, from a corbel up to its capital."""
    return lathe([(0, low - .7), (r * .6, low - .6), (r * 1.6, low - .05), (r * 1.6, low + .1), (r, low + .2), (r, high - .6), (r * 1.7, high - .12), (r * 1.7, high + .02), (0, high + .02)], 10)


def curve(half, rise, steps=8):
    """Shares of the way across and of the height, along a pointed arch."""
    a = arch(1., rise / half, steps)
    return a[:, 0], a[:, 1] / a[:, 1].max()


def web(half_x, half_z, spring, rise, thick=.22, steps=8):
    """A cross vault around the origin."""
    t, h = curve(half_x, rise, steps)
    low = spring + rise * np.maximum(h[None, :], h[:, None])
    return unrolled(sheet(t * half_x, t * half_z, low, low + thick), len(t), len(t))


def ribs(half_x, half_z, spring, rise, size=.13, steps=8):
    """The two ribs below the creases of a cross vault, and the boss."""
    t, h = curve(half_x, rise, steps)
    out = []
    for s in (-1, 1):
        path = np.stack([t * half_x, spring + rise * h, s * t * half_z], 1)
        side = np.array([-s * half_z, 0, half_x]) / np.hypot(half_x, half_z)
        out.append(sweep(path, side, [(-size, -.16), (-size * .5, -.3), (size * .5, -.3), (size, -.16), (size, .08), (-size, .08)]))
    out.append(move(lathe([(0, -.5), (.2, -.46), (.32, -.3), (.32, -.05), (0, -.05)], 12), 0, spring + rise))
    return out


def arch_rib(half, spring, rise, wide, deep, steps=8):
    """An arch from side to side, below a vault."""
    a = arch(half, rise, steps) + (0, spring)
    return sweep(np.c_[a, np.zeros(len(a))], (0, 0, 1), rect(-wide / 2, -deep, wide / 2, .12))


def tracery(sill, spring, half, rise, thick=.26):
    """Stone bars in a window with a pointed arch: two lights and a circle. They
    go a little into the wall. x = 0 is the middle, z = 0 the middle of the bars."""
    bar, eye = .11, .44 * half
    light = (half - 1.5 * bar) / 2
    mid = (half + .5 * bar) / 2 - bar / 4
    top = spring + rise - eye - .32 * half
    foot = top - eye - light * 1.45 - .08
    lights = [opening(s * mid, sill + bar, foot, light, light * 1.3, 8) for s in (-1, 1)]
    return extrude([opening(0, sill - .06, spring, half + .06, rise + .08, 6), circle(0, top, eye, 28)] + lights, thick, -thick / 2)


def rose(r, thick=.35):
    """A round window with twelve petals around an eye, and circles between
    their ends."""
    holes = [circle(0, 0, .15 * r, 36)]
    for k in range(12):
        a = k * np.pi / 6
        c, s = np.cos(a), np.sin(a)
        end = np.linspace(-np.pi / 2, np.pi / 2, 13)
        petal = np.vstack([[(.235 * r, .03 * r), (.235 * r, -.03 * r)], np.stack([.52 * r + .118 * r * np.cos(end), .118 * r * np.sin(end)], 1)])
        holes.append(petal @ np.array([(c, s), (-s, c)]))
        b = a + np.pi / 12
        holes.append(circle(.81 * r * np.cos(b), .81 * r * np.sin(b), .145 * r, 28))
    return extrude([circle(0, 0, r + .06, 48)] + holes, thick, -thick / 2)


def frame(half, spring, rise, wide, out, foot=0.):
    """A stone border around a door, in front of the wall at z = 0."""
    a = arch(half + wide / 2, rise * (half + wide / 2) / half, 8) + (0, spring)
    path = np.vstack([[(-half - wide / 2, foot)], a, [(half + wide / 2, foot)]])
    return sweep(np.c_[path, np.zeros(len(path))], (0, 0, 1), rect(-.05, -wide / 2, out, wide / 2))


def pinnacle(high, wide):
    h = wide / 2
    sq = lambda r, y: np.array([(-r, y, r), (r, y, r), (r, y, -r), (-r, y, -r)])
    return loft([sq(h, -.3), sq(h, high * .4), sq(h * 1.25, high * .43), sq(h * 1.25, high * .47), sq(h * .8, high * .5), sq(.03, high)])


def spire(foot, high, r, sides=8, over=.35):
    eight = circle(0, 0, 1, sides, np.pi / sides)[::-1]
    ring = lambda s, y: np.stack([eight[:, 0] * s, np.full(sides, y), eight[:, 1] * s], 1)
    return loft([ring(r, foot - .3), ring(r + over, foot), ring(r + over, foot + .25), ring(r, foot + .6), ring(.06, high)])


# ---- The church

def arcade(p0, count):
    """The wall of the nave over its piers: arches below, a row of small arches
    before the roof of the aisle, and windows on top."""
    out = [(p0, LOW)]
    half = BAY / 2 - .72
    holes = []
    for k in range(count):
        mid = p0 + (k + .5) * BAY
        out += [tuple(a) for a in arch(half, half * 1.33, 8) + (mid, LOW)]
        holes += [opening(mid + s * 1.35, 11.1, 12.5, .42, .6, 4) for s in (-1, 0, 1)]
        holes.append(opening(mid, 14.9, 18.2, 1.35, 2.1, 12))
    end = p0 + count * BAY
    return along([np.array(out + [(end, LOW), (end, TOP), (p0, TOP)])] + holes, FACE)


def outer_wall(p0, count):
    end = p0 + count * BAY
    holes = [opening(p0 + (k + .5) * BAY, 3., 6.3, 1.3, 2., 12) for k in range(count)]
    return along([rect(p0, -.5, end, 10.75)] + holes, AISLE)


def aisle(m, p0, count):
    """One aisle on the right with all that stands beside and above it."""
    end = p0 + count * BAY
    mid = (FACE + WALL + AISLE) / 2
    half = AISLE - mid + .1
    m.add(WALLS, arcade(p0, count), outer_wall(p0, count))
    for k in range(count):
        c = p0 + (k + .5) * BAY
        m.add(STONE, move(turn(tracery(3., 6.3, 1.3, 2.), 90), AISLE + WALL * .55, 0, Z0 - c), move(turn(tracery(14.9, 18.2, 1.35, 2.1), 90), FACE + WALL * .55, 0, Z0 - c))
        m.add(WEB, at(web(half, BAY / 2, LOW, LOW_RISE, .18, 6), mid, c), at(web(FACE + .1, BAY / 2, HIGH, RISE), 0, c))
        m.add(RIBS, *[at(r, mid, c) for r in ribs(half, BAY / 2, LOW, LOW_RISE, .1, 6)], *[at(r, 0, c) for r in ribs(FACE + .1, BAY / 2, HIGH, RISE)])
        m.add(STONE, block(AISLE + WALL - .05, 2.7, c - BAY / 2, AISLE + WALL + .12, 2.95, c + BAY / 2))
    for k in range(count + 1):
        p = p0 + k * BAY
        m.add(PIERS, at(pier(LOW), PIER, p))
        m.add(STONE, at(shaft(LOW + .9, HIGH), FACE + .02, p), at(shaft(.7, LOW, .16), AISLE - .02, p))
        m.add(RIBS, at(arch_rib(half, LOW, LOW_RISE, .5, .34, 6), mid, p), at(arch_rib(FACE + .1, HIGH, RISE, .55, .42), 0, p))
        if 0 < k < count or (k == count and p0 > CROSS):
            # A pillar beyond the aisle holds the high vault with an arch.
            shape = [(12.2, -5.5), (14.5, -5.5), (14.5, 5.8), (14., 6.7), (14., 11.6), (13.7, 12.2), (13.7, 14.9), (12.2, 14.9)]
            m.add(WALLS, move(extrude(np.array(shape), 1.2, -.6), 0, 0, Z0 - p))
            m.add(STONE, at(pinnacle(5., .95), 12.95, p, 14.9))
            a = np.linspace(0, np.pi / 2, 9)
            low = np.stack([12.5 - 6.45 * np.sin(a), 18.3 - 5.6 * np.cos(a)], 1)
            m.add(WALLS, move(extrude(np.vstack([[(12.5, 14.6)], low, [(6.05, 19.9)]])[::-1], .5, -.25), 0, 0, Z0 - p))
    slope = np.array([(6.0, 14.05), (6.0, 14.35), (13., 10.55), (13., 10.25)])[::-1]
    m.add(ROOF, move(extrude(slope, end - p0 + .1, 0), 0, 0, Z0 - end - .05))
    m.add(STONE, block(AISLE + .3, 10.3, p0, 12.75, 10.5, end), block(FACE + WALL - .02, TOP - .45, p0, FACE + WALL + .3, TOP - .05, end))


def transept_arm(m):
    """The right arm: a west and an east wall, the end with a rose, its vault."""
    x0, x1 = FACE + WALL - .05, ARM + WALL
    mid = (FACE + WALL + AISLE) / 2
    for p in (CROSS - WALL, CHOIR):
        # Not quite as wide as the aisle, so that its arch stands on something.
        holes = [opening(mid, -.01, LOW, 1.95, 2.9, 7), opening(14.15, 3.6, 15.2, .95, 1.8, 12), opening(8.9, 14.9, 18., 1.15, 1.9, 12)]
        m.add(WALLS, across([rect(x0, -.5, x1, TOP)] + holes, p))
        m.add(STONE, at(tracery(14.9, 18., 1.15, 1.9), 8.9, p + WALL / 2), at(tracery(3.6, 15.2, .95, 1.8), 14.15, p + WALL / 2))
        m.add(STONE, at(frame(1.95, LOW, 2.9, .3, .12), mid, p) if p < CHOIR else at(turn(frame(1.95, LOW, 2.9, .3, .12), 180), mid, p + WALL))
    a, b = CROSS - WALL, CHOIR + WALL
    c = (a + b) / 2
    lights = [opening(c + s * 2.6, 3.6, 8.6 + (s == 0) * .9, .95, 1.6, 12) for s in (-1, 0, 1)]
    shape = np.array([(a + .05, -.5), (b - .05, -.5), (b - .05, TOP), (c, RIDGE - .1), (a + .05, TOP)])
    m.add(WALLS, along([shape, circle(c, 16.4, 2.9, 40), circle(c, 26., .8, 16)] + lights, ARM))
    m.add(STONE, move(turn(rose(2.9), 90), ARM + WALL / 2, 16.4, Z0 - c))
    for s in (-1, 0, 1):
        m.add(STONE, move(turn(tracery(3.6, 8.6 + (s == 0) * .9, .95, 1.6), 90), ARM + WALL / 2, 0, Z0 - c - s * 2.6))
    for p in (a + .55, b - .55):
        m.add(WALLS, block(ARM + .2, -5.5, p - .75, ARM + 2.4, 17., p + .75), block(ARM + .2, 16.9, p - .6, ARM + 1.7, 23., p + .6))
        m.add(STONE, at(pinnacle(5.5, 1.3), ARM + .85, p, 23.))
    m.add(STONE, block(ARM + WALL - .02, 12.4, a + 1.3, ARM + WALL + .16, 12.75, b - 1.3))
    h = (ARM - FACE - WALL) / 2 + .1
    vault_mid = FACE + WALL + h - .1
    m.add(WEB, at(web(h, 5.6, HIGH, RISE), vault_mid, c))
    m.add(RIBS, *[at(r, vault_mid, c) for r in ribs(h, 5.6, HIGH, RISE, .15)])
    for p in (CROSS + .02, CHOIR - .02):
        m.add(STONE, at(shaft(.7, HIGH, .2), ARM - .05, p))


def tower(m):
    """The right one. Its lowest room is the way from a side door to the aisle."""
    x0, x1, t = FACE - .05, FACE - .05 + TOWER, 1.3
    mid, body = (x0 + x1) / 2, 39.
    m.corner = x0, Z0
    way = (FACE + WALL + AISLE) / 2
    belfry = [(s * 1.55, 26.5, 33., .95, 1.7) for s in (-1, 1)]
    front = [opening(mid, -.01, 3.6, 1.2, 1.9, 7), opening(mid, 12.2, 17., 1., 1.8), opening(mid, 8.1, 8.9, .7, .7)] + [opening(mid + x, *r) for x, *r in belfry]
    m.add(WALLS, across([rect(x0, -.5, x1, body)] + front, 0, t))
    back = [opening(way, -.01, LOW, 2., 2.9, 7)] + [opening(mid + x, *r) for x, *r in belfry]
    m.add(WALLS, across([rect(x0, -.5, x1, body)] + back, TOWER - t, t))
    a, b, c = t - .05, TOWER - t + .05, TOWER / 2
    inner = [opening(c, -.01, LOW, 2.2, 3.1, 7)] + [opening(c + x, *r) for x, *r in belfry]
    m.add(WALLS, along([rect(a, -.5, b, body)] + inner, x0, t))
    outer = [opening(c, 3., 6.3, 1.1, 1.8), opening(c, 12.2, 17., 1., 1.8)] + [opening(c + x, *r) for x, *r in belfry]
    m.add(WALLS, along([rect(a, -.5, b, body)] + outer, x1 - t, t))
    place = lambda s, x=0., y=0.: at(s, mid + x, c, y)
    m.add(STONE, at(tracery(12.2, 17., 1., 1.8), mid, t / 2), move(turn(tracery(3., 6.3, 1.1, 1.8), 90), x1 - t / 2, 0, Z0 - c), move(turn(tracery(12.2, 17., 1., 1.8), 90), x1 - t / 2, 0, Z0 - c))
    room = TOWER / 2 - t + .08
    m.add(WEB, place(web(room, room, LOW, 4.1, .2, 6)))
    m.add(RIBS, *[place(r) for r in ribs(room, room, LOW, 4.1, .12, 6)])
    for y in (10.8, 24.):
        m.add("wood", place(box(-room, y, -room, room, y + .3, room)))
    for y, out in ((10.6, .16), (22.3, .22), (24.9, .16), (body - .5, .45)):
        m.add(STONE, place(extruded_band(TOWER, TOWER, y, .42, out)))
    for y in (27.9, 29.6, 31.3, 33.):  # boards that throw the sound of the bells down
        for k in range(4):
            for x, *_ in belfry:
                m.add("timber", place(turn(box(x - .97, y, TOWER / 2 - .9, x + .97, y + .09, TOWER / 2 - .35), 90 * k)))
    # Buttresses at the outer corners, thinner with each step.
    for px, pz, dx, dz in ((x1 - .8, .02, 0, -1), (x1 - .02, .8, 1, 0), (x1 - .02, TOWER - .8, 1, 0), (x0 + .75, .02, 0, -1)):
        for top, out in ((9.5, 1.3), (20., .85), (31., .45)):
            m.add(WALLS, block(px - (.65 if dz else .1), -5.5 if top < 10 else top - 11, pz - (.65 if dx else out), px + (.65 if dz else out), top, pz + (.65 if dx else .1)))
            wedge = np.array([(0, 0), (out, 0), (0, out * 1.3)])
            s = extrude(wedge, 1.3, -.65)
            m.add(STONE, move(s if dx else turn(s, -90), px, top - .01, Z0 - pz))
    m.add("footing-wall", place(box(-TOWER / 2, body - .06, -TOWER / 2, TOWER / 2, body + .1, TOWER / 2)))
    m.add(WALLS, place(lay(extrude([rect(-5.2, -5.2, 5.2, 5.2), rect(-4.8, -4.8, 4.8, 4.8)], 1.2)), 0, body - .1))
    for sx in (-1, 1):
        for sz in (-1, 1):
            m.add(STONE, at(pinnacle(6.5, 1.3), mid + sx * 4.5, c + sz * 4.5, body + .2))
    m.add(ROOF, place(spire(body + .4, 62., 4.1)))
    m.add("gold", place(lathe([(0, 0), (.22, .1), (.22, .35), (.05, .5), (.05, 1.7), (0, 1.75)], 8), 0, 61.7))
    # The leaf of the side door, open.
    m.add("wood", along([np.vstack([[(t - .05, .03), (t + 1.1, .03), (t + 1.1, 5.2)], [(t + .6, 4.7), (t - .05, 3.6)]])], mid + 1.2, .1))
    m.add(STONE, at(frame(1.2, 3.6, 1.9, .35, .35, -5.5), mid, 0), at(frame(1.55, 3.6, 2.4, .35, .18, -5.5), mid, 0))


def west_front(m):
    """The wall between the towers with the main door and the rose."""
    t, r = 1.5, 3.7
    shape = np.array([(-FACE, -.5), (FACE, -.5), (FACE, TOP), (0, RIDGE + .6), (-FACE, TOP)])
    shape[2:, 1] += (0, .8, 0)
    m.add(WALLS, across([shape, opening(0, -.01, 5., 2.1, 3.4, 9), circle(0, 16.3, r, 48), circle(0, 26., .9, 16)], 0, t))
    m.add(STONE, at(rose(r), 0, t / 2, 16.3))
    m.add(STONE, at(extrude([circle(0, 16.3, r + .5, 48), circle(0, 16.3, r + .01, 48)], .22, -.02), 0, 0))
    for k, out in ((0, .3), (1, .6), (2, .9)):
        half = 2.1 + .36 * k
        m.add(STONE, at(frame(half, 5., 3.4 * half / 2.1, .36, out, -5.5), 0, 0))
    # A steep gable over the door.
    top = 13.
    m.add(STONE, at(extrude([np.array([(-3.9, 7.1), (0, top - .2), (3.9, 7.1), (3.9, 7.7), (0, top + .55), (-3.9, 7.7)])[::-1]], .8, -.05), 0, 0))
    m.add(STONE, block(-FACE, 22.3, -.22, FACE, 22.72, .1))
    for s in (-1, 1):  # both leaves of the door stand open
        a = arch(2.1, 3.4, 8)[8:] + (0, 5.)
        leaf = np.vstack([[(t - .05, .03), (t + 2.1, .03)], np.stack([t + 2.1 - a[:, 0], a[:, 1]], 1)[:-1], [(t - .05, 5.)]])
        m.add("wood", along([leaf], 2.12 if s > 0 else -2.24, .12))
        for y in (1., 2.6, 4.2):
            m.add("iron", along([rect(t, y, t + 1.7, y + .12)], 2.08 if s > 0 else -2.28, .2))
    for k in range(1, 11):
        m.add("footing-stone", block(-FACE - TOWER + .35, -6., -.36 * k, FACE + TOWER - .35, -.17 * k, -.36 * (k - 1) + .05))


def apse(m):
    r = 5.3
    turnpoints = np.radians(36. * np.arange(6))
    corners = np.stack([np.cos(turnpoints), np.sin(turnpoints)], 1)
    near = r * np.cos(np.radians(18))
    half = r * np.sin(np.radians(18))
    t, h = curve(1., RISE / FACE, 8)
    far = t[8:]
    far = np.concatenate([[.05], far[1:]])
    for k in range(5):
        a = 18 + 36 * k + 90
        wide = half + WALL * np.tan(np.radians(18)) * .98
        put = lambda s, a=a: at(turn(s, a), 0, APSE)
        m.add(WALLS, put(move(extrude([rect(-wide, -.5, wide, TOP), opening(0, 4., 16.6, .95, 1.7, 12)], WALL), 0, 0, near)))
        m.add(STONE, put(move(tracery(4., 16.6, .95, 1.7), 0, 0, near + WALL / 2)))
        m.add(STONE, put(box(-wide, 3.6, near + WALL - .02, wide, 3.85, near + WALL + .14)), put(box(-wide - .1, TOP - .45, near + WALL - .02, wide + .1, TOP - .05, near + WALL + .28)))
        # A vault over each side, higher toward the window than at the corners.
        fall = np.interp(far, t[8:], h[8:])
        low = HIGH + RISE * np.maximum(h[None, :], fall[:, None])
        v, f, _ = sheet(t, far + 1., low, low + .22)
        u, w = v[:, 0], v[:, 2] - 1.
        flat_ = ((1 - u) / 2)[:, None] * corners[k] + ((1 + u) / 2)[:, None] * corners[k + 1]
        v = np.stack([flat_[:, 0] * w * (r + .12), v[:, 1], -flat_[:, 1] * w * (r + .12)], 1)
        m.add(WEB, at((v, f, woven(v, f, len(t), len(far))), 0, APSE))
    for k in range(6):
        c, s = corners[k]
        path = np.stack([far * (r + .1) * c, HIGH + RISE * np.interp(far, t[8:], h[8:]), -far * (r + .1) * s], 1)
        m.add(RIBS, at(sweep(path, (s, 0, c), [(-.14, -.3), (.14, -.3), (.14, .1), (-.14, .1)]), 0, APSE))
        m.add(STONE, at(shaft(.7, HIGH, .17), (r - .03) * c, APSE + (r - .03) * s))
        if 0 < k < 5:
            out = lambda s_, k=k: at(turn(s_, 36 * k + 90), 0, APSE)
            m.add(WALLS, out(box(-.55, -5.5, r + .5, .55, 13., r + 2.6)), out(box(-.45, 12.9, r + .5, .45, 21., r + 1.7)))
            m.add(STONE, out(move(pinnacle(4.5, 1.), 0, 21., r + 1.1)))
    m.add(STONE, at(move(lathe([(0, -.55), (.3, -.5), (.45, -.3), (.45, .3), (0, .3)], 12), 0, HIGH + RISE), 0, APSE))
    edge = np.vstack([corners * (r + 1.75) / np.cos(np.radians(18)) * .98, [(-(r + 1.75), -.5), (r + 1.75, -.5)]])
    base = lambda y: np.stack([edge[:, 0], np.full(len(edge), y), Z0 - APSE - edge[:, 1]], 1)
    m.add(ROOF, loft([base(TOP - .1), base(TOP + .15), [(0, RIDGE + .2, Z0 - APSE - .3)]]))
    ground = np.vstack([corners * (r + 1.5), [(-(r + 1.5), -.5), (r + 1.5, -.5)]]) + (0, APSE)
    m.add("footing-wall", flat(ground, -6., 6.))


def furniture(m):
    for side in (-1, 1):
        for p in np.arange(NAVE + 5.4, CROSS - 3, 1.25):
            a, b = sorted((side * 1.35, side * 4.5))
            m.add("wood-pew", block(a, .42, p, b, .48, p + .42), block(a, .45, p - .06, b, .92, p), block(a, 0, p - .06, a + .07, .95, p + .45), block(b - .07, 0, p - .06, b, .95, p + .45))
    for k in range(3):  # steps to the choir
        out = .35 * (3 - k)
        m.add(STONE, block(-FACE - .05, -.02, CHOIR + 1.2 - out, FACE + .05, .16 * (k + 1), APSE + (.1 if k < 2 else 0)))
    ring = np.vstack([5.32 * np.stack([np.cos(np.radians(36. * np.arange(6))), np.sin(np.radians(36. * np.arange(6)))], 1)]) + (0, APSE)
    m.add("limestone-floor", flat(ring, -.02, .5))
    high = .48
    p = APSE - 1.6
    m.add(STONE, block(-1.5, high, p, 1.5, high + .95, p + .95))
    m.add(STONE, block(-1.65, high + .93, p - .1, 1.65, high + 1.05, p + 1.05), block(-2.4, high - .1, p - .9, 2.4, high + .14, p + 1.7))
    m.add("cloth-red", block(-.45, high + .2, p - .13, .45, high + 1.07, p + .5))
    m.add("gold", block(-.05, high + 1., p + .6, .05, high + 2.7, p + .7), block(-.42, high + 2.05, p + .6, .42, high + 2.15, p + .7))
    for x in (-1.2, 1.2):
        m.add("gold", at(lathe([(0, 0), (.13, .02), (.05, .1), (.04, .5), (.09, .55), (0, .56)], 10), x, p + .5, high + 1.04))
    m.inside += [(x, high + 1.85, Z0 - p - .5, 250) for x in (-1.2, 1.2)]
    # Rings with lamps hang from the vault.
    hang = [NAVE + (k + .5) * BAY for k in range(0, BAYS, 2)] + [(CROSS + CHOIR) / 2, CHOIR + 1.5 * BAY]
    for p in hang:
        wide = 1.7 if abs(p - (CROSS + CHOIR) / 2) < .1 else 1.15
        y = 9.4
        m.add("iron", at(lay(extrude([circle(0, 0, wide, 24), circle(0, 0, wide - .12, 24)], .14)), 0, p, y))
        m.add("iron", block(-wide + .06, y + .02, p - .04, wide - .06, y + .1, p + .04), block(-.04, y + .02, p - wide + .06, .04, y + .1, p + wide - .06), block(-.025, y + .05, p - .025, .025, HIGH + RISE - .3, p + .025))
        for a in np.arange(8) * np.pi / 4:
            m.add("white", at(lathe([(0, 0), (.04, 0), (.04, .25), (0, .25)], 6), (wide - .06) * np.cos(a), p + (wide - .06) * np.sin(a), y + .12))
        m.inside.append((0, y - .35, Z0 - p, 18000 if wide > 1.5 else 9750))
    # A lamp on each pier, on the side of the nave.
    for p in [NAVE + k * BAY for k in range(1, BAYS)] + [CHOIR + k * BAY for k in range(1, CHOIR_BAYS)]:
        for s in (-1, 1):
            x = s * (PIER - .83)
            a, b = sorted((x + s * .1, x - s * .22))
            m.add("iron", block(a, 3.18, p - .02, b, 3.22, p + .02), at(lathe([(0, -.32), (.09, -.3), (.13, -.17), (0, -.17)], 8), x - s * .22, p, 3.4))
            m.inside.append((x - s * .22, 3.4, Z0 - p, 900))
    mid = FACE - .05 + TOWER / 2
    m.inside += [(s * mid, 5.2, Z0 - TOWER / 2, 900) for s in (-1, 1)] + [(s * mid, 28.4, Z0 - TOWER / 2, 2500) for s in (-1, 1)]
    way = (FACE + WALL + AISLE) / 2
    m.inside += [(s * way, 5.6, Z0 - NAVE - (k + .5) * BAY, 700) for s in (-1, 1) for k in (1, 3, 5)]


def cathedral():
    m = Building(6.)
    right = Building(6.)
    aisle(right, NAVE, BAYS)
    aisle(right, CHOIR, CHOIR_BAYS)
    transept_arm(right)
    tower(right)
    # The wall that ends the aisle of the choir.
    way = (FACE + WALL + AISLE) / 2
    right.add(WALLS, across([np.array([(6., -.5), (12.3, -.5), (12.3, 10.6), (6., 14.1)]), opening(way, 3., 6.3, 1.1, 1.8, 12)], APSE - .05, 1.))
    right.add(STONE, at(tracery(3., 6.3, 1.1, 1.8), way, APSE + .45))
    # The high arch from the crossing to the arm, and its pier on both ends.
    arch_ = np.array([(CROSS, HIGH)] + [tuple(a) for a in arch(4.9, RISE - .25, 9) + ((CROSS + CHOIR) / 2, HIGH)] + [(CHOIR, HIGH), (CHOIR, TOP), (CROSS, TOP)])
    right.add(WALLS, along(arch_, FACE))
    for p in (CROSS, CHOIR):
        right.add(PIERS, at(pier(HIGH, 1.25), PIER, p))
    # Solids on the axis were added with the right side. Take them once.
    for name, v, f, uv in right.solids:
        middle = abs(v[:, 0].min() + v[:, 0].max()) < 1e-6
        m.solids.append((name, v, f, uv))
        if not middle:
            m.solids.append((name, *mirror((v, f, uv))))
    c, porch = (CROSS + CHOIR) / 2, (NAVE - 1.4) / 2
    m.add(WEB, at(web(FACE + .1, 5.55, HIGH, RISE), 0, c), at(web(FACE + .1, porch, HIGH, RISE), 0, NAVE - porch))
    m.add(RIBS, *[at(r, 0, c) for r in ribs(FACE + .1, 5.55, HIGH, RISE, .16)], *[at(r, 0, NAVE - porch) for r in ribs(FACE + .1, porch, HIGH, RISE)])
    west_front(m)
    apse(m)
    # Roofs: two slopes over nave and choir, and two over the transept.
    k = (RIDGE - TOP) / (FACE + WALL)
    roof = lambda half, k: np.array([(-half - .5, TOP - .5 * k), (0, TOP + half * k), (half + .5, TOP - .5 * k), (half + .5, TOP - .5 * k + .35), (0, TOP + half * k + .4), (-half - .5, TOP - .5 * k + .35)])
    m.add(ROOF, move(extrude(roof(FACE + WALL, k), APSE - 1.2, 0), 0, 0, Z0 - APSE - .2))
    half = (CHOIR - CROSS) / 2 + WALL
    m.add(ROOF, move(turn(extrude(roof(half, (RIDGE - .3 - TOP) / half), 2 * (ARM + .15), -ARM - .15), 90), 0, 0, Z0 - c))
    m.add(ROOF, at(spire(RIDGE + 1.6, RIDGE + 15., 1.), 0, c))
    m.add("timber", at(column(circle(0, 0, 1, 8, np.pi / 8), [(RIDGE - 2., 1.), (RIDGE + 1.6, 1.)]), 0, c))
    # What it stands on, and its floor.
    m.add("footing-wall", block(-14.75, -6., -.15, 14.75, 0, APSE + .9), block(-ARM - WALL - .15, -6., CROSS - WALL - .15, ARM + WALL + .15, -.001, CHOIR + WALL + .15))
    m.add("limestone-floor", block(-AISLE - .05, -.01, 1.2, AISLE + .05, .015, APSE), block(-ARM - .05, -.01, CROSS - .05, ARM + .05, .014, CHOIR + .05))
    m.add("flagstones", block(-1.15, 0, 1.3, 1.15, .03, CHOIR + .1), block(-ARM, 0, c - 1.15, ARM, .028, c + 1.15))
    furniture(m)
    m.door = (0, Z0 + 3.5)
    return m


# ---- Its glass

def pane(shape, grown):
    """One flat face that fills a window and reaches a little into its walls.
    The box of the window goes from 0 to 1, with u to the right as seen from
    inside. The outside is +z before it is put in its place."""
    lo, hi = shape.min(0), shape.max(0)
    f = cut([grown])[:, ::-1]
    u = (hi[0] - grown[:, 0]) / (hi[0] - lo[0])
    v = (grown[:, 1] - lo[1]) / (hi[1] - lo[1])
    return Solid(np.c_[grown, np.zeros(len(grown))], f, np.stack([u, v], 1)[f])


def lancet(sill, spring, half, rise):
    return pane(opening(0, sill, spring, half, rise, 12), opening(0, sill - .04, spring, half + .04, rise + .06, 12)), 2 * half, spring + rise - sill


def round_(y, r):
    return pane(circle(0, y, r, 48), circle(0, y, r + .04, 48)), 2 * r, 2 * r


def windows():
    """All windows, as (name, pane, width, height). Numbers count from the west
    front, and south is the right side."""
    out = []

    def add(name, made, place):
        glass, wide, high = made
        out.append((f"glass-{name}", place(glass), wide, high))

    c = (CROSS + CHOIR) / 2
    way = (FACE + WALL + AISLE) / 2
    add("rose-west", round_(16.3, 3.7), lambda s: at(s, 0, .75))
    add("gable-west", round_(26., .9), lambda s: at(s, 0, .75))
    for side, name in ((1, "south"), (-1, "north")):
        wall = lambda x, p, side=side: lambda s: at(turn(s, 90 * side), side * x, p)       # in a wall along the church
        west = lambda x, p, side=side: lambda s: at(s, side * x, p)                        # and across, with the outside to the west
        east = lambda x, p, side=side: lambda s: at(turn(s, 180), side * x, p)
        add(f"rose-{name}", round_(16.4, 2.9), wall(ARM + WALL / 2, c))
        add(f"gable-{name}", round_(26., .8), wall(ARM + WALL / 2, c))
        bays = [NAVE + (k + .5) * BAY for k in range(BAYS)] + [CHOIR + (k + .5) * BAY for k in range(CHOIR_BAYS)]
        for k, p in enumerate(bays, 1):
            add(f"aisle-{name}-{k}", lancet(3., 6.3, 1.3, 2.), wall(AISLE + WALL * .55, p))
            add(f"high-{name}-{k}", lancet(14.9, 18.2, 1.35, 2.1), wall(FACE + WALL * .55, p))
        add(f"aisle-{name}-{len(bays) + 1}", lancet(3., 6.3, 1.1, 1.8), east(way, APSE + .45))
        for k, p, put in ((1, CROSS - WALL / 2, west), (6, CHOIR + WALL / 2, east)):
            add(f"transept-{name}-{k}", lancet(14.9, 18., 1.15, 1.9), put(8.9, p))
            add(f"transept-{name}-{k + 1}", lancet(3.6, 15.2, .95, 1.8), put(14.15, p))
        for k in (-1, 0, 1):
            add(f"transept-{name}-{k + 4}", lancet(3.6, 8.6 + (k == 0) * .9, .95, 1.6), wall(ARM + WALL / 2, c + k * 2.6))
        x = FACE - .05
        add(f"tower-{name}-1", lancet(12.2, 17., 1., 1.8), west(x + TOWER / 2, .65))
        add(f"tower-{name}-2", lancet(8.1, 8.9, .7, .7), west(x + TOWER / 2, .65))
        add(f"tower-{name}-3", lancet(3., 6.3, 1.1, 1.8), wall(x + TOWER - .65, TOWER / 2))
        add(f"tower-{name}-4", lancet(12.2, 17., 1., 1.8), wall(x + TOWER - .65, TOWER / 2))
    near = 5.3 * np.cos(np.radians(18))
    for k in range(5):
        add(f"choir-{k + 1}", lancet(4., 16.6, .95, 1.7), lambda s, k=k: at(turn(move(s, 0, 0, near + WALL / 2), 108 + 36 * k), 0, APSE))
    return sorted(out, key=lambda w: w[0])


def glass():
    m = Building(0.)
    for name, solid, *_ in windows():
        m.add(name, solid)
    return m
