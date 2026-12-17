"""Vulkan image checks for focus, reflections and diffuse bounce. Run from the project root with Pillow."""
import os
from pathlib import Path
import subprocess
import tempfile

from PIL import Image, ImageChops, ImageStat


def render(directory, focus, aperture, samples):
    scene = Path("docs/examples/focus.scene").read_text()
    scene = scene.replace("(var focus-distance 5 ", f"(var focus-distance {focus} ")
    scene = scene.replace("(var aperture 0.17 ", f"(var aperture {aperture} ")
    scene = scene.replace("(lens-samples 8)", f"(lens-samples {samples})")
    return capture(directory, scene, 24)


def capture(directory, scene, frames, *, indirect=False, dispersion=None):
    source = directory / "focus.scene"
    image = directory / "focus.png"
    image.unlink(missing_ok=True)
    source.write_text(scene)
    env = os.environ.copy()
    if indirect:
        env["RAY_FIELD_BOUNCE"] = "1"
    options = [] if dispersion is None else ["--dispersion", str(dispersion)]
    run = subprocess.run(["./build/ray", "--debug", "--scene", str(source), "--frames", str(frames),
                          "--screenshot", str(image), *options], stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                         env=env, text=True, timeout=180)
    assert run.returncode == 0 and image.exists() and "VUID-" not in run.stdout, run.stdout
    with Image.open(image) as frame:
        return frame.convert("RGB")


def region(image, box):
    # Coordinates in the 800 x 600 test view, relative to its optical axis.
    w, h = image.size
    x, y, u, v = box
    return image.crop((round(w/2 + (x-400)*h/600), round(y*h/600),
                       round(w/2 + (u-400)*h/600), round(v*h/600)))


def contrast(image, box):
    return ImageStat.Stat(region(image, box).convert("L")).stddev[0]


def test_focus(directory):
    sharp = render(directory, 5, 0, 4)
    front = render(directory, 5, .17, 8)
    # Exercise a pupil count that leaves idle lanes at the end of a workgroup.
    back = render(directory, 10, .17, 5)
    for name, box, focused, blurred in (
            ("panel", (335, 256, 465, 344), front, back),
            ("wall", (100, 40, 700, 170), back, front)):
        base = contrast(sharp, box)
        high = contrast(focused, box)
        low = contrast(blurred, box)
        print(name, "pinhole, focused, defocused contrast", base, high, low)
        assert base > 50 and high > .95 * base and low < .85 * base

    # Rays at the silhouette must mix the red sphere and background.
    # A lone chief ray or a last-writer-wins pupil cannot do this.
    def mixed(image):
        strip = region(image, (50, 266, 83, 334))
        area = strip.width * strip.height
        return sum(n for n, (r, _, b) in strip.getcolors(area) if 18 < r - b < 85) / area

    assert mixed(sharp) < .02
    assert mixed(front) > .12 and mixed(back) > .12, "missing physical lens coverage"


def test_reflection(directory):
    # Look into the back of the blue cube, with the teapot behind the eye.
    basic = Path("scenes/showcase/basic.scene").resolve()
    scene = f'(include "{basic}")\n(camera (at 1.05 1.32 -1.5) (target 0 0.9 2.1))'
    first = capture(directory, scene, 1)
    settled = capture(directory, scene, 120)
    for name, box in (("handle", (373, 175, 434, 254)), ("checker", (265, 360, 520, 440))):
        def blue_contrast(frame):
            return ImageStat.Stat(region(frame, box).getchannel("B")).stddev[0]

        early, late = blue_contrast(first), blue_contrast(settled)
        print(name, "initial and settled reflection contrast", early, late)
        assert early > 40 and late > .7 * early, "settling erased reflection detail"


