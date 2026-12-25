#!/usr/bin/env python3
"""Shows the bodies of a system that tools/system prints, one body on a line as JSON."""
import argparse
import json
import math
import os
import subprocess
import sys
import tempfile
from pathlib import Path

import painters
import wells
from bodies import System
from scope import Scope


def browser(figure, path, size=1):
    """The light page is an SVG, and a browser makes a picture of it."""
    with tempfile.TemporaryDirectory() as folder:
        page = Path(folder, "page.html")
        page.write_text(f'<!DOCTYPE html><meta charset=utf-8><body style="margin:0">{figure.paper(size)}', encoding="utf-8")
        try:
            subprocess.run(["chromium", "--headless", "--disable-gpu", "--hide-scrollbars", f"--user-data-dir={folder}/profile",
                            f"--window-size={round(figure.width * size)},{round(figure.height * size)}", f"--screenshot={path.absolute()}", str(page)],
                           capture_output=True, timeout=60, check=True)
        except FileNotFoundError:
            raise ValueError("the light picture needs chromium. --mode dark works without it") from None
        except subprocess.SubprocessError:
            raise ValueError("chromium could not draw the light picture") from None


def put(path, write):
    """A file appears whole or not at all, since a window may wait for it."""
    path = Path(path)
    part = path.with_name(f"{path.name}.{os.getpid()}{path.suffix}")
    try:
        write(part)
        part.replace(path)
    finally:
        part.unlink(missing_ok=True)


def save(figure, name, modes, size=1):
    for mode in modes:
        if mode == "svg":
            put(f"{name}.svg", lambda part: part.write_text(figure.paper(size), encoding="utf-8"))
        elif mode == "light":
            put(f"{name}-light.png", lambda part: browser(figure, part, size))
        else:
            put(f"{name}-dark.png", lambda part: figure.pixels(size).save(part))


def ids(path):
    return set(Path(path).read_text(encoding="utf-8").splitlines()) if path else set()


class Parser(argparse.ArgumentParser):
    def error(self, message):
        raise ValueError(message)


def arguments():
    parser = Parser(prog="navigator.py", description=__doc__, allow_abbrev=False)
    parser.add_argument("files", nargs="*", default=["-"], metavar="FILE",
                        help="a system, or - for standard input. Several stand below each other on one scale")
    parser.add_argument("--draw", metavar="NAME", help="write NAME-dark.png and NAME-light.png instead of a table")
    parser.add_argument("--mode", choices=("dark", "light", "svg"),
                        help="only one of the two, or the light one as NAME.svg. The dark one and the SVG are faster and need no browser")
    parser.add_argument("--raw", metavar="FILE", help="write the dark picture as bare bytes, red, green, blue and 255 for each pixel. The map has its size")
    parser.add_argument("--width", type=int, metavar="PIXELS", help="the width of the figure for one body, 1280 if left out. The height follows")
    parser.add_argument("--size", type=float, choices=painters.SIZES, default=1, metavar="TIMES",
                        help="larger letters and signs, 1 to 3 in steps of a quarter. The picture keeps its width, so less stands beside each other")
    parser.add_argument("--at", metavar="BODY", help="the body at the left, by its id")
    parser.add_argument("--plates", metavar="FOLDER", help="pictures of the bodies, as ID.png")
    parser.add_argument("--above", action="store_true", help="the pictures over the figure and not below it")
    parser.add_argument("--from", type=float, default=0, dest="start", metavar="N",
                        help="where the figure begins if not all bodies fit, in columns. 3.5 is the middle of the fourth")
    parser.add_argument("--hide", metavar="FILE", help="leave out the bodies whose ids stand in this file, one on a line, and say how many")
    parser.add_argument("--back", metavar="FILE", help="let these bodies step back: they stay in their places, but pale")
    parser.add_argument("--valued", action="store_true",
                        help="something beside the figure shows the values, so a body that stands alone does without them")
    parser.add_argument("--turning", action="store_true",
                        help="leave room for the body at the left, which a window draws as a ball that turns, and for its map. --map says where")
    parser.add_argument("--atlas", choices=("open", "closed"), help="with --turning: whether its map shows. If left out, only when nothing circles it")
    parser.add_argument("--map", metavar="FILE", help="what lies where in the picture, as JSON")
    parser.add_argument("--by", choices=("well", "orbit"), help="all bodies in one row, by gravity well or by orbit, with all values")
    parser.add_argument("--on", choices=wells.AXES, default="escape", help="what several systems are compared by")
    parser.add_argument("--serve", action="store_true",
                        help="stay, and read these options from standard input, a JSON array on a line for each picture. A line of JSON answers each")
    return parser


def draw(options, read):
    """Writes what the options ask for."""
    systems = [read(path) for path in options.files]
    if len(systems) > 1 or options.by:
        if options.map:
            raise ValueError("--map belongs to the figure with a body at the left")
        figure = wells.several(systems, options.on) if len(systems) > 1 else wells.one_row(systems[0], options.by == "orbit")
    else:
        if not math.isfinite(options.start):
            raise ValueError("--from takes a number of columns")
        scope = Scope(systems[0], options.at, options.plates, options.above, int((options.width or 1280) / options.size), options.start, ids(options.hide), ids(options.back), options.valued, options.turning,
                      None if options.atlas is None else options.atlas == "open")
        figure = scope.g
        if options.map:
            put(options.map, lambda part: part.write_text(json.dumps(painters.larger(scope.map(), options.size), indent=1) + "\n", encoding="utf-8"))
    if options.raw:
        put(options.raw, lambda part: part.write_bytes(figure.pixels(options.size).convert("RGBA").tobytes()))
    if options.draw:
        save(figure, options.draw, [options.mode] if options.mode else ["dark", "light"], options.size)


def serve(parser):
    """Draws one picture after another. A mistake is an answer and ends nothing."""
    kept = {}

    def read(path):
        if path == "-":
            raise ValueError("the data have to be a file here, since the options come by standard input")
        about = os.stat(path)
        now = (about.st_mtime_ns, about.st_size, about.st_ino)
        if kept.get(path, (None,))[0] != now:
            if len(kept) > 7:
                kept.clear()
            kept[path] = now, System.read(path)
        return kept[path][1]

    for line in sys.stdin:
        if not line.strip():
            continue
        try:
            words = json.loads(line)
            if not isinstance(words, list) or not all(isinstance(word, str) for word in words):
                raise ValueError("a line is an array of words")
            if {"-h", "--help"} & set(words):
                raise ValueError("--help is for the command line")
            options = parser.parse_args(words)
            if options.serve or not (options.draw or options.raw):
                raise ValueError("a line needs --draw or --raw, and no --serve")
            draw(options, read)
            answer = {"done": options.draw or options.raw}
        except Exception as e:  # whatever it is, the next picture may work
            answer = {"error": " ".join(str(e).split()) or type(e).__name__}
        print(json.dumps(answer), flush=True)


def main():
    parser = arguments()
    options = parser.parse_args()
    if options.serve:
        serve(parser)
    elif options.draw or options.raw:
        draw(options, System.read)
    else:
        print("\n\n".join(wells.table(System.read(path), options.by == "orbit") for path in options.files))


if __name__ == "__main__":
    try:
        main()
    except BrokenPipeError:  # head has seen enough
        os.dup2(os.open(os.devnull, os.O_WRONLY), sys.stdout.fileno())
    except (ValueError, OSError) as e:
        sys.exit(f"navigator: {e}")
