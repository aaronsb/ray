"""The command line over a generated system, driven by text alone. Scripts stand in for Ray and the navigator's window, so it needs no display."""
import base64
import fcntl
import json
import os
import pty
import signal
import socket
import struct
import subprocess
import sys
import tempfile
import termios
import time
from pathlib import Path

BUILD = Path(sys.argv[1] if len(sys.argv) > 1 else "build-line").absolute()
ROOT = Path(__file__).resolve().parents[2]
KEPT = ROOT / "tools/system/kept-190.jsonl"
REMEMBERED = tempfile.TemporaryDirectory()  # never the folder of whoever runs this
os.environ["SPLATIVERSE_SETTINGS"] = REMEMBERED.name
STAND_IN = """#!/usr/bin/env python3
import json, os, sys, time
here = "{folder}/{name}"
with open(here + ".pids", "a") as f: print(os.getpid(), file=f)
with open(here + ".args", "w") as f: print(*sys.argv[1:], sep="\\n", file=f)
for line in sys.stdin:
    with open(here + ".in", "a") as f: f.write(line)
    if line == '["screenshot"]\\n': print("Rejected scene command: for the test", file=sys.stderr, flush=True)
    if line.startswith('["exposure"'):  # the older Ray wants a number and true or false, a new one has three modes
        words = json.loads(line)
        if os.path.exists("{folder}/a-room"): print("Rejected scene command: exposure works only on a planet.", flush=True)
        elif isinstance(words[1], str) and not (os.path.exists("{folder}/new") and isinstance(words[2], (int, float))): print("Rejected scene command: STOPS must be a number from -10 to 10.", flush=True)
        elif len(words) > 2 and not isinstance(words[2], (bool, int, float)): print("Rejected scene command: ADAPTS must be on or off.", flush=True)
        elif isinstance(words[1], str): print("The exposure is " + words[1] + ", " + str(words[2]) + " stops.", flush=True)
    if line == '["copy-address"]\\n': print("The address is terra@1,2,3,4,5", flush=True)
    if line == '["is-the-scene-there"]\\n': time.sleep(.3); print("Rejected scene command: There is no command is-the-scene-there.", flush=True)
while True: time.sleep(1)  # as Ray does when nobody can send commands any more
"""


def until(ready, what, seconds=10):
    end = time.monotonic() + seconds
    while not (found := ready()):
        assert time.monotonic() < end, what
        time.sleep(.02)
    return found


def script(text, *options, code=0):
    """What a script gives, as the lines that everybody hears."""
    run = subprocess.run([BUILD / "ray_line", KEPT, "--json", *options], input=text, capture_output=True, text=True, timeout=60)
    assert run.returncode == code, (run.returncode, run.stdout[-500:], run.stderr)
    return [json.loads(line) for line in run.stdout.splitlines()]


def all_of(lines, key):
    return [line[key] for line in lines if key in line]


def changed(lines, key):
    return [line["to"] for line in lines if line.get("changed") == key]


def value(lines, body, name):
    return next(b for b in changed(lines, "bodies")[-1] if b["id"] == body)[name]