def test_fringe(directory):
    # Disable the photon pass to isolate camera dispersion on a fixed diamond.
    source = Path("docs/examples/fringing.scene").resolve()
    scene = f'(include "{source}")'
    def jewel(spread):
        return region(capture(directory, scene, 72, dispersion=spread), (290, 97, 510, 316))

    clear, split = jewel(0), jewel(.05)
    red, green, blue = ImageStat.Stat(ImageChops.difference(clear, split)).mean
    print("dispersion change by channel", red, green, blue)
    assert min(red, blue) > green + .5, "missing color separation"
    for frame in (clear, split):
        area = frame.width * frame.height
        white = sum(n for n, rgb in frame.getcolors(area) if min(rgb) > 248)
        assert white > .004 * area, "missing white panel reflection"


def test_material_dispersion(directory):
    # Both spheres share the same scene, illumination and index. Only the
    # sphere on the right should change when the global override is removed.
    scene = """
    (physics off)
    (camera (at 0 0 5) (target 0 0 0))
    (render (caustics off) (aperture 0) (focal-length 30))
    (sun (intensity 0) (ambient 1))
    (material tiles (type checker) (rgb 1 1 1) (color2 0 0 0) (scale 5))
    (material clear (type glass) (rgb 1 1 1) (ior 1.5) (dispersion 0))
    (material split (base clear) (dispersion 0.05))
    (shape (sphere (at -1 0 0) (r 0.95)) clear)
    (shape (sphere (at 1 0 0) (r 0.95)) split)
    (shape (box (at 0 0 -2.1) (half 8 8 0.1)) tiles)
    """
    neutral = capture(directory, scene, 24, dispersion=0)
    authored = capture(directory, scene, 24)
    delta = ImageChops.difference(neutral, authored)
    left = ImageStat.Stat(region(delta, (70, 150, 395, 450))).mean
    right = ImageStat.Stat(region(delta, (405, 150, 730, 450))).mean
    print("clear and dispersive sphere changes", left, right)
    # Small neutral differences come from scheduling the diffuse field.
    assert max(left) - min(left) < .1 and min(right[0], right[2]) > right[1] + .5


def test_projected_spectrum(directory):
    scene = Path("scenes/optics/gem-spectrum.scene").read_text()
    scene = scene.replace('"../lib/', '"' + str(Path("scenes/lib").resolve()) + '/')

    def wall(source, spread=None):
        # Above the stones, outside the camera-side glass filter.
        return region(capture(directory, source, 48, dispersion=spread), (235, 70, 565, 280))

    clear = wall(scene, 0)
    full = wall(scene)
    eight = wall(scene.replace("(choice bands 13 8 3)", "(choice bands 8 13 3)"))
    split = ImageStat.Stat(ImageChops.difference(full, clear)).mean
    change = ImageStat.Stat(ImageChops.difference(full, eight)).mean
    print("wall change from zero to 13 bands and from 8 to 13", split, change)
    assert min(split) > 2 and .05 < sum(change) < .6 * sum(split)


def test_bounce(directory):
    scene = Path("scenes/showcase/radiosity.scene").read_text()
    scene = scene.replace('"../lib/', '"' + str(Path("scenes/lib").resolve()) + '/')
    for walls, sign in (("color", 1), ("reversed", -1), ("neutral", 0)):
        source = scene.replace("(choice walls color neutral reversed)", f"(choice walls {walls} unused)")
        frame = capture(directory, source, 400, indirect=True)
        # Both faces are white. Their indirect tint must follow the walls.
        for box, side in (((219, 412, 306, 477), 1), ((457, 323, 540, 418), -1)):
            r, g, _ = ImageStat.Stat(region(frame, box)).mean
            print(walls, "red minus green", round(r - g, 1))
            if sign:
                assert (r - g) * side * sign > 15, "missing wall color transfer"
            else:
                assert abs(r - g) < 2, "unexpected tint under neutral lighting"
        # Each side of a sharp edge needs a collector even in a shared cell.
        edge = region(frame, (446, 264, 454, 507)).convert("L")
        assert edge.getextrema()[0] > 65, "missing light along rotated box edge"


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as temp:
        test_focus(Path(temp))
        test_reflection(Path(temp))
        test_bounce(Path(temp))
        test_fringe(Path(temp))
        test_material_dispersion(Path(temp))
        test_projected_spectrum(Path(temp))
