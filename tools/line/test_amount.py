"""How much the line prints in a terminal: quiet, summary and all. What a script or a window hears is the same in each."""
import errno
import fcntl
import os
import pty
import struct
import tempfile
import termios
import time
from pathlib import Path

from test import BUILD, KEPT, Visitor, all_of, ended, until


class Terminal:
    def __init__(self, folder, amount):
        (folder / "set").mkdir()
        (folder / "set/navigator").write_text(f"lines {amount}\n" if amount else "")
        self.pid, self.screen = pty.fork()
        if not self.pid:
            os.execv(BUILD / "ray_line", ["ray_line", str(KEPT), "--socket", str(folder / "s"), "--settings", str(folder / "set"), "--shown", "p12"])
        os.set_blocking(self.screen, False)
        fcntl.ioctl(self.screen, termios.TIOCSWINSZ, struct.pack("HHHH", 200, 150, 1500, 2000))
        self.seen = b""
        until(lambda: self.has("\x1b[c"), "it does not ask what the terminal can")
        os.write(self.screen, b"\x1b[?62;c")
        until(lambda: self.has("ype a command"), "no prompt")
        self.seen = b""

    def has(self, text):
        try:
            self.seen += os.read(self.screen, 1 << 16)
        except OSError:  # nothing yet, or the program has just ended
            pass
        except OSError as gone:  # how Linux says that the program at the other end has ended
            if gone.errno != errno.EIO:
                raise
        return text.encode() in self.seen

    def type(self, text):
        os.write(self.screen, text.encode() + b"\r")

    def end(self):
        self.type("quit")
        until(lambda: self.has("\0") or os.waitpid(self.pid, os.WNOHANG)[0], "it does not end")
        os.close(self.screen)


def shown(folder, amount):
    """What stands in the terminal after somebody typed and two panes were used, and what a window heard."""
    here = Terminal(folder, amount)
    pane = Visitor(folder / "s", "navigator")
    until(pane.heard, "nothing to begin with")
    here.type("state star.mass 0.6 sun")
    until(lambda: here.has("star G to K"), "what somebody typed has no answer")
    for k in range(1, 5):
        pane.send(f"@light set exposure camera -{k}")
    pane.send("@system pan 3")
    pane.send("@light set mapping nowhere")
    pane.send("@system at p4")
    until(lambda: any(e["command"] == "at p4" for e in ended(pane.heard())), "the panes are not heard")
    time.sleep(1.2)  # what a hand moves is printed once it rests
    here.type("why p12.mass")
    until(lambda: here.has("drawn once"), "why has no answer")
    entries = ended(pane.heard())
    here.end()
    return here.seen.decode(errors="replace"), entries


def main():
    heard = {}
    for amount in ("quiet", "summary", "all", ""):
        with tempfile.TemporaryDirectory() as folder:
            text, heard[amount] = shown(Path(folder), amount)
        # What somebody typed, its answer, and every fault stand there always.
        for always in ("> state star.mass 0.6 sun", "star G to K", "> why p12.mass", "no mapping nowhere"):
            assert always in text, (amount, always, text[-1500:])
        assert ("4 stops" in text) == (amount != "quiet"), (amount, "what was set", text[-1500:])
        assert text.count("4 stops") <= 1 and "1 stop" not in text and "3 stops" not in text, (amount, "each step of the hand stands there")
        # Where a view went is of interest to nobody but who looks for a fault.
        assert ("strip moved" in text) == (amount == "all") and ("looks at p4" in text) == (amount == "all"), (amount, "views", text[-1500:])
        # All of it, or how one gets it.
        assert ("luminosity" in text) == (amount == "all") and ("show 1" in text) == (amount != "all"), (amount, "the table", text[-1500:])
    bare = {amount: [{k: v for k, v in e.items()} for e in entries] for amount, entries in heard.items()}
    assert bare["quiet"] == bare["summary"] == bare["all"] == bare[""], "a window hears other things when the terminal shows less"
    print("quiet, summary and all print what they say, and windows hear the same.")


if __name__ == "__main__":
    main()