def by_text():
    lines = script("at p4.m1\nup\nup\n")
    assert changed(lines, "at") == ["star", "p4.m1", "p4", "star"]
    assert len(changed(lines, "bodies")) == 1, "looking elsewhere has changed the bodies"

    # What is stated stays, what depends on it follows, and undo brings it back.
    before = script("")
    after = script("state p12.mass 2 jupiter\n")
    assert value(after, "p12", "mass")["origin"] == "stated" and 600 < value(after, "p12", "mass")["value"] < 700
    assert value(after, "p12", "radius") != value(before, "p12", "radius")
    assert changed(after, "stated")[-1] == {"p12.mass": "2 jupiter"} and "no longer follows" not in all_of(after, "said")[-1]
    assert "no longer follows from mass, iron" in all_of(script("state p12.radius 1\n"), "said")[-1]
    back = script("state p12.mass 2 jupiter\nundo\n")
    assert changed(back, "bodies")[-1] == changed(before, "bodies")[-1] and changed(back, "stated")[-1] == {}
    assert "p12.mass: 635.6 earth -> 1.089 earth" in all_of(back, "said")[-1] and "body" not in all_of(back, "said")[-1], "undo does not say what it brought back"
    assert "asked mass" in all_of(script("why p12.radius\n"), "said")[-1]

    # A word that lacks something asks, takes the first letters, and ends with an empty line.
    lines = script("state\np12\nmas\n3\n")
    assert next(a["options"] for a in lines if a.get("asks") == "property")[:3] == ["class", "mass", "radius"]
    assert [a["asks"] for a in lines if "asks" in a] == ["body", "property", "value", ""], lines
    assert all_of(lines, "line") == ["state p12.mass 3"] and value(lines, "p12", "mass")["value"] == 3
    lines = script("state\n\nat p4\n")
    assert all_of(lines, "line") == ["at p4"]
    assert all_of(script("state\nat p4\n"), "line") == ["at p4"], "a whole command does not end one that asks"
    assert all_of(script("at p4\n\n"), "line") == ["at p4", "at p4"], "an empty line does not repeat"

    # A filter holds bodies back in the table, and changes nothing.
    lines = script("filter class=giant\nat p4\nat star\n")
    assert changed(lines, "passing")[-1] == ["p4"] and len(changed(lines, "bodies")) == 1
    rows = [row.split()[0] for row in all_of(lines, "said")[-1].splitlines()[4:]]
    assert rows == ["star", "p4"], rows
    some = {what: changed(script(f"filter {what}\n"), "passing")[-1] for what in ("class=rock", "class=ice", "mass>1", "mass>1 class=rock", "air", "kind=moon", "kind!=moon", "mass<=0")}
    masses = {b["id"]: b["mass"]["value"] for b in changed(lines, "bodies")[0]}
    assert some["mass>1"] == [i for i, m in masses.items() if m > 1] and some["mass<=0"] == []
    assert "p9" in some["class=rock"] and "p8" in some["class=ice"] and "p8" not in some["class=rock"]
    assert some["mass>1 class=rock"] == [i for i in some["mass>1"] if i in some["class=rock"]]
    assert "p12" in some["air"] and "p9" not in some["air"] and len(some["kind=moon"]) + len(some["kind!=moon"]) == len(masses)
    lines = script("state p12.mass 3\nfilter mass>2\npan 3.5\nundo\nfilter\n")
    assert changed(lines, "filter") == ["mass>2", ""] and changed(lines, "from") == [3.5], "undo has touched the view"
    assert "p12" in changed(lines, "passing")[0] and "p12" not in changed(lines, "passing")[1], "the filter does not follow a change"
    assert changed(script("pan 3\npan +2\npan -1\nat p4\n"), "from") == [3, 5, 4, 0]
    assert all_of(script("pan 3\npan 4\npan 5\n"), "line")[-1] == "pan 5"

    # What is wrong is refused with a reason, and changes nothing.
    for wrong, reason in {"at p99": "no body p99", "state p12.nothing 3": "has no nothing", "state p99.mass 3": "no body p99", "state p12.mass much": "wants a number and a unit, such as 1.1 earth", "seed x": "whole number",
                          "nonsense": "no word nonsense", "turn 90": "Ray is not here", "load no-such-file": "No such file", "go star coast": "", "undo": "nothing to take back",
                          "ray nonsense": "Ray has no word", "ray turn 90": "Ray is not here", "snapshot p99": "no body p99", "snapshot > a.txt": ".png",
                          "filter nothing=3": "No body has nothing", "filter mass>much": "needs a number", "filter =3": "no condition", "pan far": "no number"}.items():
        lines = script(wrong + "\n", code=1)
        assert reason in all_of(lines, "refused")[-1] and all_of(lines, "refused")[-1], (wrong, lines)
        assert len(changed(lines, "bodies")) == 1, wrong

    with tempfile.TemporaryDirectory() as folder:
        # The history is a script that leads to the same place.
        first = script("state\np12\nmass\n2\nat p4\nsort orbit\nseed 7\nundo\nstate p4.m1.mass .01\n")
        again = script("\n".join(all_of(first, "line")) + "\n")
        for key in ("bodies", "at", "seed", "stated", "sort"):
            assert changed(first, key)[-1:] == changed(again, key)[-1:], key
        # A snapshot stays as it was, and looks at another body without going there.
        lines = script(f"snapshot p12 > {folder}/before.png\nstate p12.mass 30\nsnapshot p12 > {folder}/after.png\n")
        assert all_of(lines, "of") == ["p12", "p12"] and changed(lines, "at") == ["star"], lines[-1]
        before, after = Path(folder, "before.png").read_bytes(), Path(folder, "after.png").read_bytes()
        assert before[:4] == after[:4] == b"\x89PNG" and before != after
        assert "7,783" not in all_of(lines, "text")[0] and all_of(lines, "text")[0] != all_of(lines, "text")[1]
        assert "exists" in all_of(script(f"snapshot > {folder}/before.png\n", code=1), "refused")[-1]
        assert Path(folder, "before.png").read_bytes() == before, "a snapshot has written over a file"

        kept = Path(folder, "kept.jsonl")
        first = script(f"state p12.mass 2\nkeep {kept}\nload {kept}\n")
        assert value(first, "p12", "mass")["value"] == 2 and changed(first, "stated")[-1] == {}
        size = kept.stat().st_size
        assert "exists" in all_of(script(f"keep {kept}\n", code=1), "refused")[-1] and kept.stat().st_size == size, "keep has written over a file"


