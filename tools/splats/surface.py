"""Extract a local collision surface from registered Gaussian centers, covariances and opacity."""
import numpy as np
from scipy import ndimage as nd


def density(centers, covariances, lower, shape, step):
    """Deposit optical thickness with a bounded quadrature along long splats."""
    field = np.zeros(shape, dtype=np.float32)
    for start in range(0, len(centers), 65536):
        batch = centers[start:start+65536]
        pos = (batch[:, :3]-lower)/step
        keep = (batch[:, 3] > .04) & ((pos > -4) & (pos < np.array(shape)+4)).all(axis=1)
        if not keep.any():
            continue
        pos = pos[keep]
        tau = -np.log1p(-np.minimum(batch[keep, 3], .97))
        c = covariances[start:start+65536][keep, :6]
        cov = c[:, [0,1,2,1,3,4,2,4,5]].reshape(-1, 3, 3)
        eig, axes = np.linalg.eigh(cov)
        # Clip long streaks to avoid giving one poorly constrained splat
        # enough influence to create a wall across an empty space.
        extent = np.minimum(np.sqrt(np.maximum(eig[:, 2], 0))/step, 4)
        delta = axes[:, :, 2] * extent[:, None]
        for offset, weight in [(0,.4), (-.8,.24), (.8,.24), (-1.6,.06), (1.6,.06)]:
            idx = np.rint(pos+offset*delta).astype(np.int32)
            inside = ((idx >= 0) & (idx < shape)).all(axis=1)
            np.add.at(field, tuple(idx[inside].T), tau[inside]*weight)
    return nd.gaussian_filter(field, .7, mode="constant")


def support(field, step):
    """Fit the dominant low surface. Bridge small capture shadows under objects."""
    # Find the most frequent lowest substantial peak. A floating object
    # cannot pull the fit up into a seat or a branch.
    significant = field > .35
    first = significant.argmax(axis=1)
    heights = first[significant.any(axis=1)]
    if not len(heights):
        return None
    mode = nd.gaussian_filter1d(np.bincount(heights).astype(float), 2).argmax()
    radius = int(np.ceil(1.3 / step))
    low, high = max(0, mode-radius), min(field.shape[1], mode+radius+1)
    band = nd.gaussian_filter(np.minimum(field[:, low:high], 1), (2, 1, 2))
    y = band.argmax(axis=1)+low
    valid = band.max(axis=1) > .09
    if valid.mean() < .3:
        return None
    # Local normalized convolution across the unobserved parts of the ground.
    smooth = nd.gaussian_filter
    weight = valid.astype(np.float32)
    sigma = .24/step
    result = smooth(weight*y, sigma)/np.maximum(1e-6, smooth(weight, sigma))
    for width in [1., 2.]:
        w = smooth(weight, width/step)
        missing = smooth(weight, sigma)<.08
        result[missing] = (smooth(weight*y, width/step)/np.maximum(w, 1e-6))[missing]
        sigma = width/step
    return np.where(smooth(weight, sigma)>.08, result, -1)


def extract(field, lower, step, ground=True):
    """Dual grid surface with one vertex per boundary cell, triangulated and relaxed."""
    floor = support(field, step) if ground else None
    solid = field > .53
    if floor is not None:
        y = np.arange(field.shape[1])[None, :, None]
        # Suppress small grass clumps at the support surface.
        solid &= y > floor[:, None, :] + .13/step
        solid |= y <= np.rint(floor[:, None, :])
    # Drop disconnected floaters smaller than a typical contact patch.
    labels, _ = nd.label(solid)
    keep = np.bincount(labels.ravel()) >= 32
    keep[0] = False
    solid = keep[labels]
    del labels
    # Each sign-changing grid edge contributes an oriented quad between
    # its four incident cells. Open crop faces leave the world unbounded.
    corners = np.eye(3, dtype=np.int32)
    quads = []
    for axis in range(3):
        a, b = corners[(axis+1)%3], corners[(axis+2)%3]
        point = np.argwhere(np.diff(solid, axis=axis)).astype(np.int32)
        other = np.arange(3) != axis
        ok = ((point[:, other] > 0) & (point[:, other] < np.array(solid.shape)[other]-1)).all(axis=1)
        point = point[ok]
        outside = ~solid[tuple(point.T)]
        quad = np.stack([point, point-a, point-a-b, point-b], axis=1)
        quad[outside] = quad[outside, ::-1]
        quads.append(np.ravel_multi_index(tuple(quad.transpose(2, 0, 1)), solid.shape))
    cells, ids = np.unique(np.concatenate(quads), return_inverse=True)
    ids = ids.reshape(-1, 4)
    if not len(cells):
        raise ValueError("No supported surfaces in this region")
    grid = np.column_stack(np.unravel_index(cells, solid.shape))
    # Average actual level crossings inside each cell. Bound the displacement
    # to avoid coincident vertices at nearly empty cell corners.
    vertices = np.zeros_like(grid, dtype=float)
    count = np.zeros(len(grid))
    for axis in range(3):
        a, b = corners[(axis+1)%3], corners[(axis+2)%3]
        for offset in [0, a, b, a+b]:
            l = grid+offset
            h = l+corners[axis]
            i, j = tuple(l.T), tuple(h.T)
            cross = solid[i] != solid[j]
            v0, v1 = field[i][cross], field[j][cross]
            frac = np.full(len(v0), .5)
            use = (v0>.53) != (v1>.53)
            frac[use] = (.53-v0[use])/(v1[use]-v0[use])
            vertices[cross] += l[cross]+frac[:, None]*corners[axis]
            count[cross] += 1
    vertices = np.clip(vertices/count[:, None], grid+.1, grid+.9)
    # Smooth sampling noise using only neighbours connected along the surface.
    src, dst = ids.ravel(), np.roll(ids, 1, axis=1).ravel()
    degree = np.bincount(src, minlength=len(grid))
    for _ in range(3):
        avg = np.column_stack([np.bincount(src, weights=v[dst]) for v in vertices.T])/degree[:, None]
        vertices += .45*(avg-vertices)
    faces = ids[:, [0, 1, 2, 0, 2, 3]].reshape(-1, 3)
    return (lower+step*vertices).astype('<f4'), faces.astype('<u4')


def save_surface(path, vertices, faces):
    with path.open('wb') as f:
        f.write(b'RSM1')
        np.array([len(vertices), len(faces)], dtype='<u4').tofile(f)
        vertices.astype('<f4').tofile(f)
        faces.astype('<u4').tofile(f)
