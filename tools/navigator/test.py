#!/usr/bin/env python3
"""Tests of the navigator. They need Pillow and NumPy, and no browser."""
import json
import math
import subprocess
import sys
import tempfile
import unittest
from collections import defaultdict
from pathlib import Path

import numpy as np
from PIL import Image, PngImagePlugin

import painters
import wells
from bodies import System
from painters import Figure
from scope import KINDS, OPEN, Scope, cuts, draw_body, draw_ring, hatch, kind_of, lean

HERE = Path(__file__).resolve().parent
KEPT = HERE.parent / "system/kept-190.jsonl"


def value(v, unit=None, origin="follows", **more):
    return {"value": v, **({"unit": unit} if unit else {}), "origin": origin, **more}


def body(id, kind, parent=None, radius=1., escape=11., orbit=1., tilt=20., day=20., year=300., **more):
    data = {"id": id, "kind": kind, "radius": value(radius, "earth"), "escape": value(escape, "km/s")}
    if parent:
        data |= {"parent": parent, "orbit": value(orbit, "au", "drawn"), "tilt": value(tilt, "degree", "drawn"),
                 "day": value(day, "hour"), "period": value(year, "day")}
    return data | more


def system(*bodies, name="", **about):
    return System([json.dumps(b) for b in (*([about] if about else []), *bodies)], name)


def kept():
    return System.read(KEPT)


def small():
    """One body with four around it, each of another kind."""
    return system(body("s", "star", radius=100, escape=600, **{"class": value("G")}),
                  body("a", "planet", "s", orbit=.5, day=24 * 100, year=100, tilt=0, **{"class": value("rock"), "air": value("lost")}),
                  body("b", "planet", "s", orbit=1, **{"class": value("rock"), "air": value("can stay")}),
                  body("c", "planet", "s", orbit=2, radius=3, **{"class": value("hulled"), "air": value("hydrogen")}),
                  body("d", "planet", "s", orbit=30, radius=11, escape=60, tilt=120, **{"class": value("giant"), "air": value("hydrogen")}),
                  body("d.m1", "moon", "d", orbit=.003, radius=.3, escape=2, **{"class": value("ice and rock"), "air": value("lost")}))


def ring(id, parent, inner, outer, unit="km", through=None, **more):
    return {"id": id, "kind": "ring", "parent": parent, "inner": value(inner, unit, "stated"), "outer": value(outer, unit, "stated"),
            "class": value("ice and rock"), **({} if through is None else {"lets-through": value(through)}), **more}


def ringed(*rings, tilt=30, at=None, ids="abc"):
    """Bodies of 10,000 km around a star, with rings at the middle one."""
    bodies = [body(id, "planet", "s", radius=10000 / 6371, orbit=i + 1, tilt=tilt, **{"class": value("giant")}) for i, id in enumerate(ids)]
    return Scope(system(body("s", "star", radius=100), *bodies, *rings), at)


def texts(figure):
    return [step[3] for step in figure.steps if step[0] == "text"]


class Reading(unittest.TestCase):
    def test_origins_differ_in_signs_and_not_only_in_color(self):
        b = system(body("a", "planet", "s", mass=value(1, "earth", "stated"), gravity=value(9.8, "m/s2"),
                        light=None, water={"value": None, "none": "it has no air"}, balance=value(255, "K", note="beyond its range"))).bodies[0]
        self.assertEqual([b.says(q) for q in ("mass", "gravity", "tilt", "light", "water", "warmth", "balance")],
                         ["5.97e24", "=9.80", "*20", "not stated", "-", "-", "=255?"])

    def test_limits_are_no_values(self):
        b = system(body("a", "planet", mass=value(None, "earth", least=2.), light=value(None, "earth", most=3.),
                        gravity=value(12, "m/s2"))).bodies[0]
        self.assertEqual([b.says(q) for q in ("mass", "light", "gravity")], [">1.19e25", "<3.00", "=12.0"])
        self.assertEqual((b.get("mass"), b.get("light"), b.get("gravity")), (None, None, 12))
        said = wells.table(System([json.dumps(body("a", "planet", mass=value(None, "earth", least=2.)))])).splitlines()[-1]
        self.assertIn("only this limit is given", said)
        self.assertNotIn("least mass", said)

    def test_a_mass_from_a_least_mass_has_a_sign_of_its_own(self):
        found = body("b", "planet", mass=value(2, "earth")) | {"least-mass": value(1.5, "earth", "stated")}
        weighed = body("c", "planet", mass=value(2, "earth", "stated")) | {"least-mass": value(1.5, "earth", "stated")}
        given = system(found, weighed)
        self.assertEqual([b.says("mass") for b in given.bodies], ["^1.19e25", "1.19e25"])
        self.assertIn("^ from a least mass that is given", wells.table(given))
        self.assertFalse(any("least mass" in t for t in texts(Scope(given).g)))  # that table has no masses

    def test_the_makers_of_the_data_are_named(self):
        given = system(body("a", "planet"), sources=[{"name": "A list", "credit": "Lists by A."}, {"name": "B"}], title="x")
        self.assertEqual(given.credits(), ["Lists by A.", "B"])
        for figure in (Scope(given).g, wells.one_row(given)):
            self.assertLessEqual({"Data: Lists by A.", "Data: B"}, set(texts(figure)))
        long = system(body("a", "planet"), sources="many words " * 60)
        self.assertGreater(sum("many words" in t for t in texts(Scope(long).g)), 2)

    def test_wrong_lines_say_where_and_why(self):
        for line, why in (('{"id":"a"}', "no 'kind'"), ('{"id":"a","kind":"planet","mass":{"value":1,"unit":"pound","origin":"drawn"}}', "pound"),
                          ('{"id":"a","kind":"planet","mass":{"value":"big","unit":"earth","origin":"drawn"}}', "no number"),
                          ('{"id":"a","kind":"planet","mass":{"value":1,"unit":"earth","origin":"guessed"}}', "guessed"), ("{", "line 1")):
            with self.assertRaisesRegex(ValueError, why):
                System([line])
        with self.assertRaisesRegex(ValueError, "two bodies"):
            system(body("a", "planet"), body("a", "planet"))

    def test_a_file_can_neither_steer_the_terminal_nor_leave_the_folder_of_pictures(self):
        given = system(body("a", "planet", name="A\x1b[2J\u202eB", **{"class": value("rock\x07")}), title="T\x1b]0;x\x07")
        self.assertEqual((given.bodies[0].name, given.title), ("A\ufffd[2J\ufffdB", "T\ufffd]0;x\ufffd"))
        self.assertTrue(all(line.isprintable() for line in wells.table(given).splitlines()))
        for id in ("../a", "/etc/a", "", "a\nb", 7):
            with self.assertRaisesRegex(ValueError, "no id"):
                system(body(id, "planet"))

    def test_titles(self):
        star = body("star", "star", seed=7)
        self.assertEqual(system(star).title, "Seed 7")
        self.assertEqual(system(star, name="mine").title, "mine")
        self.assertEqual(system(star, kept="2026-12-25").title, "Seed 7, kept 2026-12-25")
        self.assertEqual(system(star, title="Home", kept="2026-12-25").title, "Home")


