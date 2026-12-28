"""Vulkan test for a saved three-channel thermal view. Run from Ray with Pillow.

Optionally give a directory for the scene, viewer log and camera-matched PNGs.
"""
import json
import math
from pathlib import Path
import socket
import sys
import tempfile
import time

from live_splats import Viewer


def radiance(wavelength):
    """Independent Planck spectral radiance in W/m²/sr/nm."""
    temperature = (1600590.77 / 5.670374419e-8) ** .25
    h, c, k = 6.62607015e-34, 299792458, 1.380649e-23
    metres = wavelength * 1e-9
    return 2*h*c*c*1e-9 / metres**5 / math.expm1(h*c/(metres*k*temperature))


def check(folder, server, endpoint):
    folder.mkdir(exist_ok=True)
    scene = folder / "hot.scene"
    palette = Path("scenes/planet/bare.inc").resolve()
    surface = folder / "test.map"
    surface.write_bytes(b"ray-map 1\nsize 360 180\nfrom -180 -90\nstep 1\nfields height\nnote terrain unit\ndata\n"
                        + bytes(360 * 180 * 4))
    # Geometry frame starts at 0N, 0E. A bright, separately lit sphere
    # beyond the planet must never contribute to the thermal view.
    scene.write_text(f"""(include "{palette}")
(planet (seed 1) (height-map "{surface}" unit) (air 0) (cover 0) (bare .6 .6 .6)
        (thermal 1600590.77 0))
(sun (toward 0 0 1) (intensity 3.6) (ambient .34) (haze .000025))
(distant moon (at 45000000 0 -100000000) (r 9000000) (light (toward 0 0 1) (strength 100)))
(camera (at 0 25000000 1) (target 0 0 0))
""")
    with Viewer(scene, SPLATIVERSE_CONTROL=endpoint) as viewer, server.accept()[0] as link:
        def request(name, bands=None):
            profile = {"name": name}
            if bands is not None:
                profile["emissionWavelengthNm"] = bands
            link.sendall((json.dumps({"changed": "spectralProfile", "to": profile})+"\n").encode())

        def report(site=False):
            def replies():
                return [json.loads(line) for line in viewer.output().splitlines()
                        if line.startswith('{') and (line.startswith('{"camera":') if site else '"sample":"rendered"' in line)]
            previous = len(replies())
            viewer.send("site-sample" if site else "view-sample")
            viewer.wait(lambda: len(replies()) > previous)
            return replies()[-1]

        def capture(name, applied, bands=None, fallback=""):
            # The profile and the stdin commands arrive on independent channels.
            for _ in range(15):
                time.sleep(.08)
                pose = report()
                if (pose.get("spectralMapping") == applied and pose.get("emissionWavelengthNm") == bands
                        and pose.get("spectralFallback", "") == fallback):
                    break
            else:
                raise AssertionError((name, pose))
            image = viewer.save(folder / (name+".png"))
            (folder / (name+".json")).write_text(json.dumps(pose, indent=2))
            if bands:
                assert pose["spectralScope"] == "thermal-emission-only"
                assert pose["exposureMode"] == "fixed" and pose["exposureStops"] == -5
                sample = report(True)
                thermal = pose["terrain"]["thermal"]
                assert sample["terrain"]["thermal"] == thermal
                assert thermal["emissionWavelengthNm"] == bands
                site = sample["terrain"]["center"]["thermal"]["emissionRadianceWm2SrNm"]
                expected = [radiance(nm) for nm in bands]
                for values in (site, thermal["emissionNormalRadianceWm2SrNm"]):
                    assert all(abs(b/a-1) < .0001 for a, b in zip(expected, values)), values
                rgb = [round(255 * (power/320)**(1/2.2)) for power in expected]
                pixel = image.getpixel((image.width//2, image.height//2))
                print(name, "expected", rgb, "measured", pixel)
                assert all(abs(a-b) <= 2 for a, b in zip(rgb, pixel))
            else:
                assert "spectralScope" not in pose
            return image

        channels = [953, 856, 724]
        request("trial", channels)
        capture("auto", "eye", fallback="Set fixed exposure")
        viewer.send("exposure", "fixed", -5)
        ir = capture("infrared", "trial", channels)
        request("trial", channels[::-1])
        capture("reversed", "trial", channels[::-1])
        request("invalid", [850, 280, 900])
        capture("invalid", "eye", fallback="Need three bands from 300 to 2500 nm")
        request("eye")
        visible = capture("eye", "eye")
        # The far side of the frame, beyond the roughly 12-degree globe.
        def outside(image):
            start = image.width//2 + int(.34 * image.height)
            return max(hi for _, hi in image.crop((start, 0, image.width, image.height)).getextrema())
        print("background peaks", outside(visible), outside(ir))
        assert outside(visible) > 50 and outside(ir) == 0
        request("trial", channels)
        capture("resumed", "trial", channels)
        scene.write_text(scene.read_text().replace("(thermal 1600590.77 0)", ""))
        viewer.send("reload")
        viewer.save(folder / "loaded.png", 300)
        capture("unsupported", "eye", fallback="Needs bare thermal ground in vacuum")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as tmp, socket.socket(socket.AF_UNIX) as server:
        endpoint = tmp + "/session"
        server.bind(endpoint)
        server.listen()
        server.settimeout(10)
        check(Path(sys.argv[1]).resolve() if len(sys.argv) > 1 else Path(tmp), server, endpoint)
