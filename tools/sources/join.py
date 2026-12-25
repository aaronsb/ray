#!/usr/bin/env python3
"""Join a list of stars and a list of planets by names, and write each system in
the form that tools/system reads.

    tools/sources/join.py FOLDER                   how well the lists fit
    tools/sources/join.py FOLDER --near 10         a table of the hosts within 10 parsecs
    tools/sources/join.py FOLDER --system "Proxima Cen" | system -    one system, and all that is drawn around it

Two entries are the same star only if a name says so. Place and distance never
join anything. They may only cast doubt on a name, and a star in doubt stays
apart and is reported.
"""
import argparse, csv, hashlib, html, json, math, pathlib, re, sys

GREEK = "alp bet gam del eps zet eta the iot kap lam mu nu xi omi pi rho sig tau ups phi chi psi ome".split()
SPELLED = {"alf": "alp", "tet": "the", "ksi": "xi", "alpha": "alp", "beta": "bet", "gamma": "gam", "delta": "del", "epsilon": "eps", "zeta": "zet", "theta": "the", "iota": "iot",
           "kappa": "kap", "lambda": "lam", "omicron": "omi", "sigma": "sig", "upsilon": "ups", "omega": "ome"}


VALUE_COLUMNS = ["pl_masse", "pl_msinie", "pl_orbincl", "pl_orbper", "pl_orbsmax", "pl_orbeccen", "pl_bmasse", "pl_rade", "st_mass", "st_rad", "st_teff", "st_lum", "st_met", "st_age"]


# ---- Names. A key is a list and a number, and the letter of a star in a double one.
def key(name):
    """The key of a name, or None for lists that nobody here shares."""
    n = re.sub(r"\s+", " ", name.strip())
    if m := re.fullmatch(r"(HIP|HD|HR) ?(\d+) ?([A-D]?)", n): return m[1], m[2], m[3]
    if m := re.fullmatch(r"(?:Gl|GJ|Gliese|NN|Wo) ?(\d+(?:\.\d+)?) ?-?([A-D]?)", n): return "GJ", m[1], m[2]
    if m := re.fullmatch(r"Gaia (DR[23]) (\d+)", n): return "Gaia " + m[1], m[2], ""
    if m := re.fullmatch(r"(\d+|[A-Za-z]+)[ -]?(\d?) ([A-Z][A-Za-z]{2}) ?([A-D]?)", n):  # 61 Vir, eps Eri, alf2 Cen
        letter = SPELLED.get(m[1].lower(), m[1].lower())
        if m[1].isdigit(): return "Flamsteed", m[1] + " " + m[3].lower(), m[4]
        if letter in GREEK: return "Bayer", f"{letter}{m[2]} {m[3].lower()}", m[4]
    return None


def called(name): return "proper", re.sub(r"[^a-z0-9]", "", name.lower()), ""


def keys_of_star(row):
    out = [key(kind + " " + row[column]) for kind, column in (("HIP", "hip"), ("HD", "hd"), ("HR", "hr")) if row[column]]
    if row["gl"]: out.append(key(row["gl"]))
    if row["flam"] and row["con"]: out.append(("Flamsteed", f"{row['flam']} {row['con'].lower()}", ""))
    if row["bayer"] and row["con"]:
        letter, _, digit = row["bayer"].partition("-")
        out.append(("Bayer", f"{letter.lower()}{digit} {row['con'].lower()}", ""))
    if row["proper"]: out.append(called(row["proper"]))
    return [k for k in out if k]


def keys_of_host(rows, others):
    out = set()
    for name in [rows[0]["hostname"], rows[0]["hip_name"], rows[0]["hd_name"], *others.get(rows[0]["hostname"], [])]:
        if name: out |= {key(name), called(name)}
    return sorted(k for k in out if k)