class Visitor:
    def __init__(self, path, name):
        self.link = socket.socket(socket.AF_UNIX)
        self.link.connect(str(path))
        self.link.setblocking(False)
        self.data = b""
        self.send(f"hello {name}")

    def send(self, text):
        self.link.sendall((text + "\n").encode())

    def heard(self):
        try:
            while more := self.link.recv(1 << 20):
                self.data += more
        except BlockingIOError:
            pass
        return [json.loads(line) for line in self.data.split(b"\n")[:-1]]


class Whole:
    """The program with a script in the place of each window."""

    def __init__(self, folder, *options):
        self.folder = folder
        for name in ("ray", "window"):
            path = folder / f"{name}.py"
            path.write_text(STAND_IN.format(folder=folder, name=name))
            path.chmod(0o755)
        self.log = open(folder / "log", "w+")
        self.run = subprocess.Popen([BUILD / "ray_line", KEPT, "--socket", folder / "s", "--shown", "p12", "--ray", folder / "ray.py", "--window", folder / "window.py", *options],
                                    stdin=subprocess.PIPE, stdout=self.log, stderr=subprocess.STDOUT, text=True)
        until((folder / "s").exists, "no socket")

    def __enter__(self):
        return self

    def __exit__(self, *_):  # nothing stays behind when a check fails
        self.run.kill()
        self.run.wait()
        for pid in filter(alive, self.pids("ray") + self.pids("window")):
            os.kill(pid, signal.SIGKILL)
        self.log.close()

    def read(self, name):
        path = self.folder / name
        return path.read_text() if path.exists() else ""

    def pids(self, name):
        return [int(p) for p in self.read(f"{name}.pids").split()]

    def type(self, text):
        self.run.stdin.write(text + "\n")
        self.run.stdin.flush()


def alive(pid):
    try:
        return Path(f"/proc/{pid}/stat").read_text().rsplit(")", 1)[1].split()[0] != "Z"
    except (FileNotFoundError, ProcessLookupError):
        return False


def by_socket(folder):
    with Whole(folder) as whole:
        one, two = Visitor(folder / "s", "one"), Visitor(folder / "s", "two")
        now = until(lambda: one.heard(), "nothing to begin with")[0]["now"]
        assert now["at"] == "star" and len(now["bodies"]) > 10
        one.send("state")
        until(lambda: any(a.get("asks") == "body" for a in two.heard()), "the question does not reach the others")
        two.send("p12")  # a click answers
        until(lambda: any(a.get("asks") == "property" for a in one.heard()), "the answer of another does not count")
        one.send("mass 2")
        until(lambda: {"line": "state p12.mass 2", "from": "one"} in one.heard() and {"line": "state p12.mass 2", "from": "one"} in two.heard(), "the two do not hear the same")
        whole.type("at p4")
        until(lambda: {"changed": "at", "to": "p4"} in one.heard() and {"line": "at p4", "from": "terminal"} in two.heard(), "typing does not reach the visitors")
        two.send("\tat p4.m")
        done = until(lambda: next((a for a in two.heard() if "completed" in a), None), "Tab has no answer over the socket")
        assert done == {"completed": "at p4.m", "offers": ["p4.m1", "p4.m3", "p4.m2"]} and not any("completed" in a for a in one.heard()), done
        late = Visitor(folder / "s", "late")
        now = until(lambda: late.heard(), "nothing for somebody who comes late")[0]["now"]
        assert now["at"] == "p4" and now["stated"] == {"p12.mass": "2"} and now["history"] == ["state p12.mass 2", "at p4"], now["history"]
        one.link.close()
        two.send("up")
        until(lambda: {"changed": "at", "to": "star"} in late.heard(), "one who leaves takes the others along")


