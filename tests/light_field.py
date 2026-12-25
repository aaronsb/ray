"""Optional integration check. Run from the repository root on a Vulkan display."""
import math
from pathlib import Path
import re
import struct
import subprocess
import tempfile
import time

import gpu

BUDGET = 768  # patches in a frame, eight in a workgroup
QUEUE = (8 + 4 * BUDGET) * 4
RECORD = struct.Struct("<3fIfIfI")
GLOSS = struct.Struct("<3fI3ff3fI3fI")
PATCHES = 262144
GLOSS_QUEUE = QUEUE + PATCHES * (RECORD.size + 2 * 32)
GLOSS_BUDGET = 2048
GLOSS_DATA = GLOSS_QUEUE + 4 * (4 + 3 * GLOSS_BUDGET + 131072)
GLOSS_TARGETS = GLOSS_DATA + 131072 * GLOSS.size
GLOSS_PATHS = GLOSS_TARGETS + 3 * GLOSS_BUDGET * GLOSS.size
OPTICAL_STATS = GLOSS_PATHS + 131072 * 64


def capture(directory, scene, frames, *extra):
    path = directory / Path(scene).stem
    dump = directory / f"{path.name}-{frames}.bin"
    example = scene in ("rough-metal", "reflection-priority")
    source = Path("docs/examples" if example else "scenes") / f"{scene}.scene"
    command = ["./build/ray", "--debug", "--scene", str(source),
               "--frames", str(frames), "--screenshot", str(path.with_suffix(".png")), *extra]
    env = gpu.environment(RAY_FIELD_DUMP=str(dump))
    if scene.startswith("physics/") or scene in ("optics/gem-spectrum", "showcase/dragon"):
        env["RAY_VERIFY_SHEETS"] = "1"
    if frames == 10:
        env["RAY_FIELD_BOUNCE"] = "1"
    run = subprocess.run(command, env=env, text=True, stdout=subprocess.PIPE,
                         stderr=subprocess.STDOUT, timeout=180)
    gpu.check(run, dump)
    # Ray saves once this many frames are done, and the window may have asked for more.
    drawn = int(re.search(r"^Frames: (\d+)", run.stdout, re.M)[1])
    data = dump.read_bytes()
    jobs, y, z, demand, *tiers = struct.unpack_from("<8I", data)
    # The projection room gives each patch a workgroup of its own.
    groups = min(192, demand) if scene == "showcase/radiance-field" else (min(BUDGET, demand) + 7) // 8
    assert (jobs, y, z) == (groups, 1, 1) and demand == sum(tiers)

    if example:
        pending, *counts = struct.unpack_from("<4I", data, GLOSS_QUEUE)
        assert sum(counts) == pending
        patches = GLOSS.iter_unpack(data[GLOSS_DATA:GLOSS_TARGETS])
        paths = struct.iter_unpack("<16I", data[GLOSS_PATHS:OPTICAL_STATS])
        active = []
        for g, path in zip(patches, paths, strict=True):
            if g[3]:
                assert any(path), "missing reflection path"
                active.append(g)
        assert active and all(0 < g[11] <= 8 and g[15] != 0 and all(map(math.isfinite, g)) for g in active)
        if scene == "reflection-priority":
            # A moving fourth object changes the light reaching three fixed
            # equal-size spheres. Inspect refreshes, excluding new reveals.
            max_pose = max(g[15] for g in active)
            assert max_pose > 2, "reflection pose never advanced"
            settled = sum(g[11] == 8 and g[15] == max_pose for g in active)
            assert settled, "unaffected reflections restarted during motion"
            refreshed = set()
            for tier, count in enumerate(counts):
                start = GLOSS_TARGETS + tier * GLOSS_BUDGET * GLOSS.size
                stop = start + min(count, GLOSS_BUDGET) * GLOSS.size
                for g in GLOSS.iter_unpack(data[start:stop]):
                    if g[11] and g[15] < max_pose:
                        assert g[3] == (0x80000000 | tier), "incorrect angular tier"
                        refreshed.add(tier)
            assert len(refreshed) >= 2, "missing angular refreshes"
            print(scene, settled, "settled during motion, requests by tier", counts)
            return
        if frames >= 100:
            assert len({g[3] for g in active}) == 4, "missing metal surface"
        if "--orbit" in extra:
            assert len({g[15] for g in active}) == 1, "camera motion invalidated geometry"
            assert any(g[11] > 1 for g in active), "camera motion prevented reflection updates"
        assert any(max(g[12:15]) > .1 for g in active), "empty reflection estimates"
        settled = sum(g[11] == 8 for g in active)
        print(scene, frames, "frames,", settled, "of", len(active), "settled,", pending, "pending")
        return settled / len(active), pending
    if scene == "showcase/dragon":
        published, exact, nearby, traced = struct.unpack_from("<4I", data, OPTICAL_STATS)
        assert exact > traced > 0 and nearby == 0 and 0 < published <= traced, "invalid static path reuse"
        print(scene, exact, "exact camera hits,", traced, "traced")
        solar = re.search(r"Solar verification: (\d+) interior hits, (\d+) guided, "
                          r"(\d+) with no corner hits", run.stdout)
        assert solar, run.stdout
        interior, guided, recovered = map(int, solar.groups())
        assert 0 < guided <= interior and 0 < recovered <= interior, solar[0]
        print(scene, solar[0])
        return
    if scene.startswith("physics/") or scene == "optics/gem-spectrum":
        guide = re.search(r"Reverse verification: (\d+) candidates, (\d+) guided, (\d+) reused, "
                          r"(\d+) mismatches, (\d+) multi-object", run.stdout)
        assert guide, run.stdout
        candidates, guided, reused, mismatches, multiple = map(int, guide.groups())
        assert 0 < guided <= candidates and mismatches == 0, guide[0]
        if scene == "physics/dragon-drop":
            # Only the smooth dragon can supply a glass path here.
            print(scene, guide[0])
            return
        if scene == "optics/gem-spectrum":
            assert multiple > 0, "no validated paths through multiple stones"
            print(scene, guide[0])
            return
        if frames > 64:
            assert reused > 0, "no reverse paths survived motion"
            print(scene, guide[0])
    if scene.startswith("showcase/"):
        stats = list(struct.iter_unpack("<8I", data[QUEUE:QUEUE + 32768]))
        assert sum(row[0] for row in stats[:80]) == 5120
        assert sum(row[4] for row in stats) == 5 * 256**2
        assert all(row[0] + row[1] <= 256 and row[2] <= 64 for row in stats)
        start = QUEUE + 32768 + 5 * (256**2 + 5 * 512**2) * 4
        count = 5120
    elif scene == "optics/glass-sphere":
        start, count = QUEUE, PATCHES
        assert f"caustic history {min(drawn,128)}.0 passes" in run.stdout, run.stdout
    elif frames == 10:
        # The direct view must get floor coverage even when the gem requests
        # the same cells through a low-priority refracted path.
        anchors = QUEUE + PATCHES * RECORD.size
        points = struct.iter_unpack("<3fI4f", data[anchors:anchors + PATCHES * 32])
        floor = [(x, z) for x, y, z, surface, nx, ny, nz, radius in points
                 if surface and abs(y + 1.4) < .001 and ny > .99]
        assert len(floor) > 200, f"only {len(floor)} floor locations at frame 10"
        print(scene, len(floor), "early floor locations")
        return
    else:
        result = re.search(r"Photon verification: (\d+) reused, (\d+) mismatches", run.stdout)
        assert result and int(result[1]) > 0 and int(result[2]) == 0, run.stdout
        print(result[0])
        start, count = QUEUE, PATCHES
    # Above its two state bits, the last word holds the frame of the last measurement, counted from 0.
    records = [(*r[:7], r[7] & 3) for r in RECORD.iter_unpack(data[start:start + count * RECORD.size])]
    newest = max(r[7] >> 2 for r in RECORD.iter_unpack(data[start:start + count * RECORD.size]))
    assert start != QUEUE or newest < drawn, f"a record of frame {newest}, though only {drawn} were drawn"
    active = [r for r in records if r[3]]
    assert all(r[3] <= 32 and r[7] <= 2 and all(map(math.isfinite, r)) for r in active)
    if frames > 64:
        assert any(r[7] in (1, 2) for r in active), "refinement starved"
    if start == QUEUE:
        assert max(r[5] for r in active) >= frames - 1, "field reset during motion"
    batches = sum(r[3] for r in active)
    print(scene, len(active), "locations,", batches, "batches,", jobs, "pending groups")
    return batches, jobs


