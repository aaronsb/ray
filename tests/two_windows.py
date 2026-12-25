"""The parent of Ray and the navigator, with a script in the place of each. Needs no display."""
import json
import os
import signal
import subprocess
import sys
import tempfile
import time
from pathlib import Path

PARENT = Path(sys.argv[1] if len(sys.argv) > 1 else "build/ray_windows").absolute()
STAND_IN = """#!/usr/bin/env python3
import os, sys, time
here = "{folder}/{name}"
with open(here + ".pids", "a") as f: print(os.getpid(), file=f)
with open(here + ".args", "w") as f: print(*sys.argv[1:], sep="\\n", file=f)
for line in sys.stdin:
    with open(here + ".in", "a") as f: f.write(line)
    if line == '["screenshot"]\\n': print("Rejected scene command: for the test", file=sys.stderr, flush=True)
while True: time.sleep(1)  # as Ray does when nobody can send commands any more
"""


def until(ready, what, seconds=10):
    end = time.monotonic() + seconds
    while not ready():
        assert time.monotonic() < end, what
        time.sleep(.02)


class Pair:
    def __init__(self, folder):
        self.folder = folder
        for name in ("ray", "window"):
            path = folder / f"{name}.py"
            path.write_text(STAND_IN.format(folder=folder, name=name))
            path.chmod(0o755)
        self.say = folder / "say"  # what the window's stand-in prints
        window = folder / "window.py"
        window.write_text(window.read_text().replace("for line in sys.stdin:", f"""import threading
def talk():
    seen = 0
    while True:
        text = open("{self.say}").read() if os.path.exists("{self.say}") else ""
        if len(text) > seen: print(text[seen:], end="", flush=True)
        seen = len(text)
        time.sleep(.02)
threading.Thread(target=talk, daemon=True).start()
for line in sys.stdin:"""))
        self.log = open(folder / "log", "w+")
        self.run = subprocess.Popen([PARENT, "continents", "--system", "none", "--shown", "p1", "--ray", folder / "ray.py", "--window", window],
                                    stdin=subprocess.PIPE, stdout=self.log, stderr=subprocess.STDOUT, text=True)
        until(lambda: self.pids("ray") and self.pids("window"), "the two did not start")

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

    def click(self, *command):
        with open(self.say, "a") as f:
            f.write(json.dumps({"ray": command}) + "\n")

    def type(self, text):
        self.run.stdin.write(text + "\n")
        self.run.stdin.flush()

    def told(self):
        return [json.loads(line) for line in self.read("window.in").splitlines()]


def alive(pid):
    try:
        return Path(f"/proc/{pid}/stat").read_text().rsplit(")", 1)[1].split()[0] != "Z"
    except FileNotFoundError:
        return False


def main():
    with tempfile.TemporaryDirectory() as folder, Pair(Path(folder)) as pair:
        assert "--control-stdin" in pair.read("ray.args") and "continents.scene" in pair.read("ray.args")
        until(lambda: pair.told(), "the window hears nothing")
        assert pair.told()[0]["viewpoints"] == ["coast", "orbit"] and pair.told()[0]["running"], pair.told()

        pair.click("viewpoint", "coast")
        until(lambda: '["viewpoint","coast"]\n' in pair.read("ray.in"), "a click does not reach Ray")
        pair.type("turn 90")
        until(lambda: '["turn",90]\n' in pair.read("ray.in"), "typed words do not reach Ray")
        pair.click("no-such-command")
        pair.type("no-such-command")
        until(lambda: pair.read("log").count("no-such-command") >= 2 and any("no-such-command" in t.get("said", "") for t in pair.told()), "a wrong command is not refused")
        assert "no-such-command" not in pair.read("ray.in")
        pair.type("screenshot")
        until(lambda: any("Rejected" in t.get("said", "") for t in pair.told()), "the window does not hear what Ray refuses")

        # Ray ends. The window stays, and its next command starts Ray again.
        os.kill(pair.pids("ray")[0], signal.SIGKILL)
        until(lambda: pair.told()[-1].get("running") is False, "the window does not hear that Ray has ended")
        assert alive(pair.pids("window")[0]) and pair.run.poll() is None
        pair.click("viewpoint", "orbit")
        until(lambda: len(pair.pids("ray")) == 2 and '["viewpoint","orbit"]\n' in pair.read("ray.in"), "Ray does not come back")

        # The window ends. Ray stays, and typing still works.
        os.kill(pair.pids("window")[0], signal.SIGKILL)
        until(lambda: "The navigator has crashed" in pair.read("log"), "nothing says that the window has ended")
        pair.type("turn 80")
        until(lambda: '["turn",80]\n' in pair.read("ray.in"), "typing stops with the window")
        pair.type("windows")
        until(lambda: len(pair.pids("window")) == 2, "the window does not come back")

        pair.run.send_signal(signal.SIGTERM)
        pair.run.wait(10)
        until(lambda: not any(alive(p) for p in pair.pids("ray") + pair.pids("window")), "something stays behind")

    with tempfile.TemporaryDirectory() as folder, Pair(Path(folder)) as pair:  # both end by themselves
        for name in ("ray", "window"):
            os.kill(pair.pids(name)[0], signal.SIGTERM)
        assert pair.run.wait(10) == 0

    with tempfile.TemporaryDirectory() as folder, Pair(Path(folder)) as pair:  # killed without a chance to end them
        pair.run.kill()
        pair.run.wait(10)
        until(lambda: not any(alive(p) for p in pair.pids("ray") + pair.pids("window")), "windows outlive a killed parent")
    print("Ray and the navigator run side by side, and each lives without the other.")


if __name__ == "__main__":
    main()
