"""Checks the figure for light: its numbers, the files of the mappings, and the program that serves."""
import json
import subprocess
import sys
import tempfile
import time
from pathlib import Path

import numpy as np

import spectrum
from spectrum import Light, mappings, place, planck, texts

HERE = Path(__file__).resolve().parent


def refused(what, *words):
    try:
        what()
    except ValueError as e:
        assert all(word in str(e) for word in words), e
    else:
        raise AssertionError(f"nobody refuses it: {words}")


def test_numbers(folder):
    nm = np.arange(200, 4000, .5)
    assert abs(nm[planck(nm, 5772).argmax()] - 502) < 1, "the sun is brightest elsewhere"
    # Of all that a black body sends, 36.7 % lie between 400 and 700 nm at 5,772 K.
    wide = np.arange(50, 200000, 1.)
    part = planck(wide[(wide >= 400) & (wide < 700)], 5772).sum() / planck(wide, 5772).sum()
    assert abs(part - .367) < .004, part


def write(folder):
    value = lambda v, **more: {"value": v, "origin": "stated", **more}
    system = folder / "system.jsonl"
    system.write_text("\n".join(map(json.dumps, (
        {"title": "A test"}, {"id": "star", "kind": "star", "temperature": value(5772, unit="K")},
        {"id": "earth", "kind": "planet", "parent": "star", "light": value(1), "air": value("can stay")},
        {"id": "p2", "kind": "planet", "parent": "star", "light": value(.5), "air": value("can stay")},
        {"id": "p3", "kind": "planet", "parent": "star", "light": value(.1), "air": value("lost")},
        {"id": "p2.m1", "kind": "moon", "parent": "p2", "air": value("lost")}))) + "\n")
    return system


def test_air(folder):
    system = write(folder)
    assert [place(system, at).air for at in ("earth", "p2", "p3", None)] == ["earth", "", "none", "none"]
    assert place(system, "p2.m1").light == .5, "a moon has the light of its planet"
    refused(lambda: place(system, "p9"), "p9")
    said = lambda at: words(light(system, at))
    assert "air not known" in said("p2") and "ozone" not in said("p2") and "ozone" in said("earth") and "there is no air" in said("p3")


def light(system, at, chosen="eye", files=HERE / "mappings", drawn="eye", width=1280, exposure="eye", stops=0):
    return Light(place(system, at), texts(files), chosen, drawn, width).set(exposure, stops)


def words(figure):
    return " ".join(step[3] for step in figure.g.steps if step[0] == "text")


def test_shares(folder):
    system = write(folder)
    narrow, eye = light(system, "p2", "h-alpha").shares()[0::2]
    assert .05 < narrow < .16, narrow  # 1 nm of 2,200, near the peak
    assert abs(eye - light(system, "p2", width=960).shares()[-1]) < 1e-9, "the share hangs on the width of the picture"
    assert abs(eye - 39.3) < .3, eye


def test_mappings(folder):
    system = write(folder)
    found, faults = mappings(texts(HERE / "mappings"))
    assert [m.id for m in found] == ["eye", "h-alpha", "near-infrared", "titan", "vegetation"] and not faults
    assert [round(nm) for nm in found[2].pins[0].bands()] == [953, 856, 724]
    # What somebody writes: remarks behind words, several in one file, light and colors that the figure has no room for.
    own = folder / "own"
    own.mkdir()
    (own / "two.mapping").write_text('''; mine
(mapping eye "Eye" (range (from 380 780) (to 380 780))) ; all of it
(mapping heat "Heat; far (out)" ; a remark with a ( in it
  (band (at 10000) (width 2000) (to 610)) (band (at 2030) (width 0) (to 380)))''')
    both = {m.id: m for m in mappings(texts(own))[0]}
    assert [round(v) for v in (both["eye"].pins[0].first, both["eye"].pins[0].last, *both["eye"].pins[0].to)] == [400, 700, 400, 700]
    assert both["heat"].title == "Heat; far (out)" and [p.beyond for p in both["heat"].pins] == [True, False]
    drawn = light(system, "p2", "heat", own)
    assert "beyond" in words(drawn) and drawn.g.pixels()
    # A mapping that cannot be read takes no other along, and says why if somebody chooses it.
    for text, *why in (("(mapping bad \"A\")", "nothing"), ("(mapping bad \"A\" (band (at 850) (to 610)))", "width"), ("(mapping bad \"A\"", ") is missing"),
                       ("(mapping bad (range (from 900 800) (to 450 640)))", "shorter"), ("(mapping bad \"A\" (tone (at 850) (to 610)))", "tone"), ("(mapping bad (band))", "to")):
        (own / "bad.map").write_text(text)
        assert light(system, "p2", "heat", own)
        refused(lambda: light(system, "p2", "bad", own), "bad.map", *why)
    refused(lambda: light(system, "p2", "none", own), "none")
    # With many of them, the chosen one is still there to see.
    for k in range(30):
        (own / f"{k}.map").write_text(f"(mapping number-{k:02} (band (at 800) (width 10) (to 500)))")
    many = light(system, "p2", "number-29", own)
    assert "number-29" in [p["to"] for p in many.places] and " more" in words(many)


