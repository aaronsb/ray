"""The command line over a generated system, driven by text alone. Scripts stand in for Ray and the navigator's window, so it needs no display."""
import base64
import fcntl
import json
import os
import pty
import re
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
if "--help" in sys.argv:
    print("  --walk  Walk or fly from the start" if os.path.exists("{folder}/walks") else "  --view  Open just the scene viewer")
    sys.exit()
if "--forms" in sys.argv:  # what a scene can say, asked by the line itself
    if os.path.exists("{folder}/sky"): print("planet seed landforms sea snow bare ice\\nsun azimuth elevation toward\\ndistant at r axis turn color light picture rings\\nfar-lights")
    sys.exit(0 if os.path.exists("{folder}/sky") else 1)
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
    if line.startswith('["goto","1-plates'):  # west of longitude 0 all is sea, east of it 812.4 m high
        at = [float(v) for v in json.loads(line)[1].split("@")[1].split(",")]
        deep = (0 if at[1] < 0 else 812.4) - at[2]
        if deep > .05 and not os.path.exists("{folder}/says-no-height"): print("This address is %.*f m below the %s, so the view is from there." % (deep < 1000, deep, "surface of the sea" if at[1] < 0 else "ground"), flush=True)
    if line == '["is-this-the-ground"]\\n': print("Rejected scene command: There is no command is-this-the-ground.", flush=True)
    if line == '["copy-address"]\\n': print("The address is terra@1,2,3,4,5", flush=True)
    if line.startswith('["scene"') and os.path.exists("{folder}/refuses"): print("Rejected scene command: " + line.split('"')[3] + " did not open, and the scene stays as it was.", flush=True)
    if line.startswith('["scene"') and os.path.exists("{folder}/dies"): sys.exit(3)
    if line == '["is-the-scene-there"]\\n': time.sleep(2 if os.path.exists("{folder}/slow") else .3); print("Rejected scene command: There is no command is-the-scene-there.", flush=True)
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

    # A belt is one of the bodies around its star, with its edges where others have one distance.
    said = "\n".join(all_of(script(f"load {ROOT}/tools/system/kept-278.jsonl\nlist\ntree\ngrep belt\nat b2\nup\nfilter kind=belt\n"), "said"))
    assert "10 planets, 2 belts, 1 with air" in said and said.count("1.74 to 6.94 au") == 2 and '2 bodies for "belt"' in said and "2 of 30 bodies: b2, b1" in said, said

    # Bodies from many systems. Each row leads to one, and a kind is a name for conditions.
    lines = script("find 300 sea>.9 water=liquid\nfind 300 ocean\nfind 300 kinds\nfind 3 hot-giant\n")
    said = all_of(lines, "said")
    rows = lambda text: [row.split() for row in text.splitlines()[2:]]
    assert "of 300 systems" in said[0] and "seed" in said[0].splitlines()[1] and rows(said[0]), said[0]
    assert [r[:2] for r in rows(said[1])] == [r[:2] for r in rows(said[0])] and "of the kind ocean" in said[1], said[1]
    table = {r[0]: int(r[1].replace(",", "")) for r in rows(said[2])}
    assert len(table) == 13 and table["ocean"] == len(rows(said[1])) and table["ice"] > 500, table
    assert said[3].startswith("No body of the kind hot-giant in 3 systems"), said[3]
    seed, body = rows(said[1])[0][:2]
    lines = script(f"seed {seed} {body}\n")
    assert changed(lines, "at")[-1] == body and changed(lines, "seed")[-1] == seed and value(lines, body, "sea")["value"] >= .9 and "liquid" in value(lines, body, "water")["value"], lines
    refused = all_of(script("find hats>3\nfind 0 ocean\n", code=1), "refused")
    assert refused == ["There is no property hats.", "find looks through 1 to 20,000 systems."], refused

    # The generator says where the bodies stand, and nobody here makes it up.
    placed = changed(script("at star\n"), "bodies")[-1]
    assert all(len(b[name]["value"]) == 3 for b in placed if b["kind"] in ("planet", "moon") for name in ("to-nearest", "ahead", "place", "axis")), "the bodies come without their places"

    # Invented stars around an invented one, the same ones whatever somebody states. Nobody makes up those around the sun.
    around = changed(script("seed 5\nstate star.mass 1.2\n"), "signs")
    assert len(around) == 2 and around[0] != around[1], "the stars around change with something else than the system, or not with it"
    for signs in around:
        assert [s["kind"] for s in signs].count("galaxy") == 1 and 4 <= len(signs) <= 7 and len({s["name"] for s in signs}) == len(signs), signs
        assert all(s["origin"] == "made up" and s["distance"] > 0 and abs(sum(x * x for x in s["toward"]) - 1) < 1e-6 for s in signs)
    sun = subprocess.run([BUILD / "ray_line", ROOT / "tools/system/sun.jsonl", "--json"], input="at star\n", capture_output=True, text=True, timeout=60)
    assert not any(changed([json.loads(line) for line in sun.stdout.splitlines()], "signs")), "the sun has invented neighbors"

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
                          "nonsense": "no word nonsense", "turn 90": "Ray is not here", "load no-such-file": "No such file", "go star coast": "", "picture p4": "Nothing here can draw a body", "undo": "nothing to take back",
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


