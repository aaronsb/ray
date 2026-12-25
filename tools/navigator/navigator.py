#!/usr/bin/env python3
"""Shows the bodies of a system that tools/system prints, one body on a line as JSON."""
import argparse
import json
import os
import subprocess
import sys
import tempfile
from pathlib import Path

import wells
from bodies import System
from scope import Scope


def browser(figure, path):
    """The light page is an SVG, and a browser makes a picture of it."""
    with tempfile.TemporaryDirectory() as folder:
        page = Path(folder, "page.html")
        page.write_text(f'<!DOCTYPE html><meta charset=utf-8><body style="margin:0">{figure.paper()}', encoding="utf-8")
        try:
            subprocess.run(["chromium", "--headless", "--disable-gpu", "--hide-scrollbars", f"--user-data-dir={folder}/profile",
                            f"--window-size={figure.width},{figure.height}", f"--screenshot={path.absolute()}", str(page)],
                           capture_output=True, timeout=60, check=True)
        except FileNotFoundError:
            raise ValueError("the light picture needs chromium. --mode dark works without it") from None
        except subprocess.SubprocessError:
            raise ValueError("chromium could not draw the light picture") from None


def save(figure, name, modes):
    """A picture appears whole or not at all, since a window may wait for it."""
    for mode in modes:
        path = Path(f"{name}.svg" if mode == "svg" else f"{name}-{mode}.png")
        part = path.with_name(f"{path.name}.{os.getpid()}{path.suffix}")
        try:
            if mode == "svg":
                part.write_text(figure.paper(), encoding="utf-8")
            elif mode == "light":
                browser(figure, part)
            else:
                figure.pixels().save(part)
            part.replace(path)
        finally:
            part.unlink(missing_ok=True)


def ids(path):
    return set(Path(path).read_text(encoding="utf-8").splitlines()) if path else set()


def main():
    parser = argparse.ArgumentParser(prog="navigator.py", description=__doc__)
    parser.add_argument("files", nargs="*", default=["-"], metavar="FILE",
                        help="a system, or - for standard input. Several stand below each other on one scale")
    parser.add_argument("--draw", metavar="NAME", help="write NAME-dark.png and NAME-light.png instead of a table")
    parser.add_argument("--mode", choices=("dark", "light", "svg"),
                        help="only one of the two, or the light one as NAME.svg. The dark one and the SVG are faster and need no browser")
    parser.add_argument("--width", type=int, metavar="PIXELS", help="the width of the figure for one body, 1280 if left out. The height follows")
    parser.add_argument("--at", metavar="BODY", help="the body at the left, by its id")
    parser.add_argument("--plates", metavar="FOLDER", help="pictures of the bodies, as ID.png")
    parser.add_argument("--above", action="store_true", help="the pictures over the figure and not below it")
    parser.add_argument("--from", type=float, default=0, dest="start", metavar="N",
                        help="where the figure begins if not all bodies fit, in columns. 3.5 is the middle of the fourth")
    parser.add_argument("--hide", metavar="FILE", help="leave out the bodies whose ids stand in this file, one on a line, and say how many")
    parser.add_argument("--back", metavar="FILE", help="let these bodies step back: they stay in their places, but pale")
    parser.add_argument("--map", metavar="FILE", help="what lies where in the picture, as JSON")
    parser.add_argument("--by", choices=("well", "orbit"), help="all bodies in one row, by gravity well or by orbit, with all values")
    parser.add_argument("--on", choices=wells.AXES, default="escape", help="what several systems are compared by")
    options = parser.parse_args()

    systems = [System.read(path) for path in options.files]
    if not options.draw:
        print("\n\n".join(wells.table(system, options.by == "orbit") for system in systems))
        return
    if len(systems) > 1 or options.by:
        if options.map:
            raise ValueError("--map belongs to the figure with a body at the left")
        figure = wells.several(systems, options.on) if len(systems) > 1 else wells.one_row(systems[0], options.by == "orbit")
    else:
        scope = Scope(systems[0], options.at, options.plates, options.above, options.width or 1280, options.start, ids(options.hide), ids(options.back))
        figure = scope.g
        if options.map:
            Path(options.map).write_text(json.dumps(scope.map(), indent=1) + "\n", encoding="utf-8")
    save(figure, options.draw, [options.mode] if options.mode else ["dark", "light"])


if __name__ == "__main__":
    try:
        main()
    except BrokenPipeError:  # head has seen enough
        os.dup2(os.open(os.devnull, os.O_WRONLY), sys.stdout.fileno())
    except (ValueError, OSError) as e:
        sys.exit(f"navigator: {e}")
