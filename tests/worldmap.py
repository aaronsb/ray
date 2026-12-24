"""The sheet of worldmap: its shares, its colors, and what it says of wrong files. Needs no graphics card."""
from array import array
from pathlib import Path
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
TOOL = sys.argv[1] if len(sys.argv) > 1 else str(ROOT / "build/worldmap")


def draw(*words):
    # Seconds on a desktop, minutes on a runner that shares four cores with other tests.
    done = subprocess.run([TOOL, *map(str, words)], capture_output=True, text=True, timeout=1200)
    rows = [line.split("\t") for line in done.stdout.splitlines()]
    return done, {(name, what, code): float(share) for name, what, code, share, _ in rows}


def save(path, fields, rows, columns, step, note=""):
    values = array("f", [v for cells in fields.values() for v in cells])
    if sys.byteorder == "big":
        values.byteswap()
    head = f"ray-map 1\nsize {columns} {rows}\nfrom -180 -90\nstep {step}\nunknown -9\n{note}fields {' '.join(fields)}\ndata\n"
    path.write_bytes(head.encode() + values.tobytes())


def pixels(path):
    kind, size, top, data = path.read_bytes().split(b"\n", 3)
    assert kind == b"P6" and top == b"255"
    wide, high = map(int, size.split())
    return lambda x, y: tuple(data[3 * (y * wide + x):3 * (y * wide + x) + 3])