def names_from_here():
    """Short names go from the body that one looks at, and the history has the whole ones."""
    lines = script("at p4\nat m1\nwhy mass\nwhy ../mass\nat ..\nwhy m1.mass\nstate m1 mass 2\nat p12\nwhy water\nstate mass 2 earth\nat p4/m1\nat ../m2\nat .\nat /p12\nwhy ..\nmass\n")
    whole = ["at p4", "at p4.m1", "why p4.m1.mass", "why p4.mass", "at p4", "why p4.m1.mass", "state p4.m1.mass 2", "at p12", "why p12.water", "state p12.mass 2 earth", "at p4.m1", "at p4.m2", "at p4.m2", "at p12", "why star.mass"]
    assert all_of(lines, "line") == whole, all_of(lines, "line")
    typed = [e.get("typed") for e in ended(lines)]
    assert typed[:4] == [None, "at m1", "why mass", "why ../mass"] and typed[-1] is None, typed
    # The same script says the same again, from wherever one begins.
    assert changed(script("at p8\n" + "\n".join(whole) + "\n"), "bodies")[-1] == changed(lines, "bodies")[-1]
    # A whole name comes before a short one.
    assert all_of(script("at p12\nwhy p4.mass\nat p4.m1\nat p4\n"), "line")[1:] == ["why p4.mass", "at p4.m1", "at p4"]
    for wrong, reason in {"at m1": "no body m1", "at p12\nwhy watr": "no body watr, and p12 has no value", "at ..": "star circles nothing", "at p4\ngo coast": "p4 is none", "at p4\nat m9": "no body m9"}.items():
        assert reason in all_of(script(wrong + "\n", code=1), "refused")[-1], wrong
    with tempfile.TemporaryDirectory() as folder:
        twice = Path(folder, "twice.jsonl")
        twice.write_text((ROOT / "tools/system/sun.jsonl").read_text() + '{"id":"earth.mass","parent":"earth","mass":0.001,"orbit":"200000 km"}\n')
        run = subprocess.run([BUILD / "ray_line", twice, "--json"], input="at earth\nstate mass 3\n", capture_output=True, text=True, timeout=60)
        lines = [json.loads(line) for line in run.stdout.splitlines()]
        assert "earth.mass" in (why := all_of(lines, "refused")[-1]) and " or " in why and len(changed(lines, "bodies")) == 1, why


def names_from_unix():
    """Each does what a word of ours does, and none hides a word of Ray's."""
    lines = script("ls\nls -la\ncd p4\npwd\nls\ncd m1\ncat\ncd ..\ncd\ncd p4/m2\ncd /\ncat p12\nls p4/\nman cd\nman\n")
    whole = ["list", "list", "at p4", "where", "list", "at p4.m1", "values", "at p4", "at star", "at p4.m2", "at star", "values p12", "list p4", "help cd", "help"]
    assert all_of(lines, "line") == whole, all_of(lines, "line")
    same = script("\n".join(whole) + "\n")
    assert all_of(lines, "said") == all_of(same, "said"), "a name from Unix does something else than its word"
    assert [e.get("typed", e["command"]) for e in ended(lines)][:4] == ["ls", "ls -la", "cd p4", "pwd"]
    where = next(e["summary"] for e in ended(lines) if e["command"] == "where")
    assert where == "/p4   p4, giant planet, kept-190.jsonl", where
    values = next(e for e in ended(lines) if e["command"] == "values p12")["details"]
    assert ["mass", "1.089 earth", "drawn"] in values["rows"] and values["clicks"][0].startswith("why p12."), values["rows"][:3]
    words = next(e for e in ended(script("list commands\n")))["details"]["rows"]
    also = {name.split()[0] for _, _, says in words if "Also: " in says for name in says.split("Also: ")[1].rstrip(".").split(", ")}
    assert also == {"ls", "cd", "pwd", "cat", "man", "history", "exit"} and not also & {row[0] for row in words}, "a name hides a word"
    assert not {"clear", "find"} & also, "Ray has these, and one of them takes away all bodies"
    assert all(word in all_of(lines, "said")[-1] for word in ("Also: ls", "Also: cat"))
    # The end, from wherever somebody asks for it, and the history before it.
    lines = script("ls\nat p4\nhistory\nexit\n")
    assert all_of(lines, "line")[-1] == "quit" and ended(lines)[2]["details"]["rows"] == [["list"], ["at p4"]], ended(lines)[2]


def from_here_down():
    """A tree of what circles what, and a search that hides nothing."""
    def rows(text):
        return [row for row in ended(script(text))[-1]["details"]["rows"]]

    tree = [row[0] for row in rows("tree\n")]
    assert tree[0] == "star" and tree[1:5] == ["   p9", "   p13", "      1 small moon", "   p5"] and tree[-5:] == ["   p4", "      m1", "      m2", "      1 small moon", "   p8"], tree
    every = [row[0].strip() for row in rows("tree -a\n")]
    assert len(every) == 16 and every[-5:] == ["p4", "m1", "m3", "m2", "p8"]
    last = lambda text: ended(script(text))[-1]
    assert last("tree\n")["summary"] == "16 bodies, 3 of them small and only counted"
    assert last("tree\n")["details"]["clicks"][3] == "tree -a p13", "a click on small ones does not spell them out"
    assert [r[0] for r in rows("at p4\ntree\n")] == ["p4", "   m1", "   m2", "   1 small moon"] and last("at p4\ntree -a m1\n")["command"] == "tree -a p4.m1"
    assert "p8" in [r[0].strip() for r in rows("filter class=ice\ntree\n")] and "p12" not in [r[0].strip() for r in rows("filter class=ice\ntree\n")]
    assert "takes -a" in all_of(script("tree -b\n", code=1), "refused")[0]
    load = f"load {ROOT}/tools/system/kept-1797.jsonl\n"
    big = [r[0].strip() for r in rows(load + "tree\n")]
    assert "r1" in big and "3 small moons, 1 thin ring" in big and "5 small moons" in big, big

    found = lambda text, before="": {r[0]: r[2] for r in rows(f"{before}grep {text}\n")}
    assert found("LIQUID") == dict.fromkeys(("p12", "p6", "p3"), "water: may be liquid") and "p8" in found("water")
    assert set(found("ice")) == {"p4.m1", "p4.m3", "p4.m2", "p8"} and found("can stay")["p12"] == "air: can stay"
    assert found("p1")["p13.m1"] == "name" and all(where == "kind" for where in found("moon").values()) and "p12" in found("sea")
    assert found("ring", load) == {"p16": "ring: p16.r1", "p16.r1": "kind", "p1": "ring: p1.r1", "p1.r1": "kind"}
    assert found("liquid", "filter class=ice\n"), "the search holds back what the filter does"
    assert last("grep ice\n")["details"]["clicks"][0] == "at p4.m1" and not any(changed(script("grep ice\n"), "passing"))
    assert last("grep nothing\n")["summary"].startswith("Nothing here has") and [a["asks"] for a in script("grep\nice\n") if "asks" in a][:1] == [""]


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
        assert done == {"completed": "at p4.m", "of": "at p4.m", "offers": ["p4.m1", "p4.m3", "p4.m2"]} and not any("completed" in a for a in one.heard()), done
        late = Visitor(folder / "s", "late")
        now = until(lambda: late.heard(), "nothing for somebody who comes late")[0]["now"]
        assert now["at"] == "p4" and now["stated"] == {"p12.mass": "2"} and now["history"] == ["state p12.mass 2", "at p4"], now["history"]
        one.link.close()
        two.send("up")
        until(lambda: {"changed": "at", "to": "star"} in late.heard(), "one who leaves takes the others along")


