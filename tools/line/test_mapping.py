#!/usr/bin/env python3
"""Checks the words that change mappings, and that no file of anybody gets lost.

    test_mapping.py BUILD
"""
import json
import os
import subprocess
import tempfile
from pathlib import Path

from test import BUILD, KEPT, Visitor, Whole, all_of, changed, until

OURS = Path(__file__).resolve().parent / "mappings"


def at(folder, text):
    """What everybody hears. Something may be refused."""
    run = subprocess.run([BUILD / "ray_line", KEPT, "--json", "--settings", folder], input=text, capture_output=True, text=True, timeout=60)
    assert run.returncode in (0, 1), (run.returncode, run.stderr)
    return [json.loads(line) for line in run.stdout.splitlines()]


def last(lines):
    """The mappings as everybody knows them at the end, by name."""
    return {m["name"]: m for m in changed(lines, "mappings")[-1]}


def refused(folder, text, *words):
    said = all_of(at(folder, text), "refused")
    assert len(said) == 1 and all(w in said[0] for w in words), (text, said)


def words(folder):
    # Whoever changes one that comes along gets a copy, and looks at it.
    lines = at(folder, "mapping vegetation band 1 at 860\n")
    now = last(lines)
    assert now["vegetation"]["bands"][0]["at"] == 850 and not now["vegetation"]["unsaved"], now["vegetation"]
    copy = now["vegetation-2"]
    assert copy["bands"][0] == {"at": 860, "width": 100, "falloff": 20, "to": 610} and copy["bands"][1:] == now["vegetation"]["bands"][1:], copy
    assert copy["own"] and copy["unsaved"] and copy["file"] == "" and changed(lines, "settings")[-1]["mapping"] == "vegetation-2", copy
    assert "vegetation stays as it is" in "".join(all_of(lines, "said")) and [f.name for f in (folder / "mappings").iterdir()] == ["vegetation-2.draft"], "it writes more than a draft before somebody saves"
    # The next one gets another number, and what goes on changes the same.
    now = last(at(folder, "mapping vegetation-2 band 1 at 870 width 30\nmapping vegetation drop band 3\n"))
    assert now["vegetation-2"]["bands"][0]["at"] == 870 and now["vegetation-2"]["bands"][0]["width"] == 30 and len(now["vegetation-3"]["bands"]) == 2, now

    now = last(at(folder, "mapping copy eye mine\nmapping mine add band 1600 40 10 610\nmapping mine range 1 from 400 700\nmapping mine range 1 to 700 400\nmapping mine band 1 falloff 0\nmapping mine drop range 1\nmapping mine add range 700 900 450 640\n"))["mine"]
    assert now["bands"] == [{"at": 1600, "width": 40, "falloff": 0, "to": 610}] and now["ranges"] == [{"from": [700, 900], "to": [450, 640]}], now

    for text, *what in (("mapping nothing band 1 at 500", "no mapping nothing"), ("mapping eye band 1 at 500", "has no band"), ("mapping vegetation band 4 at 500", "has 3 bands"), ("mapping vegetation band 1 at blue", "blue is no number"),
                        ("mapping vegetation band 1 at 5", "from 10"), ("mapping vegetation band 1 to 900", "from 380 to 780"), ("mapping vegetation band 1 at nan", "nm"), ("mapping vegetation band 1 width -3", "from 0"),
                        ("mapping eye range 1 from 700 400", "shorter wave"), ("mapping h-alpha drop band 1", "the last one"), ("mapping vegetation band 1 colour 500", "It takes band"), ("mapping vegetation add band 500 3", "It takes band"),
                        ("mapping copy eye Mine", "small letters"), ("mapping copy eye titan", "already"), ("mapping copy eye save", "a word here"), ("mapping rename eye mine", "comes along"), ("mapping remove eye", "comes along"),
                        ("mapping save eye", "comes along"), ("set mapping none\nmapping save", "eye comes along"), ("mapping save a b c", "takes NAME")):
        refused(folder, text + "\n", *what)
    assert {f.suffix for f in (folder / "mappings").iterdir()} == {".draft"}