class OneFigure(unittest.TestCase):
    def test_majors_stand_from_the_inside_out_and_minors_below_them(self):
        scope = Scope(kept())
        spots = {p["body"]: p for p in scope.places if p["what"] == "body"}
        majors = ["p9", "p13", "p5", "p1", "p2", "p12", "p6", "p3", "p4", "p8"]
        self.assertEqual(sorted(majors, key=lambda b: spots[b]["x"] + spots[b]["width"] / 2), majors)
        self.assertEqual(sorted(("p4.m1", "p4.m2", "p4.m3"), key=lambda b: spots[b]["y"]), ["p4.m1", "p4.m3", "p4.m2"])

    def test_a_square_stands_below_each_body_of_the_line(self):
        scope, middles = Scope(kept()), defaultdict(dict)
        for p in scope.places:
            if p["what"] in ("body", "plate"):
                middles[p["what"]][p["body"]] = p["x"] + p["width"] / 2
        self.assertEqual(len(middles["plate"]), 11)
        for id, x in middles["plate"].items():
            self.assertLess(abs(x - middles["body"][id]), 2)

    def test_the_scale_is_true_between_its_cuts(self):
        system = kept()
        scope = Scope(system)
        dots = [step[2] for step in scope.g.steps if step[0] == "mark" and step[1] == "dot"]
        far = [b.get("distance") for b in scope.majors]
        ratios = [(dots[i + 1] - dots[i]) / (far[i + 1] - far[i]) for i in range(7)]
        self.assertLess(max(ratios) / min(ratios), 1.001)
        self.assertIn("3.09 au", texts(scope.g))
        self.assertIn("13.9 au", texts(scope.g))

    def test_only_gaps_that_squeeze_the_rest_are_cut(self):
        self.assertEqual(cuts([1, 2, 3, 4, 40]), [4])
        self.assertEqual(cuts([1, 2, 3, 4]), [])
        self.assertEqual(cuts([331, 408, 1196]), [])
        self.assertEqual(cuts([5]), [])

    def test_sizes_keep_the_relation_that_the_figure_states(self):
        scope = Scope(kept())
        big, little = (next(b for b in scope.majors if b.id == id) for id in ("p4", "p12"))
        self.assertAlmostEqual(scope.size(big) / scope.size(little), (big.get("radius") / little.get("radius")) ** .4)
        self.assertTrue(any("ten times as large is drawn 2.5 times as large" in t for t in texts(scope.g)))

    def test_any_body_can_stand_at_the_left(self):
        scope = Scope(kept(), "p4")
        self.assertEqual([b.id for b in scope.majors], ["p4.m1", "p4.m3", "p4.m2"])
        self.assertEqual([p["body"] for p in scope.places if p["what"] == "breadcrumb"], ["star", "p4"])
        self.assertFalse([t for t in texts(Scope(kept(), "p12").g) if t.startswith("Nothing")])  # one sees that nothing circles it
        with self.assertRaisesRegex(ValueError, "p99"):
            Scope(kept(), "p99")

    def test_a_diamond_beside_the_root_leads_up(self):
        def up(scope):
            return [p for p in scope.places if p["what"] == "up"]
        self.assertEqual(up(Scope(kept())), [])  # the star circles nothing here
        for at, parent in (("p4", "star"), ("p12", "star"), ("p4.m1", "p4")):
            scope = Scope(kept(), at)
            (sign,), (root,) = up(scope), [p for p in scope.places if p["what"] == "body" and p["body"] == at]
            self.assertEqual(sign["body"], parent)
            self.assertLess(sign["x"] + sign["width"] / 2, root["x"])
            self.assertGreaterEqual(min(sign["width"], sign["height"]), 30)  # easy to hit
            middle = root["y"] + root["height"] / 2
            self.assertTrue(sign["y"] < middle < sign["y"] + sign["height"])

    def test_the_bands_of_a_giant_are_seen_as_its_rings_are(self):
        """The same eye looks at both, so the equator is the front half of a ring that touches the ground."""
        def lines(draw):
            g = Figure(100, 100)
            draw(g)
            return [step[1] for step in g.steps if step[0] == "path" and step[2] == "giant"]

        for tilt in (0, 27, 90, 120, 180):
            both = system(body("p", "planet", "s", tilt=tilt, **{"class": value("giant")}),
                                  ring("p.r", "p", 6371, 6371 * 1.01))
            planet, = both.bodies
            g = Figure(100, 100)
            draw_ring(g, both.rings[0], planet, 50, 50, 40, front=True)
            equator, = [step[1] for step in g.steps if step[0] == "path"]
            bands = lines(lambda g: draw_body(g, planet, 50, 50, 40))[1:]  # the first one is the edge
            self.assertEqual(len(bands), 5)
            self.assertLess(np.abs(np.array(bands[2])[::4] - np.array(equator)[::5]).max(), .3)
            c, s = math.cos(lean(planet)), math.sin(lean(planet))
            for line, up in zip(bands, (-.72, -.36, 0, .36, .72)):
                there = (np.array(line) - 50) / 40
                self.assertLessEqual(np.hypot(*there.T).max(), 1 + 1e-9)
                # Back from the picture to the ball: each point has the height of its circle, and faces the eye.
                along, rise = there @ (c, s), there @ (s, -c)
                near = np.sqrt(np.maximum(0, 1 - along ** 2 - rise ** 2))
                np.testing.assert_allclose(rise * math.sqrt(1 - OPEN ** 2) + near * OPEN, up, atol=1e-6)
        small = system(body("p", "planet", "s", **{"class": value("giant")})).bodies[0]
        self.assertEqual(len(lines(lambda g: draw_body(g, small, 50, 50, 10))), 1 + 3)

    def test_every_kind_has_a_hatching_of_its_own(self):
        drawn = {}
        for kind in KINDS:
            if kind not in ("air", "none"):  # rock that keeps air has the hatching of rock, and a ring
                g = Figure(80, 80)
                hatch(g, 40, 40, 20, kind)
                drawn[kind] = np.asarray(g.pixels()).max(-1) > 60
        kinds = list(drawn)
        for i, a in enumerate(kinds):
            for b in kinds[:i]:
                self.assertGreater((drawn[a] != drawn[b]).sum(), 60, (a, b))
        self.assertEqual([kind_of(b) for b in small().bodies], ["star", "rock", "air", "hull", "giant", "ice"])

    def test_what_is_made_up_among_known_bodies_is_dashed(self):
        def dashed(*bodies):
            scope = Scope(system(body("s", "star", radius=100), *bodies))
            circles = [step for step in scope.g.steps if step[0] == "path" and len(step[1]) == 81 and step[4]]
            return [bool(step[3]) for step in circles[1:1 + len(bodies)]], "not known, made up" in texts(scope.g)
        known = body("b", "planet", "s", orbit=1) | {"period": value(300, "day", "stated")}
        partly = body("c", "planet", "s", orbit=2) | {"radius": value(1, "earth", "stated")}
        drawn, moon = body("p1", "planet", "s", orbit=3), body("p2", "planet", "s", orbit=4)
        self.assertEqual(dashed(known, partly, drawn, moon), ([False, False, True, True], True))
        self.assertEqual(dashed(drawn, moon), ([False, False], False))
        self.assertEqual(dashed(partly, drawn), ([False, False], False))  # one stated value for tuning makes no real system

    def test_signs_for_turning(self):
        def strokes(tilt, day):
            scope = Scope(system(body("s", "star", radius=100), body("a", "planet", "s", tilt=tilt, day=day, year=100)))
            x, y = scope.xs[0], next(p["y"] + p["height"] / 2 for p in scope.places if p["what"] == "body" and p["body"] == "a")
            return [[(px - x, py - y) for px, py in step[1]] for step in scope.g.steps
                    if step[0] == "path" and len(step[1]) == 2 and step[2] == "ink" and all(math.dist(p, (x, y)) < 45 for p in step[1])]
        upright, over = strokes(0, 20), strokes(180, 20)
        self.assertGreater(upright[2][1][0], upright[2][0][0])  # the near side moves to the right
        self.assertLess(over[2][1][0], over[2][0][0])           # and to the left with the axis upside down
        self.assertTrue(all(x < 0 for stroke in strokes(0, 2400) for x, _ in stroke))  # one sign, toward what it circles

    def test_pictures_fill_their_squares_and_a_guess_shows(self):
        with tempfile.TemporaryDirectory() as folder:
            Image.new("RGBA", (64, 64), (1, 200, 3, 255)).save(f"{folder}/p6.png")
            guess = PngImagePlugin.PngInfo()
            guess.add_text("guessed", "warmth from air, water\x1b")
            Image.new("RGBA", (64, 64), (0, 0, 0, 0)).save(f"{folder}/p3.png", pnginfo=guess)
            scope = Scope(kept(), plates=folder)
        plates = {p["body"]: p for p in scope.places if p["what"] == "plate"}
        green = np.argwhere((np.asarray(scope.g.pixels()) == (1, 200, 3)).all(-1))
        self.assertEqual(len(green), plates["p6"]["width"] * plates["p6"]["height"])
        self.assertEqual([p["file"] for p in plates.values() if p["drawn"]], ["p6.png", "p3.png"])
        self.assertEqual({id for id, p in plates.items() if "guessed" in p}, {"p3"})
        self.assertTrue(any(t.endswith("Guessed there: warmth from air, water.") for t in texts(scope.g)))

    def test_room_for_a_ball_that_turns(self):
        def places(at, atlas=None, system=None, width=1280):
            return {p["what"]: p for p in Scope(system or kept(), at, width=width, turning=True, atlas=atlas).map()["places"] if "of" in p}

        for width in (960, 1280, 2200):
            for at, atlas in (("p12", None), ("p12", False), ("p4", None), ("p4", True), ("p1", None)):
                found = places(at, atlas, width=width)
                scope = Scope(kept(), at, width=width, turning=True, atlas=atlas)
                self.assertEqual("atlas" in found, at != "p4" if atlas is None else atlas)
                self.assertEqual(found["drawer"]["open"], "atlas" in found)
                self.assertEqual(found["drawer"]["others"], at == "p4")
                # The ball, the map, its handle and the others stand beside each other.
                row = [found[w] for w in ("globe", "atlas", "drawer") if w in found]
                for a, b in zip(row, row[1:]):
                    self.assertLessEqual(a["x"] + a["width"], b["x"] + 1, (width, at, atlas))
                last = row[-1]["x"] + row[-1]["width"]
                self.assertLessEqual(last, min([x - scope.size(b) for b, x in zip(scope.majors, scope.xs)] + [width]), (width, at, atlas))
                self.assertEqual(found["globe"]["width"], found["globe"]["height"])
                if "atlas" in found:
                    self.assertAlmostEqual(found["atlas"]["height"] / found["atlas"]["width"], .4867, delta=.01)
                # Wherever regions show, there is room for the words on what they are based on.
                self.assertEqual("legend" in found, "atlas" in found or at == "p12")
        # Nothing is drawn where the window draws, and a star stays as it is.
        self.assertFalse([s for s in Scope(kept(), "p12", turning=True).g.steps if s[0] == "path" and s[4] == "air tint" and max(y for _, y in s[1]) < 400])
        self.assertNotIn("globe", places("star"))

    def test_values_that_stand_beside_the_figure(self):
        alone, beside = (texts(Scope(kept(), "p12", valued=v).g) for v in (False, True))
        self.assertIn("radius, km", alone)
        self.assertNotIn("radius, km", beside)
        self.assertIn("p12", beside)
        # Several bodies are compared by them.
        self.assertEqual(*(texts(Scope(kept(), "p4", valued=v).g) for v in (False, True)))

    def test_a_larger_picture_and_its_map(self):
        scope = Scope(kept())
        plain, made = np.array(scope.g.pixels()), scope.map()
        for size in painters.SIZES:
            picture, larger = np.array(scope.g.pixels(size)), painters.larger(made, size)
            self.assertEqual(picture.shape[:2], (larger["height"], larger["width"]))
            for before, place in zip(made["places"], larger["places"]):  # what one clicks on is where the map says
                x, y = place["x"] + place["width"] / 2, place["y"] + place["height"] / 2
                self.assertAlmostEqual(x, (before["x"] + before["width"] / 2) * size, delta=.02)
                self.assertLessEqual(place["x"] + place["width"], larger["width"] + 1)
                box = picture[int(place["y"]):int(y * 2 - place["y"]) + 1, int(place["x"]):int(x * 2 - place["x"]) + 1]
                self.assertTrue((box != picture[0, 0]).any(), (size, place))
        # The letters: with whole sizes each of their pixels is a square, and in between as much is covered.
        letters = painters.word("Seed 190", 1)[0].size
        self.assertEqual(painters.word("Seed 190", 2)[0].size, 4 * letters)
        for quarters in (5, 6, 7):
            self.assertAlmostEqual(painters.smooth("Seed 190", quarters).sum(), letters * (quarters / 4) ** 2, places=2)
        self.assertTrue((np.array(scope.g.pixels()) == plain).all())

    def test_the_map_knows_every_pixel_of_the_accent(self):
        orange = tuple(int(painters.DARK["accent"][i:i + 2], 16) for i in (1, 3, 5))
        for scope in (Scope(kept()), Scope(kept(), "p4.m1")):
            picture = np.array(scope.g.pixels().convert("RGB"))
            self.assertTrue((picture == orange).all(axis=2).any())
            for left, top, right, bottom in scope.map()["accents"]:
                picture[top:bottom + 1, left:right + 1] = 0
            self.assertFalse((picture == orange).all(axis=2).any())
            for size in (1.25, 2):
                picture = np.array(scope.g.pixels(size))
                for left, top, right, bottom in painters.larger(scope.map(), size)["accents"]:
                    picture[top:bottom + 1, left:right + 1] = 0
                self.assertFalse((picture == orange).all(axis=2).any())

    def test_the_number_of_bodies_behind_stands_beside_the_cuts(self):
        for width in range(960, 1240, 20):
            scope = Scope(kept(), width=width)
            words = {t: (x, anchor) for kind, *step in scope.g.steps if kind == "text" for x, _, t, anchor, *_ in [step] if t.endswith(" more") or t == "cut"}
            more = next((t for t in words if t.endswith(" more")), None)
            if more:
                end = words[more][0]
                for kind, *step in scope.g.steps:
                    if kind == "text" and step[2] == "cut":
                        self.assertFalse(step[0] - 12 < end and end - Figure.wide(more) < step[0] + 12, (width, step[0], end))

    def test_every_place_on_the_map_can_be_hit(self):
        for scope in (Scope(kept()), Scope(kept(), "p4"), Scope(small()), Scope(small(), above=True), Scope(kept(), width=960), Scope(kept(), width=2560)):
            made, ids = scope.map(), {b.id for b in scope.system.bodies}
            for place in made["places"]:
                x, y = place["x"] + place["width"] // 2, place["y"] + place["height"] // 2
                on_top = [p for p in made["places"] if p["x"] <= x < p["x"] + p["width"] and p["y"] <= y < p["y"] + p["height"]][-1]
                self.assertIs(on_top, place)
                if place["what"] != "edge":
                    self.assertIn(place.get("body", place.get("before")), ids)
                self.assertLessEqual(place["x"] + place["width"], made["width"])
                self.assertLessEqual(place["y"] + place["height"], made["height"])

    def test_the_map_says_what_circles_what(self):
        made = Scope(kept(), "p4").map()
        self.assertEqual((made["at"], made["outward"]), ("p4", "star"))
        self.assertIsNone(Scope(kept()).map()["outward"])
        self.assertEqual({b["id"]: (b["parent"], b["around"]) for b in made["bodies"]},
                         {"star": (None, 10), "p4": ("star", 3), "p4.m1": ("p4", 0), "p4.m2": ("p4", 0), "p4.m3": ("p4", 0)})

    def test_any_width(self):
        for width in (960, 1280, 2560):
            scope = Scope(kept(), width=width)
            self.assertEqual(scope.g.pixels().width, width)
            self.fits(scope, width)
        real = kept()  # with every sign that the legend can have
        for b in real.bodies:
            b.made_up, b.placed = b.id != "p9", b.id == "p9"
        real.bodies[2].values["light"].sign, real.bodies[2].values["radius"].note = "<", "beyond"
        scope = Scope(real, width=960)
        self.assertLessEqual({"not known, made up", "distance cut out"}, set(texts(scope.g)))
        self.fits(scope, 960)
        with self.assertRaisesRegex(ValueError, "960"):
            Scope(kept(), width=500)

    def fits(self, scope, width):
        self.assertGreater(max(scope.xs), width - 180)
        inside = False  # what is cut at the edge of the strip may go beyond it
        for step in scope.g.steps:
            inside = step[1] is not None if step[0] == "only" else inside
            if step[0] != "text" or inside:
                continue
            _, x, _, text, anchor, *_ = step
            self.assertLessEqual(x + Figure.wide(text) * {"start": 1, "middle": .5, "end": 0}[anchor], width, text)

    def test_a_body_without_a_size_is_an_error_in_words(self):
        with self.assertRaisesRegex(ValueError, "b has no radius"):
            Scope(system(body("s", "star"), body("b", "planet", "s") | {"radius": None}))

    def test_the_figure_knows_no_planets(self):
        code = (HERE / "scope.py").read_text().split('"""', 2)[2]
        self.assertNotRegex(code, "planet|moon")


