"""Takes the pictures of docs/how-*.md, measures their times and fills their tables.

  explainer.py pictures [name...]   into docs/media
  explainer.py times [name...]      adds a round to tools/explainer/times.json
  explainer.py tables               writes the tables between the markers in the pages

shots.json has the scene, view and options of each. Everything runs on a virtual
display of its own, so that no window of the desktop gets in the way.
"""
import argparse, contextlib, datetime, json, os, re, shutil, signal, statistics, struct, subprocess, sys, tempfile, time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
HERE = Path(__file__).resolve().parent
SHOTS = json.loads((HERE / "shots.json").read_text())
TIMES = HERE / "times.json"
WINDOW = "1845,1029"  # with its frame, whose width follows from the theme of KWin
SIZE = "1833 x 997"    # of the picture in it, which the crops in shots.json are made for
# Shaded pictures. Every pixel keeps its own color, since the views have hard edges between strong ones.
def jpeg(width, quality): return ["-filter", "Lanczos", "-resize", f"{width}x>", "-strip", "-interlace", "JPEG", "-sampling-factor", "4:4:4", "-quality", str(quality)]


JPEG, SMALL = jpeg(1600, 88), jpeg(1280, 85)  # small for those that have detail everywhere
# Flat colors, at full size, since the small blocks in them would blur.
PNG = ["+dither", "-colors", "256", "-strip"]
SOURCE = ("commit", "card", "driver", "size", "processors")  # what two rounds must share to stand in one table


def need(*tools):
    if missing := [t for t in tools if not shutil.which(t)]: sys.exit(f"Not installed: {', '.join(missing)}. tools/explainer/README.md lists what is needed.")


@contextlib.contextmanager
def display():
    """A desktop that nobody sees, and one rule that gives each window its size."""
    signal.signal(signal.SIGTERM, lambda *_: sys.exit("Stopped."))  # so that timeout leaves no display and no copy of a scene behind
    with tempfile.TemporaryDirectory() as folder:
        Path(folder, "kwinrulesrc").write_text(f"[General]\nOrder=size\n\n[size]\nDescription=size\nsize={WINDOW}\nsizerule=2\ntypes=1\nwmclassmatch=0\n")
        name = f"ray-explainer-{os.getpid()}"
        # With settings of its own, it would write KDE's list of programs anew in ~/.cache, and the real desktop would wait for that.
        run = subprocess.Popen(["dbus-run-session", "--", "kwin_wayland", "--virtual", "--width", "1920", "--height", "1200", "--no-lockscreen",
                                "--no-global-shortcuts", "--socket", name], env=dict(os.environ, XDG_CONFIG_HOME=folder, KDESYCOCA=f"{folder}/ksycoca"),
                               stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, start_new_session=True)
        try:
            socket = Path(os.environ["XDG_RUNTIME_DIR"], name)
            for _ in range(100):
                if socket.exists() or run.poll() is not None: break
                time.sleep(.1)
            if not socket.exists(): sys.exit("The virtual display did not start. Try: kwin_wayland --virtual")
            yield dict(os.environ, WAYLAND_DISPLAY=name, QT_QPA_PLATFORM="wayland", QT_FORCE_STDERR_LOGGING="1")
        finally:
            with contextlib.suppress(ProcessLookupError): os.killpg(run.pid, 15)
            run.wait()


def figures(line):
    words = line.split()[1:]
    return {k: float(v) for k, v in zip(words[::2], words[1::2]) if re.fullmatch(r"-?[\d.]+", v)}


class Viewer:
    """A window of Ray that takes commands and prints its figures twice a second."""

    def __init__(self, ray, scene, env):
        self.log = tempfile.NamedTemporaryFile("w+", suffix=".log")
        self.run = subprocess.Popen([ray, "--view", "--control-stdin", "--stats", "log", "--scene", scene], cwd=ROOT, env=env, text=True,
                                    stdin=subprocess.PIPE, stdout=self.log, stderr=subprocess.STDOUT)

    def __enter__(self): return self

    def __exit__(self, *_):
        self.run.terminate()
        try: self.run.wait(10)
        except subprocess.TimeoutExpired: self.run.kill()

    def text(self): return Path(self.log.name).read_text(errors="replace")

    def lines(self): return [figures(l) for l in self.text().splitlines() if l.startswith("stats ")]

    def send(self, *command): print(json.dumps(command), file=self.run.stdin, flush=True)

    def wait(self, ready, most=120):
        end = time.monotonic() + most
        while not ready():
            if self.run.poll() is not None or time.monotonic() > end: sys.exit("Ray stopped or did not get ready:\n" + self.text()[-2000:])
            time.sleep(.1)

    def drawn(self):
        """The first frames are there. New shaders take up to a minute."""
        self.wait(lambda: any("gpu-ms" in f for f in self.lines()))

    def settled(self, seconds):
        """No tile is missing in two figures, and then some time for light and eye."""
        self.wait(lambda: len(self.lines()) > 2 and not any(f.get("waiting") for f in self.lines()[-2:]))
        time.sleep(seconds)

    def turn(self, speed, seconds):
        start = last = time.monotonic()
        while (now := time.monotonic()) < start + seconds:
            self.send("turn", speed * (now - last))
            last = now
            time.sleep(1 / 60)

    def save(self, path):
        path.unlink(missing_ok=True)
        self.send("save-image", str(path))
        self.wait(lambda: path.exists() and b"IEND" in path.read_bytes()[-12:], 30)


