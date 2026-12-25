#!/usr/bin/env python3
"""Fill up a real system with the generator, so that nothing known is contradicted.

    tools/sources/join.py FOLDER --system "Proxima Cen" | tools/sources/settle.py PATH/TO/system [SEED] > proxima.jsonl

The generator keeps what is stated and draws the rest. It knows no limits, so
they are turned into values here, each by one draw that cannot miss:

- A least mass is the true one times the sine of the angle between the axis of
  the path and our line of sight. One angle is drawn for the whole system, with
  its cosine even between 0 and 1, as for axes that point anywhere, and all
  masses follow. It is not drawn where it is known: from a transit, a stated
  angle, or a planet of which both masses are stated.
- Close to our line of sight a small sine makes heavy planets. The range of the
  angle ends, before the draw, where a planet would burn deuterium (13 times
  Jupiter) or two neighbors would come closer than is stable (Gladman 1993).
- Any other limit is a value drawn evenly between it and a plain bound.

A further planet of the generator that pulls its star harder than the faintest
known one would have been found, so it has no room.

The same input and seed always give the same system. SEED is another draw.
"""
import hashlib, json, math, subprocess, sys

HEAVIEST = 13 * 317.8  # Earths
LONGEST = 4000  # days: slower planets may well be unseen
# Where a value ends that is only bounded on one side. Free choices.
BOUNDS = {"age": (.1, 13), "eccentricity": (0, .8), "metals": (-1, .6), "temperature": (2000, 12000), "radius": (.1, 20), "mass": (.01, HEAVIEST), "orbit": (.005, 100), "period": (.2, 100000)}


def drawn(seed, what):  # evenly between 0 and 1, by its own key
    return (int.from_bytes(hashlib.sha256(f"{seed}/{what}".encode()).digest()[:7], "big") + .5) / 2 ** 56


def stated(body, name):
    v = body.get(name)
    return v.get("value") if isinstance(v, dict) else None


def path(body, star):  # in au
    days = stated(body, "period")
    return stated(body, "orbit") or (days and (star * (days / 365.25) ** 2) ** (1 / 3))


def pull(mass, period, star, eccentricity=0):  # in m/s along the line of sight, for the mass times the sine
    return 28.4 * (mass / 317.8) * star ** (-2 / 3) * (period / 365.25) ** (-1 / 3) / math.sqrt(1 - eccentricity ** 2)


def known_angles(planets):
    """What is known of single planets: id -> (degrees, how)."""
    out = {}
    for b in planets:
        a = stated(b, "angle")
        if a is not None: out[b["id"]] = min(a, 180 - a), "stated"
        elif b.get("sine") and b["sine"] <= 1: out[b["id"]] = math.degrees(math.asin(b["sine"])), "from both masses"
        elif b.get("transits"): out[b["id"]] = 90, "it transits"
    return out


def least_sine(planets, star):
    """The smallest sine for which all are planets and no two too close, and what sets it."""
    least = {b["id"]: b["mass"]["least"] for b in planets if by_pull(b)}
    sine, why = .02, "a plain end"
    for i, m in least.items():
        if m < HEAVIEST and m / HEAVIEST > sine: sine, why = m / HEAVIEST, f"{i} would be no planet"
    row = sorted((path(b, star), b["id"], least.get(b["id"], 0), stated(b, "mass") or 0) for b in planets if path(b, star))
    for (a, i, m, fixed), (c, k, n, other) in zip(row, row[1:]):
        # Stable if they are 2 sqrt(3) mutual Hill radii apart, for round paths.
        most = 3 * star * 332946 * ((c - a) / (math.sqrt(3) * (a + c))) ** 3 - fixed - other
        if m + n and m + n < most and (m + n) / most > sine: sine, why = (m + n) / most, f"{i} and {k} would come too close"
    return sine, why


def by_pull(b): return isinstance(b.get("mass"), dict) and b["mass"].get("of", "").startswith("mass times")