class Rings(unittest.TestCase):
    def arcs(self, scope):
        return [step for step in scope.g.steps if step[0] == "path" and len(step[1]) == 41 and step[2] in KINDS]

    def test_a_ring_leans_with_the_equator_and_is_true_in_radii(self):
        for tilt in (0, 30, 98, 177):
            scope = ringed(ring("b.ring", "b", 15000, 25000), tilt=tilt)
            x, radius = scope.xs[1], scope.size(scope.majors[1])
            arcs = self.arcs(scope)
            self.assertEqual(len(arcs), 4)  # two edges, half of each behind the body
            y = next(p["y"] + p["height"] / 2 for p in scope.places if p["what"] == "body" and p["body"] == "b")
            for arc, edge in zip(arcs, (1.5, 2.5, 1.5, 2.5)):
                (x0, y0), (x1, y1) = arc[1][0], arc[1][-1]
                self.assertAlmostEqual(math.dist((x0, y0), (x1, y1)) / 2, edge * radius, 5)
                self.assertAlmostEqual((x0 + x1) / 2, x, 0)
                self.assertAlmostEqual(math.degrees(math.atan2(y1 - y0, x1 - x0)) % 180, tilt % 180, 5)
            self.assertLess(arcs[0][1][20][1], y)     # the half behind lies above the middle,
            self.assertGreater(arcs[2][1][20][1], y)  # and the one before it below, whatever the tilt

    def test_the_body_lies_between_the_halves_of_its_ring(self):
        scope = ringed(ring("b.ring", "b", 15000, 25000))
        order = ["body" if len(step[1]) == 81 else "ring" for step in scope.g.steps if step[0] == "path" and step[4]
                 and step[4].endswith("tint") and abs(sum(x for x, _ in step[1]) / len(step[1]) - scope.xs[1]) < 30]
        self.assertEqual(order[:3], ["ring", "body", "ring"])

    def test_a_ring_meets_nothing_beside_it(self):
        for rings in ([ring("b.r", "b", 20000, 39000)], [ring(f"{id}.r", id, 20000, 39000) for id in "abcdefghi"]):
            scope = ringed(*rings, tilt=0, ids="abcdefghi")
            spans = [(x - scope.size(b) * scope.reach(b)[0], x + scope.size(b) * scope.reach(b)[0]) for b, x in zip(scope.majors, scope.xs)]
            for left, right in zip(spans, spans[1:]):
                self.assertGreater(right[0] - left[1], 10)
        self.assertGreaterEqual(min(x for arc in self.arcs(ringed(ring("b.r", "b", 20000, 39000), at="b")) for x, _ in arc[1]), 23.9)

    def test_ice_and_rock_and_thin_ones_look_different(self):
        def ways(**more):
            """The directions of the lines within reach of the body, 1 for down to the right."""
            scope = ringed(ring("b.r", "b", 15000, 25000, **more))
            lines = [s[1] for s in scope.g.steps if s[0] == "path" and len(s[1]) == 2 and s[2] in ("ice", "rock") and abs(s[1][0][0] - scope.xs[1]) < 120]
            return {way: sum((q[0] - p[0]) * (q[1] - p[1]) * way > 0 for p, q in lines) for way in (1, -1)}
        ice, rock, thin = ways(), ways(**{"class": value("rock")}), ways(through=.95)
        self.assertGreater(min(ice.values()), 5)
        self.assertEqual((rock[1], rock[-1] > 5), (0, True))
        self.assertEqual(thin, {1: 0, -1: 0})
        self.assertEqual(len(self.arcs(ringed(ring("b.r", "b", 20000, 20100)))), 2)  # one line where the edges are one

    def test_a_ring_is_a_body_for_a_click_and_none_in_the_rows(self):
        scope = ringed(ring("b.ring", "b", 15000, 25000), ring("b.far", "b", 60000, 90000), ring("belt", "s", 2.1, 3.3, "au"))
        made = scope.map()
        self.assertEqual([p["what"] for p in made["places"] if p.get("body") == "b.ring"], ["ring", "ring"])
        self.assertEqual(next(b for b in made["bodies"] if b["id"] == "b.ring"), {"id": "b.ring", "name": "b.ring", "kind": "ring", "parent": "b", "around": 0})
        for place in (p for p in made["places"] if p["what"] == "ring"):
            x, y = place["x"] + place["width"] // 2, place["y"] + place["height"] // 2
            self.assertIs([p for p in made["places"] if p["x"] <= x < p["x"] + p["width"] and p["y"] <= y < p["y"] + p["height"]][-1], place)
        said = texts(scope.g)
        self.assertIn("1.50-2.50", said)
        self.assertIn("Too wide to draw at this size: belt, 2.10 to 3.30 au, b.far, 60,000 to 90,000 km.", said)
        self.assertNotIn("b.ring", wells.table(scope.system))
        self.assertEqual([b.id for b in scope.majors], ["a", "b", "c"])

    def test_a_belt_is_dots_between_its_neighbors_and_no_column(self):
        """In its gap, whatever is hidden, or behind the last. It can be clicked, and steps back as others do."""
        def belt(id, inner, outer, **more):
            return ring(id, "s", inner, outer, "au") | {"kind": "belt"} | more

        planets = [body(id, "planet", "s", orbit=k + 1, **{"class": value("giant")}) for k, id in enumerate("abcd")]
        made = system(body("s", "star", radius=100), *planets, belt("inner", 2.2, 2.7, **{"class": value("rock", origin="follows")}), belt("outer", 5, 9))
        plain, scope = Scope(system(body("s", "star", radius=100), *planets)), Scope(made)
        spots = {p["body"]: p for p in scope.map()["places"] if p["what"] == "belt"}
        middle = {id: x for (b, x) in scope.seen for id in [b.id]}
        self.assertEqual(plain.xs, scope.xs)
        self.assertEqual(plain.scale, scope.scale)
        for id, low, high in (("inner", middle["b"], middle["c"]), ("outer", middle["d"], scope.right)):
            self.assertTrue(low < spots[id]["x"] and spots[id]["x"] + spots[id]["width"] <= high + 1, id)
        dots = [step[1] for step in scope.g.steps if step[0] == "path" and step[4] == "rock"]
        self.assertGreater(len(dots), 30)
        self.assertTrue(all(middle["b"] < x < middle["c"] for dot in dots for x, _ in dot))
        self.assertEqual({b["id"]: b["kind"] for b in scope.map()["bodies"]}["outer"], "belt")
        self.assertNotIn("outer", [b.id for b in scope.majors])
        there = Scope(made, "inner").map()
        self.assertEqual((there["at"], there["outward"]), ("inner", "s"))
        less = Scope(made, hide=("inner", "a"))
        self.assertEqual([p["body"] for p in less.map()["places"] if p["what"] == "belt"], ["outer"])
        self.assertEqual(less.hidden, 2)
        self.assertFalse([step for step in Scope(made, back=("inner",)).g.steps if step[0] == "path" and step[4] == "rock"])
        with self.assertRaisesRegex(ValueError, "belt"):
            system(body("s", "star", radius=100), belt("odd", 3, 2))
        # On a strip it moves with its neighbors, and shows only in the window.
        many = system(body("s", "star", radius=100), *(body(f"n{k}", "planet", "s", orbit=k + 1) for k in range(30)), belt("far", 20.2, 20.8))
        self.assertFalse([p for p in Scope(many).map()["places"] if p["what"] == "belt"])
        self.assertEqual(len([p for p in Scope(many, start=16).map()["places"] if p["what"] == "belt"]), 1)

    def test_each_edge_of_a_ring_has_its_own_origin(self):
        def row(inner, outer):
            made = ring("b.r", "b", 15000, 25000)
            made["inner"]["origin"], made["outer"]["origin"] = inner, outer
            return [t for t in texts(ringed(made).g) if "2.50" in t]
        self.assertEqual([row("drawn", "follows"), row("follows", "follows"), row("stated", "drawn")], [["*1.50-=2.50"], ["=1.50-2.50"], ["1.50-*2.50"]])

    def test_a_ring_is_shown_at_its_body(self):
        made = ringed(ring("b.ring", "b", 15000, 25000), at="b.ring").map()
        self.assertEqual((made["at"], made["outward"]), ("b.ring", "b"))
        self.assertEqual([p["body"] for p in made["places"] if p["what"] == "breadcrumb"], ["s", "b", "b.ring"])

    def test_wrong_rings_say_why(self):
        for wrong, why in ((ring("r", "b", 3, 2), "outside"), (ring("r", "q", 2, 3), "not there"), (ring("b", "b", 2, 3), "one id"),
                           (ring("r", "b", 2, 3, through=1.5), "share"), (ring("r", "b", None, 3), "inner"), (ring("r", None, 2, 3), "parent")):
            with self.assertRaisesRegex(ValueError, why):
                ringed(wrong)