# ---- Who is who
class Join:
    """hosts: name -> rows of planets. star: name -> row of the star. doubt: name -> why it stays apart."""

    def __init__(self, stars, planets, names=None):
        by = {}
        for row in stars:
            for k in keys_of_star(row): by.setdefault(k, {})[row["id"]] = row
        self.hosts, self.star, self.doubt, self.by_name = {}, {}, {}, {}
        for p in planets: self.hosts.setdefault(p["hostname"], []).append(p)
        self.hosts = {h: sorted(self.hosts[h], key=lambda p: (float(p["pl_orbper"] or "inf"), p["pl_name"])) for h in sorted(self.hosts)}
        taken = {}
        for host, rows in self.hosts.items():
            found, hits = {}, []
            keys = keys_of_host(rows, names or {})
            letter = next((k[2] for k in keys if k[2]), "")
            # HIP 73674 B: the list may have one entry for the pair. A name without
            # its letter is asked only if no whole name is known.
            whole = any(k in by for k in keys)
            for k in keys:
                for row in by.get(k if whole else (k[0], k[1], ""), {}).values(): found[row["id"]] = row; hits.append((k, row["id"]))
            why = ""
            if len(found) > 1: why = "its names lead to %d stars: %s" % (len(found), ", ".join(sorted(f"{k[0]} {k[1]}{k[2]} to {i}" for k, i in hits)))
            elif found:
                row, = found.values()
                own = (key(row["gl"]) or ("", "", ""))[2] if row["gl"] else ""
                if letter and own and own != letter: why = f"the host is star {letter}, the entry is star {own}"
                elif letter > "A" and not own and not whole: why = f"the host is star {letter}, and the entry does not say which one it is"
                elif not agree(row, rows[0]): why = "the name fits, but it stands %.1f arc minutes away" % (60 * apart(row, rows[0]))
            if why: self.doubt[host] = why
            elif found: self.star[host] = row; self.by_name[host] = sorted({k[0] for k, _ in hits}); taken.setdefault(row["id"], []).append(host)
        for i, hosts in taken.items():
            if len(hosts) > 1:
                for h in hosts: del self.star[h]; self.doubt[h] = "one entry for " + " and ".join(hosts)
        self.lonely = [h for h in self.hosts if h not in self.star and h not in self.doubt]


    def distance(self, host):
        """In parsecs, and from where. The parallax of the archive rules, since it is
        measured and mostly newer. Then comes Hipparcos, then the distance that the
        archive names, which at times contradicts its own parallax, and last the
        old catalog of Gliese. The other values stay visible."""
        row, first = self.star.get(host), self.hosts[host][0]
        if float(first["sy_plx"] or 0) > 0: return float("%.5g" % (1000 / float(first["sy_plx"]))), "parallax"
        if row and row["hip"] and float(row["dist"]) < 1e5: return float(row["dist"]), "stars"
        return (float(first["sy_dist"]), "planets") if first["sy_dist"] else (float(row["dist"]), "stars") if row else (math.inf, "")

    def others(self, host):
        """The distances that do not rule."""
        ruling, row, seen = self.distance(host)[1], self.star.get(host), self.hosts[host][0]["sy_dist"]
        return {**({"stars": float(row["dist"])} if row and ruling != "stars" else {}), **({"planets": float(seen)} if seen and ruling != "planets" else {})}


def off(a, b): return bool(a) and abs(math.log(a / b)) > .2


def apart(row, planet):  # in degrees
    a, b, c, d = math.radians(15 * float(row["ra"])), math.radians(float(row["dec"])), math.radians(float(planet["ra"])), math.radians(float(planet["dec"]))
    h = math.sin((d - b) / 2) ** 2 + math.cos(b) * math.cos(d) * math.sin((c - a) / 2) ** 2
    return math.degrees(2 * math.asin(min(1, math.sqrt(h))))


def agree(row, planet):
    # Both say J2000, but the archive gives the place of about 2016. So a star may
    # be as far off as it moves in 20 years, and old places by a few minutes.
    if not planet["ra"]: return True
    moved = math.hypot(float(row["pmra"] or 0), float(row["pmdec"] or 0)) * 20 / 3.6e6
    return apart(row, planet) < moved + 5 / 60


# ---- Values, with where they come from
def source_of(link):
    text = html.unescape(re.sub("<[^>]*>", "", link)).strip()
    address = re.search(r"href=(\S+?)[\s>]", link)
    return text, address[1] if address and address[1].startswith("http") else ""


