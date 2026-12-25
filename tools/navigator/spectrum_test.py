"""Checks the figure for light: its numbers, the files of the mappings, and the program that serves."""
import json
import subprocess
import sys
import tempfile
from pathlib import Path

import numpy as np

import spectrum
from spectrum import Light, Mapping, mappings, place, planck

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
    said = lambda at: " ".join(step[3] for step in light(system, at).g.steps if step[0] == "text")
    assert "air not known" in said("p2") and "ozone" not in said("p2") and "ozone" in said("earth") and "there is no air" in said("p3")


def light(system, at, chosen="human-eye", **more):
    said = {"exposure": "eye", "stops": 0, "drawn": "human-eye", "width": 1280} | more
    return Light(place(system, at), mappings(HERE / "mappings"), chosen, *said.values())


def test_shares(folder):
    system = write(folder)
    narrow, eye = light(system, "p2", "hydrogen-alpha").shares()[0::2]
    assert .05 < narrow < .16, narrow  # 1 nm of 2,200, near the peak
    assert abs(eye - light(system, "p2", width=960).shares()[-1]) < 1e-9, "the share hangs on the width of the picture"
    assert abs(eye - 39.3) < .3, eye


def test_mappings(folder):
    assert [m.id for m in mappings(HERE / "mappings")][0] == "human-eye"
    infrared = Mapping(HERE / "mappings" / "near-infrared.map")
    assert [round(nm) for nm in infrared.pins[0].bands()] == [953, 856, 724]
    for text, *words in (("(mapping a \"A\")", "nothing"), ("(mapping a \"A\" (band (at 850) (to 610)))", "width"), ("(mapping a \"A\"", ") is missing"),
                         ("(mapping a \"A\" (band (at 5000) (width 10) (to 610)))", "2500"), ("(mapping a \"A\" (tone (at 850) (to 610)))", "tone"), ("", "")):
        bad = folder / "bad.map"
        bad.write_text(text)
        refused(lambda: Mapping(bad), "bad.map", *words)


def test_places(folder):
    drawn = light(write(folder), "p2", "vegetation")
    where = drawn.map()
    assert {(p["what"], p["to"]) for p in where["places"]} == {("mapping", m.id) for m in drawn.mappings} | {("exposure", e) for e in spectrum.EXPOSURES} | {("stops", k) for k in range(-4, 5)}
    for i, a in enumerate(where["places"]):
        assert 0 <= a["x"] and a["x"] + a["width"] <= where["width"] and 0 <= a["y"] and a["y"] + a["height"] <= where["height"], a
        for b in where["places"][i + 1:]:
            assert a["x"] + a["width"] <= b["x"] or b["x"] + b["width"] <= a["x"] or a["y"] + a["height"] <= b["y"] or b["y"] + b["height"] <= a["y"], ("two places for one click", a, b)
    words = " ".join(step[3] for step in drawn.g.steps if step[0] == "text")
    assert "Ray draws what the eye sees." in words
    assert "Ray draws" not in " ".join(step[3] for step in light(write(folder), "p2").g.steps if step[0] == "text")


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


if __name__ == "__main__":
    for name, test in list(globals().items()):
        if name.startswith("test_"):
            with tempfile.TemporaryDirectory() as folder:
                test(Path(folder))
            print("passed", name)