def many(count=100, **options):
    """A planet with so many moons, the first ones close together and one of them large."""
    moons = [body(f"m{i}", "moon", "p", radius=9 if i == 60 else .05 + .3 * (i % 7 == 3), orbit=.001 * 1.05 ** i, day=20, year=30, **{"class": value(("rock", "ice and rock")[i % 2])})
             for i in range(count)]
    return Scope(system(body("p", "planet", radius=11, **{"class": value("giant")}), *moons), **options)


class Strip(unittest.TestCase):
    def spots(self, scope, what="body"):
        return {p["body"]: p["x"] + p["width"] / 2 for p in scope.places if p["what"] == what}

    def test_a_hundred_bodies_go_on_beyond_the_edge(self):
        made = many().map()
        self.assertAlmostEqual(many(start=3.503).start * 82, 287)  # whole pixels
        self.assertEqual({k: made["strip"][k] for k in ("from", "of", "column", "left", "right")}, {"from": 0, "of": 100, "column": 82, "left": 264, "right": 1256})
        self.assertEqual([(p["side"], p["count"]) for p in made["places"] if p["what"] == "edge"], [("behind", 88)])
        said = texts(many(start=40.6).g)
        self.assertIn("41 before", said)
        self.assertIn("47 more", said)
        self.assertEqual([p["side"] for p in many(start=1e9).places if p["what"] == "edge"], ["before"])
        self.assertIsNone(Scope(small()).map()["strip"])

    def test_everything_moves_as_one(self):
        """A drag by some pixels moves all that belongs to a body by as many."""
        one, two = many(start=30), many(start=30 + 25 / 82)
        for what in ("body", "plate", "name"):
            a, b = self.spots(one, what), self.spots(two, what)
            whole = [id for id in a if id in b and 330 < a[id] < 1150 and id != "p"]
            self.assertGreater(len(whole), 7)
            for id in whole:
                self.assertLessEqual(abs(a[id] - b[id] - 25), 1, (what, id))
            if what != "name":
                self.assertEqual(a["p"], b["p"])
        columns = {step[3]: step[1] for step in two.g.steps if step[0] == "text" and step[3] in self.spots(two)}
        self.assertTrue(all(abs(x - two.xs[int(id[1:])]) < .01 for id, x in columns.items() if id != "p"))

    def test_nothing_jumps_while_one_pans(self):
        views = [many(start=i / 4) for i in range(0, 352, 7)]
        self.assertEqual({(v.g.height, v.scale) for v in views}, {(views[0].g.height, views[0].scale)})
        lines = {next(p["y"] for p in v.places if p["what"] == "body" and p["body"] == "p") for v in views}
        self.assertEqual(len(lines), 1)

    def test_the_scale_stays_true_in_every_part(self):
        for start in (0, 7.3, 50, 88):
            scope = many(start=start)
            dots = [step[2] for step in scope.g.steps if step[0] == "mark" and step[1] == "dot"]
            seen = [b for b, x in zip(scope.majors, scope.xs) if 264 < x < 1256]
            self.assertEqual(len(dots), len(seen))
            ratios = [(dots[i + 1] - dots[i]) / (seen[i + 1].get("distance") - seen[i].get("distance")) for i in range(len(seen) - 1)]
            self.assertLess(max(ratios) / min(ratios), 1.001)
            self.assertTrue(263 < min(dots) < 400 and 1150 < max(dots) < 1256, dots)  # it holds the part in view and no more
            self.assertEqual(start > 0 and [p for p in scope.places if p["what"] == "torn"], [] if start else False)

    def test_only_what_shows_is_drawn(self):
        self.assertLess(len(many(1000, start=500).g.steps), 1.3 * len(many(30, start=10).g.steps))
        with tempfile.TemporaryDirectory() as folder:
            Path(folder, "m90.png").write_text("no picture")  # it would fail if anybody read it
            many(plates=folder)

    def test_the_strip_is_cut_at_its_edges(self):
        scope = many(start=20.3)
        kept = np.asarray(scope.g.pixels())
        page = tuple(kept[2, 2])
        self.assertTrue((kept[90:380, 1264:] == page).all())
        scope.g.steps = [s for s in scope.g.steps if s[0] != "only"]
        self.assertFalse((np.asarray(scope.g.pixels())[90:380, 1264:] == page).all())
        scope = many(start=20.3)
        self.assertEqual(scope.g.paper().count("<g clip-path"), scope.g.paper().count("</g>"))

    def test_places_in_a_strip_can_be_hit(self):
        for start in (0, 3.5, 40.2, 88):
            made = many(start=start).map()
            for place in made["places"]:
                x, y = place["x"] + place["width"] // 2, place["y"] + place["height"] // 2
                self.assertIs([p for p in made["places"] if p["x"] <= x < p["x"] + p["width"] and p["y"] <= y < p["y"] + p["height"]][-1], place)

    def test_what_does_not_match_closes_up_or_steps_back(self):
        without = {f"m{i}" for i in range(100) if i % 10}
        hidden = many(hide=without)
        self.assertEqual([b.id for b in hidden.majors], [f"m{i}" for i in range(0, 100, 10)])
        self.assertEqual((hidden.map()["hidden"], hidden.map()["strip"]), (90, None))
        self.assertIn("90 hidden, since they do not match.", texts(hidden.g))
        self.assertNotIn("p", many(back={"p", "m1"}).back)
        back = many(back=without)
        self.assertEqual(back.xs, many().xs)
        self.assertEqual({b["id"] for b in back.map()["bodies"] if not b.get("back")}, {"p", "m0", "m10"})
        pale = {step[3] for step in back.g.steps if step[0] == "text" and step[5] == "faint"}
        self.assertTrue({"m1", "m9"} <= pale and not {"m0", "m10", "p"} & pale)
        below = Scope(small(), hide={"d.m1"})
        self.assertEqual((below.hidden, below.minors["d"]), (1, []))
        self.assertEqual(Scope(small(), hide={"d"}).hidden, 2)