def with_windows(folder):
    with Whole(folder, "--navigator", "--scene", "continents") as whole:
        until(lambda: whole.pids("ray") and whole.pids("window"), "the two did not start")
        until(lambda: "continents.scene" in whole.read("ray.args") and str(folder / "s") in whole.read("window.args"), "wrong arguments")
        click = Visitor(folder / "s", "navigator")
        assert until(lambda: click.heard(), "silence")[0]["now"]["worlds"]["p12"] == ["coast", "orbit", "home"]
        click.send("go p12")
        until(lambda: click.heard()[-1].get("options") == ["coast", "orbit", "home"], "go does not ask for the place")
        click.send("coast")
        until(lambda: '["viewpoint","coast"]\n' in whole.read("ray.in"), "a click does not reach Ray")
        until(lambda: any(a.get("said") == "Ray shows continents." for a in click.heard()), "nobody hears that the scene is there")
        assert not any("is-the-scene" in str(a) for a in click.heard() if "ray" not in a), "the question to Ray is heard"
        until(lambda: any("stands in for p12" in a.get("said", "") for a in click.heard()), "nothing says that this is not p12")
        # The scene comes from what is known about p12, and changes with it. Who stands there stays there.
        scene = lambda: [json.loads(a)[1] for a in whole.read("ray.in").splitlines() if a.startswith('["scene"')]
        until(lambda: any(a.get("said") == "Ray shows p12." for a in click.heard()), "the scene of p12 does not come")
        first = Path(scene()[0]).read_text()
        click.send("state star.mass 0.6 sun")
        until(lambda: '["goto","terra@1,2,3,4,5"]\n' in whole.read("ray.in"), "the camera does not come back")
        sent = [json.loads(a)[0] for a in whole.read("ray.in").splitlines()]
        assert sent[-4:] == ["copy-address", "scene", "is-the-scene-there", "goto"] and len(scene()) == 2 and Path(scene()[1]).read_text() != first, sent
        said = lambda: "\n".join(a.get("said", "") for a in click.heard())
        until(lambda: "back to where you stand" in said(), "nothing says that Ray loads")
        assert "star.class: G -> K\n" in said() and "p12.water: may be liquid -> frozen" in said(), said()
        # Several changes while Ray loads are one, and a change that p12 does not feel is none.
        click.send("undo")
        until(lambda: len(scene()) == 3, "undo does not reach Ray")
        click.send("state star.mass 0.7 sun"), click.send("state star.mass 0.8 sun"), click.send("undo")
        until(lambda: len(scene()) == 4, "a change while Ray loads gets lost")
        time.sleep(1), click.send("undo")
        until(lambda: len(scene()) == 5, "undo does not reach Ray")
        click.send("state p4.mass 200")
        time.sleep(1)
        assert len(scene()) == 5 and Path(scene()[4]).read_text() == first != Path(scene()[3]).read_text(), "Ray loads for nothing"
        whole.type("turn 90")
        until(lambda: '["turn",90]\n' in whole.read("ray.in"), "Ray's own words do not reach it")
        whole.type("ray turn 70")
        until(lambda: '["turn",70]\n' in whole.read("ray.in"), "Ray cannot be asked by name")
        click.send("go p4 coast")
        until(lambda: any(a.get("refused") for a in click.heard()), "one can go to a giant")
        whole.type("screenshot")
        until(lambda: any(a.get("refused") == "for the test" for a in click.heard()), "what Ray refuses is not heard")

        # The same name is another body in another system, and Ray does not follow there by itself.
        loads = len(scene())
        click.send(f"load {ROOT}/tools/system/kept-1797.jsonl"), click.send("state star.mass 0.7 sun")
        until(lambda: any("still shows p12 of the system before" in a.get("said", "") for a in click.heard()), "nothing says that Ray shows another system")
        click.send("go p4 orbit")
        until(lambda: len(scene()) == loads + 1 and scene()[-1].endswith("/p4.scene"), "one cannot go to a body of the other system")
        until(lambda: any(a.get("said") == "Ray shows p4." for a in click.heard()), "the scene of p4 does not come")
        for _ in range(3): click.send("undo")

        # Ray ends. The rest stays, and the next command starts Ray again.
        os.kill(whole.pids("ray")[0], signal.SIGKILL)
        until(lambda: {"changed": "running", "to": False} in click.heard(), "nobody hears that Ray has ended")
        assert alive(whole.pids("window")[0]) and whole.run.poll() is None
        click.send("go p12 orbit")
        until(lambda: any("Ray starts" in a.get("said", "") for a in click.heard()), "nothing says that Ray has to load first")
        until(lambda: len(whole.pids("ray")) == 2 and '["viewpoint","orbit"]\n' in whole.read("ray.in"), "Ray does not come back")

        # The window ends, and another one opens.
        os.kill(whole.pids("window")[0], signal.SIGKILL)
        until(lambda: any("The navigator has crashed" in a.get("said", "") for a in click.heard()), "nobody hears that the window has ended")
        whole.type("turn 80")
        until(lambda: '["turn",80]\n' in whole.read("ray.in"), "typing stops with the window")
        whole.type("navigator")
        until(lambda: len(whole.pids("window")) == 2, "no new window")

        whole.run.send_signal(signal.SIGTERM)
        whole.run.wait(10)
        until(lambda: not any(alive(p) for p in whole.pids("ray") + whole.pids("window")), "something stays behind")


