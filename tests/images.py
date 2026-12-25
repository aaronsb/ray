"""Vulkan image checks for focus, reflections and diffuse bounce. Run from the project root with Pillow."""
from pathlib import Path
import json
import math
import re
import subprocess
import tempfile

from PIL import Image, ImageChops, ImageFilter, ImageStat

import gpu


def render(directory, focus, aperture, samples):
    scene = Path("docs/examples/focus.scene").read_text()
    scene = scene.replace("(var focus-distance 5 ", f"(var focus-distance {focus} ")
    scene = scene.replace("(var aperture 0.17 ", f"(var aperture {aperture} ")
    scene = scene.replace("(lens-samples 8)", f"(lens-samples {samples})")
    return capture(directory, scene, 24)


def capture(directory, scene, frames, *, indirect=False, coverage=False, dispersion=None, probe=None, **switches):
    source = directory / "focus.scene"
    image = directory / "focus.png"
    image.unlink(missing_ok=True)
    source.write_text(scene)
    env = gpu.environment(**switches)
    if probe is not None:
        env["RAY_RADIANCE_PROBE"] = str(probe)
    if indirect:
        env["RAY_FIELD_BOUNCE"] = "1"
    if coverage:
        env["RAY_FIELD_COVERAGE"] = "1"
    options = [] if dispersion is None else ["--dispersion", str(dispersion)]
    run = subprocess.run(["./build/ray", "--debug", "--scene", str(source), "--frames", str(frames),
                          "--screenshot", str(image), *options], stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                         env=env, text=True, timeout=180)
    gpu.check(run, image)
    with Image.open(image) as frame:
        return frame.convert("RGB")


def test_narrow_steps(directory):
    # Treads and risers narrower than one light field patch share its cell.
    # Each face still needs its own measurement. One slot per cell misses 54%.
    vertices, faces = [], []
    for i in range(20):
        y, z = i * .08, -i * .08
        for quad in ([(-1, y, z), (1, y, z), (1, y + .08, z), (-1, y + .08, z)],
                     [(-1, y + .08, z), (1, y + .08, z), (1, y + .08, z - .08), (-1, y + .08, z - .08)]):
            faces.append([len(vertices) + k for k in (1, 2, 3, 4)])
            vertices += quad
    (directory / "steps.obj").write_text("".join("v %g %g %g\n" % v for v in vertices) +
                                         "".join("f %d %d %d %d\n" % tuple(f) for f in faces))
    image = capture(directory, """(physics off)
(background 0 0 0)
(sun (intensity 0) (ambient 1))
(material plain (type diffuse) (rgb 1 1 1))
(obj-mesh steps "steps.obj")
(camera (at 0 2.6 2.6) (target 0 0.8 -0.8))
(instance steps (at 0 0 0) plain)
""", 240, coverage=True)
    pixels = [image.getpixel((x, y)) for y in range(0, image.height, 2) for x in range(0, image.width, 2)]
    steps = [p for p in pixels if max(p) > 60]  # the background is black
    missing = sum(b > 200 and r < 90 for r, g, b in steps) / len(steps)
    print("narrow steps without a measurement: %.2f%%" % (100 * missing))
    assert len(steps) > .1 * len(pixels) and missing < .1, "faces that share a cell lost their light"


def region(image, box):
    # Coordinates in the 800 x 600 test view, relative to its optical axis.
    w, h = image.size
    x, y, u, v = box
    return image.crop((round(w/2 + (x-400)*h/600), round(y*h/600),
                       round(w/2 + (u-400)*h/600), round(v*h/600)))


def contrast(image, box):
    return ImageStat.Stat(region(image, box).convert("L")).stddev[0]


def test_radiance_probe(directory):
    # A central ray exits along -Z. Its weaker Fresnel reflection sees +Z.
    scene = """
    (camera (at 0 0 5) (target 0 0 0))
    (background 0 0 0)
    (sun (intensity 0) (ambient 0))
    (material clear (type glass) (rgb 1 1 1) (ior 1.5))
    (shape (sphere (at 0 0 0) (r 1)) clear)
    """
    probe = directory / "probe.png"
    faces = Image.new("RGB", (16, 96), "red")
    faces.paste("blue", (0, 80, 16, 96))
    faces.save(probe)
    frame = capture(directory, scene, 4, probe=probe)
    red, _, blue = ImageStat.Stat(region(frame, (396, 296, 404, 304))).mean
    assert blue > red + 80, (red, blue)
    assert frame.getpixel((0, 0)) == (0, 0, 0), "probe replaced primary background"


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