def completes(folder):
    """Tab knows what each word takes."""
    with Whole(folder) as whole:
        one = Visitor(folder / "s", "one")
        worlds = until(lambda: one.heard(), "silence")[0]["now"]["worlds"]

        def tab(text):
            before = sum("completed" in a for a in one.heard())
            one.send("\t" + text)
            answer = until(lambda: [a for a in one.heard() if "completed" in a][before:], f"no answer to {text}")[0]
            assert answer["of"] == text, answer
            return answer["completed"], answer["offers"]

        assert tab("set ") == ("set ", ["mode", "size", "lines", "atlas", "atlas-with-others", "exposure", "mapping"]) and tab("set ex") == ("set exposure ", [])
        assert tab("set exposure c") == ("set exposure camera", []) and "vegetation" in tab("set mapping ")[1]
        # Kept systems have short names, and any other file goes folder by folder.
        assert tab("load ") == ("load ", ["1797", "190", "278", "kinds", "sun"]) and tab("load 17") == ("load 1797", [])
        assert tab(f"load {ROOT}/tools/sys") == (f"load {ROOT}/tools/system/", [])
        assert tab(f"load {ROOT}/tools/system/kept-1") == (f"load {ROOT}/tools/system/kept-1", [f"{ROOT}/tools/system/kept-{n}.jsonl" for n in (1797, 190)])
        # Only where one can go.
        there = tab("go ")[1]
        assert "p12" in there and not {"star", "p4"} & set(there) and set(there) == set(worlds), there
        assert tab("go p12 c") == ("go p12 coast", []) and tab("go sta") == ("go sta", [])
        assert {"p4", "p12"} < set(tab("at p")[1]) and tab("at p12") == ("at p12", []) and tab("state p12.mas") == ("state p12.mass ", [])
        assert {"class", "mass", "water"} < set(tab("filter ")[1]) and tab("filter mass>1 wate")[0] == "filter mass>1 water"
        assert set(tab("filter class=")[1]) == {"class=G", "class=rock", "class=giant", "class=ice"} and tab("filter class!=r") == ("filter class!=rock", [])
        assert {"set", "state", "scene"} < set(tab("help s")[1]) and tab("help fil") == ("help filter", [])
        assert tab("loa") == ("load ", []) and tab("und") == ("undo", []) and tab("scen") == ("scene ", [])
        assert tab("scene pend") == ("scene pendant", ["pendant", "pendant-tour"]) and tab("ray scene pend")[0] == "ray scene pendant"
        # What a value offers, the filter understands, also for values of several words.
        for word, passing in (("air=stay", "p12"), ("class=ice", "p4.m1")):
            one.send("filter " + word)
            until(lambda: any(a.get("changed") == "passing" and passing in (a["to"] or []) for a in one.heard()), f"{word} finds nothing")
        # From a planet its moons and its values have short names, which come first.
        one.send("at p4")
        until(lambda: {"changed": "at", "to": "p4"} in one.heard(), "nobody goes to p4")
        assert tab("at ")[1][:4] == ["m1", "m3", "m2", "star"] and tab("at m1") == ("at m1", []) and tab("why m1.wat")[1] == ["m1.water", "m1.water-by-light"]
        assert "class" in tab("why ")[1] and tab("state rad") == ("state radius ", []) and tab("at ../p1")[1] == ["../p13", "../p1", "../p12"]
        assert "m1" in tab("go ")[1] and tab("go m1 su") == ("go m1 surface", [])
        one.send("at p12")
        until(lambda: {"changed": "at", "to": "p12"} in one.heard(), "nobody goes to p12")
        assert tab("go ")[1][:3] == ["coast", "orbit", "home"] and tab("go co") == ("go coast", [])
        one.send("at star")
        assert tab("ls sys") == ("ls systems", []) and tab("cd p1")[1] == tab("at p1")[1] != []
        assert tab("cat p12") == ("cat p12", []) and tab("man filt") == ("man filter", []) and tab("hist") == ("history", []) and tab("cd") == ("cd ", [])
        # An answer goes on with the word that waits.
        one.send("go")
        until(lambda: any(a.get("asks") == "body" and set(a["options"]) == set(worlds) for a in one.heard()), "go asks for bodies where one cannot go")
        assert tab("p12 co") == ("p12 coast", []) and tab("undo") == ("undo", [])
        one.send("load"), one.send("1797")
        until(lambda: any(a.get("changed") == "seed" and a["to"].endswith("kept-1797.jsonl") for a in one.heard()), "a short name does not load")