class Wells(unittest.TestCase):
    def test_from_the_deepest_to_the_smallest(self):
        system = kept()
        order = [b.id for b in system.by_well()]
        self.assertEqual(order[:5], ["star", "p4", "p6", "p9", "p12"])
        g = wells.one_row(system)
        spots = {step[3]: step[1] for step in g.steps if step[0] == "text" and step[3] in order and step[6] == "b"}
        self.assertEqual(sorted(spots, key=spots.get), order[:16])

    def test_every_value_fits_its_column(self):
        for system in (kept(), small()):
            for b in system.bodies:
                for what in b.values:
                    self.assertLess(Figure.wide(b.says(what)), (wells.RIGHT - 126) / wells.MOST, (b.id, what))

    def test_lines_between_rows_are_upright_where_nothing_changed(self):
        def slants(*systems):
            return [q[0] - p[0] for step in wells.several(systems).steps if step[0] == "path" and len(step[1]) == 2
                    for p, q in [step[1]] if abs(q[1] - p[1]) == 140]
        self.assertEqual(slants(small(), small()), [0] * 6)
        heavier = small()
        heavier.bodies[2].values["escape"].value *= 2
        self.assertEqual(sum(abs(s) > 1 for s in slants(small(), heavier)), 1)
        one, two = system(body("star", "star", seed=1), body("p1", "planet", "star")), system(body("star", "star", seed=2), body("p1", "planet", "star"))
        self.assertEqual(slants(one, two), [])  # another seed has other bodies, though they have the same names

    def test_what_came_and_went_is_named(self):
        fewer = small()
        del fewer.bodies[1]
        said = texts(wells.several([small(), fewer]))
        self.assertIn("gone since the row above: a.", said)

    def test_names_do_not_lie_on_each_other(self):
        widths = [40, 60, 30, 50]
        places = wells.spread([100, 101, 102, 400], widths, 1256)
        for i in range(3):
            self.assertGreaterEqual(places[i + 1] - places[i], (widths[i] + widths[i + 1]) / 2 + 7.99)
        self.assertAlmostEqual(places[3], 400)
        self.assertLessEqual(wells.spread([1250, 1251], [60, 60], 1256)[1] + 30, 1256)


