"""The ground from a valley to the horizon, as a function of place alone.

Height is a sum of bands. A band holds detail of one size, from 65 km down to
4 m, each half the size of the one before. Its values come from a hash of the
seed, the band and the place on a grid, so any part of the world can be made on
its own and neighbors fit without knowing each other.

A band is noise minus what a coarser grid can show of it (Cook and DeRose,
"Wavelet Noise", 2005). So it adds nothing on average, and far ground can leave
out the bands that are too small to see.

x and z are meters from the middle of the valley, y is up. The ground bends
down with distance as on a planet of the size of the Earth.
"""
import numpy as np

RADIUS = 6371000.
RING = 320                                      # cells across a ring of the mesh
WAVES = [2. ** k for k in range(16, 1, -1)]     # meters


def step(a, b, x):
    t = np.clip((x - a) / (b - a), 0, 1)
    return t * t * (3 - 2 * t)


def hashed(i, j, key):
    """A number from -1 to 1 for each place on the grid."""
    h = (i.astype(np.uint64) * np.uint64(0x9E3779B97F4A7C15)) ^ (j.astype(np.uint64) * np.uint64(0xC2B2AE3D27D4EB4F)) ^ np.uint64(key)
    for shift, by in ((30, 0xBF58476D1CE4E5B9), (27, 0x94D049BB133111EB)):
        h = (h ^ (h >> np.uint64(shift))) * np.uint64(by)
    return (h ^ (h >> np.uint64(31))).astype(np.float64) / 2. ** 63 - 1


def halve(a, axis):
    """Values on a grid of half as many points, the first on an even place."""
    a = np.moveaxis(a, axis, 0)
    return np.moveaxis((a[1:-3:2] + 3 * a[2:-2:2] + 3 * a[3:-1:2] + a[4::2]) / 8, 0, axis)


def double(a, axis):
    """The smooth curve through coarse values, on the fine grid again."""
    a = np.moveaxis(a, axis, 0)
    out = np.empty((2 * (len(a) - 1),) + a.shape[1:])
    out[0::2] = (3 * a[:-1] + a[1:]) / 4
    out[1::2] = (a[:-1] + 3 * a[1:]) / 4
    return np.moveaxis(out, 0, axis)


