"""Check the rendered waterline against the sampled physics plane. Run from Ray."""
import json
import math
from pathlib import Path
import sys
import time

from PIL import Image
from live_splats import Viewer


def dot(a, b):
    return sum(x*y for x, y in zip(a, b))


def sub(a, b):
    return tuple(x-y for x, y in zip(a, b))


def compare(scene, image):
    """Shoot sparse pinhole rays independently and count pixels where mean
    water and the support plane predict different visibility of the red hull."""
    camera = scene["camera"]
    body, = scene["terrain"]["dynamics"]["bodies"]
    water = body["waves"]
    assert water["contactPlane"] and water["seconds"] == camera["epochSeconds"]
    assert int(image.info["RecordedFrame"]) == camera["lastRecordedFrame"]
    assert image.size == tuple(camera["pixels"]) and camera["aperture"] == 0

    a, b, c, d = body["rotationWorldXYZW"]
    axes = [(1-2*(b*b+c*c), 2*(a*b+c*d), 2*(a*c-b*d)),
            (2*(a*b-c*d), 1-2*(a*a+c*c), 2*(b*c+a*d)),
            (2*(a*c+b*d), 2*(b*c-a*d), 1-2*(a*a+b*b))]
    eye = camera["position"]
    start = sub(eye, body["positionWorld"])
    bounds = [(dot(start, axis), half, axis) for axis, half in zip(axes, body["halfM"])]
    up, forward = camera["up"], camera["forward"]
    right = [forward[i-2]*up[i-1] - forward[i-1]*up[i-2] for i in range(3)]
    scale = image.height / (2*math.tan(math.radians(camera["verticalFovDeg"])/2))
    # At this fixed near-equator pose the mean surface differs from its
    # z tangent by less than 1 µm. Exclude a 3 mm band at both waterlines.
    radius = camera["terrain"]["referenceRadiusM"]
    agree = tested = 0
    for y in range(1, image.height, 3):
        v = (.5*image.height-y-.5)/scale
        for x in range(1, image.width, 3):
            u = (x+.5-.5*image.width)/scale
            ray = tuple(f+u*r+v*t for f, r, t in zip(forward, right, up))
            near, far = 0., math.inf
            for p, h, axis in bounds:
                q = dot(ray, axis) or 1e-20
                t1, t2 = (-h-p)/q, (h-p)/q
                near, far = max(near, min(t1,t2)), min(far, max(t1,t2))
                if near >= far:
                    break
            else:
                hit = tuple(s+near*r for s, r in zip(eye, ray))
                above = dot(sub(hit, water["atWorld"]), water["normalWorld"])
                flat = hit[2]-radius
                if above*flat >= 0 or min(abs(above), abs(flat)) < .003:
                    continue
                red, green, blue = image.getpixel((x,y))
                tested += 1
                agree += (red > max(green,blue)*1.35) == (above > 0)
    print("Frame", camera["lastRecordedFrame"], "wave", round(water["heightM"],3),
          "m, hull visibility follows support on", agree, "of", tested, "decisive pixels")
    assert tested >= 30 and agree >= .85*tested, (agree, tested)


def check(folder):
    folder.mkdir(exist_ok=True)
    scene = folder / "contact.scene"
    scene.write_text(f"""(include "{Path('scenes/planet/bare.inc').resolve()}")
(material fluid (type liquid) (density 998.2) (tension .0727361) (ior 1.333))
(material marker (type diffuse) (rgb .75 .015 .01))
(planet (seed 1) (bare .2 .2 .2) (sea 1 fluid) (cover 0))
(surface-gravity 20.7124)
(sun (toward 0 -.6 .8) (intensity 2) (ambient .4))
(epoch 1.75)
(sea-wind (at 0 0) (speed 4) (toward 0))
(local-solid sample (box (half .3 .06 .3)) (density 500) (at 0 0 0) marker)
(render (focal-length 46))
(camera (at 0 .95 1.5) (target 0 0 0))
""")
    with Viewer(scene) as viewer, (folder / "contacts.jsonl").open("x") as log:
        def reports():
            return [line for line in viewer.output().splitlines()
                    if line.startswith('{"camera":') and '"dynamics":' in line]

        def capture(name, epoch):
            shot = folder / f"{name}.png"
            end = time.monotonic()+180
            while time.monotonic() < end:
                n = len(reports())
                viewer.send("site-sample")
                viewer.wait(lambda: len(reports()) > n)
                first = json.loads(reports()[-1])
                bodies = first["terrain"]["dynamics"]["bodies"]
                if not bodies or not bodies[0]["waves"].get("contactPlane"):
                    time.sleep(.2)
                    continue
                # Send all three in one write. Match by submitted frame
                # number even when the window is updating continuously.
                shot.unlink(missing_ok=True)
                viewer.run.stdin.write('["site-sample"]\n' + json.dumps(["save-image",str(shot)])+'\n["site-sample"]\n')
                viewer.run.stdin.flush()
                viewer.wait(lambda: shot.exists() and len(reports()) >= n+3)
                with Image.open(shot) as image:
                    for line in reports()[-2:]:
                        sample = json.loads(line)
                        if int(image.info["RecordedFrame"]) != sample["camera"]["lastRecordedFrame"]:
                            continue
                        print(line, file=log, flush=True)
                        assert sample["camera"]["epochSeconds"] == epoch
                        height = sample["terrain"]["dynamics"]["bodies"][0]["waves"]["heightM"]
                        assert (height < -.01 if name == "trough" else height > .01), height
                        compare(sample,image)
                        return sample["camera"]["sceneSerial"]
            raise AssertionError("Missing a matched frame with an active contact")

        serial = capture("trough", 1.75)
        viewer.send("epoch-sun",1,serial,1.75,2.25,0,-.6,.8,1,1,1,2,.4,.53)
        viewer.wait(lambda: "Ray epoch " in viewer.output())
        capture("crest", 2.25)


if __name__ == "__main__":
    check(Path(sys.argv[1]).resolve())