class Navigator:
    """The real window, on a display that nobody sees."""

    def __init__(self, folder, *options):
        self.log = open(folder / f"navigator-{time.monotonic_ns()}", "w+")
        self.run = subprocess.Popen([BUILD / "ray_navigator", "--socket", folder / "s", "--draw", ROOT / "tools/navigator/navigator.py", "--tell", *options],
                                    stdout=self.log, stderr=subprocess.DEVNULL, env=dict(os.environ, QT_QPA_PLATFORM="offscreen"))

    def shows(self):
        return [told for line in Path(self.log.name).read_text().splitlines() if "shows" in (told := json.loads(line))]

    def panes(self):
        return [told["panes"] for line in Path(self.log.name).read_text().splitlines() if "panes" in (told := json.loads(line))][-1:]

    def width(self, pane):
        return [told[pane] for line in Path(self.log.name).read_text().splitlines() if "panes" in (told := json.loads(line))][-1]

    def follows(self, body, **more):
        return until(lambda: (last := self.shows()[-1:]) and last[0]["shows"] == body and all(last[0][k] == v for k, v in more.items()) and last[0], f"a window does not show {body} {more}: {self.shows()[-1:]}", 20)

    def close(self):
        self.run.terminate()
        self.run.wait(10)


def two_navigators(folder):
    plates = folder / "plates"
    plates.mkdir()
    with Whole(folder, "--plates", str(plates), "--plate", "") as whole:
        one, two = Navigator(folder), Navigator(folder)
        try:
            one.follows("star", plates=0), two.follows("star", plates=0)
            until(lambda: one.shows()[-1]["places"] == two.shows()[-1]["places"] > 20, "two windows show different things")
            whole.type("at p4")
            one.follows("p4"), two.follows("p4")
            until(lambda: one.shows()[-1]["places"] == two.shows()[-1]["places"], "two windows show different things")
            # As wide as its place, next to the scroll bar, or as narrow as it can be.
            until(lambda: all(w.shows()[-1]["width"] in (960, w.shows()[-1]["room"]) for w in (one, two)), "the figure does not fit its window")
            one.close()
            whole.type("at p4.m1")
            two.follows("p4.m1")
            until(lambda: two.panes() == ["Figure Light Line"], "a new window does not look as it should")
            one = Navigator(folder, "--values")
            one.follows("p4.m1")
            until(lambda: one.panes() == ["Figure Light Line Values"], "the values do not open")
            until(lambda: one.width("figure") > one.width("values") > 100, "the values take the room of the figure")
            one.close()
            one = Navigator(folder)
            until(lambda: one.panes() == ["Figure Light Line Values"], "the arrangement is not remembered")
            one.follows("p4.m1")
            assert one.shows()[0]["shows"] == "p4.m1", "a new window does not begin where the line stands"
            whole.type("snapshot p4")
            until(lambda: '"snapshot":"p4"' in Path(two.log.name).read_text(), "no snapshot in a window")
            assert two.shows()[-1]["shows"] == "p4.m1", "a snapshot has changed what the window looks at"
            # What the filter holds back steps back in both, but never the body at the left.
            whole.type("up")
            whole.type("filter class=rock")
            one.follows("p4", back=4), two.follows("p4", back=4)  # three moons, and the star on the way back
            whole.type("filter")
            one.follows("p4", back=0), two.follows("p4", back=0)
            whole.type("at p4.m1")
            one.follows("p4.m1"), two.follows("p4.m1")
            # A picture that arrives later comes into both.
            (folder / "p4.m1.png").write_bytes((ROOT / "docs/media/system-navigator.png").read_bytes())
            (folder / "p4.m1.png").rename(plates / "p4.m1.png")
            one.follows("p4.m1", plates=1), two.follows("p4.m1", plates=1)
            # It shows the body as it was, so it goes when the body changes.
            whole.type("state p4.m1.mass .02")
            one.follows("p4.m1", plates=0), two.follows("p4.m1", plates=0)
            whole.type("undo")
            one.follows("p4.m1", plates=1), two.follows("p4.m1", plates=1)
        finally:
            one.close(), two.close()


