"""What the navigator remembers, and the mappings beside it. Nothing here touches the folder of whoever runs it."""
import os
import signal
import subprocess
import tempfile
import time
from pathlib import Path

from test import BUILD, KEPT, ROOT, Navigator, Visitor, Whole, all_of, changed, script, until

OURS = ROOT / "tools/line/mappings"


def at(folder, text, code=0):
    return script(text, "--settings", str(folder), code=code)


def the_file(folder):
    file = folder / "navigator"
    lines = at(folder, "set mode light\nset exposure eye -1\nset exposure fixed 2\nset mapping vegetation\nstate p12.mass 2\n")
    assert file.read_text().splitlines()[1:] == ["mode light", "exposure fixed 2", "mapping vegetation"], file.read_text()
    assert changed(lines, "settings")[-1] == {"mode": "light", "exposure": "fixed 2", "mapping": "vegetation"}
    assert "Exposure: eye, -1 stop" in all_of(lines, "said") and "Exposure: fixed, 2 stops" in all_of(lines, "said") and "cannot draw other light" in "".join(all_of(lines, "said"))
    # The next time it is there, and what a window sets by itself stands in no history.
    lines = at(folder, "set panes Figure Line\nset\n")
    assert "vegetation" in all_of(lines, "said")[-1] and all_of(lines, "line") == ["set"], lines
    assert not (folder / "mappings").exists()

    # Somebody edits it by hand. What is wrong is named, does not count, and stays.
    mine = "# mine\n\nmode drak\nmode dark   # at night\ncolour red\nexposure eye 99\nmapping vegetation\nmode light\npanes Figure Line\n"
    file.write_text(mine)
    lines = at(folder, "set exposure camera 1.5\nset mode light\n")
    wrong = all_of(lines, "said")[0].splitlines()
    assert [w.split(": ")[0].rsplit(" ", 1)[1] for w in wrong] == ["3", "5", "6", "8"], wrong
    for word, line in zip(("drak", "no setting colour", "99", "twice"), wrong):
        assert str(file) in line and word in line, line
    assert file.read_text() == mine.replace("mode dark   # at night", "mode light  # at night") + "exposure camera 1.5\n", file.read_text()
    # A name without a value forgets it.
    at(folder, "set mode none\n")
    assert "at night" not in file.read_text() and "mode drak" in file.read_text()

    for text, reason in {"set mode pink": "dark, light, desktop", "set nothing 3": "no setting nothing", "set exposure eye much": "stops", "set mapping nowhere": "There are eye, h-alpha",
                         "set window ???": "a window writes it"}.items():
        assert reason in all_of(at(folder, text + "\n", code=1), "refused")[-1], text
    before = file.read_bytes()
    at(folder, "at p4\nwhy p12.mass\n")
    assert file.read_bytes() == before, "it writes although nothing has changed"
    file.write_bytes(b"mode dark\n# caf\xe9\n")
    assert "UTF-8" in "".join(all_of(at(folder, "set mode light\n"), "said")) and file.read_bytes() == b"mode dark\n# caf\xe9\n", "it has spoiled a file that it cannot read"


def where(folder):
    """The folder is the option, else the variable, else that of the user."""
    clean = {k: v for k, v in os.environ.items() if k != "SPLATIVERSE_SETTINGS"}
    for more, there in (({"XDG_CONFIG_HOME": str(folder / "xdg")}, folder / "xdg/splativerse"), ({"XDG_CONFIG_HOME": str(folder / "no"), "SPLATIVERSE_SETTINGS": str(folder / "own")}, folder / "own"),
                        ({"HOME": str(folder / "home"), "XDG_CONFIG_HOME": ""}, folder / "home/.config/splativerse")):
        subprocess.run([BUILD / "ray_line", KEPT], input="set mode dark\n", text=True, capture_output=True, env=clean | more, check=True, timeout=60)
        assert "mode dark" in (there / "navigator").read_text(), there
    assert not (folder / "no").exists()
    # Where nobody can write, it says so and goes on.
    (folder / "file").write_text("")
    assert "not kept" in "".join(all_of(at(folder / "file/below", "set mode dark\nat p4\n"), "said"))


