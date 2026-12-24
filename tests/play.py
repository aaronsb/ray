"""./play against small repositories, with a stand-in for cmake. Needs no graphics card."""
import fcntl
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import time

SCRIPT = Path(__file__).resolve().parents[1] / "play"
CMAKE = """#!/bin/sh
[ "$1" = -S ] || exit 0
sleep 2 & # stays behind, as a server of a compiler cache does
mkdir -p "$4" && printf '#!/bin/sh\\necho "$PWD|$*"\\n' >"$4/ray" && chmod +x "$4/ray"
"""


def main():
    with tempfile.TemporaryDirectory() as folder:
        root = Path(folder).resolve()
        env = {**os.environ, "HOME": str(root), "XDG_CACHE_HOME": str(root / "cache"), "PATH": f"{root}/bin:{os.environ['PATH']}",
               "GIT_CONFIG_GLOBAL": os.devnull, "GIT_CONFIG_SYSTEM": os.devnull}
        for who in "AUTHOR", "COMMITTER":
            env |= {f"GIT_{who}_NAME": "Test", f"GIT_{who}_EMAIL": "test@example.com"}

        def git(at, *words):
            return subprocess.run(["git", *words], cwd=at, env=env, check=True, capture_output=True, text=True).stdout.strip()

        def play(*words, at=None):
            done = subprocess.run([work / "play", *words], cwd=at or elsewhere, env=env, capture_output=True, text=True, timeout=60)
            return done.returncode, done.stdout + done.stderr

        def commit(files, message="change"):
            for name, text in files.items():
                (work / name).parent.mkdir(parents=True, exist_ok=True)
                (work / name).write_text(text)
                git(work, "add", name)
            git(work, "commit", "-m", message)

        (root / "bin").mkdir()
        (root / "bin/cmake").write_text(CMAKE)
        (root / "bin/cmake").chmod(0o755)
        elsewhere = root / "elsewhere"
        elsewhere.mkdir()
        git(root, "init", "--bare", "-b", "main", "origin.git")
        git(root, "clone", "origin.git", "work")
        work = root / "work"
        git(work, "switch", "-c", "main")
        (work / "play").write_bytes(SCRIPT.read_bytes())
        (work / "play").chmod(0o755)
        commit({"play": SCRIPT.read_text(), ".gitignore": "build/\n*.png\n", "scenes/a/box.scene": "; A box.\n", "scenes/a/boxes.scene": "; Boxes.\n",
                "scenes/a/same.scene": "; One.\n", "scenes/b/same.scene": "; Two.\n"})
        git(work, "push", "origin", "main")
        git(work, "switch", "-c", "without", "main")
        git(work, "rm", "scenes/a/box.scene")
        git(work, "commit", "-m", "remove")
        git(work, "push", "origin", "without")
        for branch in "k/z", "k-z", "odd&|name":
            git(work, "switch", "-c", branch, "main")
            commit({"scenes/a/box.scene": f"; Box of {branch}.\n", f"scenes/a/only{branch[1]}.scene": f"; Only on {branch}.\n"})
            git(work, "push", "origin", branch)
        git(work, "switch", "main")
        (work / "unsaved").write_text("mine")
        before = git(work, "rev-parse", "HEAD"), git(work, "status", "--porcelain", "--branch"), git(work, "worktree", "list")

        code, text = play()
        assert code == 0 and "A box." in text and "Only on odd&|name." in text and "Box of" not in text, text
        home, = (root / "cache/ray-play").iterdir()
        code, text = play("nothing")
        assert code == 1 and "No scene is called nothing" in text, text
        code, text = play("same")
        assert code == 1 and "a/same on main" in text and "b/same on main" in text, text
        code, text = play("b/same")
        assert code == 0 and "/branches/main/ray/scenes/b/same.scene" in text, text
        code, text = play("box", "--", "--frames", "3")  # and not boxes
        assert code == 0 and "add --on k/z" in text and "without" not in text and "Another" not in text and text.splitlines()[-1].startswith(f"{elsewhere}|--view"), text
        assert text.endswith("/scenes/a/box.scene --stats live --frames 3\n"), text
        for branch in "k/z", "k-z", "odd&|name":
            code, text = play("box", "--on", branch)
            place = home / "branches" / branch / "ray"
            assert code == 0 and f"{place}/scenes/a/box.scene" in text, text
            assert (place / "scenes/a/box.scene").read_text() == f"; Box of {branch}.\n"

        # What somebody leaves there stays, also when the branch is gone.
        place = home / "branches/k/z/ray"
        (place / "shot.png").write_text("a picture")
        git(work, "push", "origin", "--delete", "k/z")
        assert play("box")[0] == 0 and (place / "shot.png").exists()
        # A rewritten branch is followed, but work in its folder is not lost.
        git(work, "switch", "k-z")
        git(work, "commit", "--amend", "-m", "another")
        git(work, "push", "--force", "origin", "k-z")
        git(work, "switch", "main")
        assert play("box", "--on", "k-z")[0] == 0
        place = home / "branches/k-z/ray"
        assert git(place, "rev-parse", "HEAD") == git(work, "rev-parse", "k-z")
        # Stopped halfway, it goes on.
        (home / "branches/k-z/whole").unlink()
        (place / "scenes/a/box.scene").unlink()
        assert play("box", "--on", "k-z")[0] == 0 and (place / "scenes/a/box.scene").exists()
        git(place, "commit", "--allow-empty", "-m", "work")
        code, text = play("box", "--on", "k-z")
        assert code == 1 and "Somebody has worked" in text, text

        (root / "origin.git").rename(root / "away.git")
        code, text = play("box")
        assert code == 0 and "No connection" in text, text
        (root / "away.git").rename(root / "origin.git")
        # Only one works at a time.
        with open(home / "lock") as lock:
            fcntl.flock(lock, fcntl.LOCK_EX)
            waiting = subprocess.Popen([work / "play", "boxes"], cwd=elsewhere, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
            time.sleep(1)
            assert waiting.poll() is None, "went on without the lock"
            whole = (work / "play").read_bytes()
            with open(work / "play", "r+b") as script:  # as a pull that comes in between
                script.write(b"exit 9 #" * (len(whole) // 8))
        text = waiting.communicate(timeout=60)[0]
        (work / "play").write_bytes(whole)
        assert waiting.returncode == 0 and "waiting for it" in text, text
        assert before == (git(work, "rev-parse", "HEAD"), git(work, "status", "--porcelain", "--branch"), git(work, "worktree", "list"))


if __name__ == "__main__":
    sys.exit(main())
