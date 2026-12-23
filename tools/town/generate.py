#!/usr/bin/env python3
"""Write the town that stands under the street lamps of scenes/planet.

usage: generate.py --models folder [--ground tool]    the meshes, as the build does
       generate.py --plan                             where they stand, by hand
                                                      after a change

buildings.py and cathedral.py shape the models from solids.py, and plan.py puts
them beside the streets, which streets.py paves. --plan writes town-built.inc,
town-rooms.inc and town-views.inc in scenes/planet. The tool is ground.cpp,
built, which knows the heights. Without it, this script builds one.
"""
import argparse
import subprocess
import tempfile
from pathlib import Path

import buildings
import models
import plan
import solids
import streets

ROOT = Path(__file__).resolve().parents[2]
SCENES = ROOT / "scenes" / "planet"
MOST = 560      # buildings
WINDOWS = 860   # rooms with a lamp


def read_ground(folder, tool=None):
    """Runs ground.cpp, and builds it if there is no tool yet."""
    land = ROOT / "src" / "parametric"
    out = Path(folder) / "ground.txt"
    if tool is None:
        tool = Path(folder) / "ground"
        subprocess.run(["c++", "-std=c++17", "-O2", "-w", "-ffp-contract=off", f"-I{land}", ROOT / "tools" / "town" / "ground.cpp", land / "land" / "planet.cpp",
                        land / "land" / "land.cpp", "-o", tool], check=True)
    with open(out, "w") as f:
        subprocess.run([tool, *map(str, (plan.WEST, plan.NORTH, plan.EAST, plan.SOUTH, plan.STEP))], stdout=f, check=True)
    return plan.Ground(out)


def make_plan(tool=None):
    with tempfile.TemporaryDirectory() as folder:
        ground = read_ground(folder, tool)
    made = {name: make() for name, make in models.MODELS.items()}
    town = plan.Plan(ground, plan.read_lamps(SCENES / "town-streets.inc", SCENES / "town-floods.inc"), made)
    town.landmarks()
    town.houses(MOST)
    town.pieces = streets.pieces(ground, town.streets, [town.square, town.court])
    town.lit = town.room_lamps(WINDOWS) + town.hall_lamps()
    return town


def write_plan(town, folder):
    note = "; Written by tools/town/generate.py --plan: "
    lines, by = [note + "the buildings of the town."], {}
    for p in town.placed:
        by.setdefault(p.model, []).append(p)
    for name, places in by.items():
        for k in range(0, len(places), plan.COPIES):
            mesh = f"town-{name}-{k // plan.COPIES}"
            lines.append(f'(obj-mesh {mesh} "models/town/{name}.obj")')
            lines += [f"(instance {mesh} (at {p.x:g} {p.y:g} {p.z:g})" + (f" (rotate 0 {p.turn} 0)" if p.turn else "") + " file-materials)" for p in places[k:k + plan.COPIES]]
    for name, x, y, z, _ in town.pieces:
        lines.append(f'(obj-mesh town-{name} "models/town/{name}.obj")')
        lines.append(f"(instance town-{name} (at {x:g} {y:g} {z:g}) file-materials)")
    (folder / "town-built.inc").write_text("\n".join(lines) + "\n")
    lines = [note + "lamps in rooms and halls."]
    lines += [f"(lamp (at {x:.1f} {y:.1f} {z:.1f}) (lumens {l}) (rgb 1 0.72 0.42) (r 0.1))" for x, y, z, l in town.lit]
    (folder / "town-rooms.inc").write_text("\n".join(lines) + "\n")
    place = lambda p: " ".join(f"{k:.2f}".rstrip("0").rstrip(".") for k in p)
    lines = [note + "views of the town."]
    for name, key, eye, target, lens in town.views():
        head = f"(viewpoint {name}" if key else "(camera"
        lines.append(f"{head} (at {place(eye)}) (target {place(target)})" + (f" (focal-length {lens}) (key {key}))" if key else ")"))
    (folder / "town-views.inc").write_text("\n".join(lines) + "\n")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--models", type=Path, metavar="folder")
    parser.add_argument("--plan", action="store_true")
    parser.add_argument("--ground", type=Path, metavar="tool")
    args = parser.parse_args()
    if not args.models and not args.plan:
        parser.error("nothing to do")
    town = make_plan(args.ground)
    if args.models:
        args.models.mkdir(parents=True, exist_ok=True)
        for name, model in [*town.models.items(), *((p[0], p[4]) for p in town.pieces)]:
            solids.write(model, args.models / f"{name}.obj", buildings.COLORS)
    if args.plan:
        write_plan(town, SCENES)


if __name__ == "__main__":
    main()
