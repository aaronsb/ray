"""Closed solids from extrusions, revolutions and lofts, and models made of them.

A model is a list of solids, each with a material. Every solid is closed by
itself: each edge belongs to two triangles that run along it in opposite
directions, seen from outside. Solids of one model may overlap.

Every corner of a triangle also has a place on a texture, in meters. See
texture().
"""
from typing import NamedTuple

import numpy as np

CREASE = 35  # degrees up to which neighboring faces share a smooth normal


# ---- Flat shapes: loops of points, counterclockwise. Holes may run either way.

def rect(x0, y0, x1, y1):
    return np.array([(x0, y0), (x1, y0), (x1, y1), (x0, y1)], float)


def arch(half, rise, steps=6):
    """Points over an arch from its left foot to its right one, both at height
    0. It is round where the rise is half the span, and pointed above that."""
    r = (half * half + rise * rise) / (2 * half)
    end = np.arctan2(rise, r - half)
    a = np.linspace(0, end, steps + 1)
    left = np.stack([r - half - r * np.cos(a), r * np.sin(a)], 1)
    left[0], left[-1] = (-half, 0), (0, rise)
    return np.vstack([left, left[-2::-1] * (-1, 1)])


def opening(x, y0, spring, half, rise, steps=6):
    """A door or window with an arch: its middle, sill, height where the arch
    starts, half its width and the rise of the arch."""
    return np.vstack([[(x - half, y0), (x + half, y0)], arch(half, rise, steps)[::-1] + (x, spring)])


def circle(x, y, r, steps=24, turn=0.):
    a = 2 * np.pi * np.arange(steps) / steps + turn
    return np.stack([x + r * np.cos(a), y + r * np.sin(a)], 1)


def area(loop):
    x, y = np.asarray(loop, float).T
    return .5 * float(np.sum(x * np.roll(y, -1) - np.roll(x, -1) * y))


def cut(loops):
    """Triangles over the first loop without the others, which are holes in it.
    Corners count through all loops in turn."""
    points = np.vstack(loops)
    first = np.cumsum([0] + [len(l) for l in loops])
    ring = list(range(first[1]))
    if area(loops[0]) < 0:
        ring.reverse()
    holes = []
    for k in range(1, len(loops)):
        hole = list(range(first[k], first[k + 1]))
        holes.append(hole if area(loops[k]) < 0 else hole[::-1])
    side = lambda a, b, c: (b[..., 0] - a[..., 0]) * (c[..., 1] - a[..., 1]) - (b[..., 1] - a[..., 1]) * (c[..., 0] - a[..., 0])
    # A slit from the ring to each hole makes one long ring of them all.
    while holes:
        k = max(range(len(holes)), key=lambda k: points[holes[k], 0].max())
        hole = holes.pop(k)
        p, q = points[ring], points[np.roll(ring, -1)]
        walls = [(points[h], points[np.roll(h, -1)]) for h in [hole] + holes]
        p2, q2 = np.vstack([p] + [w[0] for w in walls]), np.vstack([q] + [w[1] for w in walls])
        gap = np.hypot(*(points[ring][:, None] - points[hole][None]).transpose(2, 0, 1))
        for at in np.argsort(gap, axis=None, kind="stable"):
            i, j = divmod(int(at), len(hole))
            a, b = points[ring[i]], points[hole[j]]
            before, after = points[ring[i - 1]], points[ring[(i + 1) % len(ring)]]
            turn = side(before, a, after)
            inside = (side(before, a, b) > 0 and side(a, after, b) > 0) if turn > 0 else (side(before, a, b) > 0 or side(a, after, b) > 0)
            s, t = side(a, b, p2), side(a, b, q2)
            u, v = side(p2, q2, a), side(p2, q2, b)
            touch = lambda c: (np.abs(c - a).max(1) < 1e-9) | (np.abs(c - b).max(1) < 1e-9)
            own = touch(p2) | touch(q2)
            on = np.abs(side(a, b, p2)) < 1e-9
            along = ((p2 - a) @ (b - a)) / max(1e-12, (b - a) @ (b - a))
            if inside and not np.any((s * t < 0) & (u * v < 0) & ~own) and not np.any(on & (along > 1e-9) & (along < 1 - 1e-9)):
                ring = ring[:i + 1] + hole[j:] + hole[:j + 1] + ring[i:]
                break
        else:
            raise ValueError("A hole lies outside its shape")
    # Then cut off one corner after the other, the best shaped of the next few.
    out = []
    while len(ring) > 3:
        n, best, choice = len(ring), -1., None
        at = points[ring]
        before, after = np.roll(at, 1, 0), np.roll(at, -1, 0)
        turns = side(before, at, after)
        long = np.maximum(np.maximum(((at - before) ** 2).sum(1), ((after - at) ** 2).sum(1)), ((after - before) ** 2).sum(1))
        good = turns / long
        for i in np.argsort(-good, kind="stable"):
            if turns[i] <= 1e-10:
                break
            a, b, c = before[i], at[i], after[i]
            inside = (side(a, b, at) >= -1e-10) & (side(b, c, at) >= -1e-10) & (side(c, a, at) >= -1e-10)
            for corner in (a, b, c):
                inside &= np.abs(at - corner).max(1) > 1e-9
            if not inside.any():
                choice = i
                break
        if choice is None:
            raise ValueError("The outline crosses itself")
        out.append((ring[choice - 1], ring[choice], ring[(choice + 1) % n]))
        del ring[choice]
    out.append(tuple(ring))
    return np.array(out)


