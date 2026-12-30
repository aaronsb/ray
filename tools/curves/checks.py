"""Run with python3 tools/curves/checks.py (NumPy). CPU math only.

Coordinates are x right, y up, z forward. All rational weights are positive.
The fourth component is a finite support radius. The optical example
separately integrates a Gaussian of
sigma = radius / 3 with infinite tails. No GPU clipping, filtering,
sorting or visibility is exercised here.
"""

from itertools import product
from math import erf, sqrt

import numpy as np


def homogeneous(points, weights):
    return np.column_stack((points, np.ones(len(points)))) * weights[:, None]


def divide(h):
    return h[:, :-1] / h[:, -1:]


def bernstein(t):
    u = 1 - t
    return np.column_stack((u**3, 3*u*u*t, 3*u*t*t, t**3))


def nurbs(h, knots, t):
    """Cubic de Boor evaluation with a closed right endpoint."""
    k = np.minimum(knots.searchsorted(t, side="right") - 1, len(h) - 1)
    d = [h[k-3+j] for j in range(4)]
    for level in range(1, 4):
        for j in range(3, level-1, -1):
            i = k-3+j
            a = ((t - knots[i]) / (knots[i+4-level] - knots[i]))[:, None]
            d[j] = (1-a)*d[j-1] + a*d[j]
    return divide(d[3])


def bezier_spans(h, knots):
    """Insert interior knots to multiplicity three in homogeneous space."""
    breaks = np.unique(knots)
    for u in breaks[1:-1]:
        for multiplicity in range(np.count_nonzero(knots == u), 3):
            k = knots.searchsorted(u, side="right") - 1
            i = np.arange(k-2, k-multiplicity+1)
            a = ((u - knots[i]) / (knots[i+3] - knots[i]))[:, None]
            blend = (1-a)*h[i-1] + a*h[i]
            h = np.vstack((h[:k-2], blend, h[k-multiplicity:]))
            knots = np.insert(knots, k+1, u)
    for j, (lo, hi) in enumerate(zip(breaks, breaks[1:])):
        yield lo, hi, h[3*j:3*j+4]


def check_curves(cases):
    t = np.linspace(0, 1, 1025)
    knots = np.repeat([0., 1.], 4)
    errors = []
    for points in cases.values():
        h = homogeneous(points, np.array([1., .4, 2., 1.]))
        errors.append(nurbs(h, knots, t) - divide(bernstein(t) @ h))
        for a in (0.25, 1., 4.):
            h = homogeneous(points, a ** np.arange(4))
            sample = nurbs(h, knots, t)
            errors.append(sample - divide(bernstein(t) @ h))
            # Geometric weights change speed. Map both centre and radius.
            mapped = a*t / (1 + (a-1)*t)
            errors.append(sample - bernstein(mapped) @ points)
    points = np.vstack((cases["bend"], [[1, 1, 2, .25], [2, 0, 4, .1]]))
    h = homogeneous(points, np.array([1., .6, 2., .7, 1.4, .9]))
    knots = np.array([0., 0., 0., 0., .17, .72, 1., 1., 1., 1.])
    spans = list(bezier_spans(h, knots))
    np.testing.assert_equal(len(spans), 3)
    for lo, hi, span in spans:
        errors.append(nurbs(h, knots, lo+(hi-lo)*t) - divide(bernstein(t) @ span))
    error = np.abs(np.vstack(errors))
    np.testing.assert_allclose(error, 0, atol=1e-12)
    print("One span and three unequal spans, max component error "
          f"xyz {error[:, :3].max():.3g}, radius {error[:, 3].max():.3g}")
    return [span for _, _, span in spans]


def project(p):
    return p[..., :2] / p[..., 2:3]


def bounds(points):
    # The padded hull contains each support ball. Projection preserves
    # convex combinations with reweighted coefficients while all w > 0.
    corners = np.array(list(product((-1, 1), repeat=3)))
    hull = points[:, None, :3] + points[:, 3].max()*corners
    if hull[..., 2].min() <= 0:
        return None  # Caller needs clipping or a conservative fallback.
    uv = project(hull)
    return uv.min(axis=(0, 1)), uv.max(axis=(0, 1))