def light(folder):
    """The pane for the light follows the body and its star, and what is set."""
    with Whole(folder) as whole:
        whole.type("set panes Light Line")  # alone, or it lies behind the figure and draws nothing
        until(lambda: (kept := Path(REMEMBERED.name) / "navigator").exists() and "panes Light Line\n" in kept.read_text(), "the line does not keep the panes")
        one = Navigator(folder)
        told = lambda: [t for line in Path(one.log.name).read_text().splitlines() if "light" in (t := json.loads(line))]
        shows = lambda why, **those: until(lambda: (last := told()[-1:]) and all(last[0]["light"].get(k) == v for k, v in those.items()) and last[0], f"the light does not {why}: {[t['light'] for t in told()[-1:]]}", 20)
        try:
            star = shows("begin at the star", star="star", body="", air="none", mapping="eye", exposure="eye", stops=0)
            whole.type("at p4.m1")
            there = shows("follow the body", star="star", body="p4.m1")["light"]
            assert there["kelvin"] == star["light"]["kelvin"] and there["light"] > 0
            whole.type("state star.mass .6 sun")
            until(lambda: told()[-1]["light"]["kelvin"] < there["kelvin"] and told()[-1]["light"]["light"] < there["light"], "the light does not follow the star", 20)
            whole.type("undo")
            shows("follow undo", kelvin=there["kelvin"], light=there["light"])
            whole.type("set mapping vegetation")
            whole.type("set exposure camera -1.5")
            places = shows("follow the settings", mapping="vegetation", exposure="camera", stops=-1.5, drawn="eye")["places"]
            # What one can click is what the line takes.
            assert {p["to"] for p in places if p["what"] == "mapping"} == {"eye", "near-infrared", "vegetation", "titan", "h-alpha"}, places
            assert {p["to"] for p in places if p["what"] == "exposure"} == {"eye", "camera", "fixed"} and [(p["from"], p["to"]) for p in places if p["what"] == "stops"] == [(-10, 10)], places
            whole.type("set mode light")
            until(lambda: told()[-1]["mode"] == "light", "the light keeps its dark picture", 20)
            whole.type("set mode dark")
            until(lambda: told()[-1]["mode"] == "dark", "the light keeps its light picture", 20)
            assert not [line for line in Path(one.log.name).read_text().splitlines() if "shows" in json.loads(line)], "a figure that nobody sees is drawn"
        finally:
            one.close()


def draws_what_is_missing(folder):
    """A program draws the bodies without a picture, the shown one first, and again after a change."""
    drawer = folder / "drawer.py"
    drawer.write_text(f"""#!/usr/bin/env python3
import json, sys
mass = {{b["id"]: b["mass"]["value"] for b in map(json.loads, sys.stdin) if "mass" in b}}
with open("{folder}/drawn", "a") as f: print(*sys.argv[3:], file=f)
for body in sys.argv[3:]: open(sys.argv[2] + "/" + body + ".png", "w").write(str(mass.get(body))), print(body, flush=True)
""")
    drawer.chmod(0o755)
    with Whole(folder, "--plate", drawer) as whole:
        one = Visitor(folder / "s", "one")
        plates = Path(until(lambda: one.heard(), "silence")[0]["now"]["plates"])
        drawn = lambda: whole.read("drawn").split()  # several programs share the bodies
        firsts = lambda: {line.split()[0] for line in whole.read("drawn").splitlines()}
        until(lambda: (plates / "p4.m1.png").exists() and len(list(plates.iterdir())) == 16, "not all bodies are drawn")
        assert "p12" in firsts() and len(drawn()) == 16, "the shown one is not among the first"
        one.send("at p4"), one.send("up")
        until(lambda: any(a.get("line") == "up" for a in one.heard()), "silence")
        assert len(drawn()) == 16, "looking elsewhere draws anew"
        one.send("at p4"), one.send("state p12.mass 3")
        until(lambda: (plates / "p12.png").exists() and (plates / "p12.png").read_text() == "3", "a changed body keeps its old picture")
        assert set(drawn()[16:]) <= {"p12"}, "bodies that did not change are drawn anew"
        assert {"changed": "plates", "to": str(plates)} in one.heard(), "nobody hears that pictures have come"