# ---- Solids: corners and triangles

class Solid(NamedTuple):
    v: np.ndarray
    f: np.ndarray
    # Where a shape knows better than texture(), for each corner of each
    # triangle: u and v in meters, or only how much v is ahead of the height.
    hint: np.ndarray = None


def climb(loop):
    """How long the way from the foot to each corner of a loop is, beyond its
    height. It is 0 up a wall and grows over an arch, alike from both feet."""
    y, step = loop[:, 1], np.linalg.norm(np.roll(loop, -1, 0) - loop, axis=1)
    n = len(loop)
    upright = np.abs(np.roll(loop[:, 0], -1) - loop[:, 0]) < 1e-9
    on_wall = upright & (np.roll(y, -1) < y) | np.roll(upright, 1) & (np.roll(y, 1) < y)  # its top end
    way = np.where(on_wall | (y <= np.roll(y, 1) + 1e-9) & (y <= np.roll(y, -1) + 1e-9), y, np.inf)
    for i in [*range(n), *range(n)]:  # only ever upward
        if y[i - 1] <= y[i]:
            way[i] = min(way[i], way[i - 1] + step[i - 1])
    for i in [*range(n), *range(n)][::-1]:
        if y[(i + 1) % n] <= y[i]:
            way[i] = min(way[i], way[(i + 1) % n] + step[i])
    return way - y


def extrude(loops, depth, base=0.):
    """A plate from flat shapes in x and y, from z = base to base + depth."""
    loops = [np.asarray(l, float) for l in (loops if isinstance(loops, list) else [loops])]
    flat = np.vstack(loops)
    n = len(flat)
    v = np.vstack([np.c_[flat, np.full(n, base)], np.c_[flat, np.full(n, base + depth)]])
    top = cut(loops)
    f = [top + n, top[:, ::-1]]
    hint = [np.full((2 * len(top), 3, 2), np.nan)]
    at = 0
    for k, l in enumerate(loops):
        i = at + np.arange(len(l))
        j = np.roll(i, -1)
        ahead, straight = climb(l), (np.abs(np.roll(l, -1, 0) - l) < 1e-9).any(1)
        a, b = ahead, np.roll(ahead, -1)
        if (area(l) > 0) != (k == 0):
            i, j, a, b = j, i, b, a
        f += [np.stack([i, j, j + n], 1), np.stack([i, j + n, i + n], 1)]
        for corners in ((a, b, b), (a, b, a)):
            h = np.full((len(l), 3, 2), np.nan)
            h[~straight, :, 1] = np.stack(corners, 1)[~straight]
            hint.append(h)
        at += len(l)
    return Solid(v, np.vstack(f), np.vstack(hint))


