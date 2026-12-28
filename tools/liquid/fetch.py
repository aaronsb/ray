#!/usr/bin/env python3
"""Map the open water upwind of a Ray address. Requires the wind_fetch target."""

import argparse
import json
from pathlib import Path
import subprocess


def main():
    here = Path(__file__).resolve().parent
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("address", help="output of ray copy-address on a generated planet with a sea")
    parser.add_argument("-o", "--output", type=Path, default=Path("fetch.html"), help="standalone map (default fetch.html)")
    parser.add_argument("--speed", type=float, default=9, help="wind speed in m/s, 0 to 60 (default 9, zero forces a flat sea)")
    parser.add_argument("--toward", type=int, default=65, help="compass heading the wind blows toward (default 65)")
    parser.add_argument("--gravity", type=float, default=9.81, help="surface gravity in m/s² (default 9.81)")
    parser.add_argument("--density", type=float, default=1000, help="liquid density in kg/m³ (default 1000)")
    parser.add_argument("--tension", type=float, default=.0728, help="surface tension in N/m (default 0.0728)")
    parser.add_argument("--build", type=Path, default=here.parents[1] / "build", help="Ray build directory")
    args = parser.parse_args()
    if args.output.suffix.lower() != ".html":
        parser.error("choose an .html output file")
    sampler = args.build.resolve() / "wind_fetch"
    if not sampler.is_file():
        parser.error(f"build the sampler first with cmake --build {args.build} --target wind_fetch")
    try:
        command = [sampler, args.address, str(args.speed), str(args.gravity), str(args.density),
                   str(args.tension), str(args.toward % 360)]
        run = subprocess.run(command, capture_output=True, text=True)
        if run.returncode:
            parser.error(run.stderr.strip() or "terrain sampling failed")
        data = json.loads(run.stdout)
        page = (here / "fetch.html.in").read_text(encoding="utf-8")
        args.output.write_text(page.replace("/*SAMPLE*/", json.dumps(data)), encoding="utf-8")
    except (OSError, ValueError) as error:
        parser.error(str(error))
    print(args.output.resolve())


if __name__ == "__main__":
    main()
