"""A trial, not a test: ray.spv as today, straight from glslc -O0, and through spirv-opt without inlining. Times in turns of 40 frames within one process, each frame at one clock of the card by the splats, then the time for the pipelines without a cache, then pictures."""
import os
from pathlib import Path
import random
import re
import statistics as st
import tempfile
import time

import numpy as np

from live_splats import Viewer

NAMES = ("ray", "raw", "noinline")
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


def times(folder, name):
    with Viewer(still(folder, name), "--stats", "log", RAY_AB="40", RAY_AB_SPV="0,1,2,0") as viewer:
        viewer.send("level-pixels", 1, 1.0)
        ready(viewer, 5)
        start = len(viewer.output())
        time.sleep(80)
        text = viewer.output()[start:]
    rows = [(int(l.split()[1]), {a: float(b) for a, b in re.findall(r"(gpu-[a-z]+) ([\d.]+)", l)}) for l in text.splitlines() if l.startswith("ab ") and "gpu-draw" in l]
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
            return f"{st.median(x) - m[0]:+6.2f} ({c[25]:+.2f} to {c[974]:+.2f})"
        seen = [st.median(d[q] for b in p for d in b) for p in side]
        print(f"   {q:<12} today {m[0]:6.2f}  raw {off(v[1])}  noinline {off(v[2])}  control {off(v[3])}  | as measured {seen[0]:.2f} {seen[1]:.2f} {seen[2]:.2f}", flush=True)


def cold(folder, name):
    for form in (*NAMES, *NAMES[::-1]):
        with Viewer(still(folder, name), "--stats", "log", RAY_SPV=form, RAY_LOG_SHADERS="1", __GL_SHADER_DISK_CACHE="0", MESA_SHADER_CACHE_DISABLE="1") as viewer:
            viewer.wait(lambda: "Shaders are ready" in viewer.output(), 400)
            text = viewer.output()
        each = sorted(map(float, re.findall(r"pipeline ([\d.]+) s", text)), reverse=True)
        print(f"{form:9} {re.findall(r'Shaders are ready.*', text)[0]}, {len(each)} pipelines, the longest {each[:4]}, together {sum(each):.0f} s, load {os.getloadavg()[0]:.0f}", flush=True)


def pictures(folder, name):
    got = []
    for form in (*NAMES, "ray"):
        with Viewer(still(folder, name), "--stats", "log", RAY_SPV=form) as viewer:
            ready(viewer, 10)
            got.append(np.asarray(viewer.image(folder / f"{form}.png")).astype(int))
        if len(got) > 1:
            d = np.abs(got[-1] - got[0])
            print(f"{name:8} {form:9} against ray: {d.mean():.2f} of 255 on average, {100 * (d.max(2) > 25).mean():.3f} % beyond 25", flush=True)


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as name:
        folder = Path(name)
        for scene in ("forest", "village"):
            times(folder, scene)
        cold(folder, "forest")
        for scene in ("forest", "village"):
            pictures(folder, scene)
