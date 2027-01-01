"""Check a moving finite projector at a fixed pose on a Vulkan display."""
from array import array
from pathlib import Path
import re
import subprocess
import tempfile

import gpu


def frame(folder, mode, footprint="default"):
    shot = folder / f"{mode}-{footprint}.png"
    dump = folder / "photons"
    dump.unlink(missing_ok=True)
    env = gpu.environment(QT_SCALE_FACTOR="0.75", RAY_FIXED_PHYSICS_CAPTURE="1",
                          RAY_PROJECTOR_GUIDE=mode, RAY_PROJECTOR_FOOTPRINT=footprint, RAY_VERIFY_SHEETS="1",
                          RAY_CAUSTIC_DUMP=str(dump), RAY_FIELD_DUMP=str(folder / "field"))
    run = subprocess.run([gpu.RAY, "--scene", "scenes/physics/pendant.scene",
                          "--frames", "10", "--debug", "--screenshot", str(shot)],
                         env=env, text=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=300)
    gpu.check(run, shot)
    checks = re.search(r"Reverse verification: (\d+) candidates, (\d+) guided, (\d+) reused, (\d+) mismatches", run.stdout)
    assert checks and "Frames: 10," in run.stdout, run.stdout
    candidates, guided, reused, mismatches = map(int, checks.groups())
    assert 0 < guided <= candidates and reused > 0 and not mismatches, checks[0]
    assert re.search(r"Photon verification: [1-9]\d* reused, 0 mismatches", run.stdout)
    cells = array("I")
    with dump.open("rb") as source:
        cells.fromfile(source, 4 * 4194304)
    # Hash bucket assignment can vary. The pendant room fits inside
    # the 10 bits per axis in the world cell signature.
    flux = {cells[i]: tuple(cells[i+1:i+4]) for i in range(0, len(cells), 4) if cells[i]}
    print(mode, footprint, checks[0], len(flux), "occupied cells")
    return flux, guided


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as tmp:
        baseline, count = frame(Path(tmp), "default")
        split, guided = frame(Path(tmp), "analytic")
        assert .75 * count < guided < count, "lost coverage or failed to select the split guide"
        black = (0, 0, 0)
        delta = sum(abs(x-y) for key in baseline.keys() | split.keys()
                    for x, y in zip(baseline.get(key, black), split.get(key, black)))
        energy = sum(map(sum, baseline.values()))
        assert energy and delta < .01 * energy, (delta, energy)
        covered, coverage_guided = frame(Path(tmp), "analytic", "edge")
        assert coverage_guided == guided, "deposition changed the guide selection"
        # Redistribute light within the footprint without dimming the lamp.
        assert abs(sum(map(sum, covered.values()))/energy - 1) < .005
        diff = sum(abs(x-y) for key in covered.keys() | split.keys()
                   for x, y in zip(covered.get(key, black), split.get(key, black)))
        assert .005 < diff/energy < .2, "edge coverage missing or excessive"
