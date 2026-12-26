"""A tour of a system with the real Ray: to each planet and moon, and to each place that the line offers there.

  tour.py --line BUILD/ray_line --ray RAY [--plate PLATE] [--out FOLDER] [SYSTEM.jsonl]

Without a file it is kinds.jsonl, one planet of each kind. Ray runs on a display that nobody sees. FOLDER gets a
picture of each place, sheet.png with all of them, table.md with times, frame rates and all that was refused, and
log.jsonl with every word of the line and of Ray. The code is 0 only if every body answered at every place.
"""
import argparse, collections, json, os, re, shlex, statistics, subprocess, sys, tempfile, threading, time
from pathlib import Path
from PIL import Image, ImageChops, ImageDraw, ImageFont, ImageStat

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools/explainer"))
import explainer

PLACES = "surface,coast,orbit"
TROUBLE = re.compile(r"error|warning|could not|cannot|failed|lost|crash|assert|abort|out of memory|no room", re.I)


class Trouble(Exception): pass


class Line:
    """ray_line with a Ray of its own. Whatever they say comes with the time at which it came."""

    def __init__(self, given, env, folder, log):
        ray = Path(folder, "ray-with-figures")
        ray.write_text(f'#!/bin/sh\n[ "$1" = --forms ] && exec {shlex.quote(given.ray)} "$@"\nexec {shlex.quote(given.ray)} --stats log "$@"\n')
        ray.chmod(0o755)
        self.heard, self.new = [], threading.Condition()
        self.run = subprocess.Popen([given.line, given.system, "--json", "--ray", str(ray), "--settings", folder, "--socket", f"{folder}/socket",
                                     *(["--plate", given.plate] if given.plate else [])],
                                    cwd=ROOT, env=env, text=True, errors="replace", stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        threading.Thread(target=self.listen, args=(log,), daemon=True).start()

    def listen(self, log):
        for text in self.run.stdout:
            log.write(text)
            try: said = json.loads(text)
            except ValueError: said = {"ray": text.rstrip()}  # from a library, past the line
            with self.new: self.heard.append((time.monotonic(), said)), self.new.notify_all()
        with self.new: self.heard.append((time.monotonic(), {"over": True})), self.new.notify_all()

    def send(self, text):
        try: print(text, file=self.run.stdin, flush=True)
        except BrokenPipeError: raise Trouble("ray_line has ended")

    def wait(self, find, since, most, what):
        """The first of what was heard from `since` on that `find` takes, with its time."""
        end, k = time.monotonic() + most, since
        with self.new:
            while True:
                for k in range(k, len(self.heard)):
                    at, said = self.heard[k]
                    if "over" in said: raise Trouble("ray_line has ended")
                    if (found := find(said)) is not None: return at, found, k
                k = len(self.heard)
                if not self.new.wait(max(0, end - time.monotonic())): raise Trouble(f"{what} did not come within {most} s")

    def figures(self, since): return [(at, explainer.figures(o["ray"])) for at, o in self.heard[since:] if o.get("ray", "").startswith("stats ")]

    def end(self):
        try: self.send("quit"), self.run.wait(20)
        except (Trouble, subprocess.TimeoutExpired): self.run.terminate(), self.run.wait()


def picture(line, path):
    path.unlink(missing_ok=True)
    line.send(f"ray save-image {path}")
    for _ in range(200):
        if path.exists() and b"IEND" in path.read_bytes()[-12:]: return Image.open(path).convert("RGB")
        time.sleep(.1)
    raise Trouble("no picture within 20 s")


def visit(line, body, place, given):
    """Goes there, and says how it went."""
    result = collections.defaultdict(lambda: None, body=body, place=place, wrong=[])
    since, start = len(line.heard), time.monotonic()
    command = f"go {body} {place}"
    try:
        line.send(command)
        _, entry, done = line.wait(lambda o: e if (e := o.get("entry", {})).get("command") == command and e["done"] else None, since, 60, "an answer")
        result["said"] = entry.get("notes", [])
        if entry.get("refused"): raise Trouble("refused: " + entry["refused"])
        loads = [o["to"] for _, o in line.heard[since:done + 1] if o.get("changed") == "loading"]
        shows = done
        if loads and "done" not in loads[-1]:
            _, how, shows = line.wait(lambda o: o["to"].get("done") if o.get("changed") == "loading" else None, done, given.most, "the scene")
            if how != "shows": raise Trouble(f"Ray {how}")
        elif loads and loads[-1]["done"] != "shows": raise Trouble("Ray " + loads[-1]["done"])
        result["load"] = line.heard[shows][0] - start
        # It stands when two figures in a row know of no tile that is missing. The first ones are from before the jump.
        def stands(k=[0]):
            f = line.figures(shows)
            return next((at for (at, a), (_, b) in zip(f[2:], f[3:]) if not a.get("waiting") and not b.get("waiting")), None)
        end = time.monotonic() + given.most
        while (stood := stands()) is None:
            if line.run.poll() is not None: raise Trouble("ray_line has ended")
            if any(o.get("changed") == "loading" and "has " in o["to"].get("done", "") or "Ray has " in o.get("said", "") for _, o in line.heard[shows + 1:]): raise Trouble("Ray has ended")
            if time.monotonic() > end:
                result["wrong"].append(f"after {given.most} s tiles are still missing" if line.figures(shows) else "Ray gives no figures")
                break
            time.sleep(.1)
        if stood: result["stood"] = stood - start
        name = given.out / f"{body}-{place}.png"
        first = picture(line, name)
        rest = len(line.heard)
        time.sleep(given.rest)
        seen = [f for _, f in line.figures(rest)]
        for key in ("fps", "gpu-ms", "vram-mib"):
            if some := [f[key] for f in seen if f.get(key)]: result[key] = statistics.median(some)
        last = picture(line, name)
        result["picture"], result["change"] = name, statistics.mean(ImageStat.Stat(ImageChops.difference(first, last)).mean) / 2.55
        if max(high - low for low, high in last.getextrema()) < 8: result["wrong"].append("the picture is empty")
    except Trouble as why: result["wrong"].append(str(why))
    for _, o in line.heard[since:]:
        text = o.get("refused") or (o.get("said", "") if o.get("from") == "ray" else "") or o.get("ray", "")
        if (o.get("refused") or TROUBLE.search(text)) and not text.startswith("stats ") and not any(text in w for w in result["wrong"]): result["wrong"].append(text.strip())
    return result


def number(x): return f"{x:.3g}" if x < 1000 else f"{x:,.0f}"


def values(body):
    """What makes its kind, in few words."""
    def of(name): return body.get(name, {}).get("value")
    said = [of("class") or "?"]
    if (light := of("light")) is not None: said.append(f"light {number(light)}")
    said.append(f"{of('warmth'):.0f} K" if of("warmth") else f"{of('balance'):.0f} K by its light alone" if of("balance") else "warmth not known")
    if of("ground") == "yes":
        said.append(f"air {number(of('pressure'))} bar" if of("pressure") else "no air")
        if of("sea") is not None: said.append(f"sea {of('sea'):.2g}")
        for name in ("water", "white", "cloud"):
            if of(name): said.append(of(name) if name == "water" else f"{name} {of(name):.2g}") if name == "water" or of(name) >= .005 else None
        if of("iron") and of("iron") > .5: said.append(f"iron {of('iron'):.2g}")
    if of("ice") and of("ice") > .05: said.append(f"ice {of('ice'):.2g}")
    return ", ".join(said)


def fitted(draw, text, font, wide, most):
    lines = [""]
    for word in text.split():
        longer = f"{lines[-1]} {word}".strip()
        if draw.textlength(longer, font) <= wide: lines[-1] = longer
        else: lines.append(word)
    return lines[:most - 1] + [lines[most - 1] + " ..."] if len(lines) > most else lines


def sheet(results, bodies, title, path):
    across, wide, high, gap, words = 4, 480, 270, 12, 92
    down = -(-len(results) // across)
    page = Image.new("RGB", (across * (wide + gap) + gap, 60 + down * (high + words + gap)), "#14161a")
    draw = ImageDraw.Draw(page)
    try: plain, bold = (ImageFont.truetype(f"DejaVuSans{b}.ttf", s) for b, s in (("", 14), ("-Bold", 17)))
    except OSError: plain = bold = ImageFont.load_default(14)
    draw.text((gap, 18), title, "#e8e6e0", bold)
    for k, r in enumerate(results):
        x, y = gap + k % across * (wide + gap), 60 + k // across * (high + words + gap)
        if r["picture"]:
            shot = Image.open(r["picture"]).convert("RGB")
            shot.thumbnail((wide, high), Image.LANCZOS)
            page.paste(shot, (x, y))
        else: draw.rectangle((x, y, x + wide - 1, y + high - 1), outline="#c0503c")
        draw.text((x, y + high + 5), f"{r['body']}, {r['place']}", "#e8e6e0", bold)
        lines = [(t, "#a8a69e") for t in fitted(draw, values(bodies[r["body"]]), plain, wide, 2)]
        if r["wrong"]: lines += [(t, "#ff8a70") for t in fitted(draw, r["wrong"][0], plain, wide, 1)]
        for n, (text, color) in enumerate(lines): draw.text((x, y + high + 28 + 19 * n), text, color, plain)
    page.save(path)


def table(results, bodies, given):
    def of(r, key, digits=0): return "" if r[key] is None else f"{r[key]:.{digits}f}"
    def cell(text): return text.replace("|", "\\|").replace("\n", " ")
    out = ["| Body | Place | Values | Scene, s | Stands, s | Frames per s | Card, ms | Card memory, MiB | Still moves, % | Refused or wrong |", "| --- | --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | --- |"]
    for r in results:
        out.append(f"| {r['body']} | {r['place']} | {values(bodies[r['body']])} | {of(r, 'load', 1)} | {of(r, 'stood', 1)} | {of(r, 'fps')} | {of(r, 'gpu-ms', 1)} | {of(r, 'vram-mib')} | {of(r, 'change', 1)} | {cell('; '.join(r['wrong']))} |")
    out += ["", f"Seconds count from the command. A picture stands when no tile is missing. \"Still moves\" compares it with one {given.rest:g} s later. {given.jobs} of Ray ran at once.", "", "What the line says about each place:", ""]
    out += [f"- **{r['body']}, {r['place']}:** {' '.join(r['said'] or ['nothing'])}" for r in results]
    return "\n".join(out) + "\n"


def tour(given, env, wanted, log):
    with tempfile.TemporaryDirectory(prefix="ray-tour-") as folder:
        line = Line(given, env, folder, log)
        try:
            _, worlds, _ = line.wait(lambda o: o["to"] if o.get("changed") == "worlds" else None, 0, 60, "the list of places")
            _, bodies, _ = line.wait(lambda o: o["to"] if o.get("changed") == "bodies" else None, 0, 60, "the system")
            bodies = {b["id"]: b for b in bodies if b.get("kind") in ("planet", "moon") and b.get("room", {}).get("value") != None}
            results = []
            for body in wanted(list(bodies)):
                places = [p for p in worlds.get(body, []) if given.places == "all" or p in given.places.split(",")]
                if not places: results.append(collections.defaultdict(lambda: None, body=body, place="nowhere", wrong=["the line offers no place there"]))
                for place in places:
                    results.append(visit(line, body, place, given))
                    r = results[-1]
                    print(f"{body} {place}: " + (f"stands after {r['stood']:.1f} s" if r["stood"] else "does not stand") + "".join(f"\n  {w}" for w in r["wrong"]), flush=True)
            return bodies, results
        finally: line.end()


def main():
    parse = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parse.add_argument("system", nargs="?", default=str(ROOT / "tools/system/kinds.jsonl"))
    parse.add_argument("--line", default=str(ROOT / "build-line/ray_line"), help="the program of tools/line")
    parse.add_argument("--ray", default=str(ROOT / "build/ray"))
    parse.add_argument("--plate", help="the program that draws the faces of the bodies in the sky (tools/plate)")
    parse.add_argument("--out", type=Path, default=Path("tour"))
    parse.add_argument("--only", help="some bodies, with commas between")
    parse.add_argument("--places", default=PLACES, help=f"which places, with commas between, or all. Else {PLACES}")
    parse.add_argument("--size", default="1280,720", help="of the window")
    parse.add_argument("--jobs", type=int, default=1, help="how many of Ray at once. Each needs memory of the card, and they share its time")
    parse.add_argument("--rest", type=float, default=4, help="seconds from the first picture to the second, in which frames are counted")
    parse.add_argument("--most", type=float, default=90, help="seconds to wait for a scene, and for its tiles")
    given = parse.parse_args()
    given.system, given.out = str(Path(given.system).resolve()), given.out.resolve()
    given.line, given.ray, given.plate = (p and str(Path(p).resolve()) for p in (given.line, given.ray, given.plate))
    for p in filter(None, (given.system, given.line, given.ray, given.plate)):
        if not Path(p).exists(): sys.exit(f"{p} is not there.")
    explainer.need("kwin_wayland", "dbus-run-session")
    given.out.mkdir(parents=True, exist_ok=True)
    explainer.WINDOW = given.size
    parts = [None] * given.jobs
    start = time.monotonic()
    with explainer.display() as env, open(given.out / "log.jsonl", "w") as log:
        def part(k):
            def wanted(all):
                if unknown := set((given.only or "").split(",")) - set(all) - {""}: raise Trouble(f"There is no {', '.join(sorted(unknown))}.")
                return [b for b in all if not given.only or b in given.only.split(",")][k::given.jobs]
            try: parts[k] = tour(given, env, wanted, log)
            except Trouble as why: print(f"The tour could not go on: {why}", file=sys.stderr)
        threads = [threading.Thread(target=part, args=(k,)) for k in range(given.jobs)]
        for t in threads: t.start()
        for t in threads: t.join()
    if not any(parts): sys.exit(1)
    bodies = next(p for p in parts if p)[0]
    order = list(bodies)
    results = sorted((r for p in parts if p for r in p[1]), key=lambda r: order.index(r["body"]))
    if not results: sys.exit("Nothing to visit.")
    wrong = sum(bool(r["wrong"]) for r in results)
    title = f"{Path(given.system).name}: {len({r['body'] for r in results})} bodies, {len(results)} places, {wrong or 'none'} with something refused or wrong"
    sheet(results, bodies, title, given.out / "sheet.png")
    (given.out / "table.md").write_text(f"# {title}\n\n{table(results, bodies, given)}")
    print(f"{title}. {time.monotonic() - start:.0f} s\n{given.out / 'sheet.png'}\n{given.out / 'table.md'}")
    sys.exit(bool(wrong) or not all(parts))


if __name__ == "__main__": main()