def box(x0, y0, z0, x1, y1, z1):
    return extrude(rect(x0, y0, x1, y1), z1 - z0, z0)


def loft(rings):
    """A solid through rings of equally many points in space. A fan from the
    middle closes the first and the last. A ring may be a single point. Rings
    run counterclockwise, seen from the side of the last one."""
    v, start = [], []
    for r in rings:
        start.append(sum(map(len, v)))
        v.append(np.atleast_2d(np.asarray(r, float)))
    f, hint = [], []
    # The texture goes once around the widest ring, and up from ring to ring.
    walks = [np.r_[0, np.cumsum(np.linalg.norm(np.roll(r, -1, 0) - r, axis=1))] for r in v if len(r) > 1]
    around = max(walks, key=lambda w: w[-1])
    height = 0.
    for a, b, p, q in zip(start, start[1:], v, v[1:]):
        rise = height + float(np.mean(np.linalg.norm(p - q, axis=1)))
        left, right = around[:-1], around[1:]
        corner = lambda u, y: np.stack([u, np.full(len(u), y)], 1)
        n = max(len(p), len(q))
        i, j = np.arange(n), (np.arange(n) + 1) % n
        if len(q) > 1:
            f.append(np.stack([a + (j if len(p) > 1 else 0 * j), b + j, b + i], 1))
            hint.append(np.stack([corner(right if len(p) > 1 else (left + right) / 2, height), corner(right, rise), corner(left, rise)], 1))
        if len(p) > 1:
            f.append(np.stack([a + i, a + j, b + (i if len(q) > 1 else 0 * i)], 1))
            hint.append(np.stack([corner(left, height), corner(right, height), corner(left if len(q) > 1 else (left + right) / 2, rise)], 1))
        height = rise
    for a, p, turn in ((start[0], v[0], True), (start[-1], v[-1], False)):
        if len(p) == 4:
            f.append(a + np.array([(0, 2, 1), (0, 3, 2)] if turn else [(0, 1, 2), (0, 2, 3)]))
        elif len(p) > 1:
            i = np.arange(len(p))
            fan = np.stack([sum(map(len, v)) + 0 * i, a + i, a + (i + 1) % len(p)], 1)
            f.append(fan[:, ::-1] if turn else fan)
            v.append(p.mean(0, keepdims=True))
    f = np.vstack(f)
    hint.append(np.full((len(f) - sum(map(len, hint)), 3, 2), np.nan))
    return Solid(np.vstack(v), f, np.vstack(hint))


def lathe(profile, steps=16):
    """Turns points (radius, height), from the bottom up, around y."""
    a = -2 * np.pi * np.arange(steps) / steps
    return loft([np.array([(0, y, 0)]) if r <= 0 else np.stack([r * np.cos(a), np.full(steps, y), r * np.sin(a)], 1) for r, y in profile])


def column(shape, levels):
    """Stacks a flat shape, given in x and z, at (height, size)."""
    shape = np.asarray(shape, float)
    if area(shape) > 0:
        shape = shape[::-1]
    return loft([np.stack([shape[:, 0] * s, np.full(len(shape), y), shape[:, 1] * s], 1) for y, s in levels])


