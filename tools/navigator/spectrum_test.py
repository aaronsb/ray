"""Checks the figure for light: its numbers, what it says about the air, what can be clicked, and the program that serves."""
import json
import subprocess
import sys
import tempfile
import time
from pathlib import Path

import numpy as np

import spectrum
from spectrum import Light, Mapping, planck

HERE = Path(__file__).resolve().parent
EYE = {"name": "eye", "title": "Human eye", "own": False, "ranges": [{"from": [380, 700], "to": [380, 700]}], "bands": []}
INFRARED = {"name": "near-infrared", "title": "Near infrared", "own": False, "ranges": [{"from": [700, 1000], "to": [450, 640]}], "bands": []}
ALPHA = {"name": "h-alpha", "title": "Hydrogen alpha", "own": False, "ranges": [], "bands": [{"at": 656.28, "width": 1, "to": 610, "falloff": 0}]}
PLANTS = {"name": "vegetation", "title": "Vegetation", "own": True, "ranges": [],
          "bands": [{"at": 850, "width": 100, "to": 610, "falloff": 20}, {"at": 660, "width": 40, "to": 549, "falloff": 10}, {"at": 560, "width": 40, "to": 465, "falloff": 10}]}
ASKED = {"body": "p12", "light": .986, "mappings": [EYE, INFRARED, ALPHA, PLANTS]}


def light(**more):
    return Light(ASKED | more)


def words(figure):
    return " ".join(step[3] for step in figure.g.steps if step[0] == "text")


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


def test_air(folder):
    assert "air not known" in words(light()) and "ozone" not in words(light())
    assert "there is no air" in words(light(air="none"))
    said = words(light(air="earth"))
    assert "ozone" in said and "stands in for the air of p12" in said, said
    assert "stands in" not in words(light(air="earth", body="earth"))


def test_shares(folder):
    narrow, _, eye = light(mapping="h-alpha").shares()
    assert .05 < narrow < .16, narrow  # 1 nm of 2,200, near the peak
    assert abs(eye - light(width=960).shares()[-1]) < 1e-9, "the share hangs on the width of the picture"
    assert abs(eye - 39.3) < .3, eye


def test_mappings(folder):
    assert [round(nm) for nm in Mapping(INFRARED).pins[0].bands()] == [953, 856, 724]
    # Of a range, what the figure has room for. The colors stay with their light.
    eye, = Mapping({"name": "eye", "ranges": [{"from": [380, 780], "to": [380, 780]}]}).pins
    assert [round(v) for v in (eye.first, eye.last, *eye.to)] == [400, 700, 400, 700]
    turned, = Mapping({"name": "x", "ranges": [{"from": [100, 500], "to": [700, 500]}]}).pins
    assert [round(v) for v in (turned.first, turned.last, *turned.to)] == [300, 500, 600, 500]
    heat = {"name": "heat", "bands": [{"at": 10000, "width": 2000, "to": 610}, {"at": 2030, "width": 0, "to": 380}]}
    assert [p.beyond for p in Mapping(heat).pins] == [True, False]
    drawn = light(mapping="heat", mappings=[EYE, heat])
    assert "beyond" in words(drawn) and drawn.g.pixels()
    # One that makes no sense takes no other along, and says why if it is chosen.
    band = {"at": 850, "width": 100, "to": 610}
    for wrong, *why in (({"bands": []}, "nothing"), ({"bands": [{"at": 850, "to": 610}]}, "width"), ({"bands": [band | {"at": "red"}]}, "red"), ({"bands": [band | {"falloff": -1}]}, "falloff"),
                        ({"ranges": [{"from": [900, 800], "to": [450, 640]}]}, "shorter"), ({"ranges": [{"from": [800], "to": [450, 640]}]}, "mine")):
        both = [EYE, {"name": "mine"} | wrong]
        assert light(mappings=both)
        refused(lambda: light(mappings=both, mapping="mine"), "mine", *why)
    for wrong, *why in (({"mapping": "x"}, "x"), ({"kelvin": "hot"}, "kelvin"), ({"stops": 11}, "stops"), ({"exposure": "none"}, "exposure"), ({"colour": 1}, "colour")):
        refused(lambda: light(**wrong), *why)
    # With many of them, the chosen one is still there to see.
    many = light(mapping="number-29", mappings=[{"name": f"number-{k}", "bands": [band]} for k in range(30)])
    assert "number-29" in [p.get("to") for p in many.places] and " more" in words(many)


def test_places(folder):
    drawn = light(mapping="vegetation", exposure="camera", stops=-2.5)
    where = drawn.map()
    assert [(p["what"], p.get("to")) for p in where["places"] if p["what"] in ("mapping", "exposure")] == [("mapping", m["name"]) for m in ASKED["mappings"]] + [("exposure", e) for e in spectrum.EXPOSURES]
    scale, = (p for p in where["places"] if p["what"] == "stops")
    assert (scale["from"], scale["to"]) == (-10, 10)
    square, = (step for step in drawn.g.steps if step[0] == "mark" and step[1] == "square")
    assert abs(scale["x"] + scale["width"] * (-2.5 + 10) / 20 - square[2]) < 1, "the mark does not stand where a click would put it"
    pins = [p for p in where["places"] if p["what"] == "pin"]  # these may lie over each other
    where["places"] = [p for p in where["places"] if p["what"] != "pin"]
    for i, a in enumerate(where["places"] + pins):
        assert 0 <= a["x"] and a["x"] + a["width"] <= where["width"] and 0 <= a["y"] and a["y"] + a["height"] <= where["height"], a
        for b in where["places"][i + 1:] if a["what"] != "pin" else ():
            assert a["x"] + a["width"] <= b["x"] or b["x"] + b["width"] <= a["x"] or a["y"] + a["height"] <= b["y"] or b["y"] + b["height"] <= a["y"], ("two places for one click", a, b)
    assert "Ray draws what the eye sees." in words(drawn) and "Ray draws" not in words(light())


