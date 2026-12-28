"""GPU check for two direct sources on terrain. Run from Ray with Pillow.

Set RAY_BIN for another build. Pass an empty directory to retain scenes,
camera telemetry, image pairs and the Vulkan log.
"""
import json
import math
from pathlib import Path
import sys
import tempfile
from PIL import ImageChops, ImageStat
from live_splats import Viewer


def check(folder):
    folder.mkdir(exist_ok=True)
    palette = Path("scenes/planet/bare.inc").resolve()
    surface = folder / "dry.map"
    surface.write_bytes(b"ray-map 1\nsize 360 180\nfrom -180 -90\nstep 1\nfields height\nnote terrain unit\ndata\n"
                        + bytes(360 * 180 * 4))
    scene = folder / "light.scene"
    # At 0N 0E, +Z points up and +X points east. Local relief is about 24 m.
    def write(name, primary, shadow=None, up=.6):
        scene.write_text(f"""(include "{palette}")
(planet (seed 1) (height-map "{surface}" unit) (air 0) (cover 0) (bare .6 .6 .6))
(sun (toward -1 0 .6) (color 1 0 0) (intensity {primary}) (ambient 0))
(material block (type diffuse) (rgb .06 .06 .06))
(shape (box (at 0 35 0) (half 5 14 5)) block)
(camera (at 0 125 120) (target 0 25 0))
""" + (f"(directional (toward 1 0 {up}) (color 0 0 1) (intensity .6) (shadow {shadow}))\n"
       if shadow else ""))
        (folder / f"{name}.scene").write_text(scene.read_text())

    write("primary", .6)
    with Viewer(scene) as viewer:
        def capture(name, *opts):
            if opts:
                write(name, *opts)
                viewer.send("reload")
            shot = viewer.image(folder / f"{name}.png")
            def samples():
                return [json.loads(line) for line in viewer.output().splitlines()
                        if line.startswith('{"camera":') and '"terrain":' in line]
            before = len(samples())
            viewer.send("site-sample")
            viewer.wait(lambda: len(samples()) > before)
            report = samples()[-1]
            (folder / f"{name}.json").write_text(json.dumps(report, indent=2))
            # With haze omitted the viewer runs at zero stops without adaptation.
            assert report["camera"]["exposureStops"] == 0 and "exposureMode" not in report["camera"]
            lights = report["terrain"].get("directionalLights", [])
            if opts:
                assert len(lights) == 2 and lights[0]["enabled"] == bool(opts[0])
                assert [light["slot"] for light in lights] == [0, 1]
                assert lights[0]["shadow"] == "primary" and lights[1]["color"] == [0, 0, 1]
                assert lights[1]["shadow"] == ("local-hard" if opts[1] == "on" else "off")
                up = opts[2] if len(opts) > 2 else .6
                assert abs(lights[1]["incidence"] - max(0, up / math.hypot(1, up))) < 1e-6
            else:
                assert not lights
            return shot

        primary = capture("primary")
        both = capture("both", .6, "on")
        direct = capture("direct", .6, "off")
        alone = capture("alone", 0, "off")
        below = capture("below", 0, "on", -.6)
        change = ImageChops.subtract(direct, both)
        # The blocker casts a blue-light shadow westward. Red illumination
        # from the opposite direction must survive inside that shadow.
        blue = change.getchannel("B")
        blue.save(folder / "blocked.png")
        w, h = blue.size
        west = blue.crop((0, 0, w//2, h))
        east = blue.crop((w//2, 0, w, h))
        def changed(region):
            return sum(region.histogram()[32:])

        red_error = ImageStat.Stat(ImageChops.difference(primary, both)).mean[0]
        gain = ImageStat.Stat(ImageChops.subtract(alone, below)).mean[2]
        print(f"Blue shadow pixels west/east {changed(west)}/{changed(east)}, "
              f"mean red change {red_error:.2f}, independent blue gain {gain:.2f}")
        assert changed(west) > .002*w*h and changed(west) > 3*changed(east)
        assert red_error < 2 and gain > 20


if __name__ == "__main__":
    if len(sys.argv) > 1:
        check(Path(sys.argv[1]).resolve())
    else:
        with tempfile.TemporaryDirectory() as root:
            check(Path(root))
