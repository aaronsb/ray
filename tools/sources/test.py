#!/usr/bin/env python3
"""Joining by names, limits, and the way into the generator. All stars here are made up.

    tools/sources/test.py [PATH/TO/system]
"""
import json, pathlib, random, subprocess, sys
from join import Join, VALUE_COLUMNS, key, write_system

HERE = pathlib.Path(__file__).parent


def star(i, **more): return {**dict.fromkeys(("hip", "hd", "hr", "gl", "flam", "bayer", "con", "proper", "pmra", "pmdec"), ""), "id": str(i), "ra": "1", "dec": "10", "dist": "5", **more}


def planet(host, letter, **more):
    row = {**dict.fromkeys(("hip_name", "hd_name", "pl_controv_flag"), ""), **{v + e: "" for v in VALUE_COLUMNS for e in ("", "err1", "err2", "lim", "_reflink")},
           "hostname": host, "pl_letter": letter, "pl_name": f"{host} {letter}", "sy_dist": "5", "sy_plx": "", "ra": "15", "dec": "10", "pl_bmassprov": "Mass", "st_mass": "0.5", "st_masslim": "0"}
    row.update({k: str(v) for k, v in more.items()})
    return row


PAPER = "<a refstr=X href=https://example.org/paper target=ref>Doe &amp; Mu&ntilde;oz 2020</a>"
STARS = [star(1, hip="101", hd="201", proper="Nera"), star(2, gl="Gl 900A", hip="102"), star(3, gl="Gl 900B"), star(4, bayer="Eps", con="Eri", flam="18"),
         star(5, hip="105"), star(6, hd="206"), star(7, hip="107"), star(8, hip="108", ra="7")]
PLANETS = [
    planet("HD 201", "b", hip_name="HIP 101", hd_name="HD 201", pl_orbper=3, pl_bmasse=2.5, pl_bmasseerr1=.5, pl_bmasseerr2=-.25, pl_bmasselim=0, pl_bmasse_reflink=PAPER, pl_orbsmax=.05, pl_orbsmaxlim=0, pl_orbsmax_reflink=PAPER),
    planet("HD 201", "c", hip_name="HIP 101", hd_name="HD 201", pl_orbper=30, pl_bmasse=4, pl_bmasselim=0, pl_bmassprov="Msini", pl_bmasse_reflink=PAPER, pl_orbsmax=.2, pl_orbsmaxlim=0, pl_orbsmax_reflink=PAPER),
    planet("HD 201", "d", hip_name="HIP 101", hd_name="HD 201", pl_orbper=300, pl_bmasse=9, pl_bmasselim=0, pl_bmassprov="M-R relationship", pl_bmasse_reflink="<a>Calculated Value</a>", pl_rade=2, pl_radelim=1, pl_rade_reflink=PAPER, pl_orbsmax=.9, pl_orbsmaxlim=0, pl_orbsmax_reflink=PAPER),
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

if len(sys.argv) > 1:
    settled = subprocess.run([sys.executable, HERE / "settle.py", sys.argv[1]], input=text, capture_output=True, text=True)
    assert settled.returncode == 0, settled.stderr
    full = lines(settled.stdout)
    assert full["b"]["mass"]["value"] == 2.5 and full["b"]["mass"]["origin"] == "stated" and full["c"]["orbit"]["value"] == .2
    assert 4 <= full["c"]["mass"]["value"] <= 16 and full["c"]["mass"]["origin"] == "drawn", "drawn within the limit, and said so"
    # By luck a first draw may fit one limit, but not these four.
    for least in (.2, 1, 8, 30):
        other = subprocess.run([sys.executable, HERE / "settle.py", sys.argv[1]], input=text.replace('"least": 4.0', f'"least": {least}'), capture_output=True, text=True)
        got = lines(other.stdout)["c"]["mass"]["value"]
        assert least <= got <= 4 * least, f"{got} for at least {least}"
    assert full["d"]["radius"]["value"] <= 2 and full["d"]["mass"]["origin"] == "drawn"
    small = subprocess.run([sys.executable, HERE / "settle.py", sys.argv[1]], input=text.replace('"most": 2.0', '"most": 0.8'), capture_output=True, text=True)
    assert lines(small.stdout)["d"]["radius"]["value"] <= .8
    again = subprocess.run([sys.executable, HERE / "settle.py", sys.argv[1]], input=text, capture_output=True, text=True)
    assert again.stdout == settled.stdout
print("names, limits" + (" and the generator" if len(sys.argv) > 1 else "") + " as they should be")
