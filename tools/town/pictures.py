"""Pictures of models on the processor, to judge their shapes.

usage: pictures.py folder [model ...]    front, corner and a cut of each model
       pictures.py folder plan           the town from above
       pictures.py folder views [name]   what the viewpoints of the scene show

It takes Pillow.
"""
import sys
from pathlib import Path

import numpy as np


def picture(v, f, color, eye, target, size=(900, 700), wide=None, fov=45., near=.05, cut_at=None, uv=None):
    """Triangles with a depth buffer. uv, one place for each corner, draws joints
    of blocks 60 cm wide and 30 cm high. wide is the width of the view in meters
    without perspective. cut_at leaves out all that is nearer than this along
    the view, and then the inside of walls shows red."""
    eye, target = np.asarray(eye, float), np.asarray(target, float)
    ahead = (target - eye) / np.linalg.norm(target - eye)
    right = np.cross(ahead, (0, 1, 0) if abs(ahead[1]) < .99 else (0, 0, -1))
    right /= np.linalg.norm(right)
    up = np.cross(right, ahead)
    q = v - eye
    if not wide:  # cut triangles that reach behind the eye
        z = q @ ahead
        behind = z[f] < near
        extra_v, extra_f, extra_c, n = [], [], [], len(v)
        for t in np.nonzero(behind.any(1) & ~behind.all(1))[0]:
            ring = []
            for a, b in zip(f[t], np.roll(f[t], -1)):
                if z[a] >= near:
                    ring.append(v[a])
                if (z[a] < near) != (z[b] < near):
                    ring.append(v[a] + (v[b] - v[a]) * (near * 1.001 - z[a]) / (z[b] - z[a]))
            for k in range(1, len(ring) - 1):
                extra_v += [ring[0], ring[k], ring[k + 1]]
                extra_f.append((n, n + 1, n + 2)), extra_c.append(color[t])
                n += 3
        if uv is not None:  # cut triangles go without joints
            uv = np.concatenate([uv[~behind.any(1)], np.full((len(extra_f), 3, 2), np.nan)])
        if extra_f:
            f, color = np.vstack([f[~behind.any(1)], extra_f]), np.vstack([color[~behind.any(1)], extra_c])
            v = np.vstack([v, extra_v])
            q = v - eye
    x, y, z = q @ right, q @ up, q @ ahead
    w, h = size
    face = np.cross(v[f[:, 1]] - v[f[:, 0]], v[f[:, 2]] - v[f[:, 0]])
    face /= np.maximum(1e-20, np.linalg.norm(face, axis=1))[:, None]
    sun = np.array([-.45, .7, .55]) / np.linalg.norm([-.45, .7, .55])
    light = .35 + .15 * face[:, 1] + .6 * np.maximum(0, face @ sun)
    out = np.full((h, w, 3), (.62, .72, .85))
    depth = np.full((h, w), 1e30)
    low = near if cut_at is None else cut_at
    if wide:
        scale = w / wide
        sx, sy, sz = w / 2 + x * scale, h / 2 - y * scale, z
        facing = -(face @ ahead)
        keep = z[f].max(1) > low
    else:
        k = w / 2 / np.tan(np.radians(fov / 2))
        with np.errstate(divide="ignore", invalid="ignore"):
            sx, sy, sz = w / 2 + x / z * k, h / 2 - y / z * k, z
        facing = np.sum(face * (eye - v[f[:, 0]]), 1)
        keep = z[f].min(1) > near
    for t in np.nonzero(keep)[0]:
        a, b, c = f[t]
        ax, ay, bx, by, cx, cy = sx[a], sy[a], sx[b], sy[b], sx[c], sy[c]
        x0, x1 = max(0, int(np.ceil(min(ax, bx, cx) - .5))), min(w - 1, int(np.floor(max(ax, bx, cx) - .5)))
        y0, y1 = max(0, int(np.ceil(min(ay, by, cy) - .5))), min(h - 1, int(np.floor(max(ay, by, cy) - .5)))
        whole = (bx - ax) * (cy - ay) - (by - ay) * (cx - ax)
        if x0 > x1 or y0 > y1 or abs(whole) < 1e-9:
            continue
        px, py = np.arange(x0, x1 + 1) + .5, (np.arange(y0, y1 + 1) + .5)[:, None]
        u = ((bx - px) * (cy - py) - (by - py) * (cx - px)) / whole
        s = ((cx - px) * (ay - py) - (cy - py) * (ax - px)) / whole
        t2 = 1 - u - s
        if wide:
            d = u * sz[a] + s * sz[b] + t2 * sz[c]
        else:
            d = 1 / np.maximum(1e-12, u / sz[a] + s / sz[b] + t2 / sz[c])
        old = depth[y0:y1 + 1, x0:x1 + 1]
        seen = (u >= 0) & (s >= 0) & (t2 >= 0) & (d < old) & (d > low)
        old[seen] = d[seen]
        paint = np.array((.75, .12, .08) if facing[t] < 0 else color[t] * light[t])
        if uv is not None and not np.isnan(uv[t]).any():
            share = [u, s, t2] if wide else [u / sz[a] * d, s / sz[b] * d, t2 / sz[c] * d]
            across, up = (sum(w * uv[t, k, i] for k, w in enumerate(share)) for i in range(2))
            row = np.floor(up / .3)
            joint = (up / .3 - row < .07) | (((across / .6 + row % 2 / 2) % 1) < .035)
            paint = np.where(joint[..., None], .35, 1.)[seen] * paint
        out[y0:y1 + 1, x0:x1 + 1][seen] = paint
    return np.clip(out, 0, 1) ** (1 / 2.2)


