#!/usr/bin/env python3
"""Fill up a real system with the generator, so that nothing known is contradicted.

    tools/sources/join.py FOLDER --system "Proxima Cen" | tools/sources/settle.py PATH/TO/system > proxima.jsonl

The generator keeps what is stated and draws the rest, but it knows no limits.
So this asks it for one seed after the other and takes the first that fits:

- A mass known as `least` is drawn between that and four times as much. The
  true mass is the least one over the sine of the tilt of the path against our
  line of sight, and 97 of 100 paths lie within a factor of four.
- A mass or radius known as `most` stays below.
- No further planet pulls the star harder than the faintest known one, or it
  would have been found too.

A choice of seeds is a fair draw under these conditions, and the same input
always gives the same system.
"""
import json, math, subprocess, sys

MOST_SEEDS, WIDEST = 20000, 4
LONGEST = 4000  # days: slower planets may well be unseen


def pull(mass, period, star):  # in m/s, seen from a mean angle
    return .785 * 28.4 * (mass / 317.8) * star ** (-2 / 3) * (period / 365.25) ** (-1 / 3)


def number(body, name):
    v = body.get(name)
    return v.get("value") if isinstance(v, dict) else v


def fits(known, bodies, least_pull):
    for b in bodies:
        k = known.get(b["id"])
        if k is None:
            if b["kind"] == "planet" and number(b, "period") < LONGEST and pull(number(b, "mass"), number(b, "period"), number(bodies[0], "mass") / 332946) > least_pull: return False
            continue
        for name, v in k.items():
            if not isinstance(v, dict) or v.get("value") is not None: continue
            got = number(b, name)
            if got is None: return False
            if "least" in v and not v["least"] <= got <= WIDEST * v["least"]: return False
            if "most" in v and got > v["most"]: return False
    return set(known) <= {b["id"] for b in bodies}


def main():
    if len(sys.argv) != 2 or sys.argv[1].startswith("-"): sys.exit(__doc__)
    lines = [json.loads(l) for l in sys.stdin if l.strip()]
    known, title = {b["id"]: b for b in lines if "id" in b}, [b for b in lines if "id" not in b]
    if "star" not in known: sys.exit("settle: no star in the data")

    def ask(seed):
        text = "".join(json.dumps({**b, "seed": seed} if b.get("id") == "star" else b, ensure_ascii=False) + "\n" for b in lines if "id" in b)
        out = subprocess.run([sys.argv[1], "-"], input=text, capture_output=True, text=True)
        if out.returncode: sys.exit("settle: the generator says " + out.stderr.strip())
        return [json.loads(l) for l in out.stdout.splitlines() if '"id"' in l[:6]], out

    faintest = math.inf
    for seed in range(MOST_SEEDS):
        bodies, out = ask(seed)
        if seed == 0:
            # What the known ones pull at least, with the period that follows.
            for b in bodies:
                m = known.get(b["id"], {}).get("mass")
                m = m and (m.get("value") or m.get("least"))
                if b["kind"] == "planet" and m: faintest = min(faintest, pull(m, number(b, "period"), number(bodies[0], "mass") / 332946) / .785)
        if fits(known, bodies, faintest):
            for t in title: print(json.dumps({**t, "settled": f"seed {seed}, the first that keeps all limits"}, ensure_ascii=False))
            sys.stdout.write("".join(l + "\n" for l in out.stdout.splitlines() if '"id"' in l[:6]))
            return print(f"settle: seed {seed}", file=sys.stderr)
    sys.exit(f"settle: none of {MOST_SEEDS} seeds keeps all limits")


if __name__ == "__main__": main()
