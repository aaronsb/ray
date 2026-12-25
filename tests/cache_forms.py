"""A trial, not a test: what it costs that the number of meshes a scene brings to a land stands in a buffer (0) and no longer in the shader (1), and that the array of images has few sizes (0) and not exactly as many as there are (1). In turns of 40 frames within one process, in the order 0,1,1,0."""
import os
from pathlib import Path
import random
import re
import statistics as st
import tempfile
import time

import numpy as np

from live_splats import Viewer

PARTS = ("gpu-ms", "gpu-camera", "gpu-light", "gpu-sunrays", "gpu-field", "gpu-air", "gpu-edges", "gpu-find")


def still(folder, name):
    path = folder / f"{name}.scene"
    path.write_text(f'(include "{Path("scenes/planet").resolve()}/{name}.scene")\n(wind (speed 0) (azimuth 0))\n')
    return path


def ready(viewer, seconds):
    def complete():
        found = re.findall(r"^stats .* waiting (\d+) ", viewer.output(), re.M)
        return len(found) > 8 and set(found[-8:]) == {"0"}
    viewer.wait(complete, 300)
    time.sleep(seconds)


def times(folder, name, scene=None):
    with Viewer(scene or still(folder, name), "--stats", "log", RAY_AB="40", RAY_AB_SPV="0,1,1,0") as viewer:
        if scene is None:
            viewer.send("level-pixels", 1, 1.0)
            ready(viewer, 5)
        else:
            time.sleep(12)
        print(*re.findall("side 1 has.*", viewer.output()))
        start = len(viewer.output())
        time.sleep(100)
        text = viewer.output()[start:]
    rows = [(int(l.split()[1]), {a: float(b) for a, b in re.findall(r"(gpu-[a-z]+) ([\d.]+)", l)}) for l in text.splitlines() if l.startswith("ab ") and ("gpu-camera" if scene else "gpu-draw") in l]
    for _, d in rows:
        if scene is not None:
            d["gpu-draw"] = 1.  # no splats to take the clock from
    ref = st.quantiles([d["gpu-draw"] for _, d in rows], n=10)[0]
    blocks = {}
    for n, d in rows:
        if n % 40 >= 12:
            blocks.setdefault(n // 40, []).append(d)
    side = [[b for k, b in blocks.items() if k % 4 == p and len(b) > 15] for p in range(4)]
    print(f"== {name}: {len(rows)} frames, {min(map(len, side))} blocks each, splats {ref:.2f} ms at one clock")
    g = random.Random(1)
    for q in PARTS:
        if q not in rows[0][1]:
            continue
        v = [[st.median(d[q] / d["gpu-draw"] for d in b) * ref for b in p] for p in side]
        m = [st.median(x) for x in v]
        if max(m) < .05:
            continue

        def off(x):
            c = sorted(st.median(g.choices(x, k=len(x))) - st.median(g.choices(v[0], k=len(v[0]))) for _ in range(1000))
            return f"{st.median(x) - m[0]:+7.3f} ({c[25]:+.3f} to {c[974]:+.3f})"
        seen = [st.median(d[q] for b in p for d in b) for p in side]
        print(f"   {q:<12} now {m[0]:7.3f}  before {off(v[1])}  before, again {off(v[2])}  control {off(v[3])}  | as measured {seen[0]:.3f} {seen[1]:.3f} {seen[2]:.3f} {seen[3]:.3f}", flush=True)


def pictures(folder):
    """A room with six pictures on its walls."""
    from PIL import Image, ImageDraw
    names = [f"p{i}" for i in range(6)]
    for i, n in enumerate(names):
        p = Image.effect_noise((1024, 1024), 60 + 20 * i).convert("RGB")
        p.save(folder / f"{n}.png")
    (folder / "many.mtl").write_text("".join(f"newmtl {n}\nKd 1 1 1\nmap_Kd {n}.png\n" for n in names))
    sides = ["4/1 3/2 2/3 1/4", "1/1 2/2 6/3 5/4", "4/1 1/2 5/3 8/4", "2/1 3/2 7/3 6/4", "5/1 6/2 7/3 8/4", "9/1 10/2 11/3 12/4"]
    from live_splats import ROOM
    points = "".join(l + "\n" for l in ROOM.splitlines() if l.startswith("v"))
    (folder / "many.obj").write_text("mtllib many.mtl\n" + points + "".join(f"usemtl {n}\nf {f}\n" for n, f in zip(names, sides)))
    path = folder / "many.scene"
    path.write_text('(physics off)\n(obj-mesh room "many.obj") (instance room (at 0 0 0) file-materials)\n(sun (intensity 0) (ambient 0)) (background 0 0 0)\n(material lamp (type emissive) (rgb 1 0.8 0.6) (emissive 60))\n(shape (sphere (at 0 3 0) (r 0.15)) lamp)\n(render (caustics off) (focal-length 20))\n(camera (at 0 1.8 2.9) (target 0 1.5 -3))\n')
    return path


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as name:
        folder = Path(name)
        times(folder, "pictures", pictures(folder))
        for scene in ("town-built", "cornell-meadow"):
            times(folder, scene)