def save(image, path):
    from PIL import Image
    Image.fromarray((image * 255).astype(np.uint8)).save(path)


def joints(model):
    """Places on the texture for the surfaces that have joints."""
    return np.concatenate([uv if m.startswith(("limestone-wall", "limestone-floor", "footing-wall", "roof-tile", "slate", "cobbles")) else np.full(uv.shape, np.nan) for m, _, _, uv in model.solids])


def of(model, colors):
    v, f, kind, names = model.merged()
    return v, f, np.array([colors[n] for n in names])[kind]


def views(model, colors, size=640):
    """Front, corner, and a cut through the middle seen from the right."""
    v, f, c = of(model, colors)
    lo, hi = model.bounds()
    lo = np.array([lo[0], max(lo[1], -2.5), lo[2]])
    mid, big = (lo + hi) / 2, float((hi - lo).max()) * 1.08
    far = 4 * big
    s = (size, size)
    uv = joints(model)
    return np.hstack([picture(v, f, c, mid + (0, 0, far), mid, s, big, uv=uv), picture(v, f, c, mid + np.array([.8, .55, 1.]) * big * 1.1, mid, s, fov=50., uv=uv),
                      picture(v, f, c, mid + (far, 0, 0), mid, s, big, cut_at=far - .3)])


def draw_plan(town, path, scale=1.8):
    """Streets, lamps, trees and buildings from above, with lines of height
    every 5 m."""
    from PIL import Image, ImageDraw
    import plan
    g = town.ground.grid
    x0, z0, x1, z1 = 725., -1280., 1670., -365.
    size = int((x1 - x0) * scale), int((z1 - z0) * scale)
    px, pz = np.meshgrid(x0 + (np.arange(size[0]) + .5) / scale, z0 + (np.arange(size[1]) + .5) / scale)
    h = town.ground.at(px, pz)
    step = np.floor(h / 5)
    line = np.zeros(h.shape, bool)
    line[:, 1:] |= step[:, 1:] != step[:, :-1]
    line[1:] |= step[1:] != step[:-1]
    base = np.full((*h.shape, 3), (226, 230, 208), np.uint8)
    base[line] = (190, 180, 150)
    image = Image.fromarray(base)
    d = ImageDraw.Draw(image)
    at = lambda x, z: ((x - x0) * scale, (z - z0) * scale)
    area = lambda b: (*at(b[0], b[1]), *at(b[2], b[3]))
    for s in town.streets:
        d.rectangle(area(s.box()), fill=(205, 203, 200))
    d.rectangle(area(town.field), fill=(150, 190, 120))
    d.rectangle(area(town.square), outline=(120, 110, 100))
    for t in town.ground.trees:
        x, y = at(t[0], t[2])
        d.ellipse((x - 2, y - 2, x + 2, y + 2), fill=(120, 165, 110))
    kinds = {"cottage": (214, 150, 110), "gabled": (200, 120, 70), "tall": (180, 85, 70), "villa": (120, 130, 160), "shops": (170, 50, 50), "terrace": (190, 90, 40),
             "barn": (110, 80, 50), "shed": (140, 110, 80), "stand": (130, 130, 130)}
    for p in town.placed:
        d.rectangle(area(p.box), fill=kinds.get(p.model.split("-")[0], (70, 60, 110)), outline=(60, 40, 30))
        door = town.models[p.model].door
        if door:
            a, b = plan.turned(door, p.turn)
            x, y = at(p.x + a, p.z + b)
            d.ellipse((x - 2, y - 2, x + 2, y + 2), fill=(255, 255, 255))
    for (x, y, z), *_ in town.lit:
        x, y = at(x, z)
        d.point([(x + i, y + j) for i in range(2) for j in range(2)], fill=(255, 235, 60))
    for l in town.lamps:
        x, y = at(l.at[0], l.at[2])
        r = 2 if l.lumens < 1e5 else 3
        d.ellipse((x - r, y - r, x + r, y + r), fill=(240, 140, 0) if l.lumens < 1e5 else (30, 60, 220))
    image.save(path)