def lists(folder):
    """What a list prints is what Tab offers, and what one can do with it."""
    with Whole(folder) as whole:
        one = Visitor(folder / "s", "one")
        until(lambda: one.heard(), "silence")

        def tab(text):
            before = sum("completed" in a for a in one.heard())
            one.send("\t" + text)
            return until(lambda: [a for a in one.heard() if "completed" in a][before:], f"no answer to {text}")[0]["offers"]

        def answer(text):
            before = len(ended(one.heard()))
            one.send(text)
            return until(lambda: ended(one.heard())[before:], f"no answer to {text}")[0]

        def names(text):
            return [row[0] for row in answer(text)["details"]["rows"]]

        assert tab("list ") == ["systems", "settings", "mappings", "scenes", "commands", "places", "changes", "history"], "the lists that fit do not come first"
        around = answer("list")
        assert around["summary"] == "10 planets, 4 with air" and around["open"] and around["details"]["columns"][0] == "body", around
        rows = {row[0]: row for row in around["details"]["rows"]}
        assert rows["p12"] == ["p12", "rock planet", "0.993 au", "can stay", "", "coast, orbit, home"] and rows["p4"][-2:] == ["3", ""], rows
        assert around["details"]["clicks"] == [f"at {name}" for name in rows]
        assert answer("filter class=giant") and names("list") == ["p4"] and "9 held back by the filter class=giant" in answer("list")["summary"]
        answer("filter"), answer("at p4")
        assert names("list") == ["m1", "m3", "m2"] == tab("at m") and names("list p4") == ["m1", "m3", "m2"] and names("list ..") == list(rows)
        assert "Ray cannot show p4" in answer("list places")["summary"] and answer("list m1")["summary"] == "Nothing circles p4.m1."
        answer("at p12"), answer("state mass 2 earth")
        assert tab("list ")[0] == "places" and tab("list ")[4] == "changes" and tab("list se") == [] and tab("list p")[:2] == ["places", "p9"]
        for what, asks in {"places": "go p12 ", "systems": "load ", "settings": "set ", "mappings": "set mapping ", "scenes": "scene ", "commands": "help "}.items():
            assert names("list " + what) == tab(asks) != [], f"list {what} and Tab differ"
        # A setting says what holds, also if nobody has chosen it.
        assert [row[1] for row in answer("list settings")["details"]["rows"]] == ["desktop (default)", "as the screen needs it (default)", "summary (default)", "open (default)", "closed (default)", "eye (default)", "eye (default)"]
        answer("set mode dark")
        assert answer("list settings")["details"]["rows"][0][1] == "dark" and answer("set mode none")["summary"] == "Mode: desktop"
        answer("set size 2")
        assert answer("set size none")["summary"] == "Size: as the screen needs it"
        one.send("set exposure")
        until(lambda: any(a.get("prompt") == "set exposure, now eye. To what?" for a in one.heard()), "the question does not say what holds")
        one.send("")
        assert answer("list changes")["details"]["rows"] == [["p12.mass", "2 earth"]] and "no list of nothing" in answer("list nothing")["refused"]
        # Each row does what it says.
        for what in ("changes", "places", "mappings", "commands", "history", "scenes", "systems"):
            click = answer("list " + what)["details"]["clicks"][-1]
            assert "refused" not in answer(click), click


def ended(lines):
    """The entries for people, once their commands are done, each as it was last."""
    return list({e["id"]: e for e in all_of(lines, "entry") if e["done"]}.values())


def entries(folder):
    # Beside the whole answer, which a script needs, stand a summary and the values as data.
    lines = script("state star.mass 0.6 sun\nundo\nstate p12.mass\n2\nat p4\nnonsense\nhelp\nstate p5.mass 3000\n", "--shown", "p12", code=1)
    less, back, own, look, wrong, words, push = ended(lines)
    assert less["summary"] == "star G to K, p12 light 0.99 to 0.13, water frozen" and less["by"] == "" and less["command"] == "state star.mass 0.6 sun", less["summary"]
    assert "star.class: G -> K" in "\n".join(all_of(lines, "said")), "a script does not get the whole answer any more"
    table = less["details"]
    rows = table["rows"]
    assert table["columns"] == ["body", "value", "before", "after"] and ["star", "class", "G", "K"] in rows[:table["first"]] and ["p12", "water", "may be liquid", "frozen"] in rows[:table["first"]]
    assert {r[0] for r in rows[:table["first"]]} == {"star", "p12"} and len({tuple(r[:2]) for r in rows}) == len(rows) > 100
    assert ["star", "radius", "690,948 km", "461,804 km"] in rows
    # What the summary leaves out: all but the class, the light, the water, and the mass that was stated.
    assert less["more"] == len(rows) - 4 and table["bodies"] == len({r[0] for r in rows[table["first"]:]})
    first, second = changed(lines, "bodies")[:2]
    here = lambda bodies, id, name: next(b for b in bodies if b["id"] == id)[name]["value"]
    assert all(here(first, id, name) != here(second, id, name) for id, name, *_ in rows), "a value is told that did not change"
    assert back["summary"] == "star K to G, p12 light 0.13 to 0.99, water may be liquid", back["summary"]
    assert own["command"] == "state p12.mass 2" and "refused" not in own, own
    assert look["summary"] == "looks at p4, with 3 around it" and "view" not in look and "\nbody" in look["details"]["text"]
    assert "no word nonsense" in wrong["refused"] and "summary" not in wrong
    assert words["open"] and "state BODY.PROPERTY VALUE" in words["details"]["text"]
    assert "p5" in push["summary"], push["summary"]
    assert ended(script("state p12.mass 2\nundo\n"))[1]["summary"] == "p12 mass 2 earth to 1.089 earth"
    lines = script("state star.mass 0.6 sun\nshow 1\nshow\nshow 99\n", code=1)
    assert "may be liquid" in ended(lines)[1]["details"]["text"]
    assert all_of(lines, "said")[-1].count("\n") > 100 and "no answer 99" in all_of(lines, "refused")[-1]

    with Whole(folder) as whole:
        pane, other = Visitor(folder / "s", "navigator"), Visitor(folder / "s", "other")
        until(lambda: pane.heard(), "nothing to begin with")
        # What a hand drags is one entry that changes, from what was there before the hand came.
        for k in range(1, 6):
            pane.send(f"@light set exposure camera -{k}")
        until(lambda: any(e["command"] == "set exposure camera -5" for e in ended(other.heard())), "a pane's setting does not arrive")
        drag, = ended(other.heard())
        assert drag["by"] == "light" and drag["summary"] == "exposure camera, -5 stops" and drag["details"]["rows"] == [["exposure", "eye", "camera -5"]], drag
        assert drag["details"]["commands"] == ["set exposure camera -5"]
        assert {"line": "set exposure camera -5", "from": "navigator"} in other.heard(), "the mark of the pane stays in the command"
        # A moved view does not come between two settings. Another pane, or somebody who types, does.
        pane.send("@system pan 3"), pane.send("@system pan 4"), pane.send("@light set mapping vegetation")
        until(lambda: len(ended(other.heard())) == 2 and "mapping" in ended(other.heard())[0]["summary"], "two settings of one pane are not one entry")
        drag, view = ended(other.heard())
        assert drag["summary"] == "exposure camera, -5 stops, mapping vegetation" and view["view"] and view["summary"].startswith("strip moved to p") and view["command"] == "pan 4", (drag, view)
        whole.type("set exposure eye")
        until(lambda: len(ended(other.heard())) == 3, "typing does not begin another entry")
        pane.send("@light set exposure fixed")
        until(lambda: len(ended(other.heard())) == 4, "a pane goes on with an entry although somebody typed meanwhile")
        assert ended(other.heard())[3]["details"]["rows"] == [["exposure", "eye", "fixed"]]
        # An empty line repeats what somebody typed, and not what a pane did.
        whole.type("")
        until(lambda: len(ended(other.heard())) == 5 and ended(other.heard())[4]["command"] == "set exposure eye", "an empty line repeats what a pane did")
        # What Ray says to a command stands in its entry, once, and a script hears it as well.
        whole.type("go p12 coast"), whole.type("go p12 orbit")
        until(lambda: len(ended(other.heard())) == 7, "going somewhere is no entry")
        first, second = ended(other.heard())[5:]
        assert first["notes"].count("Ray starts.") == 1 and second["notes"].count("Ray does this once it has loaded.") == 1, (first, second)
        assert {"said": "Ray does this once it has loaded.", "from": "ray"} in other.heard()
        late = Visitor(folder / "s", "late")
        now = until(lambda: late.heard(), "nothing for somebody who comes late")[0]["now"]
        assert [e["id"] for e in now["entries"]] == [1, 2, 3, 4, 5, 6, 7] and now["entries"] == ended(other.heard()), "who comes late sees other entries"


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
        until(lambda: "p12.water: may be liquid -> frozen" in said(), "nothing says what the change did")
        assert "Ray loads it again." not in said(), "the line says what a window shows by itself"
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

        click.send("exit")  # typed into a window, it ends all of it
        whole.run.wait(10)
        until(lambda: not any(alive(p) for p in whole.pids("ray") + whole.pids("window")), "something stays behind")


