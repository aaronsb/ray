"""GPU regression test for native geometry -> Gaussian PLY -> mixed scene -> PLY."""
from pathlib import Path
import math
import os
import struct
import subprocess
import tempfile

from PIL import Image, ImageChops, ImageStat


def render(scene, output, views=1):
    args = ["./build/ray", "--scene", str(scene), "--debug", "--frames", "16"]
    if output.suffix == ".ply":
        args += ["--splat-out", str(output), "--splat-views", str(views)]
    else:
        args += ["--screenshot", str(output)]
    run = subprocess.run(args, env={**os.environ, "QT_SCALE_FACTOR": "0.6"},
                         stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, timeout=180)
    assert run.returncode == 0 and output.exists() and "VUID-" not in run.stdout, run.stdout


ROW = struct.Struct("<62f")


def records(path):
    header, data = path.read_bytes().split(b"end_header\n", 1)
    count = int(header.split(b"element vertex ")[1].splitlines()[0])
    assert b"comment ray_camera_v1 " in header
    assert header.count(b"property float f_rest_") == 45
    assert count and len(data) == count * ROW.size
    return data


def test_round_trip(folder):
    scene = Path("scenes/showcase/basic.scene")
    render(scene, folder / "before.png")
    render(scene, folder / "basic.ply")
    source = records(folder / "basic.ply")
    # Even one camera can observe the angular response of the chrome
    # sphere. Purely diffuse checks must remain constant in every direction.
    chrome = directional = floor = 0
    for row in ROW.iter_unpack(source):
        x, y, z = row[:3]
        if abs(y+.01)<.0001:
            floor += 1
            assert not any(row[9:54])
        if abs((x+4)**2+(y-1)**2+(z-2)**2-1) < .001:
            chrome += 1
            assert all(math.isfinite(k) for k in row)
            if any(abs(k)>.01 for k in row[17:24]):
                directional += 1
    assert floor and chrome and directional > chrome*.6
    reload = folder / "reload.scene"
    reload.write_text('(splat-set "basic.ply")\n')
    render(reload, folder / "after.png")
    with Image.open(folder / "before.png") as before, Image.open(folder / "after.png") as after:
        size = (128, 96)  # Compare object placement and color independently of fine checker aliasing.
        delta = ImageChops.difference(before.convert("RGB").resize(size), after.convert("RGB").resize(size))
        assert max(ImageStat.Stat(delta).mean) < 15, "PLY view diverged from the original"
        assert ImageStat.Stat(after.convert("L")).stddev[0] > 20
    reload.write_text(reload.read_text() + """
        (material red (type diffuse) (rgb 1 0.1 0.1))
        (shape (sphere (at 2.3 0.95 5) (r 0.95)) red)
    """)
    render(reload, folder / "more.ply", views=2)
    combined = records(folder / "more.ply")
    assert len(combined) > len(source) and combined.startswith(source)
    reload.write_text('(splat-set "more.ply")\n')
    render(reload, folder / "more.png")
    with Image.open(folder / "more.png") as image:
        r, g, b = image.convert("RGB").split()
        red = ImageChops.subtract(r, ImageChops.lighter(g, b))
        assert red.getextrema()[1] > 40
    print(f"Round trip preserved {len(source)//ROW.size} records and added {(len(combined)-len(source))//ROW.size}.")


def test_camera_hint(folder):
    # The analytic projection room has its own primary pass and a non-default camera.
    scene = Path("scenes/showcase/radiance-field.scene")
    render(scene, folder / "room.png")
    render(scene, folder / "room.ply")
    records(folder / "room.ply")
    reload = folder / "room.scene"
    reload.write_text('(splat-set "room.ply")\n')
    render(reload, folder / "room-reload.png")
    with Image.open(folder / "room.png") as before, Image.open(folder / "room-reload.png") as after:
        delta = ImageChops.difference(before.convert("RGB"), after.convert("RGB"))
        assert max(ImageStat.Stat(delta).mean) < 10, "Camera or room projection changed on reload"
    print("Restored the analytic room camera from PLY metadata.")


def test_sweep(folder):
    scene = Path("scenes/showcase/basic.scene")
    ply = folder / "sweep.ply"
    render(scene, ply, views=4)
    header, data = ply.read_bytes().split(b"end_header\n", 1)
    count = int(header.split(b"element vertex ")[1].splitlines()[0])
    sky = int(header.split(b"comment ray_sky_v1 ")[1].splitlines()[0])
    assert 0 < sky < count and len(data) == count * ROW.size
    assert header.count(b"property float f_rest_") == 45
    # All cameras look at the target. Even the opposite hemisphere must be present.
    up = '(camera (at 0 3 0) (target 0 4 -0.2))\n'
    view = folder / "compare.scene"
    view.write_text(f'(include "{scene.resolve()}")\n' + up)
    render(view, folder / "native-sky.png")
    view.write_text('(splat-set "sweep.ply")\n' + up)
    render(view, folder / "sky.png")
    with Image.open(folder / "native-sky.png") as before, Image.open(folder / "sky.png") as after:
        delta = ImageChops.difference(before.convert("RGB"), after.convert("RGB"))
        assert max(ImageStat.Stat(delta).mean) < 5, "Sky diverged from native shader"
        assert after.convert("L").getextrema()[0] > 0
    # Preserve the sky and directional terms even if the next export has no live objects.
    render(view, folder / "copied.ply", views=2)
    copied, records = (folder / "copied.ply").read_bytes().split(b"end_header\n", 1)
    assert f"comment ray_sky_v1 {sky}\n".encode() in copied and records == data
    print(f"Sweep retained {sky} sky and {count-sky} surface records.")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as folder:
        test_round_trip(Path(folder))
        test_camera_hint(Path(folder))
        test_sweep(Path(folder))