@contextlib.contextmanager
def scene_of(shot):
    """The scene, or a copy beside it with another camera."""
    path = ROOT / shot["scene"]
    if "camera" not in shot:
        yield str(path)
        return
    text, found = re.subn(r"^\(camera .*\)$", shot["camera"], path.read_text(), flags=re.M)
    assert found == 1, f"{path} needs one line with a camera"
    copy = path.with_name(f"explainer-{os.getpid()}.scene")
    copy.write_text(text)
    try: yield str(copy)
    finally: copy.unlink()


def environment(shot, env, more={}):
    show = {"RAY_SHOW": shot["show"]} if "show" in shot else {}
    return {**env, **shot.get("env", {}), **show, **more}


def begin(viewer, shot):
    viewer.drawn()
    if "viewpoint" in shot: viewer.send("viewpoint", shot["viewpoint"])
    if "orbit" in shot: viewer.send("orbit", shot["orbit"])
    if "send" in shot: viewer.send(*shot["send"])


def size_of(png): return "%d x %d" % struct.unpack(">II", png.read_bytes()[16:24])


def drawn_to_file(command, env):
    try: run = subprocess.run(command, cwd=ROOT, env=env, timeout=180, text=True, errors="replace", stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    except subprocess.TimeoutExpired as e: sys.exit("Ray took more than three minutes:\n" + (e.stdout or b"").decode(errors="replace")[-2000:])
    if run.returncode: sys.exit(f"Ray ended with status {run.returncode}:\n{run.stdout[-2000:]}")


def picture(ray, name, shot, env, folder):
    parts = []
    for i, more in enumerate(shot.get("beside", [{}])):
        part = Path(folder, f"{name}-{i}.png")
        parts.append(part)
        with scene_of(shot) as scene:
            if "frames" in shot:
                drawn_to_file([ray, "--scene", scene, "--screenshot", part, "--frames", str(shot["frames"])], environment(shot, env, more))
                continue
            with Viewer(ray, scene, environment(shot, env, more)) as viewer:
                begin(viewer, shot)
                viewer.settled(shot.get("settle", 5))
                if "turn" in shot: viewer.turn(shot["turn"], 1.4)
                viewer.save(part)
    for part in parts:
        if (size := size_of(part)) != SIZE: sys.exit(f"{name} is {size} and not {SIZE}, so its crop would be wrong. The frame of the window has another width here: change WINDOW in explainer.py by the difference.")
    crop = ["-crop", shot["crop"], "+repage"] if "crop" in shot else []
    subprocess.run(["magick", *parts, "-alpha", "off", *crop, "+append", *(PNG if shot.get("flat") else SMALL if shot.get("small") else JPEG),
                    f"PNG8:{ROOT}/docs/media/{name}.png" if shot.get("flat") else ROOT / "docs/media" / f"{name}.jpg"], check=True)


def measure(ray, shot, env):
    """The figures of one round, the card, and the size of the picture."""
    with tempfile.TemporaryDirectory() as folder, scene_of(shot) as scene, Viewer(ray, scene, environment({**shot, "env": {"RAY_LOG_LEVELS": "1", **shot.get("env", {})}}, env)) as viewer:
        begin(viewer, shot)
        if not scene.endswith("tour.scene"): viewer.settled(3)
        before, seconds, load = len(viewer.lines()), shot.get("seconds", 5), os.getloadavg()[0]
        viewer.turn(shot["turn"], seconds) if "turn" in shot else time.sleep(seconds)
        rows = [f for f in viewer.lines()[before + 1:] if "gpu-ms" in f]
        found = {"load": round(max(load, os.getloadavg()[0]), 1)}
        found |= {k: round(statistics.median(f[k] for f in rows if k in f), 3) for k in dict.fromkeys(k for f in rows for k in f) if k != "time"}
        for k in ("gpu-ms", "frame-ms"): found[k + "-95"] = sorted(f[k] for f in rows if k in f)[int(.95 * (len(rows) - 1))]
        found["splat-rays-most"] = max(f.get("splat-rays", 0) for f in rows)
        for groups, tested in re.findall(r"^levels used .* groups (\d+) tested (\d+)", viewer.text(), re.M)[-1:]:
            found["groups"], found["groups-tested"] = int(groups), int(tested)
        device = re.search(r"^Vulkan device: (.*)$", viewer.text(), re.M)
        last = Path(folder, "size.png")
        viewer.save(last)
        return found, device[1] if device else "unknown", size_of(last)


def store(stored):
    """One line for each round, so that a change shows as few lines."""
    TIMES.write_text("{\n" + ",\n".join(f" {json.dumps(name)}: [\n  " + ",\n  ".join(map(json.dumps, rounds)) + "\n ]" for name, rounds in stored.items()) + "\n}\n")


def times(ray, names, env):
    # The last one that changed the engine or a scene, so that work on the pages keeps the rounds.
    commit = subprocess.run(["git", "log", "-1", "--format=%h", "--abbrev=7", "--", "src", "shaders", "scenes", "docs/examples", "CMakeLists.txt"], cwd=ROOT, capture_output=True, text=True).stdout.strip()
    stored = json.loads(TIMES.read_text()) if TIMES.exists() else {}
    for name in names:
        found, card, size = measure(ray, SHOTS["times"][name], env)
        source = dict(zip(SOURCE, (commit, card, driver(card), size, os.cpu_count())))
        # Another commit starts anew. Rounds of another card or driver stay, and the tables keep them apart.
        stored[name] = [r for r in stored.get(name, []) if r["commit"] == commit] + [{**source, "date": str(datetime.date.today()), **found}]
        store(stored)
        print(f"{name}: {found['gpu-ms']} ms on the card, load {found['load']:.0f}", flush=True)


def driver(card):
    """Of the card that Ray took, which need not be the first in the list."""
    out = subprocess.run(["vulkaninfo", "--summary"], capture_output=True, text=True).stdout
    for device in out.split("\nGPU")[1:]:
        facts = dict(re.findall(r"^\s*(\w+)\s*=\s*(.*?)\s*$", device, re.M))
        if facts.get("deviceName") == card: return facts.get("driverInfo", "unknown driver")
    return "unknown driver"


# ---- Tables

def ms(v): return f"{v:.1f}" if v >= .05 else "0"
def big(v): return f"{v / 1e6:.1f} million" if v >= 1e5 else f"{v:,.0f}"


def loads(rounds): return ", ".join(f"{r['load']:.0f}" for r in sorted(rounds, key=lambda r: r["load"]))


def span(rounds, key, unit=""):
    """The least and the most of all rounds."""
    low, high = ms(min(r[key] for r in rounds)), ms(max(r[key] for r in rounds))
    return (low if low == high else f"{low} to {high}") + unit


def alike(rounds):
    """Those from the same commit, card, driver, size and computer as the last one."""
    return [r for r in rounds if all(r[k] == rounds[-1][k] for k in SOURCE)]


def best(stored, name): return min(stored[name], key=lambda r: r["gpu-ms"])


def link(name):
    path = SHOTS["times"][name]["scene"]
    return f"[{name}]({path[5:] if path.startswith('docs/') else '../' + path})"


def least_and_most(values): return " to ".join(dict.fromkeys(f"{v:.0f}" for v in (min(values), max(values))))


def source(stored, names):
    """The line below a table: where its numbers come from, and how busy the computer was."""
    rounds = [r for n in names for r in stored[n]]
    lines = []
    for key in dict.fromkeys(tuple(r[k] for k in SOURCE) for r in rounds):
        commit, card, drv, size, threads = key
        own = [r for r in rounds if tuple(r[k] for k in SOURCE) == key]
        lines.append(f"{card}, {drv}, {size.replace('x', '×')}, commit {commit}, {' and '.join(sorted({r['date'] for r in own}))}, load {least_and_most([r['load'] for r in own])} on {threads} threads")
    counts = [len(stored[n]) for n in names]
    many = "One round." if max(counts) == 1 else f"{least_and_most(counts)} rounds each, and a cell with two numbers has the least and the most."
    return f"*Measured with [explainer.py](../tools/explainer/README.md): {'; '.join(lines)}. {many}*"


def table(head, align, rows): return ["| " + " | ".join(head) + " |", "| " + " | ".join(align) + " |"] + ["| " + " | ".join(r) + " |" for r in rows]


def steps(t):
    names = ["cornell", "radiosity", "pendant", "lamps", "forest", "planet", "ridge", "noon", "orbit", "town", "cornell-meadow"]
    rows = []
    for n in names:
        r = best(t, n)
        g = lambda *keys: ms(sum(r.get("gpu-" + k, 0) for k in keys)) if any("gpu-" + k in r for k in keys) else ""
        rows.append([link(n), loads(t[n]), span(t[n], "gpu-ms"), g("field"), g("camera"), g("find", "light"), g("sunrays"), g("draw", "resolve")])
    return table(["Scene", "Load", "Whole frame", "`field`", "`camera`", "`find` and `light`", "`sunrays`", "`draw` and `resolve`"], ["---"] + ["---:"] * 7, rows), names


def amounts(t):
    names = ["forest", "planet", "ridge", "noon", "orbit", "town", "cornell-meadow"]
    rows = []
    for n in names:
        r = best(t, n)
        rows.append([link(n), big(r.get("splats", 0)), big(r.get("splat-plants", 0)), big(r.get("tree-plants", 0)), " / ".join(big(r.get(k, 0)) for k in ("ground", "forest", "sky")),
                     big(r.get("splat-rays", 0) + r.get("pixel-rays", 0)), f"{r['vram-mib'] / 1024:.1f} GiB"])
    return table(["Scene", "Splats drawn", "Plants drawn as splats", "Plants in the ray tree", "Tiles of ground, forest, sky", "Rays on the list", "Graphics memory"], ["---"] + ["---:"] * 6, rows), names


def pairs(head, rows):
    return lambda t: (table(head, ["---"] + ["---:"] * (len(head) - 1), [[label] + [f"{span(t[n], 'gpu-ms', ' ms')} (load {loads(t[n])})" for n in names] for label, *names in rows]),
                      [n for _, *names in rows for n in names])


def groups(t):
    names = ["forest", "planet", "ridge"]
    return table(["Scene", "Groups tested", "Groups left", "Share"], ["---"] + ["---:"] * 3,
                 [[link(n), f"{r['groups-tested']:,}", f"{r['groups']:,}", f"{100 * r['groups'] / r['groups-tested']:.0f} %"] for n in names for r in [best(t, n)]]), names


def turn(t):
    names = ["turn-focus", "turn-even"]
    return table(["In a turn of 30 degrees per second", "On the card", "Splats drawn", "Tiles of forest"], ["---"] + ["---:"] * 3,
                 [[label, f"{span(t[n], 'gpu-ms', ' ms')} (load {loads(t[n])})", big(best(t, n)["splats"]), big(best(t, n)["forest"])] for label, n in (("With the focus", names[0]), ("The same detail everywhere", names[1]))]), names


def tour(t):
    r = t["tour"]
    return table([f"[tour](../scenes/planet/tour.scene), one minute (load {loads(r)})", "Median", "Slower in 1 of 20"], ["---", "---:", "---:"],
                 [["On the card", span(r, "gpu-ms", " ms"), span(r, "gpu-ms-95", " ms")], ["From frame to frame", span(r, "frame-ms", " ms"), span(r, "frame-ms-95", " ms")]]), ["tour"]


TABLES = {"steps": steps, "amounts": amounts, "groups": groups, "turn": turn, "tour": tour,
          "shaders": pairs(["View", "With small shaders", "The whole one everywhere"], [("The box in the meadow, from afar", "box", "box-one-shader"), ("The planet, without any shape", "planet", "planet-one-shader")]),
          "lamps": pairs(["Ten lamps", "With cells", "All traced"], [("[lamps.scene](examples/lamps.scene)", "lamps", "lamps-traced")])}


def tables():
    stored, used = {n: alike(rounds) for n, rounds in json.loads(TIMES.read_text()).items()}, set()
    for page in sorted((ROOT / "docs").glob("how-*.md")):
        def fill(m):
            used.add(m[1])
            rows, names = TABLES[m[1]](stored)
            return f"<!-- times:{m[1]} -->\n\n" + "\n".join(rows) + f"\n\n{source(stored, dict.fromkeys(names))}\n\n<!-- /times -->"
        page.write_text(re.sub(r"<!-- times:(\w+) -->.*?<!-- /times -->", fill, page.read_text(), flags=re.S))
    if missing := set(TABLES) - used: sys.exit(f"No page has a place for {', '.join(sorted(missing))}")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("what", choices=["pictures", "times", "tables"])
    parser.add_argument("names", nargs="*")
    parser.add_argument("--ray", default=str(ROOT / "build/ray"))
    args = parser.parse_args()
    if args.what == "tables": return tables()
    names = args.names or list(SHOTS[args.what])
    if unknown := [n for n in names if n not in SHOTS[args.what]]: sys.exit(f"Not in shots.json: {', '.join(unknown)}")
    if not os.access(args.ray, os.X_OK): sys.exit(f"{args.ray} is not there. Build Ray first, or name the program with --ray.")
    need("dbus-run-session", "kwin_wayland", "git" if args.what == "times" else "magick", *["vulkaninfo"] * (args.what == "times"))
    with display() as env, tempfile.TemporaryDirectory() as folder:
        if args.what == "times": return times(args.ray, names, env)
        for name in names:
            picture(args.ray, name, SHOTS["pictures"][name], env, folder)
            print(name, flush=True)


if __name__ == "__main__":
    main()