def check_projection(cases, spans):
    rng = np.random.default_rng(134)
    directions = rng.normal(size=(64, 3))
    directions /= np.linalg.norm(directions, axis=1, keepdims=True)
    directions = np.vstack((directions, np.eye(3), -np.eye(3)))
    basis = bernstein(np.linspace(0, 1, 257))
    stress = np.array([[.4, .1, .201, .2], [-1, 2, 8, .04],
                       [1, -2, 3, .12], [.5, .1, 20, .1]])
    samples = 0
    naive = 0.
    single = [homogeneous(p, np.array([1., .4, 2., 1.]))
              for p in (*cases.values(), stress)]
    for h in spans + single:
        p = divide(h)
        curve = divide(basis @ h)
        direct = project(curve)
        # Clip w = z multiplies the original rational weights.
        projected = homogeneous(project(p), h[:, -1]*p[:, 2])
        np.testing.assert_allclose(divide(basis @ projected), direct, atol=1e-12, rtol=0)
        wrong = divide(basis @ homogeneous(project(p), h[:, -1]))
        naive = max(naive, np.abs(direct - wrong).max())
        lo, hi = bounds(p)
        uv = project(curve[:, None, :3] + directions*curve[:, None, 3:])
        np.testing.assert_array_less(lo - uv, 1e-12)
        np.testing.assert_array_less(uv - hi, 1e-12)
        samples += uv.shape[0] * uv.shape[1]
    stress[0, 2] = .19
    np.testing.assert_equal(bounds(stress), None)
    np.testing.assert_array_less(.1, naive)
    print(f"{samples} projected support samples enclosed, eye crossing flagged, "
          f"max error ignoring clip w {naive:.3g} focal lengths")


def optical_depth(h, n, ray):
    # Composite midpoint rule, weighting by 3D chord length per interval.
    points = divide(bernstein(np.linspace(0, 1, n+1)) @ h)
    ds = np.linalg.norm(np.diff(points[:, :3], axis=0), axis=1)
    mids = divide(bernstein((np.arange(n)+.5)/n) @ h)
    sigma = mids[:, 3]/3
    distance = np.linalg.norm(np.cross(mids[:, :3], ray), axis=1)
    return np.sum(np.exp(-.5*(distance/sigma)**2) * ds / (np.sqrt(2*np.pi)*sigma))


def check_optics(cases):
    for name, points in cases.items():
        h = homogeneous(points, np.ones(4))
        ray = divide(bernstein(np.array([.5])) @ h)[0, :3]
        ray /= np.linalg.norm(ray)
        sigma = points[0, 3]/3
        if name == "straight":
            ref = erf(1.5 / (sqrt(2)*sigma))
        elif name == "edge-on":
            ref = 3 / (np.sqrt(2*np.pi)*sigma)
        else:
            ref = optical_depth(h, 65536, ray)
        errors = []
        for n in (256, 1024, 4096):
            tau = [optical_depth(homogeneous(points, a**np.arange(4)), n, ray)
                   for a in (.25, 1., 4.)]
            errors.append(max(abs(np.array(tau)/ref - 1)))
        np.testing.assert_array_less(errors, [1e-4, 1e-5, 1e-6])
        print(f"{name} target depth {ref:.6g}, max relative error at "
              f"256/1024/4096 intervals " + " ".join(f"{e:.3g}" for e in errors))


if __name__ == "__main__":
    cases = {
        "straight": np.array([[x, 0, 4, .3] for x in (-1.5, -.5, .5, 1.5)]),
        "edge-on": np.array([[0, 0, z, .3] for z in (2, 3, 4, 5)]),
        "bend": np.array([[-.5, -1, 4, .2], [-.4, 2, 2, .12],
                          [.4, 2, 2, .35], [.5, -1, 4, .15]]),
    }
    spans = check_curves(cases)
    check_projection(cases, spans)
    check_optics(cases)
