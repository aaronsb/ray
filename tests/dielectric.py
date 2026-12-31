"""Direct light on a textured floor. Run on a Vulkan display with RAY_BIN set."""
from pathlib import Path
import subprocess
import tempfile

from PIL import Image, ImageChops, ImageStat
import gpu


def capture(folder, name, roughness, x, blend=""):
    scene = folder / (name + ".scene")
    shot = scene.with_suffix(".png")
    scene.write_text(f"""(physics off)
(camera (at 0 0.8 1.5) (target 0 0 0))
(sun (intensity 0) (ambient 0.15))
(light (at {x} 0.6 -1.0) (intensity 1.2))
(material sample (finish dielectric) {blend} (rgb 1 1 1) (albedo-map "tint.png")
    (roughness {roughness}) (roughness-map "roughness-map.png"))
(floor (y 0) sample)
""")
    run = subprocess.run([gpu.RAY, "--scene", str(scene), "--debug", "--frames", "12",
                          "--screenshot", str(shot)], env=gpu.environment(), timeout=300,
                         stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    gpu.check(run, shot)
    return Image.open(shot).convert("RGB")


def difference(a, b):
    return sum(ImageStat.Stat(ImageChops.difference(a, b)).mean) / 3


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as tmp:
        folder = Path(tmp)
        tile = Image.new("RGB", (16, 16), (118, 80, 48))
        tile.paste((65, 33, 20), (3, 4, 12, 10))
        tile.save(folder / "tint.png")
        Image.new("L", (16, 16), 220).save(folder / "roughness-map.png")
        matte = capture(folder, "rough", 1, .32)
        repeat = capture(folder, "repeat", 1, .32)
        smooth = capture(folder, "smooth", .5, .32)
        moved = capture(folder, "moved", .5, -.32)
        print("Repeat, roughness, moving light:", difference(matte, repeat),
              difference(matte, smooth), difference(smooth, moved))
        assert difference(matte, smooth) > 1 + 3*difference(matte, repeat)
        assert difference(smooth, moved) > 1 + 3*difference(matte, repeat)
        blend = capture(folder, "blend", 1, .32, "(tile-blend 11)")
        same = capture(folder, "same", 1, .32, "(tile-blend 11)")
        print("Blend and replay:", difference(matte, blend), difference(blend, same))
        assert difference(matte, blend) > 1 + 3*difference(blend, same)
