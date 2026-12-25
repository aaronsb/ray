#!/usr/bin/env python3
"""Joining by names, limits, and the way into the generator. All stars here are made up.

    tools/sources/test.py [PATH/TO/system]
"""
import json, pathlib, random, subprocess, sys
from join import Join, VALUE_COLUMNS, key, write_system
from settle import HEAVIEST, settle

HERE = pathlib.Path(__file__).parent


def star(i, **more): return {**dict.fromkeys(("hip", "hd", "hr", "gl", "flam", "bayer", "con", "proper", "pmra", "pmdec"), ""), "id": str(i), "ra": "1", "dec": "10", "dist": "5", **more}


def planet(host, letter, **more):
    row = {**dict.fromkeys(("hip_name", "hd_name", "pl_controv_flag", "tran_flag"), ""), **{v + e: "" for v in VALUE_COLUMNS for e in ("", "err1", "err2", "lim", "_reflink")},
           "hostname": host, "pl_letter": letter, "pl_name": f"{host} {letter}", "sy_dist": "5", "sy_plx": "", "ra": "15", "dec": "10", "pl_bmassprov": "Mass", "st_mass": "0.5", "st_masslim": "0"}
    row.update({k: str(v) for k, v in more.items()})
    return row


PAPER = "<a refstr=X href=https://example.org/paper target=ref>Doe &amp; Mu&ntilde;oz 2020</a>"
STARS = [star(1, hip="101", hd="201", proper="Nera"), star(2, gl="Gl 900A", hip="102"), star(3, gl="Gl 900B"), star(4, bayer="Eps", con="Eri", flam="18"),
         star(5, hip="105"), star(6, hd="206"), star(7, hip="107"), star(8, hip="108", ra="7")]
PLANETS = [
    planet("HD 201", "b", hip_name="HIP 101", hd_name="HD 201", pl_orbper=3, pl_bmasse=2.5, pl_bmasseerr1=.5, pl_bmasseerr2=-.25, pl_bmasselim=0, pl_bmasse_reflink=PAPER, pl_orbsmax=.0323, pl_orbsmaxlim=0, pl_orbsmax_reflink=PAPER),
    planet("HD 201", "c", hip_name="HIP 101", hd_name="HD 201", pl_orbper=30, pl_bmasse=4, pl_bmasselim=0, pl_bmassprov="Msini", pl_bmasse_reflink=PAPER, pl_orbsmax=.15, pl_orbsmaxlim=0, pl_orbsmax_reflink=PAPER),
    planet("HD 201", "d", hip_name="HIP 101", hd_name="HD 201", pl_orbper=300, pl_bmasse=9, pl_bmasselim=0, pl_bmassprov="M-R relationship", pl_bmasse_reflink="<a>Calculated Value</a>", pl_rade=2, pl_radelim=1, pl_rade_reflink=PAPER, pl_orbsmax=.696, pl_orbsmaxlim=0, pl_orbsmax_reflink=PAPER),
    planet("GJ 900 B", "b"), planet("eps Eri", "b"), planet("Lonely-1", "b"),
    planet("Torn", "b", hip_name="HIP 105", hd_name="HD 206"),  # its names lead to two stars
    planet("HIP 107 B", "b", hip_name="HIP 107 B"),             # the entry may be the other star of the pair
    planet("Far", "b", hip_name="HIP 108"),                     # the name fits, but it stands elsewhere
    planet("Beside", "b"),                                      # at the very place of star 1, with no name in common
]
ABOUT = {"planets": {"name": "Archive", "edition": "today"}}
lines = lambda text: {b.get("id", "title"): b for b in map(json.loads, text.splitlines())}

# Names: one key however they are written, and none for what nobody shares.
assert key("GJ 667 C") == key("Gl 667C") == key("Gliese 667 C") != key("GJ 667 A")
assert key("alf2 Cen A") == ("Bayer", "alp2 cen", "A") and key("61 Vir") == ("Flamsteed", "61 vir", "") and key("Kepler-22") is None

join = Join(STARS, PLANETS)
assert {h: r["id"] for h, r in join.star.items()} == {"HD 201": "1", "GJ 900 B": "3", "eps Eri": "4"}
assert sorted(join.doubt) == ["Far", "HIP 107 B", "Torn"] and "2 stars" in join.doubt["Torn"], join.doubt
assert join.lonely == ["Beside", "Lonely-1"], "a place alone joins nothing"