class Navigator:
    """The real window, on a display that nobody sees."""

    def __init__(self, folder, *options):
        self.log = open(folder / f"navigator-{time.monotonic_ns()}", "w+")
        self.run = subprocess.Popen([BUILD / "ray_navigator", "--socket", folder / "s", "--draw", ROOT / "tools/navigator/navigator.py", "--tell", *options],
                                    stdout=self.log, stderr=subprocess.DEVNULL, env=dict(os.environ, QT_QPA_PLATFORM="offscreen"))

    def shows(self):
        return [told for line in Path(self.log.name).read_text().split("\n")[:-1] if "shows" in (told := json.loads(line))]

    def panes(self):
        return [told["panes"] for line in Path(self.log.name).read_text().split("\n")[:-1] if "panes" in (told := json.loads(line))][-1:]

    def width(self, pane):
        return [told[pane] for line in Path(self.log.name).read_text().split("\n")[:-1] if "panes" in (told := json.loads(line))][-1]

    def follows(self, body, **more):
        return until(lambda: (last := self.shows()[-1:]) and last[0]["shows"] == body and all(last[0][k] == v for k, v in more.items()) and last[0], f"a window does not show {body} {more}: {self.shows()[-1:]}", 20)

    def close(self):
        self.run.terminate()
        self.run.wait(10)


def two_navigators(folder):
    plates = folder / "plates"
    plates.mkdir()
    with Whole(folder, "--plates", str(plates)) as whole:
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
            until(lambda: two.panes() == ["Figure Light Orbits Line"], "a new window does not look as it should")
            one = Navigator(folder, "--values")
            one.follows("p4.m1")
            until(lambda: one.panes() == ["Figure Light Orbits Line Values"], "the values do not open")
            until(lambda: one.width("figure") > one.width("values") > 100, "the values take the room of the figure")
            one.close()
            one = Navigator(folder)
            until(lambda: one.panes() == ["Figure Light Orbits Line Values"], "the arrangement is not remembered")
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
            # The heading is that of the system which shows.
            for text, title in ((f"load {ROOT}/tools/system/kept-1797.jsonl", "Seed 1797"), ("seed 5", "Seed 5"), (f"load {KEPT}", "Seed 190, as it was shown on 25 December 2026"), (f"load {ROOT}/tools/system/kept-1797.jsonl", "Seed 1797")):
                whole.type(text)
                one.follows("star", title=title), two.follows("star", title=title)
        finally:
            one.close(), two.close()


def light(folder):
    """The pane for the light follows the body and its star, and what is set."""
    with Whole(folder) as whole:
        whole.type("set panes Light Line")  # alone, or it lies behind the figure and draws nothing
        until(lambda: (kept := Path(REMEMBERED.name) / "navigator").exists() and "panes Light Line\n" in kept.read_text(), "the line does not keep the panes")
        one = Navigator(folder)
        told = lambda: [t for line in Path(one.log.name).read_text().split("\n")[:-1] if "light" in (t := json.loads(line))]
        shows = lambda why, **those: until(lambda: (last := told()[-1:]) and all(last[0]["light"].get(k) == v for k, v in those.items()) and last[0], f"the light does not {why}: {[t['light'] for t in told()[-1:]]}", 20)
        try:
            star = shows("begin at the star", star="star", body="", air="none", mapping="eye", exposure="eye", stops=0)
            assert [t["active"] for line in Path(one.log.name).read_text().split("\n")[:-1] if "active" in (t := json.loads(line))] == ["Line"], "the keys do not go to the line at first"
            # As long as nobody has chosen a planet, it is the one that Ray shows.
            whole.type("go p12 coast")
            shows("take the body that Ray shows", star="star", body="p12", air=None)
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
            # And what somebody clicks there stands in the history under the name of the pane.
            Visitor(folder / "s", "navigator").send("@light set exposure camera 2")
            until(lambda: any("[>] light exposure camera, 2 stops" in json.loads(line).get("past", "") for line in Path(one.log.name).read_text().split("\n")[:-1]), "the history does not say what the light pane did")
            whole.type("set exposure camera -1.5")
            whole.type("set mode light")
            until(lambda: told()[-1]["mode"] == "light", "the light keeps its dark picture", 20)
            whole.type("set mode dark")
            until(lambda: told()[-1]["mode"] == "dark", "the light keeps its light picture", 20)
            assert not [line for line in Path(one.log.name).read_text().split("\n")[:-1] if "shows" in json.loads(line)], "a figure that nobody sees is drawn"
        finally:
            one.close()