def value(row, column, unit, archive, convert=lambda x: x):
    """A stated value. A limit is none: it stands as `least` or `most` beside an empty value."""
    if not row[column]: return None
    text, address = source_of(row[column + "_reflink"])
    if "calculated" in text.lower(): return None  # worked out by the archive from other values
    x = float("%.10g" % convert(float(row[column])))
    out = {"value": x, "origin": "stated"}
    if unit: out["unit"] = unit
    if row[column + "lim"] in ("1", "-1"): out = {"value": None, **({"unit": unit} if unit else {}), "most" if row[column + "lim"] == "1" else "least": x}
    elif row[column + "err1"] and row[column + "err2"]:
        out["error"] = [float("%.4g" % (convert(float(row[column]) + float(row[column + e])) - x)) for e in ("err2", "err1")]
    out["source"] = text or "not named"
    if address: out["at"] = address
    out["edition"] = archive
    return out


def masses(p, archive):
    """`mass`, and `least-mass` for what the pull along our line of sight gives: the
    mass times the sine of the angle. Both together tell the angle, so both stand
    only if one paper gives them."""
    whole, pulled = value(p, "pl_bmasse", "earth", archive), value(p, "pl_msinie", "earth", archive)
    if p["pl_bmassprov"] == "Msini": whole, pulled = None, pulled or whole
    if pulled and pulled["value"] is None: pulled = None
    if whole and pulled and whole["value"] is not None and not (p["pl_masse_reflink"] == p["pl_msinie_reflink"] and p["pl_masselim"] == "0"): pulled = None
    if whole and pulled and whole["value"] is None: whole = None  # only bounded, but the pull is measured
    return {k: v for k, v in (("mass", whole), ("least-mass", pulled)) if v}


def write_system(host, join, about):
    rows, row = join.hosts[host], join.star.get(host)
    archive = about.get("planets", {}).get("name", "planets") + ", " + about.get("planets", {}).get("edition", "")
    first = rows[0]
    # Its own dice for what nobody knows, the same ones each time.
    star = {"id": "star", "seed": int.from_bytes(hashlib.sha256(host.encode()).digest()[:4], "big")}
    for to, column, unit, convert in (("mass", "st_mass", "sun", float), ("radius", "st_rad", "sun", float), ("temperature", "st_teff", "K", float),
                                      ("luminosity", "st_lum", "sun", lambda x: 10 ** x), ("metals", "st_met", "dex", float), ("age", "st_age", "Gyr", float)):
        if v := value(first, column, unit, archive, convert): star[to] = v
    lines, left_out = [star], []
    for p in rows:
        body = {"id": p["pl_letter"] or p["pl_name"]}
        body.update(masses(p, archive))
        if len(body) == 1 and p["pl_bmasse"]: left_out.append(p["pl_name"] + ": the mass is a guess of the archive from the radius")
        for to, column, unit in (("radius", "pl_rade", "earth"), ("orbit", "pl_orbsmax", "au"), ("period", "pl_orbper", "day"), ("eccentricity", "pl_orbeccen", ""),
                                 ("view", "pl_orbincl", "degree")):  # view: the angle between the axis of the path and our line of sight
            if v := value(p, column, unit, archive): body[to] = v
        if (body.get("view", {}).get("value") or 0) > 90:  # which way it goes around does not count
            body["view"]["value"] = float("%.8g" % (180 - body["view"]["value"]))
            if "error" in body["view"]: body["view"]["error"] = [-e for e in reversed(body["view"]["error"])]
        if p["tran_flag"] == "1": body["transits"] = {"value": "yes", "origin": "stated", "source": "a mark of the archive", "edition": archive}
        path, period, weight = body.get("orbit", {}).get("value"), body.get("period", {}).get("value"), star.get("mass", {}).get("value")
        if path and period and weight and abs(period / 365.25 / math.sqrt(path ** 3 / weight) - 1) > .015:
            # The two come from different papers. The period is measured far better.
            left_out.append(f"{p['pl_name']}: a path of {path} au, which contradicts the period and the mass of the star"); del body["orbit"]
        if p["pl_controv_flag"] == "1": body["note"] = "disputed"
        lines.append(body)
    title = {"title": host, "names": sorted({n for n in (host, first["hip_name"], first["hd_name"], row and row["gl"], row and row["proper"]) if n}), "distance": {"value": join.distance(host)[0], "unit": "parsec", "from": join.distance(host)[1], "others": join.others(host)},
             "sources": [{k: about[w][k] for k in ("name", "edition", "fetched", "license", "credit") if k in about[w]} for w in ("stars", "planets") if w in about and (w == "planets" or row)]}
    if left_out: title["left out"] = left_out
    if host in join.doubt: title["doubt"] = join.doubt[host]
    return "".join(json.dumps(x, ensure_ascii=False) + "\n" for x in [title, *lines])