def test_pins(folder):
    """One can take hold of each part of a pin, however narrow it is, at the place where it is drawn."""
    band = lambda at, width, falloff, to: {"at": at, "width": width, "falloff": falloff, "to": to}
    drawn = light(mapping="mine", mappings=[{"name": "mine", "own": True, "unsaved": True, "ranges": [{"from": [1000, 1600], "to": [640, 450]}], "bands": [band(656.28, 1, 0, 610), band(850, 100, 20, 549)]}])
    where = drawn.map()
    screen, lower = where["scales"]
    nm = lambda scale, x: scale["from"] + (x - scale["x"]) / scale["width"] * (scale["to"] - scale["from"])
    places = [p for p in where["places"] if p["what"] == "pin"]

    def at(kind, number, part, side=1):
        """The middle of its place that no other one covers."""
        own, = (p for p in places if (p["kind"], p["number"], p["to"], p["side"]) == (kind, number, part, side))
        free = [x for x in range(own["x"], own["x"] + own["width"] + 1) for y in range(own["y"], own["y"] + own["height"] + 1)
                if [p for p in places if p["x"] <= x < p["x"] + p["width"] and p["y"] <= y < p["y"] + p["height"]][-1:] == [own]]
        assert free, (kind, number, part, side)
        return (min(free) + max(free) + 1) / 2

    for scale, kind, number, part, side, there in ((lower, "band", 1, "at", 1, 656.28), (lower, "band", 2, "at", 1, 850), (lower, "band", 2, "width", 1, 900), (lower, "band", 2, "width", -1, 800), (screen, "band", 2, "to", 1, 549),
                                                   (lower, "range", 1, "from 0", 1, 1000), (lower, "range", 1, "from 1", 1, 1600), (screen, "range", 1, "to 0", 1, 640), (screen, "range", 1, "to 1", 1, 450), (lower, "range", 1, "from", 1, 1300)):
        assert abs(nm(scale, at(kind, number, part, side)) - there) < 5, (kind, number, part, nm(scale, at(kind, number, part, side)))
    order = [at("band", 1, "falloff", -1), at("band", 1, "width", -1), at("band", 1, "at"), at("band", 1, "width"), at("band", 1, "falloff")]
    assert order == sorted(order) and min(np.diff(order)) >= 4, order
    does = lambda drawn, what: [p["to"] for p in drawn.places if p["what"] == what]
    assert does(drawn, "verb") == ["remove", "rename", "save", "copy"] and does(light(mapping="vegetation"), "verb") == ["remove", "rename", "copy"] and does(light(mapping="h-alpha"), "verb") == ["copy"]
    assert sorted(does(drawn, "do"))[2:] == ["drop band 1", "drop band 2", "drop range 1"] and all(w.split()[0] == "add" for w in does(light(mapping="h-alpha"), "do")), "the last one can be taken out"
    typed = [(p["kind"], p["number"], p["to"], p["says"]) for p in drawn.places if p["what"] == "number"]
    assert ("band", 1, "at", "656.28") in typed and ("range", 1, "from", "1,000-1,600") in typed and len(typed) == 10


def test_unseen_is_never_filled(folder):
    """Beyond what an eye sees, less than half of the pixels have a color, also where two patterns meet."""
    drawn = light()
    pixels = np.asarray(drawn.g.pixels())[400:440]
    dark = np.array([7, 9, 13])
    for a, b in ((310, 390), (720, 900), (950, 1050), (1100, 1600)):
        part = pixels[:, drawn.lower(a):drawn.lower(b)]
        assert .1 < (abs(part.astype(int) - dark).max(-1) > 8).mean() < .5, (a, b)
    assert (abs(pixels[:, drawn.lower(430):drawn.lower(670)].astype(int) - dark).max(-1) > 8).all(), "the visible part has gaps"


def test_serve(folder):
    lines = [ASKED | {"mapping": "vegetation", "raw": str(folder / "a"), "map": str(folder / "a.json")}, {"mapping": "none"}, [], {"stops": 2, "raw": str(folder / "b")}]
    run = subprocess.run([sys.executable, str(HERE / "spectrum.py"), "--serve"], input="\n".join(map(json.dumps, lines)) + "\n{\n", capture_output=True, text=True, timeout=60)
    first, second, third, fourth, last = map(json.loads, run.stdout.splitlines())
    where = json.loads((folder / "a.json").read_text())
    assert first == {"done": str(folder / "a")} and (folder / "a").stat().st_size == 4 * where["width"] * where["height"]
    assert "none" in second["error"] and "error" in third and "error" in last
    assert fourth == {"done": str(folder / "b")}, "a mistake is kept"
    same = Light(ASKED | {"mapping": "vegetation", "stops": 2}).g.pixels().convert("RGBA").tobytes()
    assert (folder / "b").read_bytes() == same, "what a line leaves out does not stay"


def test_speed(folder):
    """Somebody drags along the stops. It is only a warning, since the computer may be busy."""
    asked = ASKED | {"mapping": "near-infrared", "raw": str(folder / "a"), "map": str(folder / "b")}
    times = []
    for k in range(12):
        begin = time.perf_counter()
        spectrum.draw(asked | {"stops": k / 4})
        times.append(1000 * (time.perf_counter() - begin))
    print(f"first {times[0]:.0f} ms, then {sorted(times[2:])[5]:.0f} ms")


if __name__ == "__main__":
    for name, test in list(globals().items()):
        if name.startswith("test_"):
            with tempfile.TemporaryDirectory() as folder:
                test(Path(folder))
            print("passed", name)