def test_places(folder):
    drawn = light(write(folder), "p2", "vegetation")
    where = drawn.map()
    assert {(p["what"], p["to"]) for p in where["places"]} == {("mapping", m.id) for m in drawn.mappings} | {("exposure", e) for e in spectrum.EXPOSURES} | {("stops", k) for k in range(-4, 5)}
    square, = (step for step in light(write(folder), "p2", stops=-2).g.steps if step[0] == "mark" and step[1] == "square")
    at, = (p for p in where["places"] if p["what"] == "stops" and p["to"] == -2)
    assert at["x"] < square[2] < at["x"] + at["width"], "the mark does not stand where a click would put it"
    for i, a in enumerate(where["places"]):
        assert 0 <= a["x"] and a["x"] + a["width"] <= where["width"] and 0 <= a["y"] and a["y"] + a["height"] <= where["height"], a
        for b in where["places"][i + 1:]:
            assert a["x"] + a["width"] <= b["x"] or b["x"] + b["width"] <= a["x"] or a["y"] + a["height"] <= b["y"] or b["y"] + b["height"] <= a["y"], ("two places for one click", a, b)
    assert "Ray draws what the eye sees." in words(drawn) and "Ray draws" not in words(light(write(folder), "p2"))
    assert "Ray draws titan." in words(light(write(folder), "p2", "vegetation", drawn="titan"))


def test_unseen_is_never_filled(folder):
    """Beyond what an eye sees, less than half of the pixels have a color, also where two patterns meet."""
    drawn = light(write(folder), "p2")
    pixels = np.asarray(drawn.g.pixels())[400:440]
    dark = np.array([7, 9, 13])
    for a, b in ((310, 390), (720, 900), (950, 1050), (1100, 1600)):
        part = pixels[:, drawn.lower(a):drawn.lower(b)]
        assert .1 < (abs(part.astype(int) - dark).max(-1) > 8).mean() < .5, (a, b)
    assert (abs(pixels[:, drawn.lower(430):drawn.lower(670)].astype(int) - dark).max(-1) > 8).all(), "the visible part has gaps"


def test_serve(folder):
    system = write(folder)
    lines = [[str(system), "--at", "p2", "--raw", str(folder / "a.raw"), "--map", str(folder / "a.json")], [str(system), "--mapping", "none", "--raw", str(folder / "b.raw")],
             [str(system), "--stops", "nan", "--raw", str(folder / "b.raw")], [str(system), "--mapping", "titan", "--draw", str(folder / "c"), "--mode", "dark"]]
    run = subprocess.run([sys.executable, str(HERE / "spectrum.py"), "--serve"], input="\n".join(map(json.dumps, lines)), capture_output=True, text=True, timeout=60)
    first, second, third, last = map(json.loads, run.stdout.splitlines())
    where = json.loads((folder / "a.json").read_text())
    assert "done" in first and (folder / "a.raw").stat().st_size == 4 * where["width"] * where["height"]
    assert "none" in second["error"] and "error" in third and "done" in last and (folder / "c-dark.png").exists()


def test_drag(folder):
    """While somebody drags along the stops, each picture is as if it were drawn alone. How long it takes is only told, since the computer may be busy."""
    system, name = write(folder), str(folder / "a")
    options = lambda stops: spectrum.arguments().parse_args([str(system), "--at", "p2", "--mapping", "near-infrared", "--raw", name, "--map", name + ".json", "--stops", str(stops)])
    times = []
    for k in range(12):
        begin = time.perf_counter()
        spectrum.draw(options(k / 4))
        times.append(1000 * (time.perf_counter() - begin))
    assert Path(name).read_bytes() == light(system, "p2", "near-infrared", stops=11 / 4).g.pixels().convert("RGBA").tobytes()
    system.write_text(system.read_text().replace("5772", "3300"))
    spectrum.draw(options(11 / 4))
    assert Path(name).read_bytes() == light(system, "p2", "near-infrared", stops=11 / 4).g.pixels().convert("RGBA").tobytes(), "another star does not show"
    print(f"first {times[0]:.0f} ms, then {sorted(times[2:])[5]:.0f} ms")


if __name__ == "__main__":
    for name, test in list(globals().items()):
        if name.startswith("test_"):
            with tempfile.TemporaryDirectory() as folder:
                test(Path(folder))
            print("passed", name)
