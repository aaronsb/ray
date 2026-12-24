"""GPU regression test for the shadows and mirror light of lamps, with and without the shadow cache."""
from pathlib import Path
import os
import re
import tempfile
import time

from PIL import Image, ImageChops, ImageStat

import gpu
from live_splats import Viewer, difference, write_room

DARK = "(physics off) (sun (intensity 0) (ambient 0)) (background 0 0 0) (render (caustics off) (focal-length 20))\n"


def shot(viewer, path):
    path.unlink(missing_ok=True)
    viewer.send("save-image", str(path))
    viewer.wait(lambda: gpu.written(path))
    with Image.open(path) as image:
        return image.convert("RGB")


def check_mode(viewer, cached):
    """The last title shows how many shadow cells are in use, and nothing without the cache."""
    seen = len(viewer.output())
    viewer.send("orbit", .001)  # draw on until the next title
    viewer.wait(lambda: " ms GPU" in viewer.output()[seen:], 20)
    viewer.send("orbit", 0)
    title = [line for line in viewer.output()[seen:].splitlines() if " ms GPU" in line][-1]
    cells = re.search(r"(\d+) shadow cells", title)
    assert bool(cells) == cached and (not cached or int(cells[1]) > 50), f"Cache asked for: {cached}. Title: {title}"


def compare(scene, wait=1.5):
    """The same still view, traced and with the cache, which must really be in use."""
    views = {}
    with Viewer(scene) as viewer:
        for cached in (False, True):
            viewer.send("shadow-cache", cached)
            time.sleep(wait)
            views[cached] = shot(viewer, scene.with_suffix(f".{cached}.png"))
            check_mode(viewer, cached)
    return views[False], views[True]


