"""GPU regression test: a wide Gaussian whose middle lies outside the picture."""
from pathlib import Path
import math
import struct
import subprocess
import sys
import tempfile

from PIL import Image

import gpu

RAY = sys.argv[1] if len(sys.argv) > 1 else "./build/ray"
FIELDS = "x y z nx ny nz f_dc_0 f_dc_1 f_dc_2 opacity scale_0 scale_1 scale_2 rot_0 rot_1 rot_2 rot_3".split()
LIMIT = .02
HALF = 12 / 30  # from the middle of the picture to its upper edge, by the lens


def picture(folder, name, at, sizes, opacity=.95):
    """A white Gaussian before a dark sky, seen from the origin along -z."""
    row = [*at, 0, 0, 0, *[.5 / .282095] * 3, math.log(opacity / (1 - opacity)), *map(math.log, sizes), 1, 0, 0, 0]
    header = "ply\nformat binary_little_endian 1.0\nelement vertex 1\n" + "".join(f"property float {f}\n" for f in FIELDS) + "end_header\n"
    (folder / f"{name}.ply").write_bytes(header.encode() + struct.pack("<17f", *row))
    scene = folder / f"{name}.scene"
    scene.write_text(f'(background 0 0 0)\n(splat-set "{name}.ply")\n(render (focal-length 30))\n(camera (at 0 0 0) (target 0 0 -1))\n')
    out = folder / f"{name}.png"
    run = subprocess.run([RAY, "--scene", str(scene), "--debug", "--frames", "16", "--screenshot", str(out)],
                         env=gpu.environment(QT_SCALE_FACTOR="0.6"), stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, timeout=180)
    gpu.check(run, out)
    with Image.open(out) as image:
        return image.convert("L")


def true_share(at, sizes, x, y, opacity=.95):
    """The largest share of the Gaussian that the ray through (x, y, -1) meets."""
    a = b = c = 0
    for d, u, s in zip(at, (x, y, -1), sizes):
        a, b, c = a + u * u / (s * s), b + u * d / (s * s), c + d * d / (s * s)
    return opacity * math.exp(-.5 * (c - b * b / a)) if b > 0 else 0


def grid(image, at, sizes):
    """True share and gray value at places all over the picture."""
    w, h = image.size
    for j in range(24):
        for i in range(32):
            u, v = (i + .5) / 32, (j + .5) / 24
            yield true_share(at, sizes, (2 * u - 1) * HALF * w / h, (1 - 2 * v) * HALF), image.getpixel((int(u * w), int(v * h)))


def share_of(gray, scale):
    """The share that a gray value stands for."""
    for (low, a), (high, b) in zip(scale, scale[1:]):
        if gray <= b:
            return low + (high - low) * max(0, gray - a) / max(1, b - a)
    return scale[-1][0]


def test_wide(folder):
    # With its middle in view the drawing is right, and gives the scale from
    # shares to gray values.
    at, sizes = (0, 0, -14), (1.6, 1.6, .2)
    seen = sorted(grid(picture(folder, "inside", at, sizes), at, sizes))
    scale = [(0, 0)] + [(sum(s for s, _ in part) / len(part), sum(g for _, g in part) / len(part)) for part in (seen[k:k + 6] for k in range(0, len(seen) - 5, 6)) if part[0][0] > .004]
    assert scale[-1][1] > 150 and all(a[1] <= b[1] + 3 for a, b in zip(scale, scale[1:])), scale
    for name, at, sizes in (("sheet above", (0, 1.3 * 10 * HALF, -10), (4, .3, 3.5)), ("lump above", (0, 1.4 * 3 * HALF, -3), (.9, .9, .9))):
        pairs = list(grid(picture(folder, name.replace(" ", "-"), at, sizes), at, sizes))
        wrong = sum(abs(share_of(g, scale) - s) for s, g in pairs) / len(pairs)
        print(f"{name}: true share {sum(s for s, _ in pairs) / len(pairs):.3f} of the picture on average, wrong by {wrong:.3f}")
        yield name, wrong


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as folder:
        wrong = dict(test_wide(Path(folder)))
    assert max(wrong.values()) < LIMIT, wrong
