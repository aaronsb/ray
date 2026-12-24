"""Vulkan image checks for lakes. Run from the project root with Pillow."""
from pathlib import Path
import re
import tempfile

from PIL import ImageChops, ImageFilter, ImageStat

from images import capture

LEVEL = 137.6  # of the water around the walls, in the scene
WALLS = f"""(material bank (rgb 0.9 0.9 0.9))
(material wall (rgb 0.02 0.02 0.02))
(shape (box (at 1520 {LEVEL} -3080) (half 60 3 1)) bank)
(shape (box (at 1520 {LEVEL} -3110) (half 60 25 1)) wall)
"""


def lake(wind, camera, extra=""):
    scene = Path("scenes/planet/lake.scene").read_text()
    world = Path("scenes/planet/world.inc").resolve()
    scene = re.sub(r"\((viewpoint|camera) .*\)\n", "", scene).replace('"world.inc"', f'"{world}"')
    # A height of its own keeps the test apart from how the land finds one.
    scene = scene.replace("(depth 25)", "(depth 25) (level 138.5)")
    return scene + extra + f"(wind (speed {wind}) (azimuth 115))\n{camera}\n"


def test_order(directory):
    # A white bank, a black wall behind it, still water and an eye 2.5 m above
    # it. From the waterline down it shows the bank, then the wall. Flat water
    # far away once mirrored more than a degree too high and began with the wall.
    eye = LEVEL + .13 + 2.5
    camera = f"(camera (at 1520 {eye} -2650) (target 1520 {eye} -3080))"
    image = capture(directory, lake(0, camera, WALLS + "(render (focal-length 150))\n"), 60)
    x, pixel = image.width // 2, 150 / 24 * image.height
    column = [sum(image.getpixel((x, y))) / 3 for y in range(image.height)]
    middle = image.height / 2
    # Heights over the water as they look 430 m away, for things and images.
    row = lambda above, away=430: round(middle + pixel * (2.5 - above) / away)
    bank, image_bank, image_wall = column[row(1.5)], column[row(-1.5)], column[row(-12, 460)]
    print("still water: bank %.0f, its image %.0f, image of the wall behind it %.0f" % (bank, image_bank, image_wall))
    assert bank > 100, "the bank is not where the test expects it"
    assert image_bank > image_wall + 40, "the water at the bank mirrors what lies behind it"
    rows = [column[y] > (image_bank + image_wall) / 2 for y in range(row(0) + 2, row(-12, 460))]
    turns = sum(a != b for a, b in zip(rows, rows[1:]))
    assert rows[0] and turns == 1, "bank and wall are out of order in the water"


def test_grain(directory):
    # In wind each pixel mirrors a wide piece of the world. Taken by chance
    # that was grain of 16 steps.
    image = capture(directory, lake(9, "(camera (at 1500 141.3 -2520) (target 1530 139 -2760))"), 60).convert("L")
    box = [round(f * s) for f, s in zip((.35, .52, .95, .58), image.size * 2)]
    water = image.crop(box)
    grain = ImageStat.Stat(ImageChops.difference(water, water.filter(ImageFilter.MedianFilter(3)))).mean[0]
    print("grain of open water: %.2f of 255" % grain)
    assert grain < 2, "the water has grain"


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as temp:
        for test in (test_order, test_grain):
            test(Path(temp))
