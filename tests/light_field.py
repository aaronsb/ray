"""Optional integration check. Run from the repository root on a Vulkan display."""
import math
import os
from pathlib import Path
import re
import struct
import subprocess
import tempfile

QUEUE = (8 + 4 * 192) * 4
RECORD = struct.Struct("<3fIfIfI")


def capture(directory, scene, frames, *extra):
    path = directory / Path(scene).stem
    dump = path.with_suffix(".bin")
    command = ["./build/ray", "--debug", "--scene", f"scenes/{scene}.scene",
               "--frames", str(frames), "--screenshot", str(path.with_suffix(".png")), *extra]
    env = dict(os.environ, RAY_FIELD_DUMP=str(dump), RAY_VERIFY_SHEETS="1")
    run = subprocess.run(command, env=env, text=True, stdout=subprocess.PIPE,
                         stderr=subprocess.STDOUT, timeout=180)
    assert run.returncode == 0 and dump.exists() and "VUID-" not in run.stdout, run.stdout
    data = dump.read_bytes()
    jobs, y, z, demand, *tiers = struct.unpack_from("<8I", data)
    assert (jobs, y, z) == (min(192, demand), 1, 1) and demand == sum(tiers)

    if scene.startswith("showcase/"):
        stats = list(struct.iter_unpack("<8I", data[QUEUE:QUEUE + 32768]))
        assert sum(row[0] for row in stats[:80]) == 5120
        assert sum(row[4] for row in stats) == 5 * 256**2
        assert all(row[0] + row[1] <= 256 and row[2] <= 64 for row in stats)
        start = QUEUE + 32768 + 5 * (256**2 + 3 * 512**2) * 4
        count = 5120
    else:
        result = re.search(r"Photon verification: (\d+) reused, (\d+) mismatches", run.stdout)
        assert result and int(result[1]) > 0 and int(result[2]) == 0, run.stdout
        print(result[0])
        start, count = QUEUE, 65536
    records = list(RECORD.iter_unpack(data[start:start + count * RECORD.size]))
    active = [r for r in records if r[3]]
    assert all(r[3] <= 32 and r[7] <= 2 and all(map(math.isfinite, r)) for r in active)
    assert any(r[7] in (1, 2) for r in active), "refinement starved"
    if start == QUEUE:
        assert max(r[5] for r in active) >= frames - 1, "field reset during motion"
    print(scene, len(active), "locations,", sum(r[3] for r in active), "batches")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as temp:
        capture(Path(temp), "showcase/radiance-field", 128, "--orbit")
        capture(Path(temp), "physics/pendant", 85)
        capture(Path(temp), "physics/pendant-tour", 90)