def sizes(folder):
    """Letters and figures get larger while the window is open, and the next window has them so too."""
    with Whole(folder) as whole:
        one = Navigator(folder)
        told = lambda n: [t["size"] for line in Path(n.log.name).read_text().split("\n")[:-1] if "size" in (t := json.loads(line))]
        try:
            before = one.follows("star")["width"]
            whole.type("set size 1.5")
            until(lambda: told(one)[-1:] == [1.5] and one.shows()[-1]["width"] >= 1.5 * 960 > before * .9, f"the figure does not get larger: {before}, {one.shows()[-1:]}", 20)
            whole.type("set size 1.3")
            until(lambda: any("size: it takes" in line for line in Path(one.log.name).read_text().split("\n")[:-1]), "a size between the quarters is not refused")
            assert told(one)[-1] == 1.5
            two = Navigator(folder)
            try:
                until(lambda: two.shows() and two.shows()[-1]["width"] >= 1.5 * 960, "the next window forgets the size", 20)
                assert all(s["width"] >= 1.5 * 960 for s in two.shows()) and not told(two), "the next window begins with another size"
            finally:
                two.close()
            whole.type("set size none")
            until(lambda: told(one)[-1] == 1 and one.shows()[-1]["width"] < 1.5 * 960, "the size does not go back", 20)
        finally:
            one.close()


def orbits(folder):
    """The pane with the orbits goes where the line goes. orbits_test.cpp clicks into it."""
    with Whole(folder) as whole:
        whole.type("set panes Orbits Line")  # alone, or it lies behind the figure and draws nothing
        until(lambda: (kept := Path(REMEMBERED.name) / "navigator").exists() and "panes Orbits Line\n" in kept.read_text(), "the line does not keep the panes")
        one = Navigator(folder)
        told = lambda: [t for line in Path(one.log.name).read_text().split("\n")[:-1] if "orbits" in (t := json.loads(line))]
        shows = lambda at, *bodies: until(lambda: (last := told()[-1:]) and last[0]["orbits"] == at and not last[0]["moving"] and {*bodies} <= {p.get("body") for p in last[0]["places"]}, f"the orbits do not show {at} with {bodies}", 20)
        try:
            shows("star", "p12", "p4")
            whole.type("at p4")
            shows("p4", "p4.m1")
            whole.type(f"load {KEPT.with_name('kept-1797.jsonl')}")
            shows("star", "p16")
        finally:
            one.close()
        whole.type("set panes none"), whole.type("set arrangement none")
        until(lambda: "panes" not in (Path(REMEMBERED.name) / "navigator").read_text(), "the line does not forget the panes")


def surfaces(folder):
    """The window asks what is known of the surface of the body one looks at, and again when its climate changes."""
    with Whole(folder) as whole:
        one = Navigator(folder)
        told = lambda: [t for line in Path(one.log.name).read_text().splitlines() if "surface" in (t := json.loads(line))]
        regions = lambda body, why: until(lambda: (last := told()[-1:]) and last[0]["surface"] == body and last[0], why, 20)["regions"]
        try:
            whole.type("at p12")
            before = regions("p12", "nothing is known of p12")
            assert before[0] == "sea" and len(before) > 2, before
            whole.type("state star.mass .6 sun")
            until(lambda: told()[-1]["regions"] == ["sea", "EF"], "a colder star does not change the regions", 20)
            whole.type("at p1")
            assert not regions("p1", "p1 says nothing") and "no air" in told()[-1]["says"][0], told()[-1]
        finally:
            one.close()


def anywhere(folder):
    """go takes any latitude and longitude, and finds the ground there by what Ray says."""
    refused = all_of(script("go p12 31.5 N\ngo p12 95 N 14 W\ngo 31.5 N 14 W\ngo p12 3 N 4 E high\ngo p12 3 N 4 S\ngo p12 31,5 14 7\ngo p4 3 N 4 E\n", code=1), "refused")
    assert [r.split()[0] for r in refused] == ["A", "Latitude", "go", "Behind", "A", "A", "p4"], refused
    with Whole(folder) as whole:
        one = Visitor(folder / "s", "one")
        until(lambda: one.heard(), "silence")
        inside = lambda: [json.loads(line) for line in whole.read("ray.in").splitlines()]
        gone = lambda: [a[1] for a in inside() if a[0] == "goto"]
        lands = lambda count, where: until(lambda: len(gone()) == count and gone()[-1], f"Ray does not come to {where}: {gone()}")
        said = lambda: "\n".join(a.get("said", "") for a in one.heard())
        whole.type("go p12 31.5n, 14 E"), whole.type("stats")  # what somebody says meanwhile leaves the camera on its way
        assert lands(3, "land").startswith("1-plates-sea0.11@31.5000000,14.0000000,814.40,"), gone()
        # Once deep, once closer for another digit, and then on the ground.
        assert [float(a.split(",")[2]) for a in gone()] == [-1000, 312, 814.4], gone()
        assert ["viewpoint", "there"] in inside() and "(viewpoint there " in Path(whole.read("ray.args").splitlines()[-1]).read_text()
        assert {"line": "go p12 31.5 N 14 E", "from": "terminal"} in one.heard() and "the sun stands 10 degrees high" in said(), said()
        assert "below the ground" not in said() and "is-this" not in str([a for a in one.heard() if "ray" not in a]), "what the line asks for itself is heard"
        whole.type("go p12 31.5 S 14 W")
        assert float(lands(6, "the sea").split(",")[2]) == 30 and gone()[-1].startswith("1-plates-sea0.11@-31.5000000,-14.0000000,"), gone()
        until(lambda: "There is sea. The camera is 30 m above the water." in said(), "nobody says that this is the sea")
        whole.type("go p12 31.5 S 14 W orbit")
        assert lands(7, "the orbit").endswith(",5000000.00,0.00,-90.00"), gone()
        # A change of the light leaves somebody there. While the camera is on its way, it goes on to the same place.
        whole.type("state star.mass 0.6 sun")
        assert lands(8, "where it was") == "terra@1,2,3,4,5"
        # A Ray that says nothing about heights gets a camera above all mountains.
        (folder / "says-no-height").touch()
        whole.type("go p12 10 N 20 E")
        assert float(lands(10, "above it").split(",")[2]) == 9000 and until(lambda: "does not say how high" in said(), "no word about it")
        # These places are among the others: in the list, and for Tab.
        whole.type("at p12"), whole.type("list places")
        rows = until(lambda: [e["details"]["rows"] for e in ended(one.heard()) if e["command"] == "list places"], "no list")[0]
        assert [r[0] for r in rows][-4:] == ["10 N 20 E", "31.5 S 14 W orbit", "31.5 S 14 W", "31.5 N 14 E"], rows

        def tab(text):
            before = sum("completed" in a for a in one.heard())
            one.send("\t" + text)
            answer = until(lambda: [a for a in one.heard() if "completed" in a][before:], f"no answer to {text}")[0]
            return answer["completed"], answer["offers"]

        assert tab("go p12 10") == ("go p12 10 N 20 E", []) and tab("go 10") == ("go 10 N 20 E", []) and tab("go p12 31.5 N ") == ("go p12 31.5 N 14 E", [])
        assert tab("go p12 10 N 20 E o") == ("go p12 10 N 20 E orbit", []) and tab("go p12 7 S 8 W ") == ("go p12 7 S 8 W orbit", [])
        assert "31.5 N 14 E" in tab("go p12 ")[1] and tab("why map") == ("why map", []) and tab("why p12.ma") == ("why p12.ma", ["p12.mass", "p12.map"])
        # The next system has another p12.
        whole.type("seed 5"), whole.type("undo"), whole.type("why p12.map")
        until(lambda: "poles get more light" in said() and "How dry a place is" in said(), "nothing says what the map is based on")