def while_it_runs(folder):
    own = folder / "remembered"
    with Whole(folder, "--settings", str(own)) as whole:
        one = Visitor(folder / "s", "one")
        now = until(one.heard, "silence")[0]["now"]
        assert now["settings"] == {} and [m["name"] for m in now["mappings"]] == ["eye", "h-alpha", "near-infrared", "titan", "vegetation"], now["mappings"]
        assert now["mappings"][2]["ranges"] == [{"from": [700, 1000], "to": [450, 640]}] and now["mappings"][1]["bands"] == [{"at": 656.28, "width": 1, "falloff": 0, "to": 610}] and all(m["note"] for m in now["mappings"])
        one.send("set mode light")
        until(lambda: (own / "navigator").exists() and "mode light" in (own / "navigator").read_text(), "it is not written soon")
        # What somebody writes meanwhile stays.
        with open(own / "navigator", "a") as f:
            f.write("lines quiet\n# by hand\n")
        one.send("set mapping titan")
        until(lambda: "mapping titan" in (own / "navigator").read_text(), "the second change is not written")
        assert "lines quiet\n# by hand\n" in (own / "navigator").read_text(), (own / "navigator").read_text()

        until(lambda: changed(one.heard(), "settings")[-1].get("lines") == "quiet", "an edit by hand does not count from then on")

        # Ray hears the exposure each time it starts, and after each scene.
        exposures = lambda: [line for line in whole.read("ray.in").splitlines() if line.startswith('["exposure"')]
        one.send("scene continents")
        until(lambda: whole.pids("ray") and "is-the-scene-there" in whole.read("ray.in"), "no Ray")
        time.sleep(.5)
        assert exposures() == [], "it tells Ray what nobody has chosen"
        one.send("set exposure fixed -1.5")
        # An older Ray refuses the modes, and gets it in the words that it knows.
        until(lambda: exposures() == ['["exposure","fixed",-1.5]', '["exposure",-1.5,false]'], f"Ray does not hear of a change: {exposures()}")
        said = lambda: [a["said"] for a in one.heard() if "said" in a]
        assert not any("no camera" in s for s in said())
        one.send("set exposure camera")
        until(lambda: exposures()[2:] == ['["exposure","camera",0]', '["exposure",0,true]'] and any("no camera" in s for s in said()), "nobody says that this Ray has no camera")
        (folder / "new").write_text("")
        one.send("set exposure camera -1")
        until(lambda: exposures()[4:] == ['["exposure","camera",-1]'], "Ray does not hear of a change")
        time.sleep(.5)
        assert len(exposures()) == 5 and sum("no camera" in s for s in said()) == 1 and not any("The exposure is" in s for s in said()), said()[-3:]
        os.kill(whole.pids("ray")[0], signal.SIGKILL)
        until(lambda: {"changed": "running", "to": False} in one.heard(), "nobody hears that Ray has ended")
        one.send("go p12 orbit")
        until(lambda: len(whole.pids("ray")) == 2 and exposures()[5:] == ['["exposure","camera",-1]'], "a new Ray does not hear the exposure")
        until(lambda: any(a.get("said") == "Ray shows p12." for a in one.heard()), "the scene does not come")
        one.send("go p6 orbit")
        until(lambda: len(exposures()) == 7, "another scene has lost the exposure")
        # A room has no exposure, and that is no news. When somebody asks for it, it is.
        (folder / "a-room").write_text("")
        shown = lambda: sum(a.get("said", "").startswith("Ray shows") for a in one.heard())
        before = until(shown, "no scene")
        one.send("scene continents")
        until(lambda: len(exposures()) == 8 and shown() > before, "the room does not come")
        time.sleep(.5)
        refused = lambda: [a["refused"] for a in one.heard() if "refused" in a]
        assert not refused(), refused()
        one.send("set exposure eye")
        until(lambda: any("scene with a sky" in s for s in said()), "nobody says why a room stays as it is")
        one.send("exposure 1")
        until(lambda: any("only on a planet" in r for r in refused()), "what somebody asks for is refused without a word")