def sweep(path, across, shape):
    """Carries a flat shape along a path in a plane. across is the direction at
    right angles to that plane, and the first number of the shape counts along
    it. The second counts to the left of the way."""
    path, across, shape = np.asarray(path, float), np.asarray(across, float), np.asarray(shape, float)
    step = np.diff(path, axis=0)
    step /= np.linalg.norm(step, axis=1)[:, None]
    ahead = np.vstack([step[:1], step[:-1] + step[1:], step[-1:]])
    ahead /= np.linalg.norm(ahead, axis=1)[:, None]
    left = np.cross(across, ahead)
    # Wider in a bend, so that the shape keeps its width along each piece.
    wide = 1 / np.maximum(.3, np.sum(np.vstack([step[:1], step]) * ahead, 1))
    if area(shape) > 0:
        shape = shape[::-1]
    return loft([p + shape[:, :1] * across + shape[:, 1:] * l * w for p, l, w in zip(path, left, wide)])


def woven(v, f, nx, nz):
    """Places on a texture for a sheet: lengths along its lower side."""
    grid = v[:nx * nz].reshape(nz, nx, 3)
    ways = [np.cumsum(np.concatenate([np.zeros_like(g[:1]), g]), 0) for g in (np.linalg.norm(np.diff(grid, axis=1), axis=2).T, np.linalg.norm(np.diff(grid, axis=0), axis=2))]
    uv = np.stack([(ways[0] - ways[0][nx // 2]).T.ravel(), (ways[1] - ways[1][nz // 2]).ravel()], 1)
    hint = np.full((len(f), 3, 2), np.nan)
    cells = 4 * (nx - 1) * (nz - 1)
    hint[:cells] = uv[f[:cells] % (nx * nz)]
    return hint


def unrolled(solid, nx, nz):
    """The same for a cross vault. Each of its parts bends one way only, so it
    lies flat without a stretch. They part along the ribs."""
    v, f = solid[:2]
    grid = v[:nx * nz].reshape(nz, nx, 3)
    ways = [np.r_[0, np.cumsum(np.linalg.norm(np.diff(line, axis=0), axis=1))] for line in (grid[-1], grid[:, 0])]
    cells = 4 * (nx - 1) * (nz - 1)
    at = f[:cells] % (nx * nz)
    p = v[f[:cells]]
    n = np.cross(p[:, 1] - p[:, 0], p[:, 2] - p[:, 0])
    hint = np.full((len(f), 3, 2), np.nan)
    hint[:cells] = np.where((np.abs(n[:, 0]) > np.abs(n[:, 2]))[:, None, None], np.stack([ways[0][at % nx], p[..., 2]], 2), np.stack([p[..., 0], ways[1][at // nx]], 2))
    return Solid(v, f, hint)


def sheet(x, z, low, high):
    """A curved plate between two heights over a grid. low and high hold a row
    for each z. Cells are cut toward the middle, for vaults."""
    nx, nz = len(x), len(z)
    gx, gz = np.meshgrid(x, z)
    n = nx * nz
    v = np.vstack([np.c_[gx.ravel(), low.ravel(), gz.ravel()], np.c_[gx.ravel(), high.ravel(), gz.ravel()]])
    f = []
    for j in range(nz - 1):
        for i in range(nx - 1):
            a, b, c, d = j * nx + i, j * nx + i + 1, (j + 1) * nx + i, (j + 1) * nx + i + 1
            if (2 * i + 1 < nx - 1) == (2 * j + 1 < nz - 1):
                f += [(a, b, d), (a, d, c)]
            else:
                f += [(a, b, c), (b, d, c)]
    under = np.array(f)
    rim = [(i, i + 1) for i in range(nx - 1)] + [((j + 1) * nx - 1, (j + 2) * nx - 1) for j in range(nz - 1)]
    rim += [(n - 1 - i, n - 2 - i) for i in range(nx - 1)] + [((j + 1) * nx, j * nx) for j in range(nz - 1)][::-1]
    i, j = np.array(rim).T
    f = np.vstack([under, under[:, ::-1] + n, np.stack([i, j + n, j], 1), np.stack([i, i + n, j + n], 1)])
    return Solid(v, f, woven(v, f, nx, nz))


# ---- Moving solids

def move(solid, x=0., y=0., z=0.):
    return Solid(solid[0] + (x, y, z), *solid[1:])


def turn(solid, degrees):
    """Around y, as (rotate 0 degrees 0) of a scene does."""
    c, s = np.cos(np.radians(degrees)), np.sin(np.radians(degrees))
    x, y, z = solid[0].T
    return Solid(np.stack([c * x + s * z, y, c * z - s * x], 1), *solid[1:])


def mirror(solid):
    """Swaps left and right."""
    return Solid(solid[0] * (-1, 1, 1), solid[1][:, ::-1], *(None if h is None else h[:, ::-1] for h in solid[2:]))


def lay(solid):
    """Lays a plate flat: its y then points to -z, and its depth goes up."""
    x, y, z = solid[0].T
    return Solid(np.stack([x, z, -y], 1), solid[1])


# ---- Models

def texture(material, solid, corner=None, origin=(0., 0.)):
    """u and v in meters for each corner of each triangle.

    On a wall, v is the height above the floor of the building, so all courses
    are level and meet at its corners. u runs to the right, seen from outside,
    and on around the corners. It is 0 at the corner given as x and z, which is
    the front left one, and the ends of the texture meet at the back right.
    Without a corner, or if a solid is small, it has its own. Over an arch, v
    follows the curve. On a roof, v goes up the slope from the eaves. What lies
    flat has u to the east and v to the north, and origin is added there."""
    v, f, hint = solid if len(solid) > 2 else (*solid, None)
    p = v[f]
    face = np.cross(p[:, 1] - p[:, 0], p[:, 2] - p[:, 0])
    n = face / np.maximum(1e-30, np.linalg.norm(face, axis=1))[:, None]
    lo, hi = v.min(0), v.max(0)
    if corner is None or max(hi[0] - lo[0], hi[2] - lo[2]) < 3.2:
        corner = lo[0], hi[2]
    q = p - (corner[0], 0., corner[1])
    out = np.stack([p[..., 0] + origin[0], -p[..., 2] - origin[1]], 2)
    level = np.hypot(n[:, 0], n[:, 2])
    side = np.stack([n[:, 2], 0 * level, -n[:, 0]], 1) / np.maximum(1e-9, level)[:, None]
    along = np.einsum("ijk,ik->ij", q, side)
    wall = level > .7
    # Front and right count from one corner, back and left from the other way.
    turn_ = np.einsum("ijk,ik->ij", q, n) * np.where(np.abs(n[:, 0]) > np.abs(n[:, 2]), 1, -1)[:, None]
    out[wall] = np.stack([along + turn_, p[..., 1]], 2)[wall]
    if material.startswith(("roof-tile", "slate")):
        slope = np.cross(n, side)
        slope *= np.where(slope[:, 1:2] < 0, -1, 1)
        up = np.einsum("ijk,ik->ij", p, slope)
        lean = (level > .2) & (np.abs(n[:, 1]) > .05)
        _, plane = np.unique(np.round(n, 2) + 0., axis=0, return_inverse=True)
        eaves = np.full(plane.max() + 1, np.inf)
        np.minimum.at(eaves, plane.ravel(), up.min(1))
        out[lean] = np.stack([along, up - eaves[plane.ravel()][:, None]], 2)[lean]
    elif hint is not None:
        whole, only = ~np.isnan(hint[..., 0]).any(1), np.isnan(hint[..., 0]).any(1) & ~np.isnan(hint[..., 1]).any(1)
        out[whole] = hint[whole]
        if material.startswith(("limestone-wall", "footing-wall")):  # courses of a round wall are level too
            whole &= level > .95
            out[whole, :, 1] = p[whole, :, 1]
        only &= (hint[..., 1] > 1e-6).any(1)
        out[only] = np.stack([along, p[..., 1] + hint[..., 1]], 2)[only]
    return out


class Model:
    """Solids with materials. y = 0 is the floor, and the front looks to +z."""

    def __init__(self):
        self.solids = []         # material, corners, triangles, places on the texture
        self.corner = None       # x and z of the front left corner, where textures of walls begin
        self.origin = 0., 0.     # added to textures of what lies flat

    def add(self, material, *solids):
        for s in solids:
            v, f = np.asarray(s[0], float), np.asarray(s[1], int)
            self.solids.append((material, v, f, texture(material, (v, f, *s[2:]), self.corner, self.origin)))
        return self

    def join(self, other, place=lambda s: s, above=0.):
        """Takes over the solids of another model with their textures, which
        begin at its own floor, or at one that lies further down."""
        for m, v, f, uv in other.solids:
            v, g, uv = place(Solid(v, f, uv + (0, above)))
            self.solids.append((m, v, g, uv))
        return self

    def count(self):
        return sum(len(f) for _, _, f, _ in self.solids)

    def bounds(self):
        v = np.vstack([v for _, v, _, _ in self.solids])
        return v.min(0), v.max(0)

    def merged(self):
        """All corners, triangles and the material of each triangle."""
        names = sorted({m for m, *_ in self.solids})
        v, f, kind, at = [], [], [], 0
        for m, p, t, _ in self.solids:
            v.append(p), f.append(t + at), kind.append(np.full(len(t), names.index(m)))
            at += len(p)
        return np.vstack(v), np.vstack(f), np.concatenate(kind), names


def normals(v, f):
    """One for each corner of each triangle: flat across sharp edges, smooth
    across those below CREASE degrees."""
    face = np.cross(v[f[:, 1]] - v[f[:, 0]], v[f[:, 2]] - v[f[:, 0]])
    unit = face / np.maximum(1e-30, np.linalg.norm(face, axis=1))[:, None]
    corner = f.ravel()
    order = np.argsort(corner, kind="stable")
    count = np.bincount(corner, minlength=len(v))
    start = np.r_[0, np.cumsum(count)[:-1]]
    # Every pair of corners at the same point.
    many = count[corner]
    one = np.repeat(np.arange(len(corner)), many)
    step = np.arange(len(one)) - np.repeat(np.r_[0, np.cumsum(many)[:-1]], many)
    other = order[start[corner[one]] + step]
    near = np.sum(unit[one // 3] * unit[other // 3], 1) > np.cos(np.radians(CREASE))
    total = np.zeros((len(corner), 3))
    for k in range(3):
        total[:, k] = np.bincount(one[near], face[other[near] // 3, k], len(corner))
    return (total / np.maximum(1e-30, np.linalg.norm(total, axis=1))[:, None]).reshape(-1, 3, 3)


def write(model, path, colors):
    """An OBJ file and beside it a library with the materials that it uses."""
    v, f, kind, names = model.merged()
    n = np.round(normals(v, f), 3) + 0.
    n, which = np.unique(n.reshape(-1, 3), axis=0, return_inverse=True)
    which = which.reshape(-1, 3)
    uv, place = np.unique(np.round(np.vstack([t for *_, t in model.solids]).reshape(-1, 2), 3) + 0., axis=0, return_inverse=True)
    place = place.reshape(-1, 3)
    with open(path.with_suffix(".mtl"), "w") as out:
        for name in names:
            out.write("newmtl %s\nKd %g %g %g\n" % (name, *colors[name]))
    with open(path, "w") as out:
        out.write(f"mtllib {path.stem}.mtl\n")
        out.writelines("v %g %g %g\n" % tuple(p) for p in np.round(v, 4) + 0.)
        out.writelines("vt %.8g %.8g\n" % tuple(p) for p in uv)
        out.writelines("vn %g %g %g\n" % tuple(p) for p in n)
        for k, name in enumerate(names):
            out.write(f"usemtl {name}\n")
            pick = kind == k
            out.writelines("f %d/%d/%d %d/%d/%d %d/%d/%d\n" % tuple(r) for r in (np.stack([f[pick], place[pick], which[pick]], 2) + 1).reshape(-1, 9))
