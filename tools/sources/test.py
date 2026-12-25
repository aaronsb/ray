#!/usr/bin/env python3
"""Joining by names, what a value is, and the way into the generator. All stars here are made up.

    tools/sources/test.py [PATH/TO/system]
"""
import json, math, random, subprocess, sys
from join import Join, VALUE_COLUMNS, key, write_system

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
assert "mass" not in known["c"] and known["c"]["least-mass"]["value"] == 4 and known["c"]["least-mass"]["origin"] == "stated"
assert "mass" not in known["d"] and known["d"]["radius"]["value"] is None and known["d"]["radius"]["most"] == 2 and "guess" in known["title"]["left out"][0]
assert "eccentricity" not in known["b"], "what is not known does not appear"

# The period goes before a path from another paper that contradicts it.
torn = Join(STARS, [planet("HD 201", "b", hd_name="HD 201", pl_orbper=3, pl_orbperlim=0, pl_orbsmax=.05, pl_orbsmaxlim=0)])
torn = lines(write_system("HD 201", torn, ABOUT))
assert "orbit" not in torn["b"] and torn["b"]["period"]["value"] == 3 and "contradicts" in torn["title"]["left out"][0]

# Two masses give the angle, so both stand only if one paper gives them. If the mass is but bounded, what the pull says counts.
both = lambda other, limit=0, **more: lines(write_system("HD 201", Join(STARS, [planet("HD 201", "b", hd_name="HD 201", pl_orbper=3, pl_bmasse=4, pl_bmasselim=limit, pl_bmasse_reflink=PAPER,
    pl_masse=4, pl_masselim=limit, pl_masse_reflink=PAPER, pl_msinie=2, pl_msinielim=0, pl_msinie_reflink=other, **more)]), ABOUT))["b"]
assert both(PAPER)["least-mass"]["value"] == 2 and both(PAPER)["mass"]["value"] == 4
assert "least-mass" not in both("<a>Roe 2001</a>") and both("<a>Roe 2001</a>")["mass"]["value"] == 4
assert both(PAPER, -1)["least-mass"]["value"] == 2 and "mass" not in both(PAPER, -1)

# The angle to our line of sight, folded to at most 90 degrees, and transits.
seen = both(PAPER, pl_orbincl=93, pl_orbinclerr1=2, pl_orbinclerr2=-1, pl_orbincllim=0, tran_flag=1)
assert seen["view"]["value"] == 87 and seen["view"]["error"] == [-2, 1] and seen["transits"]["value"] == "yes" and "transits" not in both(PAPER)

if len(sys.argv) > 1:
    # Through the generator: what is known stays, and one angle holds for all planets.
    def full(text, seed=None):
        bodies = [json.loads(l) for l in text.splitlines()]
        if seed is not None: bodies[1]["seed"] = seed
        return lines(subprocess.run([sys.argv[1], "-"], input="".join(json.dumps(b, ensure_ascii=False) + "\n" for b in bodies), capture_output=True, text=True, check=True).stdout)
    pull = {"pl_bmassprov": "Msini", "pl_bmasselim": 0, "pl_bmasse_reflink": PAPER}
    two = [planet("HD 201", "b", hd_name="HD 201", pl_orbper=5, pl_bmasse=1, **pull), planet("HD 201", "c", hd_name="HD 201", pl_orbper=50, pl_bmasse=3, **pull)]
    drawn, passing = (write_system("HD 201", Join(STARS, x), ABOUT) for x in (two, [{**two[0], "tran_flag": "1"}, two[1]]))
    factors = []
    for seed in range(40):
        by, edge, stated = full(drawn, seed), full(passing, seed), full(text, seed)
        b, c = by["b"]["mass"]["value"], by["c"]["mass"]["value"]
        assert b >= .9999 and math.isclose(c, 3 * b, rel_tol=1e-4) and by["b"]["least-mass"]["source"] == "Doe & Muñoz 2020"
        assert math.isclose(edge["c"]["mass"]["value"], 3, rel_tol=1e-4), "a transit tells the angle of all"
        assert stated["b"]["mass"]["value"] == 2.5 and stated["c"]["orbit"]["value"] == .15 and stated["c"]["mass"]["value"] >= 3.9999
        factors.append(b)
    assert max(factors) > 1.5 and len(set(factors)) == 40
    # Two stars do not share their dice.
    one, other = (full(write_system(h, Join(STARS, [planet(h, "b", pl_orbper=5, pl_bmasse=1, **pull)]), ABOUT)) for h in ("Alpha", "Omega"))
    assert one["b"]["mass"]["value"] != other["b"]["mass"]["value"]
print("names, values" + (" and the generator" if len(sys.argv) > 1 else "") + " as they should be")