# Every host is in one of the three groups, and a star in both lists stands once.
assert sorted([*join.star, *join.doubt, *join.lonely]) == sorted(join.hosts)
assert len({r["id"] for r in join.star.values()}) == len(join.star)
twice = Join(STARS, [*PLANETS, planet("Nera", "b", hip_name="HIP 101")])
assert "HD 201" in twice.doubt and "Nera" in twice.doubt, "two hosts must not share one star in silence"

# The order of both lists does not count.
for seed in range(20):
    a, b = STARS[:], PLANETS[:]
    random.Random(seed).shuffle(a), random.Random(seed + 99).shuffle(b)
    other = Join(a, b)
    assert other.doubt == join.doubt and other.star == join.star and all(write_system(h, other, ABOUT) == write_system(h, join, ABOUT) for h in join.hosts)

# The parallax goes before a distance that somebody made of it, and the others stay visible.
far = Join(STARS, [planet("HD 201", "b", hd_name="HD 201", sy_plx=400, sy_dist=6)])
assert far.distance("HD 201") == (2.5, "parallax") and far.others("HD 201") == {"stars": 5.0, "planets": 6.0}

# A limit is a limit, an error stays, and a guess of the archive is left out.
text = write_system("HD 201", join, ABOUT)
known = lines(text)
assert known["b"]["mass"] == {"value": 2.5, "origin": "stated", "unit": "earth", "error": [-.25, .5], "source": "Doe & Muñoz 2020", "at": "https://example.org/paper", "edition": "Archive, today"}
assert known["c"]["mass"]["value"] is None and known["c"]["mass"]["least"] == 4 and "origin" not in known["c"]["mass"]
assert "mass" not in known["d"] and known["d"]["radius"]["value"] is None and known["d"]["radius"]["most"] == 2 and "guess" in known["title"]["left out"][0]
assert "eccentricity" not in known["b"], "what is not known does not appear"

# The period goes before a path from another paper that contradicts it.
torn = Join(STARS, [planet("HD 201", "b", hd_name="HD 201", pl_orbper=3, pl_orbperlim=0, pl_orbsmax=.05, pl_orbsmaxlim=0)])
torn = lines(write_system("HD 201", torn, ABOUT))
assert "orbit" not in torn["b"] and torn["b"]["period"]["value"] == 3 and "contradicts" in torn["title"]["left out"][0]

# Two masses give the angle only if one paper states both. If the mass is but bounded, what the pull says counts.
both = lambda other, limit=0: lines(write_system("HD 201", Join(STARS, [planet("HD 201", "b", hd_name="HD 201", pl_orbper=3, pl_bmasse=4, pl_bmasselim=limit, pl_bmasse_reflink=PAPER,
    pl_masse=4, pl_masselim=limit, pl_masse_reflink=PAPER, pl_msinie=2, pl_msinielim=0, pl_msinie_reflink=other)]), ABOUT))["b"]
assert both(PAPER)["sine"] == .5 and both(PAPER)["mass"]["value"] == 4 and "sine" not in both("<a>Roe 2001</a>")
assert both(PAPER, -1)["mass"]["least"] == 2 and both(PAPER, -1)["mass"]["of"].startswith("mass times") and "sine" not in both(PAPER, -1)

# One angle for a system, and every least mass follows from it.
def system(*planets, **star): return [{"title": "Made up"}, {"id": "star", "mass": {"value": .5, "unit": "sun"}, **star}, *planets]
def world(i, days, **more): return {"id": i, "period": {"value": days, "unit": "day"}, **more}
def least(x): return {"value": None, "unit": "earth", "least": x, "of": "mass times the sine of the angle"}
def mass(x): return {"value": x, "unit": "earth", "origin": "stated"}
def result(lines, seed=1):
    title, bodies = settle(lines, seed)
    return title.get("line of sight", {}), {b["id"]: b for b in bodies}


pair = system(world("b", 5, mass=least(1)), world("c", 50, mass=least(3)))
factors = []
for seed in range(4000):
    says, by = result(pair, seed)
    b, c = by["b"]["mass"]["value"], by["c"]["mass"]["value"]
    assert b >= 1 and abs(c / b - 3) < 1e-4 and by["b"]["mass"]["how"] == "least mass, angle drawn" and by["b"]["mass"]["least"] == 1
    factors.append(b)
# With axes that point anywhere, half of all lie within 1.155 times the least mass, and 13 of 100 above twice.
factors.sort()
assert abs(factors[2000] - 1.155) < .01 and abs(sum(f > 2 for f in factors) / 4000 - .134) < .02, (factors[2000], sum(f > 2 for f in factors) / 4000)