class Program(unittest.TestCase):
    def run_it(self, *arguments, text=None):
        return subprocess.run([sys.executable, str(HERE / "navigator.py"), *arguments], input=text, capture_output=True, text=True, cwd="/")

    def test_a_table_in_a_pipe(self):
        done = self.run_it(text=KEPT.read_text())
        self.assertEqual((done.returncode, len(done.stdout.splitlines())), (0, 16 + 3))
        self.assertTrue(done.stdout.splitlines()[3].startswith("p4 "))
        cut = subprocess.run(f"'{sys.executable}' '{HERE}/navigator.py' '{KEPT}' | head -2", shell=True, capture_output=True, text=True)
        self.assertEqual(cut.stderr, "")

    def test_a_picture_with_its_map(self):
        with tempfile.TemporaryDirectory() as folder:
            done = self.run_it(str(KEPT), "--at", "p4", "--mode", "dark", "--draw", f"{folder}/a", "--map", f"{folder}/a.json")
            self.assertEqual((done.returncode, done.stderr), (0, ""))
            self.assertEqual(sorted(p.name for p in Path(folder).iterdir()), ["a-dark.png", "a.json"])
            made = json.loads(Path(folder, "a.json").read_text())
            with Image.open(f"{folder}/a-dark.png") as picture:
                self.assertEqual(picture.size, (made["width"], made["height"]))
            self.assertEqual(made["at"], "p4")

    def test_a_part_of_a_strip_with_a_filter(self):
        with tempfile.TemporaryDirectory() as folder:
            Path(folder, "back").write_text("p5\np1\n")
            Path(folder, "hide").write_text("p13\n")
            done = self.run_it(str(KEPT), "--from", "1.5", "--width", "960", "--back", f"{folder}/back", "--hide", f"{folder}/hide",
                               "--mode", "dark", "--draw", f"{folder}/a", "--map", f"{folder}/a.json")
            self.assertEqual((done.returncode, done.stderr), (0, ""))
            made = json.loads(Path(folder, "a.json").read_text())
            self.assertEqual((made["strip"]["of"], made["hidden"]), (9, 2))  # with its moon
            self.assertAlmostEqual(made["strip"]["from"], 9 - 672 / 82)  # no further than to the end

    def test_a_process_that_stays(self):
        with tempfile.TemporaryDirectory() as folder:
            data, name = Path(folder, "a.jsonl"), f"{folder}/a"
            data.write_text(KEPT.read_text())
            Path(folder, "directory").mkdir()
            server = subprocess.Popen([sys.executable, str(HERE / "navigator.py"), "--serve"], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                      stderr=subprocess.PIPE, text=True, cwd="/")

            def ask(*words, line=None):
                server.stdin.write((line or json.dumps(words)) + "\n")
                server.stdin.flush()
                return json.loads(server.stdout.readline())

            for wrong, why in (((str(data),), "needs --draw"), ((str(data), "--wrong", "--draw", name), "--wrong"), ((str(data), "--at", "p99", "--draw", name), "p99"),
                               ((str(data), "--width", "wide", "--draw", name), "wide"), (("--draw", name), "file here"), ((str(data), "--help"), "command line"),
                               (("/no/such", "--draw", name), "No such file"), ((str(data), "--from", "nan", "--draw", name), "number"),
                               ((str(data), "--raw", f"{folder}/directory"), "directory"), ((str(data), "--serve", "--draw", name), "--serve")):
                self.assertIn(why, ask(*wrong)["error"])
            for wrong in ("{", "7", "[7]", '"--draw"'):
                self.assertEqual(list(ask(line=wrong)), ["error"])
            self.assertEqual(ask(str(data), "--mode", "dark", "--draw", name, "--raw", f"{name}.raw", "--map", f"{name}.json"), {"done": name})
            made = json.loads(Path(f"{name}.json").read_text())
            with Image.open(f"{name}-dark.png") as picture:
                self.assertEqual(picture.convert("RGBA").tobytes(), Path(f"{name}.raw").read_bytes())
                self.assertEqual(picture.size, (made["width"], made["height"]))
            data.write_text("\n".join(l for l in KEPT.read_text().splitlines() if '"id":"p8"' not in l))
            self.assertEqual(ask(str(data), "--raw", f"{name}.raw", "--map", f"{name}.json"), {"done": f"{name}.raw"})
            self.assertNotIn("p8", {b["id"] for b in json.loads(Path(f"{name}.json").read_text())["bodies"]})
            self.assertEqual(sorted(p.name for p in Path(folder).iterdir()), ["a-dark.png", "a.json", "a.jsonl", "a.raw", "directory"])
            _, said = server.communicate(timeout=20)
            self.assertEqual((server.returncode, said), (0, ""))

    def test_faults_are_one_line(self):
        for arguments, text in ((["-"], '{"id":"a"}'), (["/no/such/file"], None), ([str(KEPT), "--at", "p99", "--draw", "/tmp/x"], None)):
            done = self.run_it(*arguments, text=text)
            self.assertEqual((done.returncode, len(done.stderr.splitlines())), (1, 1), done.stderr)