def files(folder):
    own = folder / "mappings"
    text = "mapping copy vegetation mine\nmapping mine band 1 at 860.5\nmapping save\n"
    lines = at(folder, text)
    kept = own / "mine.mapping"
    assert last(lines)["mine"]["unsaved"] is False and last(lines)["mine"]["file"] == str(kept) and [f.name for f in own.iterdir()] == ["mine.mapping"], last(lines)["mine"]
    # It is there the next time, just as it was.
    again = last(at(folder, ""))["mine"]
    assert again == last(lines)["mine"] and again["bands"][0]["at"] == 860.5 and again["note"] == "Made from vegetation.", again
    refused(folder, "mapping save mine\n", "saved already")

    was = kept.read_bytes()
    at(folder, "mapping mine band 1 at 700\n")
    assert kept.read_bytes() == was and last(at(folder, "undo\n"))["mine"]["bands"][0]["at"] == 700, "it writes before somebody saves, or forgets what is not saved"
    at(folder, "mapping mine band 1 at 860.5\nmapping save mine\n")
    assert kept.read_bytes() == was and len(list(own.iterdir())) == 1, "the draft stays although it is saved"
    now = last(at(folder, "mapping rename mine leaves\nmapping leaves band 1 at 900\nmapping save leaves\n"))
    assert "mine" not in now and now["leaves"]["bands"][0]["at"] == 900 and [f.name for f in own.iterdir()] == ["leaves.mapping"], now
    lines = at(folder, "mapping remove leaves\n")
    assert "leaves" not in last(lines) and not list(own.iterdir()) and "mapping" not in changed(lines, "settings")[-1], lines[-3:]

    # Remarks and other mappings in the same file stay word for word, or nothing is written.
    several = own / "several.mapping"
    several.write_text("; mine\n(mapping one (band (at 500)(width 3)(to 500))) ; first\n(mapping two\n  ; why\n  (band (at 600) (width 3) (to 600)))\n")
    was = several.read_text()
    at(folder, "mapping one band 1 at 510\nmapping save one\nmapping rename one first\n")
    assert several.read_text() == "; mine\n(mapping first\n  (band (at 510) (width 3) (falloff 0) (to 500))) ; first\n" + was[was.index("(mapping two"):], several.read_text()
    was = several.read_text()
    refused(folder, "mapping two band 1 at 610\nmapping save two\n", "remarks", "mapping copy two two-2")
    refused(folder, "mapping remove two\n", "remarks", "by hand")
    assert several.read_text() == was
    at(folder, "mapping rename two second\nmapping remove first\n")
    assert several.read_text() == "; mine\n ; first\n(mapping second\n  ; why\n  (band (at 600) (width 3) (to 600)))\n", several.read_text()
    several.unlink()

    # A file with a fault stays, also if it only has the name.
    broken = own / "broken.mapping"
    broken.write_text("(mapping good (band (at 500) (width 3) (to 500)))\n(mapping bad (band))\n")
    refused(folder, "mapping good band 1 at 510\n", "broken.mapping, line 2", "stays as it is")
    refused(folder, "mapping copy eye broken\n", "a file", "stays as it is")
    refused(folder, "mapping rename good broken\n", "already")
    refused(folder, "mapping remove good\n", "stays as it is")
    assert broken.read_text().endswith("(mapping bad (band))\n")
    broken.write_bytes(b'(mapping latin "gr\xfcn" (band (at 500) (width 3) (to 500)))\n')
    refused(folder, "mapping latin band 1 at 510\n", "UTF-8")
    broken.unlink()

    if os.geteuid():  # where nobody can write, it says so, and the change is still there
        own.chmod(0o500)
        lines = at(folder, "mapping copy eye mine\nmapping save\n")
        assert "cannot be written" in "".join(all_of(lines, "refused")) and last(lines)["mine"]["unsaved"], lines[-2:]
        own.chmod(0o700)


