"""Neighboring pixels read different pictures. Every read has to say so in the
compiled shader, since a driver may else give a pixel the picture of another,
and no validation layer complains. Usage: nonuniform.py spirv-dis ray.spv"""
import re
import subprocess
import sys

PICTURES = 36  # their binding in image_texture.glsl

text = subprocess.run([sys.argv[1], "--no-header", "--raw-id", sys.argv[2]], check=True, capture_output=True, text=True).stdout
marked = set(re.findall(r"OpDecorate (%\d+) NonUniform", text))
array = re.search(rf"OpDecorate (%\d+) Binding {PICTURES}\b", text)[1]
pictures, reads, wrong = set(), 0, []
for line in text.splitlines():
    found = re.match(r"\s*(%\d+) = (Op\w+) %\d+ (.*)", line)
    if not found:
        continue
    result, op, args = found[1], found[2], found[3].split()
    if op in ("OpAccessChain", "OpInBoundsAccessChain") and args[0] == array:
        pictures.add(result)
    elif op in ("OpLoad", "OpSampledImage", "OpImage", "OpCopyObject") and args[0] in pictures:
        pictures.add(result)
    elif op.startswith("OpImage") and args and args[0] in pictures:
        reads += 1
        if args[0] not in marked:
            wrong.append(line.strip())
print(reads, "reads of pictures,", len(wrong), "do not say that pixels may differ")
print("\n".join(wrong[:5]))
sys.exit(bool(wrong) or not reads)