def killed(folder):
    with Whole(folder, "--navigator", "--scene", "continents") as whole:
        until(lambda: whole.pids("ray") and whole.pids("window"), "the two did not start")
        whole.run.kill()
        whole.run.wait(10)
        until(lambda: not any(alive(p) for p in whole.pids("ray") + whole.pids("window")), "windows outlive a killed parent")


def in_a_terminal(pictures):
    pid, screen = pty.fork()
    if not pid:
        os.execv(BUILD / "ray_line", ["ray_line", str(KEPT)])
    os.set_blocking(screen, False)
    seen = b""

    def look():
        nonlocal seen
        try:
            seen += os.read(screen, 1 << 16)
        except BlockingIOError:
            pass

    def shows(text, what):
        nonlocal seen
        until(lambda: look() or text in seen, what)
        seen = seen[seen.index(text) + len(text):]

    fcntl.ioctl(screen, termios.TIOCSWINSZ, struct.pack("HHHH", 50, 150, 1500, 1000))
    shows(b"\x1b[c", "it does not ask what the terminal can")
    os.write(screen, (b"\x1b_Gi=31;OK\x1b\\" if pictures else b"") + b"\x1b[?62;c")
    shows(b"ype a command", "no prompt")
    os.write(screen, b"snapshot p4\r")
    if pictures:
        shows(b"\x1b_Ga=T,f=100", "no picture")
        until(lambda: look() or b"m=0;" in seen and b"\x1b\\" in seen[seen.index(b"m=0;"):], "the picture does not end")
        whole = seen[:seen.index(b"\x1b\\", seen.index(b"m=0;"))]
        parts = [part.split(b";", 1)[1] for part in whole.split(b"\x1b\\")]
        picture = base64.b64decode(b"".join(parts))
        assert picture[:4] == b"\x89PNG" and struct.unpack(">I", picture[16:20])[0] == 1500, "the picture is not as wide as the terminal"
        shows(b"ype a command", "no prompt after a picture")
    else:
        shows(b"-dark.png", "no file for a terminal without pictures")
    os.write(screen, b"at p4.m\t")
    shows(b"p4.m1", "Tab shows no names")
    os.write(screen, b"1\r")
    shows(b"> at p4.m1\r\n", "the line is not run")
    os.write(screen, b"state\r")
    shows(b"state which body?", "no question")
    os.write(screen, b"\x1b")
    shows(b"nothing changed", "Escape does not end the question")
    os.write(screen, b"quit\r")
    assert os.waitstatus_to_exitcode(os.waitpid(pid, 0)[1]) == 0
    os.close(screen)


SLOW_PLATE = """#!/usr/bin/env python3
import os, subprocess, sys, time
with open("{folder}/plate.pids", "a") as f: print(os.getpid(), *sys.argv[3:], file=f)
data = sys.stdin.buffer.read()
for one in sys.argv[3:]:
    time.sleep(.25)
    if one == "p13": print("plate: p13 for the test", file=sys.stderr)
    else: subprocess.run(["{plate}", *sys.argv[1:3], one], input=data)
"""