def load(folder):
    read = lambda f: list(csv.DictReader(open(folder / f, newline="", encoding="utf-8")))
    extra = lambda f: json.loads((folder / f).read_text()) if (folder / f).exists() else {}
    return Join(read("hyg.csv"), read("planets.csv"), extra("names.json")), extra("sources.json")


def main():
    ask = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ask.add_argument("folder", type=pathlib.Path)
    ask.add_argument("--near", type=float, metavar="PARSEC")
    ask.add_argument("--system", metavar="NAME")
    ask.add_argument("--doubt", action="store_true", help="each star in doubt, with the reason")
    o = ask.parse_args()
    join, about = load(o.folder)
    if o.system:
        if o.system not in join.hosts: sys.exit(f"join: no host {o.system}. " + "Near names: " + ", ".join([h for h in join.hosts if o.system.lower()[:4] in h.lower()][:8]))
        return sys.stdout.write(write_system(o.system, join, about)) and None
    if o.doubt: return print("\n".join(f"{h}: {w}" for h, w in join.doubt.items()))
    count = lambda hosts: sum(len(join.hosts[h]) for h in hosts)
    if o.near is None:
        rows = [p for r in join.hosts.values() for p in r]
        print(f"{len(join.hosts)} hosts with {len(rows)} planets")
        for what, hosts in (("one star by name", join.star), ("in doubt, kept apart", join.doubt), ("not in the list of stars", join.lonely)): print(f"  {what:<26}{len(hosts):>6} hosts {count(hosts):>6} planets")
        for what, says in (("stars", "the list of stars"), ("planets", "the archive's own distance")):
            far = [f"{h} ({join.others(h)[what]:.3g}, not {join.distance(h)[0]:.3g})" for h in join.hosts if join.distance(h)[1] == "parallax" and off(join.others(h).get(what), join.distance(h)[0])]
            print(f"{says} is off by more than a fifth from the parallax: {len(far)} hosts, such as {', '.join(far[:4])} parsecs")
        weights = [masses(p, "") for p in rows]
        kinds = {"stated": sum("mass" in v and v["mass"]["value"] is not None for v in weights), "least by the pull": sum("mass" not in v and "least-mass" in v for v in weights),
                 "otherwise bounded": sum("mass" in v and v["mass"]["value"] is None for v in weights), "left out as a guess from the radius": sum("Calculated" in p["pl_bmasse_reflink"] for p in rows)}
        return print("masses: " + ", ".join(f"{n} {k}" for k, n in kinds.items()))
    near = sorted((join.distance(h)[0], h) for h in join.hosts if join.distance(h)[0] <= o.near)
    print(f"{'host':<18}{'parsec':>7}{'stars':>8} {'archive':>8}  {'joined by':<26}planets, mass in Earths (> at least, < at most, ? none)")
    for d, h in near:
        cells = []
        for p in join.hosts[h]:
            known = masses(p, "")
            v = known.get("mass") or known.get("least-mass")
            sign = "" if not v else ">" if "mass" not in known or "least" in v else "<" if "most" in v else ""
            x = v and (v["value"] if v["value"] is not None else v.get("least", v.get("most")))
            cells.append(p["pl_letter"] + (f" {sign}{x:.3g}" if v else " ?") + ("*" if p["pl_controv_flag"] == "1" else ""))
        cell = lambda x: f"{x:.2f}" + ("!" if off(x, d) else " ") if x else "- "
        others = join.others(h)
        joined = ", ".join(join.by_name.get(h, ["in doubt" if h in join.doubt else "not in the list"]))
        print(f"{h:<18}{d:>7.2f}{cell(others.get('stars')):>9}{cell(others.get('planets')):>9} {joined:<26}{', '.join(cells)}")
    print(f"{len(near)} hosts with {sum(len(join.hosts[h]) for _, h in near)} planets. The first distance rules, mostly the parallax. ! is off by more than a fifth, * is disputed")


if __name__ == "__main__": main()