def optical_motion(directory):
    # A slow orbit moves the eye enough to invalidate exact paths while
    # leaving some world-space footprints within the angular tolerance.
    dump = directory / "orbit.bin"
    command = ["./build/ray", "--debug", "--scene", "scenes/showcase/dragon.scene",
               "--control-stdin", "--frames", "16", "--screenshot", str(directory / "orbit.png")]
    run = subprocess.run(command, env=gpu.environment(RAY_FIELD_DUMP=str(dump)),
                         input='["orbit",0.5]\n', text=True, stdout=subprocess.PIPE,
                         stderr=subprocess.STDOUT, timeout=180)
    gpu.check(run, dump)
    published, exact, nearby, traced = struct.unpack_from("<4I", dump.read_bytes(), OPTICAL_STATS)
    print("orbit", exact, "exact,", nearby, "Gaussian,", traced, "traced")
    assert nearby > 0 and 0 < published <= traced, "missing directional reuse or fresh paths"


def reflection_change(directory):
    # Move an emissive sphere across a stationary metal in a single GPU session.
    # Its old position tests departing hits, its new one tests previous misses.
    dump = directory / "marker.bin"
    first = directory / "left.png"
    scene = Path("docs/examples/reflection-change.scene").resolve()
    command = [str(Path("build/ray").resolve()), "--scene", str(scene), "--no-exit",
               "--control-stdin", "--frames", "112", "--screenshot", str(first)]
    with subprocess.Popen(command, cwd=directory, stdin=subprocess.PIPE, text=True,
                          env=gpu.environment(RAY_FIELD_DUMP=str(dump))) as ray:
        deadline = time.monotonic() + 120

        def snapshot(pattern):
            while not any(directory.glob(pattern)):
                assert ray.poll() is None and time.monotonic() < deadline, "no screenshot"
                time.sleep(.05)
            data = dump.read_bytes()
            patches = GLOSS.iter_unpack(data[GLOSS_DATA:GLOSS_TARGETS])
            return [g[0] for g in patches if g[3] == 0x80000000 and
                    g[12] > .5 and g[12] > 2 * g[13]]

        try:
            left = snapshot(first.name)
            assert left and max(left) < 0, "missing initial red reflection"
            print('["move",1,1.25,0.1,1.45]', file=ray.stdin, flush=True)
            while True:
                time.sleep(.5)
                print('["screenshot"]', file=ray.stdin, flush=True)
                right = snapshot("raytrace_*.png")
                if right and min(right) > 0:
                    break
                assert time.monotonic() < deadline, "red reflection failed to move"
                for path in directory.glob("raytrace_*.png"):
                    path.unlink()
        finally:
            ray.terminate()
    print("reflection-change", len(left), "red patches on left moved to", len(right), "on right")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as temp:
        early, pending = capture(Path(temp), "rough-metal", 5)
        late, remaining = capture(Path(temp), "rough-metal", 112)
        assert early < late and late > .95 and remaining < pending, "reflection collectors failed to converge"
        capture(Path(temp), "rough-metal", 48, "--orbit")
        capture(Path(temp), "reflection-priority", 48)
        reflection_change(Path(temp))
        capture(Path(temp), "showcase/radiance-field", 128, "--orbit")
        capture(Path(temp), "optics/gem-spectrum", 8, "--orbit")
        capture(Path(temp), "showcase/dragon", 8)
        capture(Path(temp), "showcase/dragon", 8, "--dispersion", "0")
        optical_motion(Path(temp))
        capture(Path(temp), "physics/dragon-drop", 8)
        capture(Path(temp), "physics/pendant", 10)
        capture(Path(temp), "physics/pendant", 85)
        capture(Path(temp), "physics/pendant-tour", 90)
        early, pending = capture(Path(temp), "optics/glass-sphere", 32)
        late, remaining = capture(Path(temp), "optics/glass-sphere", 850)
        assert pending and late > early and not remaining, "static field failed to settle"