def test_rough_panel(directory):
    cornell = Path("scenes/showcase/cornell.scene").resolve()
    scene = f'(include "{cornell}")\n(camera (at 0 2.3 7.6) (target 0 1.15 0))'
    frame = capture(directory, scene, 160)
    # The panel is bright. Count only isolated highlights in the dark
    # reflection just below it, away from both the light and the silhouette.
    panel = region(frame, (467, 268, 495, 289)).convert("L")
    patch = region(frame, (467, 293, 506, 310)).convert("L")
    excess = ImageChops.subtract(patch, patch.filter(ImageFilter.MedianFilter(5)))
    spikes = sum(excess.histogram()[30:])
    print("rough reflection bright outliers", spikes)
    assert sum(panel.histogram()[241:]) > .15 * panel.width * panel.height, "lost the panel reflection"
    assert spikes < .01 * patch.width * patch.height, "rough reflection retained isolated panel hits"


def test_opaque_edges(directory):
    # A white silhouette against black can only produce intermediate
    # values by combining different surfaces inside the same pixel.
    scene = """
    (physics off)
    (camera (at 0 0 5) (target 0 0 0))
    (render (caustics off) (aperture 0) (focal-length 30))
    (sun (intensity 0) (ambient 0))
    (background 0 0 0)
    (material white (type emissive) (rgb 1 1 1) (emissive 1))
    (shape (sphere (at 0 0 0) (r 1)) white)
    """

    def mixed(frames):
        image = capture(directory, scene, frames).convert("L")
        return sum(image.histogram()[10:245]) / image.height

    early, late = mixed(1), mixed(32)
    print("opaque edge coverage per row", early, late)
    assert early == 0 and late > .7, "missing subpixel silhouette coverage"


def test_settled_glass(directory):
    # Remove photon noise and spectral filtering. Sample the pinhole view
    # once, then allow the queue time to visit divergent transmission paths.
    dragon = Path("scenes/showcase/dragon.scene").resolve()
    scene = f'(include "{dragon}")\n(render (caustics off))'
    early = capture(directory, scene, 1, dispersion=0)
    late = capture(directory, scene, 56, dispersion=0)

    def spikes(frame):
        patch = region(frame, (260, 194, 665, 360)).convert("L")
        w, h = patch.size
        values = patch.load()
        return sum(abs(4 * values[x, y] - values[x-1, y] - values[x+1, y]
                       - values[x, y-1] - values[x, y+1]) > 280
                   for x in range(1, w-1) for y in range(1, h-1))

    before, after = spikes(early), spikes(late)
    print("dragon local brightness spikes", before, after)
    assert before > 100 and after < .4 * before, "glass paths did not converge"
    assert contrast(late, (300, 220, 530, 345)) > 10, "missing dragon detail"
    # The diffuse reference sphere lies outside the transmission mask.
    reference = (178, 321, 222, 365)
    assert abs(contrast(early, reference) - contrast(late, reference)) < 3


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


def test_light_lost_at_faces(directory):
    # A clear mesh pane in even light. The first face sends F back to the eye,
    # the second keeps F inside: F + (1-F)^2 of the light arrives. F goes by the
    # angle outside the glass at both faces, so a slanted pane tells which is used.
    # At 85 degrees more than half is reflected, and the rest still has to get out.
    # Faces with corners of their own stay flat. Shared ones would be shaded as if round.
    corners = [(x, y, z) for z in (-.02, .02) for y in (-1, 1) for x in (-3, 3)]
    faces = ((0, 2, 3, 1), (4, 5, 7, 6), (0, 1, 5, 4), (2, 6, 7, 3), (0, 4, 6, 2), (1, 3, 7, 5))
    (directory / "pane.obj").write_text("".join("v %g %g %g\n" % corners[k] for f in faces for k in f) +
                                        "".join("f %d %d %d %d\n" % tuple(range(k, k + 4)) for k in range(1, 25, 4)))
    scene = """
    (physics off)
    (camera (at 0 0 5) (target 0 0 0))
    (render (caustics off) (aperture 0) (focal-length 30))
    (sun (intensity 0) (ambient 0))
    (material even (type emissive) (rgb 1 1 1) (emissive LIGHT))
    (material clear (type glass) (rgb 1 1 1) (ior 2.4) (dispersion 0))
    (shape (box (at 0 0 -9) (half 20 20 0.1)) even)
    (shape (box (at 0 0 9) (half 20 20 0.1)) even)
    (shape (box (at -9 0 0) (half 0.1 20 20)) even)
    (shape (box (at 9 0 0) (half 0.1 20 20)) even)
    PANE
    """

    def middle(level, pane=""):
        frame = capture(directory, scene.replace("LIGHT", f"{level:.4f}").replace("PANE", pane), 24)
        return ImageStat.Stat(region(frame, (390, 280, 410, 320)).convert("L")).mean[0]

    full = middle(.5)
    for slant in (0, 75, 85):
        base = ((2.4 - 1) / (2.4 + 1)) ** 2
        facing = base + (1 - base) * (1 - math.cos(math.radians(slant))) ** 5
        expected = middle(.5 * (facing + (1 - facing) ** 2))
        pane = middle(.5, f'(obj-mesh pane "pane.obj") (instance pane (at 0 0 0) (rotate 0 {slant} 0) clear)')
        print(f"even light, through a pane at {slant} degrees, expected", full, pane, expected)
        assert full - expected > 4, "the test cannot tell the two apart"
        assert abs(pane - expected) < 2, "a pane passes on the wrong share of light"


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