def draw_views(town, folder, only=(), size=(960, 540)):
    import buildings
    ready = {n: of(m, buildings.COLORS) for n, m in town.models.items()}
    for name, _, eye, target, lens in town.views():
        if only and name not in only:
            continue
        eye, ahead = np.array(eye), np.array(target) - eye
        ahead /= np.linalg.norm(ahead)
        vs, fs, cs, at = [], [], [], 0
        x, z = np.meshgrid(np.arange(eye[0] - 400, eye[0] + 400, 8 if eye[1] > 330 else 4), np.arange(eye[2] - 400, eye[2] + 400, 8 if eye[1] > 330 else 4))
        x, z = np.clip(x, 682, 1716), np.clip(z, -1338, -324)
        y = town.ground.at(x, z)
        n = x.shape[1]
        i = (np.arange(x.shape[0] - 1)[:, None] * n + np.arange(n - 1)).ravel()
        parts = [(np.stack([x, y, z], 2).reshape(-1, 3), np.vstack([np.stack([i, i + n, i + 1], 1), np.stack([i + 1, i + n, i + n + 1], 1)]), None)]
        for p in town.placed:
            v, f, c = ready[p.model]
            w = v.copy()
            a = np.radians(p.turn)
            w[:, 0], w[:, 2] = np.cos(a) * v[:, 0] + np.sin(a) * v[:, 2], np.cos(a) * v[:, 2] - np.sin(a) * v[:, 0]
            w += (p.x, p.y, p.z)
            if np.linalg.norm(w.mean(0) - eye) < 420 and ((w - eye) @ ahead).max() > 0:
                parts.append((w, f, c))
        for _, px, py, pz, m in town.pieces:
            v, f, c = of(m, buildings.COLORS)
            parts.append((v + (px, py, pz), f, c))
        for w, f, c in parts:
            c = np.tile((.2, .24, .09), (len(f), 1)) if c is None else c
            face = np.cross(w[f[:, 1]] - w[f[:, 0]], w[f[:, 2]] - w[f[:, 0]])
            keep = (np.sum(face * (eye - w[f[:, 0]]), 1) > 0) & (((w - eye) @ ahead)[f].max(1) > .05)
            vs.append(w), fs.append(f[keep] + at), cs.append(c[keep])
            at += len(w)
        save(picture(np.vstack(vs), np.vstack(fs), np.vstack(cs), eye, target, size, fov=np.degrees(2 * np.arctan(12 / lens * size[0] / size[1]))), folder / f"view-{name}.png")


if __name__ == "__main__":
    if sys.argv[2:3] in (["plan"], ["views"]):
        import generate
        town = generate.make_plan()
        if sys.argv[2] == "plan":
            draw_plan(town, Path(sys.argv[1]) / "plan.png")
        else:
            draw_views(town, Path(sys.argv[1]), sys.argv[3:])
        sys.exit()
    import buildings
    import models
    folder = Path(sys.argv[1])
    folder.mkdir(parents=True, exist_ok=True)
    for name in sys.argv[2:] or models.MODELS:
        m = models.MODELS[name]()
        save(views(m, buildings.COLORS), folder / f"model-{name}.png")
        print(name, m.count(), "triangles, from", *np.round(m.bounds(), 1))