class Terrain:
    def __init__(self, seed):
        self.seed = seed

    def band(self, wave, x, z, layer=0):
        """Detail of one size at each place, about -2 to 2."""
        if not len(x):
            return np.zeros(0)
        u, w = x / wave * 2, z / wave * 2
        lo = [2 * (int(np.floor(v.min())) // 2) - 8 for v in (u, w)]
        n = [2 * ((int(np.ceil(v.max())) - l) // 2) + 16 for v, l in zip((u, w), lo)]
        i, j = np.meshgrid(np.arange(n[0]) + lo[0], np.arange(n[1]) + lo[1], indexing="ij")
        key = hash((self.seed, int(wave), layer)) & 0xFFFFFFFFFFFF
        a = hashed(i.astype(np.int64), j.astype(np.int64), key)
        smooth = double(double(halve(halve(a, 0), 1), 0), 1)
        # Four values make a coarse one and two of those a smooth one, so the
        # first smooth value belongs to the fourth place of the grid.
        a = a[3:3 + smooth.shape[0], 3:3 + smooth.shape[1]] - smooth
        u, w = u - lo[0] - 3, w - lo[1] - 3
        c, d = np.floor(u).astype(int), np.floor(w).astype(int)
        f, g = u - c, w - d

        def spline(t):
            return (1 - t) ** 3 / 6, (3 * t ** 3 - 6 * t * t + 4) / 6, (-3 * t ** 3 + 3 * t * t + 3 * t + 1) / 6, t ** 3 / 6
        out = np.zeros(len(x))
        for p, s in enumerate(spline(f)):
            for q, t in enumerate(spline(g)):
                out += s * t * a[c + p - 1, d + q - 1]
        return 4.5 * out

    def height(self, x, z, fine=True, cell=None):
        """Height and how mountainous it is, 0 to 1, at any places.

        With a cell size in meters, detail goes by it and not by the distance
        from the valley, as in src/parametric/land.
        """
        shape = np.shape(x)
        x, z = np.ravel(np.asarray(x, float)), np.ravel(np.asarray(z, float))
        far = np.maximum(np.abs(x), np.abs(z))

        def seen(wave):
            """The weight of a band: none if the mesh out there cannot show it."""
            if cell:
                return np.full(len(x), step(1, 2, wave / (4 * cell)))
            return step(1, 2, wave * RING / (8 * np.maximum(far, 1)))

        def sized(wave, layer=0):
            weight = seen(wave)
            at = weight > 0
            out = np.zeros(len(x))
            out[at] = weight[at] * self.band(wave, x[at], z[at], layer)
            return out

        # The valley opens to a plain. Mountains stand beyond it, and to its sides.
        north = -z / 1000
        rise = step(24, 52, north + 5 * self.band(32768., x, z, 1)) + .75 * step(9, 24, np.abs(x) / 1000 - .25 * north + 4 * self.band(16384., x, z, 1))
        high = np.clip(rise + .22 * self.band(32768., x, z, 2), 0, 1)
        # Mountains are a broad uplift that ridges and gullies cut up. Bent
        # coordinates keep the ridges from running in even loops.
        u = x + 1500 * self.band(8192., x, z, 4) + 420 * self.band(2048., x, z, 4)
        w = z + 1500 * self.band(8192., x, z, 5) + 420 * self.band(2048., x, z, 5)
        peaks, carry = 950 + 330 * self.band(16384., x, z, 6), np.ones(len(x))
        hills = np.zeros(len(x))
        for wave in WAVES:
            weight = seen(wave)
            at = weight > 0
            if wave <= 8192:
                # Sharp crests, rough near the top and smoother in the valleys.
                ridge = np.full(len(x), .42)
                n = np.abs(self.band(wave, u[at], w[at], 3))
                ridge[at] += weight[at] * ((1 - np.minimum(1, .62 * n)) ** 1.6 - .42)
                peaks += .115 * wave ** 1.01 * carry * (ridge - .30)
                carry = np.clip(carry * (.35 + 1.25 * ridge), 0, 1.2)
            if wave <= 4096:
                hills += .013 * wave ** .97 * sized(wave)
        world = 40 + 1.2 * hills * (1 - .6 * high) + high ** 1.2 * np.maximum(peaks, 0)

        # The valley itself winds and falls between two ridges.
        bend = 70 * np.sin(z / 200 + .6)
        side = step(30, 430, np.abs(x - bend))
        rough = sum(.05 * wave ** .92 * sized(wave) for wave in WAVES if wave <= 256)
        valley = 420 + 190 * side + .045 * np.clip(z, -4000, 1500) + (.15 + .85 * side) * rough
        away = np.hypot(x, np.where(z < 0, .55 * z, z))
        part = step(650, 4200, away)
        y = valley * (1 - part) + world * part
        return y.reshape(shape), (high * part).reshape(shape), side.reshape(shape)

    def drop(self, x, z):
        """How far the ground has bent away from the plane through the valley."""
        return (np.asarray(x) ** 2 + np.asarray(z) ** 2) / (2 * RADIUS)


def rings(terrain, cell=2., count=9):
    """The ground as one mesh: square rings, each twice as coarse as the last.

    Returns vertices, normals and triangles without gaps between the rings.
    """
    vertices, normals, faces, base = [], [], [], 0
    n = RING
    for k in range(count):
        c = cell * 2 ** k
        at = (np.arange(n + 1) - n // 2) * c
        x, z = np.meshgrid(at, at, indexing="ij")
        y = terrain.height(x, z)[0]
        d = .5 * c
        slope = [(terrain.height(x + d * a, z + d * b)[0] - terrain.height(x - d * a, z - d * b)[0]) / c for a, b in ((1, 0), (0, 1))]
        # The next ring has every second point of the edge. Put the others on
        # the line between them.
        for edge in (y[0], y[-1], y[:, 0], y[:, -1]):
            edge[1::2] = (edge[:-1:2] + edge[2::2]) / 2
        y = y - terrain.drop(x, z)
        vertices.append(np.stack([x, y, z], -1).reshape(-1, 3))
        normal = np.stack([-slope[0], np.ones_like(x), -slope[1]], -1).reshape(-1, 3)
        normals.append(normal / np.linalg.norm(normal, axis=1, keepdims=True))
        i, j = np.meshgrid(np.arange(n), np.arange(n), indexing="ij")
        inner = (i >= n // 4) & (i < 3 * n // 4) & (j >= n // 4) & (j < 3 * n // 4)
        a = (i * (n + 1) + j)[~inner if k else np.ones_like(inner)]
        faces.append(np.concatenate([np.stack([a, a + 1, a + n + 2], -1), np.stack([a, a + n + 2, a + n + 1], -1)]) + base)
        base += (n + 1) ** 2
    return np.concatenate(vertices), np.concatenate(normals), np.concatenate(faces)