def settle(lines, seed, weight=None):
    """The lines for the generator, and what was decided about the angle. weight: of the star in Suns, if nobody states it."""
    star, planets, title = next(b for b in lines if b.get("id") == "star"), [b for b in lines if b.get("id", "star") != "star"], next((b for b in lines if "id" not in b), {})
    weight = stated(star, "mass") or weight or 1
    known = known_angles(planets)
    says = {}
    if any(by_pull(b) and b["id"] not in known for b in planets):
        if known:
            # All in one plane, unless the data say otherwise. A transit says most.
            by = min(known, key=lambda i: (known[i][1] != "it transits" and not next(b for b in planets if b["id"] == i).get("transits"), [b["id"] for b in planets].index(i)))
            angle, says = known[by][0], {"how": f"taken from {by}: {known[by][1]}"}
        else:
            end, why = least_sine(planets, weight)
            most = math.sqrt(1 - end * end)  # of the cosine
            angle = math.degrees(math.acos(most * drawn(seed, "angle")))
            says = {"how": "drawn, its cosine even from 0", "end": round(math.degrees(math.asin(end)), 2), "set by": why}
        says = {"angle": round(angle, 2), "unit": "degree", **says}
        off = {i: round(a - angle, 1) for i, (a, _) in known.items() if abs(a - angle) > 10}
        if off: says["out of the plane"] = off
    out = []
    for b in [star, *planets]:
        new = {k: v for k, v in b.items() if k not in ("angle", "sine", "transits", "note")}
        for name, v in b.items():
            if not isinstance(v, dict) or name not in new or v.get("value") is not None: continue
            rest = {k: x for k, x in v.items() if k not in ("value", "origin")}
            if by_pull(b) and name == "mass":
                a = known.get(b["id"], (says.get("angle"),))[0]
                how = "least mass, angle " + ("known" if b["id"] in known or "taken" in says.get("how", "") else "drawn")
                x = v["least"] / math.sin(math.radians(a))
            else:
                low, high = v.get("least", BOUNDS[name][0]), v.get("most", BOUNDS[name][1])
                if "least" in v and name in ("mass", "radius", "orbit", "period"): high = 2 * low
                x, how = low + max(0, high - low) * drawn(seed, f"{b['id']}.{name}"), "at least" if "least" in v else "at most"
                how += " this, drawn within"
            new[name] = {"value": float("%.6g" % x), "origin": "stated", "how": how, **rest}
        if stated(new, "period") and stated(new, "mass") is None and b is not star:
            # The generator asks for the mass to get from the period to the path, and
            # for the path to draw the mass. What a planet weighs hardly moves its
            # path, so the star alone gives it. The period follows again from there.
            if not stated(new, "orbit"): new["orbit"] = {"value": float("%.6g" % path(b, weight)), "unit": "au", "origin": "stated", "how": "from the period and the star", **{k: x for k, x in b["period"].items() if k not in ("value", "unit", "origin", "error")}}
            del new["period"]
        out.append(new)
    out[0]["seed"] = seed
    return {**title, **({"line of sight": says} if says else {})}, out


def ask(program, bodies):
    out = subprocess.run([program, "-"], input="".join(json.dumps(b, ensure_ascii=False) + "\n" for b in bodies), capture_output=True, text=True)
    if out.returncode: sys.exit("settle: the generator says " + out.stderr.strip())
    # What has no room is printed all the same if it is stated, so leave it out here.
    lines = [l for l in out.stdout.splitlines() if '"id"' in l[:6]]
    return {l: b for l in lines for b in [json.loads(l)] if b["id"] == "star" or stated(b, "room") == "yes"}, out.stderr


def main():
    if len(sys.argv) not in (2, 3) or sys.argv[1].startswith("-"): sys.exit(__doc__)
    lines = [json.loads(l) for l in sys.stdin if l.strip()]
    if not any(b.get("id") == "star" for b in lines): sys.exit("settle: no star in the data")
    name = next((b["title"] for b in lines if "title" in b), "")
    seed = int(sys.argv[2]) if len(sys.argv) == 3 else int(1e9 * drawn(name, "seed"))
    title, bodies = settle(lines, seed)
    if stated(bodies[0], "mass") is None:
        # Then the generator draws the mass of the star, whatever goes around it.
        first = ask(sys.argv[1], bodies[:1])[0].values()
        title, bodies = settle(lines, seed, stated(next(iter(first)), "mass") / 332946)
    known, unseen = {b["id"] for b in bodies}, []
    while True:
        text, says = ask(sys.argv[1], bodies)
        full = list(text.values())
        by, star = {b["id"]: b for b in full}, stated(full[0], "mass") / 332946
        if lost := sorted(known - set(by)): sys.exit(f"settle: the generator leaves out {', '.join(lost)}, though known")
        weights = {b["id"]: (b["mass"]["least"] if by_pull(b) else stated(by[b["id"]], "mass")) for b in lines if b.get("id", "star") != "star" and b.get("mass")}
        faintest = min((pull(m, stated(by[i], "period"), star) for i, m in weights.items()), default=math.inf)
        found = [b["id"] for b in full if b["kind"] == "planet" and b["id"] not in known and stated(b, "period") < LONGEST and math.pi / 4 * pull(stated(b, "mass"), stated(b, "period"), star) > faintest]
        if not found: break
        # Lighter candidates may find room now, so look again. There are few.
        unseen += found
        bodies += [{"id": i, "room": "none"} for i in found]
    if unseen: title["would have been found"] = len(unseen)
    print(json.dumps(title, ensure_ascii=False))
    sys.stdout.write("".join(l + "\n" for l in text))
    if says.strip(): print(says.strip(), file=sys.stderr)


if __name__ == "__main__": main()