def test_edges_under_projector(directory):
    # Samples across an edge may give anything between its two sides, but nothing
    # darker than both. They did when they missed the light of the projector.
    scene = Path("scenes/optics/gem-spectrum.scene").read_text()
    scene = scene.replace('"../lib/', '"' + str(Path("scenes/lib").resolve()) + '/')
    centers = capture(directory, scene, 1).convert("L")  # one ray through the middle of each pixel

    def darker(picture, reach):
        darkest = centers.filter(ImageFilter.MinFilter(2 * reach + 1))
        return sum(ImageChops.subtract(darkest, picture.convert("L")).histogram()[13:])

    settled = darker(capture(directory, scene, 40), 1)
    lens = darker(capture(directory, scene + "(render (aperture 0.01) (focus-distance 5))\n", 8), 4)
    print("pixels darker than all around them, at rest and through a lens", settled, lens)
    # Without that light it is about 7,000 of 480,000 at rest.
    assert settled < 100, "smoothing darkens the edges"
    assert lens < 100, "the lens darkens the edges"


def test_rough_metal_under_projector(directory):
    # Rough metal gathers its reflection over many frames. In that of a floor
    # under a projector the light of the projector must stay.
    scene = """
    (physics on (gravity 0 0 0) (caustics off))
    (bounds (box (min -2 -2 -2) (max 2 2 2)))
    (camera (at 0 0.6 4.5) (target 0 0 0))
    (var lamp-radius 0.012 0.005 0.15)
    (material lamp (type emissive) (rgb 1 1 1) (emissive (/ 28 (* (pi) $lamp-radius $lamp-radius))))
    (shape (sphere (at -1.35 1.7 0.85) (r $lamp-radius)) lamp)
    (projector (source lamp) (pitch 14) (aperture 1.05 0.8) (pattern solid))
    (sun (intensity 0) (ambient 0.025))
    (background 0.025 0.03 0.045)
    (material white (type diffuse) (rgb 0.8 0.8 0.8))
    (material steel (type metal) (rgb 0.95 0.95 0.95) (roughness ROUGH))
    (shape (box (at 0 -2.05 0) (half 2.1 0.05 2.1)) white)
    (shape (box (at 0 0 -2.05) (half 2 2 0.05)) white)
    (shape (sphere (at 0.2 -1.2 -0.2) (r 0.8)) steel)
    """
    light = [ImageStat.Stat(region(capture(directory, scene.replace("ROUGH", rough), 300), (370, 540, 490, 580)).convert("L")).mean[0]
             for rough in ("0", "0.15")]
    print("floor under a projector, in a mirror and in rough metal", light)
    assert light[0] > 80 and light[1] > .8 * light[0], "rough metal loses the light of the projector"