def drafts(folder):
    """What is not saved is there the next time, with all that save has to know."""
    own = folder / "mappings"
    own.mkdir()
    mine = own / "mine.mapping"
    mine.write_text("(mapping mine\n  ; why\n  (band (at 500) (width 3) (to 500)))\n")
    at(folder, "mapping mine band 1 at 510\nmapping vegetation band 2 to 560\n")
    lines = at(folder, "")
    now = last(lines)
    assert now["mine"]["bands"][0]["at"] == 510 and now["mine"]["unsaved"] and now["mine"]["file"] == str(mine) and now["vegetation-2"]["bands"][1]["to"] == 560 and now["vegetation-2"]["file"] == "", now
    assert "mapping vegetation-2" in (folder / "navigator").read_text() and not [s for s in all_of(lines, "said") if "not there" in s], "the chosen one is lost"
    refused(folder, "mapping save mine\n", "remarks")
    mine.write_text("(mapping mine (band (at 505) (width 3) (to 500)))\n")
    refused(folder, "mapping save mine\n", "meanwhile")
    # A new name takes the draft along, and undo leaves nothing behind.
    at(folder, "mapping rename vegetation-2 leaves\n")
    assert sorted(f.name for f in own.iterdir()) == ["leaves.draft", "mine.draft", "mine.mapping"]
    at(folder, "mapping copy eye other\nmapping remove leaves\nundo\nundo\n")
    assert sorted(f.name for f in own.iterdir()) == ["leaves.draft", "mine.draft", "mine.mapping"]
    at(folder, "mapping save leaves\nmapping remove leaves\n")
    assert sorted(f.name for f in own.iterdir()) == ["mine.draft", "mine.mapping"]
    # One that nobody can read stays, and the line names it.
    (own / "mine.draft").write_text("(mapping mine (band))")
    lines = at(folder, "mapping mine band 1 at 520\n")
    said = "".join(all_of(lines, "said"))
    assert "mine.draft, line 1" in said and "not kept for the next time" in said and last(lines)["mine"]["bands"][0]["at"] == 520, said
    assert (own / "mine.draft").read_text() == "(mapping mine (band))"
    refused(folder, "mapping copy eye mine\n", "already")


def undo(folder):
    own = folder / "mappings"
    own.mkdir()
    (own / "mine.mapping").write_text('(mapping mine (band (at 500)   (width 3) (to 500)))\n')
    was = (own / "mine.mapping").read_bytes()
    seen = [last(at(folder, "")), changed(at(folder, "set mapping mine\n"), "settings")[-1]]
    commands = ["mapping mine band 1 at 510", "mapping save", "mapping rename mine other", "state p12.mass 2", "mapping other drop band 1", "mapping other add band 700 3 0 610", "mapping vegetation band 1 at 860", "mapping copy eye", "mapping remove other"]
    with Whole(folder, "--settings", str(folder)) as whole:
        one = Visitor(folder / "s", "one")
        state = until(one.heard, "silence")[0]["now"]
        now = lambda: ((changed(one.heard(), "mappings") or [state["mappings"]])[-1], (changed(one.heard(), "settings") or [state["settings"]])[-1].get("mapping"), {f.name: f.read_bytes() for f in own.glob('*.mapping')})
        done = lambda: sum(a["entry"]["done"] for a in one.heard() if "entry" in a)

        def tell(text):
            before = done()
            one.send(text)
            until(lambda: done() > before, f"no answer to {text}")

        steps = [now()]
        for c in commands:
            tell(c)
            steps.append(now())
        wrong = [a["refused"] for a in one.heard() if "refused" in a]
        assert len(wrong) == 1 and "the last one" in wrong[0], wrong  # it is no step for undo
        assert steps.pop(5) == steps[4] and "other" not in {m["name"] for m in steps[-1][0]} and not steps[-1][2], steps[-1]
        for k in range(len(steps) - 1, 0, -1):
            tell("undo")
            assert now() == steps[k - 1], (k, now(), steps[k - 1])
        assert (own / "mine.mapping").read_bytes() == was, "undo does not bring back the file"
        tell("undo")
        assert "nothing to take back" in [a["refused"] for a in one.heard() if "refused" in a][-1]
        # What somebody has written since stays.
        tell("mapping mine band 1 at 520"), tell("mapping save mine")
        (own / "mine.mapping").write_text("(mapping mine (band (at 530) (width 3) (to 500)))\n")
        tell("undo")
        assert "has changed since" in [a["refused"] for a in one.heard() if "refused" in a][-1] and "530" in (own / "mine.mapping").read_text()
        tell("mapping mine band 1 at 540")
        (own / "mine.mapping").write_text("(mapping mine (band (at 550) (width 3) (to 500)))\n")
        tell("mapping save mine")
        assert "meanwhile" in [a["refused"] for a in one.heard() if "refused" in a][-1] and "550" in (own / "mine.mapping").read_text()
    assert seen[0]["mine"]["bands"][0]["at"] == 500 and seen[1]["mapping"] == "mine"


def main():
    ours = {f.name: f.read_bytes() for f in OURS.iterdir()}
    for part in (words, files, drafts, undo):
        with tempfile.TemporaryDirectory() as folder:
            part(Path(folder))
        assert ours == {f.name: f.read_bytes() for f in OURS.iterdir()}, "it has written over what comes along"
    print("Mappings change by words, their files keep what else stands in them, and undo takes back each step.")


if __name__ == "__main__":
    main()