def draws_what_is_missing(folder):
    """A program draws the bodies without a picture, the shown one first, and again after a change."""
    drawer = folder / "drawer.py"
    drawer.write_text(f"""#!/usr/bin/env python3
import json, sys
mass = {{b["id"]: b["mass"]["value"] for b in map(json.loads, sys.stdin) if "mass" in b}}
if sys.argv[1] != "--fill":  # one body large, as `picture` wants it
    if sys.argv[1] == "p9": sys.exit("no light")
    if sys.argv[1] == "p8": import time; time.sleep(60)
    print("guessed: wind", file=sys.stderr), print(sys.argv[1:], mass[sys.argv[1]], end=""), sys.exit()
with open("{folder}/drawn", "a") as f: print(*sys.argv[3:], file=f)
for body in sys.argv[3:]: open(sys.argv[2] + "/" + body + ".png", "w").write(str(mass.get(body))), print(body, flush=True)
""")
    drawer.chmod(0o755)
    with Whole(folder, "--plate", drawer) as whole:
        one = Visitor(folder / "s", "one")
        plates = Path(until(lambda: one.heard(), "silence")[0]["now"]["plates"])
        drawn = lambda: [line.split() for line in whole.read("drawn").splitlines()]
        until(lambda: (plates / "p4.m1.png").exists() and len(list(plates.iterdir())) == 16, "not all bodies are drawn")
        assert drawn()[0][0] == "p12" and len(drawn()[0]) == 16
        one.send("at p4"), one.send("state p12.mass 3")
        until(lambda: (plates / "p12.png").exists() and (plates / "p12.png").read_text() == "3", "a changed body keeps its old picture")
        assert len(drawn()) == 2, "looking elsewhere draws anew"
        assert {"changed": "plates", "to": str(plates)} in one.heard(), "nobody hears that pictures have come"
        # One body large comes when it is ready, and shows what is stated now.
        one.send("picture p12"), one.send("picture"), one.send("picture m1"), one.send("picture p9"), one.send("picture p99")
        large = lambda: {a["of"]: a for a in one.heard() if "picture" in a}
        until(lambda: large().keys() == {"p12", "p4", "p4.m1"}, "no large picture")
        assert Path(large()["p12"]["picture"]).read_text() == "['p12', '900'] 3" and large()["p12"]["text"] == "p12 guessed: wind", large()
        refused = lambda: [a["refused"] for a in one.heard() if "refused" in a]
        until(lambda: sorted(refused()) == ["The picture of p9 cannot be drawn. no light", "There is no body p99."], f"a picture that fails: {refused()}")
        one.send("go p4 orbit")
        until(lambda: refused()[-1:] == ["p4 is a giant. This Ray draws only bodies with ground."], f"why Ray has no p4: {refused()}")
        # The end does not wait for one that is being drawn, and calls it no fault.
        one.send("picture p8")
        until(lambda: any("picture of p8" in a.get("said", "") for a in one.heard()), "nothing says that a picture comes")
        whole.type("quit"), whole.run.wait(5)
        assert not any("p8" in text for text in refused()) and "p8 cannot" not in whole.read("log"), whole.read("log")[-300:]


def loading(folder):
    """Everybody hears that Ray loads, and how that ends, and the window shows it."""
    with Whole(folder) as whole:
        one, other = Navigator(folder), Visitor(folder / "s", "other")
        heard = lambda: [a["to"] for a in other.heard() if a.get("changed") == "loading"]
        ends = lambda: [a for a in heard() if "done" in a]
        strip = lambda: [t["strip"] for line in Path(one.log.name).read_text().split("\n")[:-1] if "strip" in (t := json.loads(line))]
        said = lambda: sum(a.get("said") == "Ray shows p12." for a in other.heard())
        try:
            one.follows("star")
            whole.type("go p12 coast")
            until(lambda: ends() == [{"of": "p12", "done": "shows"}], "nobody hears that Ray shows")
            assert len(heard()) == 2 and heard()[0]["of"] == "p12" and heard()[0]["for"] < 300, heard()
            until(lambda: strip() == ["Ray is loading p12", ""], f"the strip: {strip()}")
            # Two changes in a row are one load that goes on.
            (folder / "slow").touch()
            whole.type("state star.mass .6 sun")
            until(lambda: len(heard()) == 3, "nobody hears that it loads again")
            whole.type("state star.mass .7 sun")
            late = Visitor(folder / "s", "late")
            now = until(lambda: late.heard(), "nothing for somebody who comes late")[0]["now"]["loading"]
            assert now["of"] == "p12" and "done" not in now, now
            until(lambda: len(ends()) == 2, "the second load does not end")
            assert len(heard()) == 5 and heard()[3]["for"] > 1500, f"two loads: {heard()}"
            (folder / "slow").unlink()
            # Ray refuses the scene, and shows the one before.
            (folder / "refuses").touch()
            shown = said()
            whole.type("undo")
            until(lambda: len(ends()) == 3, "a refused scene loads for ever")
            assert ends()[-1]["done"] == "refused" and said() == shown, ends()
            (folder / "refuses").unlink()
            until(lambda: strip()[-1] == "Ray did not open p12.", f"the strip: {strip()}")
            (folder / "dies").touch()
            whole.type("undo")
            until(lambda: len(ends()) == 4, "Ray has ended and still loads")
            until(lambda: strip()[-1] == "Ray has ended with code 3 while it was loading p12.", f"the strip: {strip()}")
        finally:
            one.close()
        # Without a window the line says it in words.
        (folder / "dies").unlink()
        whole.type("go p12 coast")
        until(lambda: len(ends()) == 5, "Ray does not start again")
        whole.type("state star.mass .6 sun")
        until(lambda: any("Ray loads it again." in str(a) for a in other.heard()), "nobody says that Ray loads")