def test_slow_shaders(directory):
    # While the driver compiles, the window shows a line of text. Those frames
    # must not count, and a command that comes early has to wait for the scene.
    scene = directory / "slow.scene"
    scene.write_text("""(physics off)
    (camera (at 0 0 5) (target 0 0 0))
    (sun (intensity 0) (ambient 1))
    (background 0 0 0)
    (material red (type diffuse) (rgb 0.8 0.1 0.1))
    (shape (sphere (at 0 0 0) (r 1)) red)
    """)
    seen = []
    for delay in ("0", "2500"):
        image, early = (directory / f"{name}-{delay}.png" for name in ("slow", "early"))
        run = subprocess.run(["./build/ray", "--debug", "--control-stdin", "--scene", str(scene), "--frames", "40", "--screenshot", str(image)],
                             input=json.dumps(["save-image", str(early)]) + "\n", stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                             env=gpu.environment(RAY_SHADER_DELAY=delay), text=True, timeout=180)
        gpu.check(run, image)
        assert delay == "0" or ("Preparing the shaders" in run.stdout and "Shaders are ready" in run.stdout), run.stdout
        assert "Frames: 40," in run.stdout or "Frames: 41," in run.stdout, run.stdout
        assert early.exists(), "the command from before the first picture was lost"
        for path in (image, early):
            with Image.open(path) as frame:
                seen.append(frame.convert("RGB"))
    middle = [frame.getpixel((frame.width // 2, frame.height // 2))[0] for frame in seen]
    assert min(middle) > 100, f"a picture does not show the scene, {middle}"
    off = max(ImageStat.Stat(ImageChops.difference(seen[0], seen[2])).mean)
    print("picture after slow shaders differs by", off)
    assert off < .1, "waiting for the shaders changed the picture"


def test_rotated_caustic(directory):
    # Quarter turns put a shape's sides along other world axes. The same
    # solid built without a rotation must cast the same light.
    def cast(shape, extra="", frames=48):
        return capture(directory, f"""
        {extra}
        (camera (at 0 9 0.01) (target 0 0 0))
        (background 0 0 0)
        (sun (azimuth 30) (elevation 60) (intensity 1) (ambient 0))
        (material clear (type glass) (rgb 1 1 1) (ior 1.5))
        (material white (type diffuse) (rgb 0.8 0.8 0.8))
        (floor (y 0) white)
        (shape {shape} clear)
        (shape (sphere (at 3 1 3) (r 0.3)) clear)
        (shape (sphere (at -3 1 -3) (r 0.3)) clear)
        """, frames)

    def changed(a, b):
        # Percentage of pixels that differ by more than sampling noise.
        counts = ImageChops.difference(a, b).convert("L").histogram()
        return 100*sum(counts[9:])/sum(counts)

    def box(half, turn="0 0 0"):
        return f"(box (at 0 2.5 0) (half {half}) (rotate {turn}))"

    plain = cast(box("0.8 0.3 0.2"))
    turned = changed(plain, cast(box("0.3 0.2 0.8", "90 90 0")))
    # Photon bounds are built once, before a track has turned the shape.
    moving = changed(plain, cast(box("0.2 0.3 0.8", "0 $turn 0"), "(track turn (key 0 0) (key 0.2 90))", 120))
    dark = changed(plain, cast(box("0.8 0.3 0.2"), "(render (caustics off))"))
    # A cylinder grows up from its base. These turns point it straight down,
    # or straight up if they are applied in the opposite order.
    upright = cast("(cylinder (at 0 1.7 0) (r 0.48) (h 1.2))")
    hanging = cast("(cylinder (at 0 2.9 0) (r 0.4) (h 1) (scale 1.2) (rotate 90 90 90))")
    base = changed(upright, hanging)
    print("rotated caustic: box, box on a track, cylinder, caustics off", turned, moving, base, dark)
    assert dark > .8, "the box casts no caustic"
    assert max(turned, moving, base) < .05, "caustic ignores the rotation"


def test_rotated_receiver(directory):
    # Torn mesh sunlight also proposes landings beside each hit. Count those
    # accepted on a slab turned a quarter turn and on its unrotated equal.
    teapot = Path("scenes/assets/teapot-patches.scene").resolve()
    source, image, dump = (directory / name for name in ("slab.scene", "slab.png", "slab.bin"))
    env = gpu.environment(RAY_VERIFY_SHEETS="1", RAY_FIELD_DUMP=str(dump))
    accepted = []
    for slab in ("(half 0.7 0.1 1.5)", "(half 1.5 0.1 0.7) (rotate 0 90 0)"):
        source.write_text(f"""
        (include "{teapot}")
        (camera (at 0 6 0.01) (target 0 0 0))
        (sun (azimuth 30) (elevation 60) (intensity 1) (ambient 0))
        (material clear (type glass) (rgb 1 1 1) (ior 1.5))
        (material white (type diffuse) (rgb 0.8 0.8 0.8))
        (instance teapot (at 0 1 0) (scale 0.35) (rotate -90 0 0) clear)
        (shape (box (at 0 0 0) {slab}) white)
        """)
        run = subprocess.run(["./build/ray", "--debug", "--scene", str(source), "--frames", "24",
                              "--screenshot", str(image)], stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                             env=env, text=True, timeout=180)
        gpu.check(run, image)
        accepted.append(int(re.search(r"interior hits, (\d+) guided", run.stdout)[1]))
    print("landings accepted on a plain and a rotated slab", *accepted)
    # Photon rounding can move a few landings across the edge.
    assert accepted[0] > 100 and abs(accepted[0]-accepted[1]) <= .02*accepted[0]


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
        test_radiance_probe(Path(temp))
        test_focus(Path(temp))
        test_reflection(Path(temp))
        test_rough_panel(Path(temp))
        test_opaque_edges(Path(temp))
        test_bounce(Path(temp))
        test_narrow_steps(Path(temp))
        test_settled_glass(Path(temp))
        test_fringe(Path(temp))
        test_material_dispersion(Path(temp))
        test_light_lost_at_faces(Path(temp))
        test_projected_spectrum(Path(temp))
        test_edges_under_projector(Path(temp))
        test_rough_metal_under_projector(Path(temp))
        test_slow_shaders(Path(temp))
        test_rotated_caustic(Path(temp))
        test_rotated_receiver(Path(temp))
