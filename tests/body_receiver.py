"""Check a falling box's shadow on splats around the 250 m sunlight handoff.

Run from Ray with Vulkan, NumPy and Pillow. The separate diagnostic
passes each need a new viewer. Use --review to rescore existing frames.
"""
import argparse
import json
from pathlib import Path
import time

import numpy as np
from PIL import Image, ImageFilter

import gpu
from live_splats import Viewer


def prepare(folder):
    folder.mkdir(parents=True)
    (folder/'dry.map').write_bytes(b"ray-map 1\nsize 360 180\nfrom -180 -90\nstep 1\n"
                                   b"fields height\nnote terrain unit\ndata\n" + bytes(360 * 180 * 4))
    tree = dict(id='single', model='aspen', variant=1, latitudeDeg=0, longitudeDeg=0, scale=.2, turnDeg=0)
    (folder/'site.json').write_text(json.dumps(dict(version=1, id='patch', instances=[tree])))


def sample(viewer):
    def reports():
        return [line for line in viewer.output().splitlines()
                if line.startswith('{"camera":') and '"terrain":' in line]

    count = len(reports())
    viewer.send('site-sample')
    viewer.wait(lambda: len(reports()) > count)
    report = json.loads(reports()[-1])
    assert 'error' not in report['terrain']['dynamics']
    return report


def crossing(viewer, scene):
    # The body starts well to the left of the crown as seen by the camera.
    # Bracket each image with actual positions since simulation time varies.
    deadline = time.monotonic() + 60
    index = 0
    with scene.with_suffix('.jsonl').open('x') as log:
        while time.monotonic() < deadline:
            before = sample(viewer)
            bodies = before['terrain']['dynamics']['bodies']
            if bodies:
                body, = bodies
                height = body['positionSceneM'][1]
                if index == 0 or height < 32:
                    viewer.save(scene.parent/f'{scene.stem}-{index}.png')
                    print(json.dumps([before, sample(viewer)]), file=log, flush=True)
                    index += 1
                if height < 24.9 or body['rests']:
                    break
            time.sleep(.025)
        else:
            raise AssertionError('No complete crossing')
    viewer.send('drop', 'nothing')
    viewer.image(scene.parent/f'{scene.stem}-clear.png')
    assert not sample(viewer)['terrain']['dynamics']['bodies']


def capture(folder, distance, mode):
    scene = folder/f'{mode}-{distance}.scene'
    live = mode == 'lit'
    box = '(local-solid sample-1 (box (half .3 .3 .3)) (density 917) (at -5 35 0) pale)'
    # Same 16 m high view at the aim point. World +Z is up at 0 N, 0 E.
    scene.write_text(f"""(include "{Path('scenes/planet/plants.inc').resolve()}")
(surface-gravity 1.62)
(planet (seed 1) (height-map "{folder/'dry.map'}" unit) (air 0) (cover 0) (scatter "site.json"))
(sun (toward -1 0 .6) (color 1 1 1) (intensity 3) (ambient .15) (radius .27))
(material pale (type diffuse) (rgb .8 .88 .96))
(wind (speed 0) (azimuth 0))
{box if live else ''}
(render (focal-length {24*distance/16}))
(camera (at 0 {26+.8*distance} {.6*distance}) (target 0 26 0))
""")
    with Viewer(scene, '--stats', 'log', **({} if live else {'RAY_SHOW': mode})) as viewer:
        viewer.wait(lambda: gpu.land_complete(viewer.output()), 120)
        if live:
            crossing(viewer, scene)
        else:
            viewer.image(scene.with_suffix('.png'))


def check(folder, distance):
    def read(name):
        with Image.open(folder/f'{name}.png') as image:
            return np.asarray(image.convert('RGB'), float)

    # White triangles and grey ground cannot count as shaded splats.
    detail = read(f'detail-{distance}')
    color = np.ptp(detail, axis=2) > 40
    core = np.asarray(Image.fromarray(color.astype('uint8')).filter(ImageFilter.MinFilter(3))) != 0
    assert core.sum() > 60, 'Missing splat interior'
    rays = read(f'rays-{distance}')[core]
    blue = np.mean(rays[:, 2] > 1.3*rays[:, 1])
    # Individual samples can lie on either side when the camera targets 250 m.
    if distance > 250:
        assert blue > .5, 'Expected the map on the far crown'
    elif distance < 250:
        assert blue < .1, 'Expected local rays on the near crown'
    name = f'lit-{distance}'
    weights = [.2126, .7152, .0722]
    clear = read(name+'-clear') @ weights
    # Sample the same shape 2 m above the crown, beyond the path of the box and shadow.
    beside = np.roll(core, -round(clear.shape[0]/8), axis=0)
    loss, drift, heights = [], [], []
    with (folder/f'{name}.jsonl').open() as log:
        for index, line in enumerate(log):
            pair = json.loads(line)
            assert len(pair) == 2
            bounds = []
            for report in pair:
                camera = report['camera']
                assert camera['pixels'] == list(clear.shape[::-1])
                assert camera['aperture'] == camera['exposureStops'] == 0
                assert abs(camera['focalLengthMm'] - 24*distance/16) < .01
                assert abs(camera['heightM'] - (26+.8*distance)) < .1
                terrain = report['terrain']
                assert terrain['scatter']['accepted'] == 1
                body, = terrain['dynamics']['bodies']
                x, y, z = body['positionSceneM']
                assert body['solidId'] == 'sample-1' and abs(x+5) < .02 and abs(z) < .02
                bounds.append(y)
            heights.append(bounds)
            change = clear - read(f'{name}-{index}') @ weights
            loss.append(change[core].mean())
            drift.append(change[beside].mean())
    peak = int(np.argmax(loss))
    print(f'{distance} m, {core.sum()} interior pixels, {blue:.1%} blue, '
          f'peak at {peak}, luma loss {np.round(loss, 1)}, control {np.round(drift, 1)}')
    assert heights[0][0] > 32 and heights[-1][0] < 25
    assert abs(loss[0]) < 5 and loss[peak] > 15 and abs(loss[-1]) < 6
    assert heights[peak][0] > 27 and heights[peak][1] < 31
    assert np.max(np.abs(drift)) < 5, 'Nearby ground also changed'


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('output', type=Path)
    parser.add_argument('--review', action='store_true')
    args = parser.parse_args()
    folder = args.output.resolve()
    if not args.review:
        prepare(folder)
    for distance in (245, 250, 255, 300):
        if not args.review:
            for mode in ('detail', 'rays', 'lit'):
                capture(folder, distance, mode)
        check(folder, distance)