def mappings(folder):
    own = folder / "mappings"
    own.mkdir()
    ours = {f.name: f.read_bytes() for f in OURS.iterdir()}
    (own / "mine.mapping").write_text('; two in one file\n(mapping blue-only "Blue"\n  (band (at 450) (width 20) (to 450)))\n(mapping titan "My Titan" (range (from 900 5000) (to 700 400)))\n')
    lines = at(folder, "set mapping blue-only\n")
    all_ = {m["name"]: m for m in changed(lines, "mappings")[-1]}
    assert len(all_) == 6 and all_["titan"]["title"] == "My Titan" and all_["titan"]["own"] and not all_["eye"]["own"], all_
    for text, line, word, what in (("(mapping a\n (band (at 500)\n  (wdith 3) (to 500)))", 3, "wdith", "a band has at, width, falloff and to"), ("(mapping a (band (at 500) (width 3)))", 1, "band", "lacks to"),
                                   ("(mapping a\n (range (from 700 1000) (to 450 9000)))", 2, "9000", "from 380 to 780"), ("(mapping a (range (from 1000 700) (to 450 640)))", 1, "from", "shorter wave"),
                                   ("(mapping a \"no end\n (range))", 1, '"no end', "quote does not end"), ("(mapping a (band (at blue) (width 3) (to 500)))", 1, "blue", "a number is missing"),
                                   ("(mapping a (band (at 500) (width 3) (to 500))", 1, "the end", ") is missing"), ("(mapping Big (band))", 1, "Big", "small letters"), ("\n\n", 3, "the end", "no mapping in it"),
                                   ("(mapping a (note plants))", 1, "plants", "stands in quotes"), ("(mapping a)", 1, "a", "needs a range or a band"), ("(mapping a (band (at 5) (width 3) (to 500)))", 1, "5", "from 10"), ("(mapping a (band (at nan) (width 3) (to 500)))", 1, "nan", "nm"),
                                   ("(mapping blue-only (band (at 500) (width 3) (to 500)))", None, "blue-only", "another file has this name")):
        (own / "wrong.mapping").write_text(text)
        lines = at(folder, "set mapping vegetation\n")
        said = [s for s in all_of(lines, "said") if "wrong.mapping" in s]
        assert len(said) == 1 and (line is None or f"line {line}, {word}: " in said[0]) and word in said[0] and what in said[0], (text, said)
        assert len(changed(lines, "mappings")[-1]) == 6, text
    (own / "wrong.mapping").unlink(), (own / "mine.mapping").unlink()
    (folder / "navigator").write_text("mapping blue-only\n")
    assert "blue-only of the settings is not there" in "".join(all_of(at(folder, ""), "said")) and "blue-only" in (folder / "navigator").read_text()
    assert ours == {f.name: f.read_bytes() for f in OURS.iterdir()}, "it has written over what comes along"


def a_window(folder):
    own = folder / "remembered"
    own.mkdir()
    (own / "navigator").write_text("mode light\npanes Figure Line Values\narrangement AAAA\n")
    with Whole(folder, "--settings", str(own)) as whole:
        one = Navigator(folder)
        try:
            assert one.follows("star")["mode"] == "light"
            until(lambda: one.panes() == ["Figure Line Values"], "a pane that somebody has opened by hand is shut")
            until(lambda: "arrangement AAAA\n" not in (own / "navigator").read_text(), "the window does not say how it is")
            whole.type("set mode dark")
            one.follows("star", mode="dark")
        finally:
            one.close()


def main():
    for part in (the_file, where, while_it_runs, mappings, a_window):
        with tempfile.TemporaryDirectory() as folder:
            part(Path(folder))
    print("The navigator remembers what somebody sets, and keeps what somebody writes.")


if __name__ == "__main__":
    main()