def main():
    with tempfile.TemporaryDirectory() as folder:
        root = Path(folder)
        # Eight cells of 45 degrees around, and four up. The west is sea. The
        # tropics of the east are class 7, its north 9, and of its south half
        # is 9 and half unknown.
        land = [0, 0, 0, 0, 1, 1, 1, 1]
        save(root / "world.map", {"height": [0] * 32, "sea": [1 - v for v in land * 4]}, 4, 8, 45)
        row = lambda *east: [-9] * 4 + list(east)
        save(root / "frost.map", {"class": row(9, 9, -9, -9) + row(7, 7, 7, 7) * 2 + row(9, 9, 9, 9)}, 4, 8, 45, "classes frost.txt\n")
        (root / "frost.txt").write_text("# Classes of a small moon\ntitle Frost\ngroup F 200 0 0 frost\ngroup N 0 0 200 nothing falls\n"
                                        "class 7 Fd F 210 10 10 by day\nclass 9 Nd N 10 10 210 bare, by day\n")
        done, share = draw(root / "sheet.ppm", "--heights", root / "world.map", "--climate", root / "frost.map", "--name", "Moon",
                           "--heights", root / "world.map", "--name", "Rule")
        assert done.returncode == 0, done.stderr
        # Beyond 45 degrees lie 1 - sin 45 = 29.3 % of a ball, half on each side.
        band = 14.64
        known = 100 - band / 2
        assert abs(share["Moon", "known", "-"] - known) < .2, share
        assert abs(share["Moon", "group", "F"] - 100 * (100 - 2 * band) / known) < .2, share
        assert abs(share["Moon", "class", "Nd"] - 150 * band / known) < .2, share
        assert abs(sum(v for (name, what, _), v in share.items() if name == "Rule" and what == "group") - 100) < .3, share
        assert {code for name, what, code in share if name == "Rule" and what == "group"} == set("ABCDE"), share

        # The first map: 880 x 440 pixels from 40, 170 on.
        at = pixels(root / "sheet.ppm")
        assert at(40 + 660, 170 + 200) == (210, 10, 10), at(700, 370)
        assert at(40 + 520, 170 + 20) == (10, 10, 210), at(560, 190)
        assert at(40 + 220, 170 + 200) == (203, 217, 230), at(260, 370)
        assert at(40 + 580, 170 + 425) == (238, 238, 238), at(620, 595)

        # Class 7 up to 30 degrees north, and unknown beyond, for a part of a world.
        save(root / "world7.map", {"class": [-9] * 12 + [-9] * 12 + [-9] * 12 + [7] * 12 + [-9] * 12 + [-9] * 12}, 6, 12, 30, "classes frost.txt\n")

        # A planet from a seed and the same from a scene.
        (root / "covers.obj").write_text("mtllib covers.mtl\nusemtl ground\nv 0 0 0\nv 1 0 0\nv 0 0 1\nf 1 2 3\n")
        (root / "covers.mtl").write_text("newmtl ground\nKd .2 .1 .1\n")
        covers = '(obj-mesh covers "covers.obj") '
        (root / "ball.scene").write_text(covers + "(planet (seed 3))")
        done, share = draw(root / "two.png", "--seed", 3, "--name", "a", "--scene", root / "ball.scene", "--name", "b")
        assert done.returncode == 0, done.stderr
        assert (root / "two.png").read_bytes()[:4] == b"\x89PNG"
        one, other = ({key[1:]: v for key, v in share.items() if key[0] == name} for name in "ab")
        assert one and one == other, (one, other)

        # A sea, and its map as another world.
        done, share = draw(root / "sea.png", "--seed", 3, "--sea", .5, "--save", root / "sea.map", "--name", "a")
        assert done.returncode == 0, done.stderr
        done, again = draw(root / "sea.png", "--heights", root / "sea.map", "--name", "b")
        assert done.returncode == 0, done.stderr
        share |= again
        assert share.pop(("a", "level", "-")) > 100, share
        one, two = ({key[1:]: v for key, v in share.items() if key[0] == name} for name in "ab")
        assert one == two and one != other, (one, two)

        # What a scene says of its planet.
        (root / "plates.scene").write_text(covers + "(planet (seed 3) (landforms plates (count 5) (seed 7)) (sea 0.6))")
        (root / "more.scene").write_text(covers + "(planet (seed 3) (landforms plates (count 14) (seed 7)) (sea 0.6))")
        done, share = draw(root / "plates.png", "--scene", root / "plates.scene", "--name", "a", "--scene", root / "plates.scene", "--name", "b", "--scene", root / "more.scene", "--name", "c")
        assert done.returncode == 0, done.stderr
        one, two, three = ({key[1:]: v for key, v in share.items() if key[0] == name} for name in "abc")
        assert one == two and one != three and abs(one["level", "-"]) < 60, (one, two, three)

        # Continents, and a file as the land of a planet. Plates have a sea
        # unless told otherwise, and an asked share of 0 is no sea.
        done, share = draw(root / "plates.png", "--seed", 1, "--landforms", "plates", "--name", "a", "--seed", 3, "--landforms", root / "world.map", "--name", "b",
                           "--seed", 3, "--landforms", root / "world.map", "--sea", 0, "--name", "c")
        assert done.returncode == 0, done.stderr
        assert abs(share["a", "level", "-"]) < 60 and share["b", "level", "-"] == 0 and ("c", "level", "-") not in share, share
        # The viewer starts at 1-plates@29.3039493,27.9986572.
        assert share["a", "start", "29.30"] == 28, share

        # A part of a world: 60 by 40 degrees, and nothing is said of the rest.
        values = array("f", [100] * 24)
        (root / "part.map").write_bytes(b"ray-map 1\nsize 6 4\nfrom 0 0\nstep 10\nfields height\ndata\n" + values.tobytes())
        done, share = draw(root / "part.ppm", "--heights", root / "part.map", "--name", "a", "--heights", root / "part.map", "--climate", root / "world7.map", "--name", "b")
        assert done.returncode == 0, done.stderr
        assert abs(share["a", "known", "-"] - 100) < .1 and share["a", "group", "E"] == 0, share
        assert abs(share["b", "known", "-"] - 100 * 0.5 / 0.6428) < 1, share
        at = pixels(root / "part.ppm")
        assert at(40 + 200, 170 + 300) == (238, 238, 238), at(240, 470)

        save(root / "below.map", {"class": [-2] * 32}, 4, 8, 45)
        (root / "short.map").write_bytes((root / "world.map").read_bytes()[:-4])
        (root / "flat.scene").write_text(covers + "(land (seed 3))")
        (root / "gap.txt").write_text((root / "frost.txt").read_text().replace("class 9 Nd N 10 10 210 bare, by day\n", ""))
        (root / "color.txt").write_text("group F 200 0 400 frost\n")
        for words, message in (
            (["--heights", root / "short.map"], "ends before"),
            (["--heights", root / "none.map"], "cannot be opened"),
            (["--heights", root / "frost.map"], 'no field "height"'),
            (["--heights", root / "world.map", "--climate", root / "world.map"], 'no field "warmth"'),
            (["--heights", root / "world.map", "--climate", root / "frost.map", "--classes", root / "gap.txt"], "class 9 is not in"),
            (["--heights", root / "world.map", "--classes", root / "color.txt"], "does not fit"),
            (["--heights", root / "world.map", "--climate", root / "below.map"], "class below 0"),
            (["--scene", root / "flat.scene"], "has no planet"),
            (["--seed", "x"], "whole number"),
            (["--name", "x"], "needs a world before it"),
            (["--seed", 3, "--see", 4], "no option --see"),
            (["--seed", 3, "--sea", 4], "from 0 to 1"),
            (["--heights", root / "world.map", "--sea", .5], "brings its own sea"),
            (["--heights", root / "world.map", "--landforms", "plates"], "is for --seed"),
            (["--seed", 3, "--landforms", root / "none.map"], "cannot be opened"),
            (["--seed", 3, "--save", root / "no" / "folder.map"], "cannot be written"),
        ):
            done, _ = draw(root / "no.png", *words)
            assert done.returncode == 1 and message in done.stderr, (words, done.returncode, done.stderr)
        assert not (root / "no.png").exists()

    # The numbers of the table are those of the code, which the shares rely on.
    header = (ROOT / "src/parametric/land/climate.h").read_text()
    names = header.split("enum class Koppen : uint8_t {")[1].split("}")[0].replace(",", " ").split()
    table = [line.split() for line in (ROOT / "tools/worldmap/koppen.txt").read_text().splitlines() if line.startswith("class")]
    assert [(int(n), code, group) for _, n, code, group, *_ in table] == [(k, name, name[0]) for k, name in enumerate(names) if k], table


if __name__ == "__main__":
    main()
