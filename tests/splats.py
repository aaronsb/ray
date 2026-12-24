"""GPU regression test for native geometry -> Gaussian PLY -> mixed scene -> PLY."""
from pathlib import Path
import math
import struct
import subprocess
import tempfile

from PIL import Image, ImageChops, ImageStat

import gpu


def render(scene, output, views=1):
    args = ["./build/ray", "--scene", str(scene), "--debug", "--frames", "16"]
    if output.suffix == ".ply":
        args += ["--splat-out", str(output), "--splat-views", str(views)]
    else:
        args += ["--screenshot", str(output)]
    run = subprocess.run(args, env=gpu.environment(QT_SCALE_FACTOR="0.6"),
                         stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, timeout=180)
    gpu.check(run, output)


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


def test_projector(folder):
    # Gaussians must hold the light of a projector on walls and in rough metal.
    scene = folder / "projector.scene"
    scene.write_text("""(physics on (gravity 0 0 0) (caustics off))
(bounds (box (min -2 -2 -2) (max 2 2 2)))
(camera (at 0 0.6 4.5) (target 0 0 0))
(var lamp-radius 0.012 0.005 0.15)
(material lamp (type emissive) (rgb 1 1 1) (emissive (/ 28 (* (pi) $lamp-radius $lamp-radius))))
(shape (sphere (at -1.35 1.7 0.85) (r $lamp-radius)) lamp)
(projector (source lamp) (pitch 14) (aperture 1.05 0.8) (pattern solid))
(sun (intensity 0) (ambient 0.025))
(background 0.025 0.03 0.045)
(material white (type diffuse) (rgb 0.8 0.8 0.8))
(material steel (type metal) (rgb 0.95 0.95 0.95) (roughness 0.15))
(shape (box (at 0 -2.05 0) (half 2.1 0.05 2.1)) white)
(shape (box (at 0 0 -2.05) (half 2 2 0.05)) white)
(shape (sphere (at 0.2 -1.2 -0.2) (r 0.8)) steel)
""")
    render(scene, folder / "traced.png")
    render(scene, folder / "projector.ply")
    reload = folder / "reload.scene"
    reload.write_text('(splat-set "projector.ply")\n')
    render(reload, folder / "reload.png")
    light = {}
    for name in ("traced", "reload"):
        with Image.open(folder / f"{name}.png") as image:
            w, h = image.size
            # The coordinates are those of an 800 x 600 view.
            for part, box in (("wall", (200, 350, 290, 460)), ("floor in the metal", (370, 540, 490, 580))):
                x0, y0, x1, y1 = (round(w/2 + (k-400)*h/600) if i % 2 == 0 else round(k*h/600) for i, k in enumerate(box))
                light[part, name] = ImageStat.Stat(image.convert("L").crop((x0, y0, x1, y1))).mean[0]
    print("light of a projector, traced and as Gaussians:",
          ", ".join(f"{part} {light[part, 'traced']:.0f} and {light[part, 'reload']:.0f}" for part in ("wall", "floor in the metal")))
    for part in ("wall", "floor in the metal"):
        assert light[part, "traced"] > 80 and abs(light[part, "reload"] - light[part, "traced"]) < 20, f"{part}: the export loses the light of the projector"


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as folder:
        test_round_trip(Path(folder))
        test_camera_hint(Path(folder))
        test_sweep(Path(folder))
        test_projector(Path(folder))
