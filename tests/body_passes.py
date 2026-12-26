"""While bodies lie on a land, the passes that know them run in shaders of their own. All
others run in shaders without the parts for bodies. This test finds the passes whose
compiled code still asks for the constant `bodies`, so that no pass is forgotten. Usage:
body_passes.py spirv-opt ray.spv ray.comp PASS..., with the passes that have a shader."""
from array import array
from concurrent.futures import ThreadPoolExecutor
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile

# These ask for it as well, but bodies change nothing in what they do on a land.
WITHOUT = {
    **dict.fromkeys((1, 2, 13), "light that is kept, whose rays never meet a body"),
    9: "smoothed edges. They rest while bodies are there, and a land has levels of splats instead",
    **dict.fromkeys((15, 16), "light for an export of splats. It leaves out the shadows of bodies"),
    17: "light on live splats, which take the place of levels only by a command. No shadows of bodies fall on them",
}
# As on a land, with everything else that a scene can have.
CONSTANTS = {1: 1, 2: 1, 4: 1, 5: 1, 7: 0, 8: 0, 9: 0, 10: 1, 11: 1, 12: 1, 20: 0}
PASS, BODIES = 6, 13
# First each function goes into its callers, once for all passes. Else the constant would
# count in a pass when a function asks for it that others share.
INLINE = """--wrap-opkill --eliminate-dead-branches --merge-return --inline-entry-points-exhaustive --eliminate-dead-functions --private-to-local
    --eliminate-local-single-block --eliminate-local-single-store --eliminate-dead-code-aggressive --ssa-rewrite --eliminate-dead-code-aggressive
    --redundancy-elimination --simplify-instructions --eliminate-dead-code-aggressive --merge-blocks --compact-ids""".split()
OPTIMIZE = """--fold-spec-const-op-composite --ccp --eliminate-dead-branches --merge-blocks --eliminate-dead-functions --private-to-local
    --eliminate-local-single-block --eliminate-local-single-store --ssa-rewrite --ccp --eliminate-dead-branches --eliminate-dead-code-aggressive""".split()

optimizer, compiled, source = sys.argv[1:4]
own = {int(p) for p in sys.argv[4:]}
text = "".join(p.read_text() for p in [Path(source), *Path(source).parent.glob("includes/**/*.glsl")])
passes = sorted({int(n) for n in re.findall(r"thisPass\s*[=<>]=?\s*(\d+)u", text)})


def instructions(words):
    """Where each instruction before the first function starts, and what it is."""
    at = 5
    while words[at] & 0xffff != 54:  # OpFunction
        yield at, words[at] & 0xffff
        at += words[at] >> 16


def numbers(words):
    """The number of each specialization constant, by its name in the module."""
    return {words[at + 1]: words[at + 3] for at, op in instructions(words) if op == 71 and words[at + 2] == 1}  # OpDecorate, SpecId


def settle(words):
    """Turn all of them but BODIES into plain constants. Returns the module and the place of the number of the pass."""
    names, out = numbers(words), words[:5]
    for at, op in instructions(words):
        line, name = words[at:at + (words[at] >> 16)], words[at + 2]
        end = at + len(line)
        if op == 71 and line[2] == 1 and line[3] != BODIES:
            continue
        if op in (48, 49, 50) and names.get(name, BODIES) != BODIES:  # OpSpecConstantTrue, False and OpSpecConstant
            if names[name] == PASS:
                place = len(out) + 3
            if op == 50:
                line[0] -= 50 - 43  # OpConstant
                line[3] = CONSTANTS.get(names[name], line[3])
            else:
                line[0] = 3 << 16 | (41 if CONSTANTS[names[name]] else 42)  # OpConstantTrue, OpConstantFalse
        out += line
    return out + words[end:], place


def optimize(words, steps):
    with tempfile.TemporaryDirectory() as folder:
        before, after = Path(folder) / "before.spv", Path(folder) / "after.spv"
        before.write_bytes(words.tobytes())
        subprocess.run([optimizer, "--target-env=vulkan1.2", "--max-id-bound=1000000000", *steps, str(before), "-o", str(after)], check=True)
        return array("I", after.read_bytes())


def asks(number):
    """Whether that pass still needs to know if there are bodies, once all else is settled."""
    words = array("I", module)
    words[place] = number
    return bool(numbers(optimize(words, OPTIMIZE)))


module, place = settle(optimize(array("I", Path(compiled).read_bytes()), INLINE))
with ThreadPoolExecutor(min(4, os.cpu_count() or 1)) as pool:
    known = {n for n, asked in zip(passes, pool.map(asks, passes)) if asked}
print(f"Of {len(passes)} passes these ask for bodies: {sorted(known)}")
missing, idle = known - own - set(WITHOUT), (own | set(WITHOUT)) - known
if missing:
    print(f"Passes {sorted(missing)} would draw or light a land without its bodies. Add them to BODY_PASSES in CMakeLists.txt.")
if idle:
    print(f"Passes {sorted(idle)} do not ask for bodies. Take them out of BODY_PASSES or of the list in this test.")
sys.exit(bool(missing or idle))