# Where the angle is known it is not drawn.
says, by = result(system(world("b", 5, transits=True, mass=mass(2)), world("c", 50, mass=least(3))))
assert abs(by["c"]["mass"]["value"] - 3) < 1e-6 and "transit" in says["how"] and by["c"]["mass"]["how"] == "least mass, angle known"
says, by = result(system(world("b", 5, sine=.5, mass=mass(2)), world("c", 50, mass=least(3))))
assert abs(by["c"]["mass"]["value"] - 6) < 1e-4 and says["angle"] == 30
says, by = result(system(world("b", 5, transits=True, mass=mass(2)), world("c", 50, angle={"value": 40}, mass=least(3)), world("d", 500, mass=least(1))))
assert abs(by["c"]["mass"]["value"] - 3 / .6427876) < 1e-3 and by["d"]["mass"]["value"] == 1 and says["out of the plane"] == {"c": -50}, says

# The range ends where a planet would be none, or two would come too close.
for made, name in ((system(world("b", 500, mass=least(2000))), "no planet"), (system(world("b", 10, mass=least(2)), world("c", 11.5, mass=least(2))), "too close")):
    every = [result(made, seed) for seed in range(500)]
    assert name in every[0][0]["set by"] and max(by["b"]["mass"]["value"] for _, by in every) <= HEAVIEST
    if name == "too close":
        a, c = ((.5 * (d / 365.25) ** 2) ** (1 / 3) for d in (10, 11.5))
        hill = ((max(by["b"]["mass"]["value"] + by["c"]["mass"]["value"] for _, by in every)) / (3 * .5 * 332946)) ** (1 / 3) * (a + c) / 2
        assert (c - a) / hill > 2 * 3 ** .5 - 1e-6

# Other limits are drawn within, and say so.
for seed in range(200):
    _, by = result(system(world("b", 5, mass={"value": None, "most": 8}, eccentricity={"value": None, "most": .3}), age={"value": None, "least": 7}), seed)
    assert 0 < by["b"]["mass"]["value"] <= 8 and 0 <= by["b"]["eccentricity"]["value"] <= .3 and 7 <= by["star"]["age"]["value"] <= 13 and "at most" in by["b"]["mass"]["how"]

# A period without a mass gives the path.
_, by = result(system(world("b", 365.25, radius={"value": 1})))
assert abs(by["b"]["orbit"]["value"] - .5 ** (1 / 3)) < 1e-5 and "period" not in by["b"] and "from the period" in by["b"]["orbit"]["how"]

if len(sys.argv) > 1:
    run = lambda t, *seed: subprocess.run([sys.executable, HERE / "settle.py", sys.argv[1], *seed], input=t, capture_output=True, text=True)
    settled = run(text)
    assert settled.returncode == 0, settled.stderr
    full = lines(settled.stdout)
    assert full["b"]["mass"]["value"] == 2.5 and full["b"]["mass"]["source"] == "Doe & Muñoz 2020" and full["c"]["orbit"]["value"] == .15
    assert full["c"]["mass"]["value"] >= 4 and full["c"]["mass"]["how"].startswith("least mass") and full["d"]["radius"]["value"] <= 2 and full["d"]["mass"]["origin"] == "drawn"
    alone = run("".join(json.dumps(b) + "\n" for b in system(world("b", 365.25, radius={"value": 1, "unit": "earth"}))))
    assert alone.returncode == 0 and abs(lines(alone.stdout)["b"]["period"]["value"] - 365.25) < 1, alone.stderr
    for seed in "123":
        nameless = lines(run("".join(json.dumps(b) + "\n" for b in [{"id": "star"}, world("b", 9, radius={"value": 1, "unit": "earth"})]), seed).stdout)
        assert abs(nameless["b"]["period"]["value"] - 9) < .02, "a star without a mass gets the one that the generator draws"
    assert run(text).stdout == settled.stdout and run(text, "7").stdout != settled.stdout
    # A planet that would have been found is not there.
    for seed in range(30):
        by = lines(run(text, str(seed)).stdout)
        limit = min(2.5 * by["b"]["period"]["value"] ** (-1 / 3), 4 * by["c"]["period"]["value"] ** (-1 / 3), by["d"]["mass"]["value"] * by["d"]["period"]["value"] ** (-1 / 3) if "least" in by["d"]["mass"] else 9e9)
        assert all(b["id"] in "bcd" or b["period"]["value"] > 4000 or .785 * b["mass"]["value"] * b["period"]["value"] ** (-1 / 3) <= limit * 1.001 for i, b in by.items() if b.get("kind") == "planet"), seed
print("names, limits" + (" and the generator" if len(sys.argv) > 1 else "") + " as they should be")
