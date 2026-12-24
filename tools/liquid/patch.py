# Does a sum over single facets stand in for a real surface of waves?
# Truth: a patch of Gaussian waves as heights, rays that take the first hit, waves that hide others, and
# every further reflection, below a sky with a sun and dark hills on the horizon.
# Model, as in shaders/mirror.comp: each facet counts by the area it shows to the eye, mirrors by its own
# angle to it (Fresnel), and one that would mirror something below the horizon is tilted up as much instead.
import numpy as np
N = 2048; rng = np.random.default_rng(5); WIND = np.radians(115); INDEX = 1.333
unit = lambda v: v / np.linalg.norm(v, axis=-1, keepdims=True)
along = np.array([np.sin(WIND), np.cos(WIND)]); aside = np.array([-along[1], along[0]])
sun = np.array([np.sin(np.radians(218)) * np.cos(np.radians(31)), np.sin(np.radians(31)), np.cos(np.radians(218)) * np.cos(np.radians(31))])

def light(d):
    off = np.degrees(np.arccos(np.clip(d @ sun, -1, 1))); high = np.degrees(np.arcsin(np.clip(d[..., 1], -1, 1)))
    sky = .25 + .9 * np.exp(-off / 18) + .15 * np.exp(-high / 12)
    return np.where(high < 7 + 3 * np.sin(3 * np.arctan2(d[..., 0], -d[..., 2])), .12, sky)

def fresnel(c):
    c = np.clip(c, 0, 1); g = np.sqrt(INDEX**2 - 1 + c * c)
    return .5 * ((g - c) / (g + c))**2 * (1 + ((c * (g + c) - 1) / (c * (g - c) + 1))**2)

def surface(var, short=16, long=128):
    """Heights and slopes in cells, with these variances of slope along the wind and across it."""
    k = np.fft.fftfreq(N) * 2 * np.pi; kx, kz = np.meshgrid(k, k); size = np.maximum(np.hypot(kx, kz), 1e-9); wave = 2 * np.pi / size
    turn = (kx * along[0] + kz * along[1]) / size; lean = 4 * var[0] / sum(var) - 2
    spectrum = np.fft.fft2(rng.normal(size=(N, N))) * np.where((wave > short) & (wave < long), size**-2, 0) * np.sqrt(1 + lean * (2 * turn**2 - 1))
    h, x, z = (np.fft.ifft2(f * spectrum).real for f in (1, 1j * kx, 1j * kz))
    scale = np.sqrt(sum(var) / (x.var() + z.var()))
    return h * scale, x * scale, z * scale

def at(field, p):
    i, j = np.floor(p[:, 0]).astype(int), np.floor(p[:, 2]).astype(int); a, b = p[:, 0] - i, p[:, 2] - j; I, J, i, j = (i + 1) % N, (j + 1) % N, i % N, j % N
    return (1 - b) * ((1 - a) * field[j, i] + a * field[j, I]) + b * ((1 - a) * field[J, i] + a * field[J, I])

def hits(h, p, d, top):
    found = np.zeros(len(p), bool); live = np.ones(len(p), bool); p = p.copy()
    while live.any():
        k = np.where(live)[0]; q = p[k] + .5 * d[k]; under = q[:, 1] < at(h, q)
        low, high = p[k[under]], q[under]
        for _ in range(12):
            mid = (low + high) / 2; u = (mid[:, 1] < at(h, mid))[:, None]; low, high = np.where(u, low, mid), np.where(u, mid, high)
        p[k] = q; p[k[under]] = low; found[k[under]] = True; live[k[under]] = False
        live[k[~under & (q[:, 1] > top) & (d[k, 1] > 0)]] = False
    return found, p

def traced(field, d, n=24000):
    """The light mirrored, and the share of light mirrored, as a mean over rays."""
    h = field[0]; top = h.max() + .01; p = np.stack([rng.uniform(0, N, n), np.full(n, top), rng.uniform(0, N, n)], 1); d = np.tile(d, (n, 1)); share = np.ones(n); hidden = 0
    for bounce in range(8):
        found, p = hits(h, p, d, top); k = np.where(found)[0]
        if bounce == 1: hidden = len(k) / n
        if not len(k): break
        up = unit(np.stack([-at(field[1], p[k]), np.ones(len(k)), -at(field[2], p[k])], 1)); c = -(up * d[k]).sum(1)
        share[k] *= fresnel(np.abs(c)); d[k] = unit(d[k] + 2 * np.maximum(c, 0)[:, None] * up); p[k, 1] += 1e-3; p[~found, 1] = 10 * top
    return (share * light(d)).mean(), share.mean(), hidden

def facets(var, d, n=60000):
    s = rng.normal(size=(n, 2)) * np.sqrt(var) @ np.stack([along, aside]); area = np.maximum(0, s @ d[[0, 2]] - d[1])
    up = unit(np.stack([-s[:, 0], np.ones(n), -s[:, 1]], 1)); c = area / np.sqrt(1 + (s**2).sum(1)); m = d + 2 * c[:, None] * up
    m = unit(m * [1, 0, 1] + np.abs(m[:, 1:2]) * [0, 1, 0]); weight = area * fresnel(c) / area.sum()
    return (weight * light(m)).sum(), weight.sum()

for name, var in (("wind of 4.5 m/s", (.0155, .0095)), ("a gentle breeze", (.0054, .0033))):
    field = surface(var); print(name)
    for angle in (.5, 1, 2, 4, 8, 14.5, 30, 60):
        a = np.radians(angle); d = np.array([.35 * np.cos(a), -np.sin(a), -np.sqrt(1 - .35**2) * np.cos(a)])
        (truth, share, hidden), (model, part) = traced(field, d), facets(np.array(var), d)
        print(f"  met at {angle:4.1f} degrees: light {model / truth - 1:+.1%}, share mirrored {part:.3f} for {share:.3f}, of the rays {hidden:.0%} meet a second wave")