def worst_block(a, b, size=12):
    small = [image.resize((image.width // size, image.height // size), Image.BOX) for image in (a, b)]
    return max(high for _, high in ImageChops.difference(*small).getextrema())


def test_cache_follows_moving_lamps(folder):
    """Lamps on a track, stepped to the same moments, must cast the same shadows with the cache."""
    write_room(folder)
    scene = folder / "lamps.scene"
    lamps = "".join(f"""(track way{i} (loop on) (key 0 {x} {y} {z}) (key 4 {-x} {y} {z}))
(material glow{i} (type emissive) (rgb {color}) (emissive {power}))
(shape (sphere (at $way{i}.x $way{i}.y $way{i}.z) (r 0.05)) glow{i})
""" for i, (x, y, z, color, power) in enumerate([
        (-2, 2.2, -.8, "1 0.8 0.6", 500), (2, 1.2, -.9, "0.3 0.5 1", 400), (-1, 3, -.5, "0.4 1 0.4", 300),
        (1.4, .7, .2, "1 0.3 0.3", 300)]))
    scene.write_text(DARK + lamps + """(obj-mesh room "room.obj") (instance room (at 0 0 0) file-materials)
(track lamp (loop on) (key 0 -2 1.6 0.5) (key 4 2 1.6 0.5))
(light (at $lamp.x $lamp.y $lamp.z) (rgb 1 1 0.5) (intensity 2))
(camera (at 0 1.8 2.9) (target 0 1.5 -3))
""")
    moments = (.9, 2.1, 3.3)
    views = {}
    with Viewer(scene) as viewer:
        for cached in (False, True):
            viewer.send("shadow-cache", cached)
            for moment in moments:
                # Arrive in small steps, so that the picture shows lamps on the move.
                for step in range(20, -1, -1):
                    viewer.send("seek-tracks", moment - .02 * step)
                    time.sleep(.04)
                if not cached:
                    time.sleep(.3)
                views[moment, cached] = shot(viewer, folder / f"{moment}-{cached}.png")
            check_mode(viewer, cached)
    change = min(difference(views[a, False], views[b, False]) for a, b in zip(moments, moments[1:]))
    errors = [difference(views[m, False], views[m, True]) for m in moments]
    # Averages over blocks forgive the grain of soft shadows, not a shadow in the wrong place.
    blocks = [worst_block(views[m, False], views[m, True]) for m in moments]
    assert change > 4, f"The lamps barely changed the picture ({change:.1f})"
    assert max(errors) < 2.5 and max(blocks) < 30, f"Cached shadows differ by {errors}, worst blocks {blocks}"
    print(f"Cached shadows follow lamps, {max(errors):.2f} from traced ones, worst block {max(blocks)}. "
          f"The lamps change the picture by {change:.1f}.")


def test_mirror_lights_a_shadowed_wall(folder):
    """A panel hides the lamp from the back wall. Only a mirror can bring its light there."""
    write_room(folder)
    light = {}
    for name, mirror in (("mirror", "(shape (box (at -2.6 2 -1) (half 0.02 1 1.2)) mirror)"), ("none", "")):
        scene = folder / f"{name}.scene"
        scene.write_text(DARK + f"""(material plain (type diffuse) (rgb 0.8 0.8 0.8))
(material black (type diffuse) (rgb 0 0 0)) (material mirror (type metal) (rgb 1 1 1) (roughness 0))
(material glow (type emissive) (rgb 1 1 1) (emissive 800))
(shape (box (at 0 2 -3) (half 3 2 0.05)) plain) {mirror}
(shape (box (at 0.6 2 -1.6) (half 1.6 2 0.03)) black)
(shape (sphere (at 0.6 2 -0.6) (r 0.05)) glow)
(camera (at 2.6 2 -2.3) (target -0.6 2 -3))
""")
        with Viewer(scene) as viewer:
            for cached in (False, True):
                viewer.send("shadow-cache", cached)
                time.sleep(1.5)
                view = shot(viewer, folder / f"{name}-{cached}.png")
                w, h = view.size
                light[name, cached] = ImageStat.Stat(view.convert("L").crop((w//2, h//3, w, 2*h//3))).mean[0]
    for cached in (False, True):
        assert light["mirror", cached] > 3 * light["none", cached] + 3, f"The mirror sends no light: {light}"
    assert abs(light["mirror", True] - light["mirror", False]) < 2, f"The cache changes mirror light: {light}"
    print("Wall behind a panel:", ", ".join(f"{k[0]} {'cached' if k[1] else 'traced'} {v:.1f}" for k, v in light.items()))


def test_shadow_edge_grows_with_the_lamp(folder):
    """An edge halfway between lamp and floor blurs over the width of the lamp."""
    width = {}
    for radius in (.05, .3):
        scene = folder / f"edge-{radius}.scene"
        scene.write_text(DARK + f"""(material plain (type diffuse) (rgb 0.8 0.8 0.8)) (floor (y 0) plain)
(material black (type diffuse) (rgb 0 0 0))
(material glow (type emissive) (rgb 1 1 1) (emissive {.3 / radius**2:.2f}))
(shape (sphere (at 0 4 0) (r {radius})) glow)
(shape (box (at -2 2 0) (half 2 0.01 2)) black)
(camera (at 0 1.5 0.01) (target 0 0 0))
""")
        with Viewer(scene) as viewer:
            for cached in (False, True):
                viewer.send("shadow-cache", cached)
                time.sleep(1.5)
                view = shot(viewer, folder / f"edge-{radius}-{cached}.png").convert("L")
                w, h = view.size
                row = view.crop((0, h//2 - 20, w, h//2 + 20)).resize((w, 1), Image.BOX)
                row = [row.getpixel((x, 0)) for x in range(w)]
                low, high = min(row), max(row)
                assert high > low + 20, f"No shadow in the picture: {low} to {high}"
                width[radius, cached] = sum(low + .1*(high-low) < v < low + .9*(high-low) for v in row)
    for cached in (False, True):
        ratio = width[.3, cached] / max(1, width[.05, cached])
        assert 3 < ratio < 12, f"A lamp six times as wide blurs the edge {ratio:.1f} times as much: {width}"
    print("Shadow edge in pixels:", ", ".join(f"r {k[0]} {'cached' if k[1] else 'traced'} {v}" for k, v in width.items()))


def test_soft_edge_among_many_lamps(folder):
    """One lamp of sixteen is half hidden and gets few rays. They must not harden its shadow."""
    scene = folder / "many.scene"
    others = "".join(f"(shape (sphere (at {-2.1 + .3*i:.1f} 1.6 {1.8 if i % 2 else -1.8}) (r 0.05)) weak)\n" for i in range(15))
    scene.write_text(DARK + f"""(material plain (type diffuse) (rgb 0.8 0.8 0.8)) (floor (y 0) plain)
(material black (type diffuse) (rgb 0 0 0))
(material glow (type emissive) (rgb 1 1 1) (emissive 3)) (material weak (type emissive) (rgb 1 1 1) (emissive 45))
(shape (sphere (at 0 4 0) (r 0.3)) glow) {others}
(shape (box (at -2 2 0) (half 2 0.01 2)) black)
(camera (at 0 1.5 0.01) (target 0 0 0))
""")
    rows = []
    for view in compare(scene):
        w, h = view.size
        row = view.convert("F").crop((0, h//2 - 60, w, h//2 + 60)).resize((w // 8, 1), Image.BOX)
        rows.append([row.getpixel((x, 0)) for x in range(w // 8)])
    height = max(rows[0]) - min(rows[0])
    error = max(abs(a - b) for a, b in zip(*rows))
    assert height > 5, f"The shadow does not show ({height:.1f})"
    assert error < .06 * height, f"The soft edge is off by {error:.2f} of {height:.1f}"
    print(f"Soft edge of one lamp among sixteen: off by {error:.2f} of {height:.1f}.")


def test_glow_blocks_a_point_light(folder):
    scene = folder / "behind.scene"
    scene.write_text(DARK + """(material plain (type diffuse) (rgb 0.8 0.8 0.8)) (floor (y 0) plain)
(material glow (type emissive) (rgb 1 0.2 0.2) (emissive 0.3))
(shape (sphere (at 0 1 0) (r 0.4)) glow) (light (at 0 3 0) (rgb 1 1 1) (intensity 8))
(camera (at 0 2.2 3) (target 0 0 0))
""")
    traced, cached = compare(scene)
    error, block = difference(traced, cached), worst_block(traced, cached)
    assert error < .6 and block < 12, f"A glowing shape lets a point light through: {error:.2f}, worst block {block}"
    print(f"Point light behind a glowing sphere: {error:.2f} from traced, worst block {block}.")


def test_more_lamps_than_cells_track(folder):
    write_room(folder)
    scene = folder / "forty.scene"
    lamps = "".join(f"(light (at {-2.4 + .6*(i % 9):.1f} {.5 + .7*(i // 9):.1f} {-2 + .4*(i % 5):.1f}) (rgb 1 1 1) (intensity 0.12))\n"
                    for i in range(40))
    scene.write_text(DARK + lamps + """(obj-mesh room "room.obj") (instance room (at 0 0 0) file-materials)
(camera (at 0 1.8 2.9) (target 0 1.5 -3))
""")
    traced, cached = compare(scene, 4)
    error, block = difference(traced, cached), worst_block(traced, cached)
    assert ImageStat.Stat(traced.convert("L")).mean[0] > 10, "The test view is dark"
    assert error < 2 and block < 20, f"Forty point lights differ by {error:.2f}, worst block {block}"
    print(f"Forty point lights: {error:.2f} from traced, worst block {block}.")


if __name__ == "__main__":
    os.environ["RAY_LOG_TITLE"] = "1"
    with tempfile.TemporaryDirectory() as folder:
        test_cache_follows_moving_lamps(Path(folder))
        test_mirror_lights_a_shadowed_wall(Path(folder))
        test_shadow_edge_grows_with_the_lamp(Path(folder))
        test_soft_edge_among_many_lamps(Path(folder))
        test_glow_blocks_a_point_light(Path(folder))
        test_more_lamps_than_cells_track(Path(folder))