def sky(folder):
    """A Ray that can draw other bodies gets them, and a night of its own."""
    (folder / "sky").touch()
    (folder / "walks").touch()
    plate = folder / "plate.py"
    plate.write_text(f"""#!/usr/bin/env python3
import json, sys
bodies = [json.loads(line) for line in sys.stdin]
if sys.argv[1] == "--map":
    with open("{folder}/maps", "a") as f: print(*sys.argv[2:], *(b["id"] for b in bodies), file=f)
    print(sys.argv[2:], bodies[-1]["radius"]["value"], end="")
""")
    plate.chmod(0o755)
    with Whole(folder, "--plate", plate) as whole:
        one = Visitor(folder / "s", "one")
        assert until(lambda: one.heard(), "silence")[0]["now"]["worlds"]["p4.m1"] == ["surface", "orbit", "night", "home"]
        scene = lambda: Path(whole.read("ray.args").splitlines()[-1]).read_text()
        whole.type("go p4.m1 surface")
        until(lambda: whole.read("ray.args"), "Ray does not start")
        day = scene()
        assert "--walk" in whole.read("ray.args").splitlines(), "nobody can fly from the start"
        assert '(distant "p4" ' in day and '(distant "p4.m1" ' not in day
        maps = lambda: [line.split() for line in whole.read("maps").splitlines()]
        assert [m[:2] for m in maps()] == [["p4", "2048"], ["p4.m2", "512"]] and maps()[0][2:] == ["star", "p4"], maps()
        face = Path(re.search(r'"p4" [^\n]*\(picture "(.*?)"\)', day)[1])
        assert face.read_text().startswith("['p4', '2048']") and re.search(r'"p6" [^\n]*\(color ', day), day[-3000:]
        stars = Path(whole.read("ray.args").splitlines()[-1]).with_name("sky.lights").read_text().splitlines()
        assert '(far-lights "sky.lights")' in day and len(stars) > 5000 and len(stars[1].split()) == 7
        until(lambda: '["viewpoint","surface"]\n' in whole.read("ray.in"), "no surface")
        assert "(bare 0.3500 0.3500 0.3500)" in day and "(sea " not in day and "(ice " not in day, "a moon of ice has a sea, or plants"
        whole.type("go p4.m1 orbit")  # the same hour, so the same scene
        until(lambda: '["viewpoint","orbit"]\n' in whole.read("ray.in"), "no orbit")
        assert '["scene"' not in whole.read("ray.in"), "the orbit loads another scene"
        whole.type("go p4.m1 night")
        other = until(lambda: [json.loads(line)[1] for line in whole.read("ray.in").splitlines() if line.startswith('["scene"')], "the night is no scene of its own")
        assert '["viewpoint","night"]' in until(lambda: '["viewpoint","night"]' in whole.read("ray.in") and whole.read("ray.in"), "no night")
        assert re.search(r"\(sun .*?\)\)?", Path(other[0]).read_text())[0] != re.search(r"\(sun .*?\)\)?", day)[0], "the sun stands where it stood"
        # A change keeps the night, and goes back to where one stood.
        whole.type("state star.mass 0.6 sun")
        until(lambda: whole.read("ray.in").count('["scene"') == 2, "the change does not reach Ray")
        assert len(maps()) == 4, "only a change of its own star or of the body draws a map anew"
        assert "at night" in " ".join(a.get("said", "") for a in one.heard())
        # A giant has one place, out in space.
        assert one.heard()[0]["now"]["worlds"]["p4"] == ["orbit"], one.heard()[0]["now"]["worlds"]
        whole.type("go p4 orbit")
        far = until(lambda: whole.read("ray.in").count('["scene"') == 3 and [json.loads(line)[1] for line in whole.read("ray.in").splitlines() if line.startswith('["scene"')][-1], "one cannot go to a giant")
        assert '(distant "p4" ' in Path(far).read_text() and "(viewpoint coast" not in Path(far).read_text()
        until(lambda: any("p4 from space, 200,000 km" in a.get("said", "") for a in one.heard()), "nobody says where one is")
        until(lambda: '["viewpoint","orbit"]' in whole.read("ray.in").split('["scene"')[-1], "the camera does not go there")
        whole.type("go p4 coast")
        until(lambda: any("coast" in a.get("refused", "") for a in one.heard()), "a giant has a coast")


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
    os.write(screen, b"cd ..\r")
    shows(b"> cd ..\r\n", "it does not show what was typed")
    shows(b"p4 > ", "the prompt does not say where one is")
    os.write(screen, b"\x0c")
    shows(b"\x1b[H\x1b[2J", "Ctrl+L does not empty the terminal")
    shows(b"p4 > ", "no prompt after that")
    # An answer is short here, and says how one gets all of it.
    os.write(screen, b"state star.mass 0.6 sun\r")
    shows(b"star G to K", "no summary")
    shows(b"more   show 4", "it does not say how to see the rest")
    assert b"-> K" not in seen, "the whole answer stands there as well"
    os.write(screen, b"show 4\r")
    shows(b"luminosity", "show does not show the values")
    os.write(screen, b"undo\r")
    shows(b"star K to G", "undo has no summary")
    os.write(screen, b"state\r")
    shows(b"state which body?", "no question")
    os.write(screen, b"\x1b")
    shows(b"nothing changed", "Escape does not end the question")
    os.write(screen, b"quit\r")
    assert os.waitstatus_to_exitcode(os.waitpid(pid, 0)[1]) == 0
    os.close(screen)


def main():
    by_text()
    names_from_here()
    names_from_unix()
    from_here_down()
    in_a_terminal(True)
    in_a_terminal(False)
    for part in (by_socket, completes, lists, entries, with_windows, two_navigators, loading, light, orbits, sizes, surfaces, anywhere, draws_what_is_missing, sky, killed):
        with tempfile.TemporaryDirectory() as folder:
            part(Path(folder))
    print("The command line works by text, over its socket, in a terminal and with windows that show what it says.")


if __name__ == "__main__":
    main()