class Painters(unittest.TestCase):
    def test_the_letters_are_those_of_ray(self):
        original = HERE.parents[1] / "src/apps/ray/picture_text.h"
        if not original.exists():
            self.skipTest("this folder stands alone")
        self.assertEqual((HERE / "picture_text.h").read_text().split("\n", 1)[1], original.read_text())

    def test_what_is_kept_looks_as_if_drawn_anew(self):
        first = np.asarray(many(start=30).g.pixels())
        for kept in (painters.outline, painters.rows, painters.word, painters.scaled):
            kept.cache_clear()
        many(start=12.6).g.pixels()
        self.assertTrue((np.asarray(many(start=30).g.pixels()) == first).all())

    def test_text_stays_text(self):
        g = Figure(100, 40)
        g.text(5, 20, "<b>&\x1b")
        self.assertIn("&lt;b>&amp;", g.paper())
        self.assertEqual(painters.plain("σ ≤ 3°"), "? ? 3 deg")
        g.text(5, 30, "one   two")
        self.assertNotIn("  ", g.paper().split("one")[1])
        self.assertEqual(g.paper().split("one")[1].split("two")[0].count("\u00a0") + 1, 3)

    def test_a_line_that_turns_slowly_has_one_pixel_in_each_column(self):
        curve = [(10 + i, 50 + 5 * math.sin(i / 40)) for i in range(200)]
        columns = [x for x, _ in painters.cells(curve)]
        self.assertEqual(len(columns), len(set(columns)))


if __name__ == "__main__":
    unittest.main()