def pictures(folder):
    """They come after any change, one by one, and never show a body as it no longer is."""
    slow = folder / "plate.py"
    slow.write_text(SLOW_PLATE.format(folder=folder, plate=BUILD / "plate"))
    slow.chmod(0o755)
    right = {}  # by the bodies: what their pictures have to be

    def drawn(bodies):
        key = json.dumps(bodies)
        if key not in right:
            with tempfile.TemporaryDirectory() as fresh:
                ids = [b["id"] for b in bodies if b["kind"] != "ring" and b["id"] != "p13" and b.get("class", {}).get("value")]
                subprocess.run([BUILD / "plate", "--fill", fresh, *ids], input="\n".join(map(json.dumps, bodies)), text=True, check=True, stdout=subprocess.DEVNULL)
                right[key] = {f.stem: f.read_bytes() for f in Path(fresh).iterdir()}
        return right[key]

    with Whole(folder, "--plate", str(slow)) as whole:
        one = Visitor(folder / "s", "one")
        until(one.heard, "silence")
        runs = lambda: [line.split() for line in whole.read("plate.pids").splitlines()]
        bodies = lambda: next(a["now"]["bodies"] if "now" in a else a["to"] for a in reversed(one.heard()) if "now" in a or a.get("changed") == "bodies")
        place = Path(one.heard()[0]["now"]["plates"])

        samples = []  # what there was to see, looked at later, since that takes longer than drawing

        def shows():
            """How many there are."""
            files = {}
            for f in place.iterdir():
                try:
                    files[f.stem] = f.read_bytes()
                except FileNotFoundError:
                    pass  # it has just gone
            samples.append((bodies(), files))
            until(lambda: sum(alive(int(run[0])) for run in runs()) <= 4, "too many draw at once", 2)
            return len(files)

        def all_there():
            until(lambda: shows() == count, "pictures are missing", 30)
            time.sleep(.3)
            shows()
            # The folder is ready a moment before the bodies are told, so a sample may also fit the next ones.
            for (was, files), (then, _) in zip(samples, samples[1:] + samples[-1:]):
                wrong = [id for id, data in files.items() if data not in (drawn(was).get(id), drawn(then).get(id))]
                assert not wrong, f"{wrong} show another state"
            assert samples[-1][1].keys() == drawn(bodies()).keys()
            samples.clear()

        count = 15  # without p13
        all_there()
        assert {run[1] for run in runs()} == {"star", "p12", *[b["id"] for b in bodies() if b.get("parent") == "star"][:2]}, "what one looks at does not come first"
        until(lambda: any(a.get("said") == "plate: p13 for the test" for a in one.heard()), "nobody hears what cannot be drawn")
        assert len(runs()) == 4, "what cannot be drawn is tried again"

        # A change, and another one while the pictures come.
        first = bodies()
        one.send("state star.mass 0.6 sun")
        until(lambda: bodies() != first and 2 < shows() < count, "no pictures come after a change")
        small = bodies()
        one.send("state star.mass 0.8 sun")
        until(lambda: bodies() not in (first, small) and len(runs()) == 12, "nothing is drawn after a second change")
        until(lambda: not any(alive(int(run[0])) for run in runs()[:8]), "it goes on drawing what nobody needs", .5)
        until(lambda: 0 < shows() < count, "no pictures come after a second change")
        all_there()
        assert drawn(first)["p12"] != drawn(small)["p12"] != drawn(bodies())["p12"], "the change does not show at all"

        # Back again. What was drawn once is there at once.
        one.send("undo")
        until(lambda: bodies() == small and shows() > 2, "undo brings no pictures")
        all_there()
        before = len(runs())
        one.send("undo")
        until(lambda: bodies() == first, "undo does not work")
        until(lambda: shows() == count, "the first pictures are not there at once", 1)
        all_there()
        assert len(runs()) == before, "it draws what is there already"

        # Craters follow from the age of the star, though no planet says so.
        old = drawn(first)
        one.send("state star.age 0.5")
        until(lambda: any("star.age" in str(a.get("line")) for a in one.heard()) and bodies() != first, "the star does not change")
        all_there()
        assert drawn(bodies())["p2"] != old["p2"], "the age does not show"
        one.send("undo")
        until(lambda: bodies() == first, "undo does not work")
        all_there()
        before = len(runs())

        # The body one looks at, and what circles it, come first.
        one.send("at p4")
        one.send("state star.mass 0.9 sun")
        until(lambda: len(runs()) == before + 4, "nothing is drawn")
        assert {run[1] for run in runs()[before:]} == {"p4", "p12", "p4.m1", "p4.m3"}, runs()[before:]
        whole.run.send_signal(signal.SIGTERM)
        whole.run.wait(10)
        until(lambda: not any(alive(int(run[0])) for run in runs()), "something draws on after the end")


def main():
    by_text()
    in_a_terminal(True)
    in_a_terminal(False)
    for part in (by_socket, with_windows, two_navigators, light, draws_what_is_missing, pictures, killed):
        with tempfile.TemporaryDirectory() as folder:
            part(Path(folder))
    print("The command line works by text, over its socket, in a terminal and with windows that show what it says.")


if __name__ == "__main__":
    main()
