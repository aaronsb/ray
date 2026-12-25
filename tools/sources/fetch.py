#!/usr/bin/env python3
"""Fetch a list of stars, a list of planets and other names of the nearest hosts
to a folder of yours.

    tools/sources/fetch.py FOLDER [stars|planets|names]

Nothing of this belongs into the repository: the lists have licenses of their
own, and the script refuses a folder inside a git checkout. Beside the files it
writes sources.json, with address, edition, day, checksum, license and credit.
The requests carry a plain client name and nothing about you.
"""
import csv, datetime, gzip, hashlib, json, pathlib, subprocess, sys, time, urllib.error, urllib.parse, urllib.request

HYG = "https://codeberg.org/astronexus/hyg/%s/branch/main/data/hyg/CURRENT/hyg_v44.csv.gz"
ARCHIVE = "https://exoplanetarchive.ipac.caltech.edu/TAP/sync"
NAMES = "https://exoplanetarchive.ipac.caltech.edu/cgi-bin/Lookup/nph-aliaslookup.py?"
NEAR = 10  # parsecs. The archive answers for one host at a time, so ask for few
# One planet a row, each value from the publication that `reflink` names. A
# value may be worked out by the archive, which `prov` tells for the mass.
VALUES = ["pl_orbper", "pl_orbsmax", "pl_orbeccen", "pl_orbincl", "pl_masse", "pl_msinie", "pl_bmasse", "pl_rade", "st_mass", "st_rad", "st_teff", "st_lum", "st_met", "st_age"]
PLAIN = ["pl_name", "pl_letter", "hostname", "hd_name", "hip_name", "tic_id", "gaia_dr3_id", "gaia_dr2_id", "sy_snum", "sy_dist", "sy_plx", "ra", "dec",
         "discoverymethod", "disc_year", "pl_controv_flag", "tran_flag", "pl_bmassprov", "st_spectype"]
COLUMNS = PLAIN + [v + end for v in VALUES for end in ("", "err1", "err2", "lim", "_reflink")]


def get(address, tries=4):
    for k in range(tries):
        try:
            with urllib.request.urlopen(urllib.request.Request(address, headers={"User-Agent": "catalog-fetch/1"}), timeout=300) as answer:
                return answer.read()
        except (urllib.error.URLError, TimeoutError) as wrong:
            if k == tries - 1: sys.exit(f"fetch: {address.split('?')[0]} does not answer: {wrong}")
            print(f"  {wrong}, once more in {10 * (k + 1)} s", file=sys.stderr)
            time.sleep(10 * (k + 1))


def stars(folder):
    # The repository holds a pointer with the checksum, the file lies elsewhere.
    pointer = dict(line.split(" ", 1) for line in get(HYG % "raw").decode().splitlines())
    data = get(HYG % "media")
    found = hashlib.sha256(data).hexdigest()
    if pointer["oid"] != "sha256:" + found: sys.exit("fetch: the list of stars came damaged, its checksum differs")
    text = gzip.decompress(data)
    (folder / "hyg.csv").write_bytes(text)
    return {"file": "hyg.csv", "name": "HYG", "edition": "4.4", "address": HYG % "media", "rows": text.count(b"\n") - 1, "sha256": hashlib.sha256(text).hexdigest(),
            "license": "CC BY-SA 4.0. Holds data of Hipparcos, which ESA gives under CC BY-NC 3.0 IGO.", "credit": "HYG database by David Nash, astronexus.com; Hipparcos, ESA; Yale Bright Star Catalog; Gliese and Jahreiss"}


def planets(folder):
    text = get(ARCHIVE + "?" + urllib.parse.urlencode({"query": "select " + ",".join(COLUMNS) + " from pscomppars", "format": "csv"}))
    if not text.startswith(b"pl_name,"): sys.exit("fetch: the planet archive sent no table but: " + text[:200].decode(errors="replace"))
    (folder / "planets.csv").write_bytes(text)
    today = datetime.date.today().isoformat()
    return {"file": "planets.csv", "name": "NASA Exoplanet Archive", "edition": "Planetary Systems Composite Parameters, " + today, "address": ARCHIVE + " (pscomppars)",
            "rows": text.count(b"\n") - 1, "sha256": hashlib.sha256(text).hexdigest(), "license": "None stated, a credit is wished.",
            "credit": "This research has made use of the NASA Exoplanet Archive, which is operated by the California Institute of Technology, under contract with the National Aeronautics and Space Administration under the Exoplanet Exploration Program. DOI 10.26133/NEA13"}


def names(folder):
    if not (folder / "planets.csv").exists(): sys.exit("fetch: the names need planets.csv first")
    with open(folder / "planets.csv", newline="") as rows:
        hosts = sorted({p["hostname"] for p in csv.DictReader(rows) if p["sy_dist"] and float(p["sy_dist"]) <= NEAR})
    found = {}
    for host in hosts:
        stars = json.loads(get(NAMES + urllib.parse.urlencode({"objname": host})))["system"]["objects"]["stellar_set"]["stars"]
        if host in stars: found[host] = sorted(stars[host]["alias_set"]["aliases"])
        time.sleep(.5)
    text = json.dumps(found, indent=1, ensure_ascii=False).encode() + b"\n"
    (folder / "names.json").write_bytes(text)
    return {"file": "names.json", "name": "NASA Exoplanet Archive, names", "edition": datetime.date.today().isoformat(), "address": NAMES, "rows": len(found),
            "sha256": hashlib.sha256(text).hexdigest(), "license": "None stated, a credit is wished.", "credit": "NASA Exoplanet Archive"}


def main():
    if len(sys.argv) not in (2, 3) or sys.argv[1].startswith("-") or sys.argv[2:] not in ([], ["stars"], ["planets"], ["names"]): sys.exit(__doc__)
    folder = pathlib.Path(sys.argv[1]).expanduser().resolve()
    there = next(f for f in (folder, *folder.parents) if f.exists())
    if subprocess.run(["git", "-C", str(there), "rev-parse", "--is-inside-work-tree"], capture_output=True).returncode == 0:
        sys.exit(f"fetch: {folder} lies in a git checkout. Choose a folder outside, since the lists must not get into a repository.")
    folder.mkdir(parents=True, exist_ok=True)
    note = folder / "sources.json"
    known = json.loads(note.read_text()) if note.exists() else {}
    for what, work in (("stars", stars), ("planets", planets), ("names", names)):
        if sys.argv[2:] and sys.argv[2] != what: continue
        known[what] = {**work(folder), "fetched": datetime.datetime.now(datetime.timezone.utc).isoformat(timespec="seconds")}
        note.write_text(json.dumps(known, indent=1) + "\n")
        print(f"{what}: {known[what]['rows']} rows, {known[what]['name']}, {known[what]['edition']}\n  {known[what]['license']}\n  {known[what]['credit']}")


main()
