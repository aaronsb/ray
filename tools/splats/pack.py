"""Pack the registered INRIA bicycle capture for the live Ray viewer."""
import json
import shutil
import subprocess
from PIL import Image
import sys
from scipy.spatial import cKDTree
from surface import density, extract, save_surface
from pathlib import Path

import numpy as np
from scipy.spatial.transform import Rotation


folder = Path(sys.argv[1])
folder.mkdir(parents=True, exist_ok=True)
# Measured orientation and crop of the seat in this specific training run.
up = np.array([-.011, -0.971, -0.238])
up /= np.linalg.norm(up)
along = np.cross(up, [1, 0, 0])
along /= np.linalg.norm(along)
across = np.cross(along, up)
basis = np.array([across*.322 - along*.94674, up, across*.94674 + along*.322])
# Use a local patch away from the metal supports. Orient +x to camera right.
scale = 0.11
origin = np.array([.56, -1.16, 0.65])
origin = origin @ basis
basis[0] *= -1
config = dict(origin=origin.tolist(), basis=basis.tolist(), scale=scale)
(folder / "registration.json").write_text(json.dumps(config))
# All six faces come from the same position above the central slat.
size = 256
probe = Image.new('RGB', (size, size*6))
for face in range(6):
    path = folder / f'face{face}.png'
    subprocess.run([folder.resolve() / 'probe', folder, str(face), path], check=True)
    with Image.open(path) as image:
        probe.paste(image, (0, face*size))

path = Path("scenes/assets/bicycle.ply")
with path.open("rb") as f:
    header = f.read(4096).split(b"end_header\n")[0]
    offset = len(header) + len(b"end_header\n")
if b"element vertex 6131954\n" not in header or b"property float rot_3\n" not in header:
    raise ValueError("Expected the degree-three INRIA bicycle 30k model")
g = np.memmap(path, mode="r", offset=offset, dtype="<f4").reshape(6131954, 62)
positions = np.empty((len(g), 4), dtype="<f4")
attrs = np.empty((len(g), 8), dtype="<f4")
for i in range(0, len(g), 65536):
    chunk = g[i:i+65536]
    out = attrs[i:i+65536]
    pos = positions[i:i+65536]
    pos[:, :3] = (chunk[:, :3]-origin) @ basis.T / scale - [0, 2, 0]
    pos[:, 3] = 1 / (1 + np.exp(-chunk[:, 54]))
    rot = Rotation.from_quat(chunk[:, [59, 60, 61, 58]]).as_matrix()
    axes = (basis @ rot) * np.exp(chunk[:, None, 55:58]) / scale
    cov = axes @ axes.transpose(0, 2, 1)
    out[:, :3] = cov[:, 0]
    out[:, 3:6] = np.column_stack((cov[:, 1, 1], cov[:, 1, 2], cov[:, 2, 2]))
    out[:, 6:8] = 0
# The bounds limit work and memory. No object locations or slat dimensions enter the fit.
lower = np.array([-10., -10., -24.])
step = .08
field = density(positions, attrs, lower, (400, 225, 475), step)
vertices, faces = extract(field, lower, step)
save_surface(folder / 'surface.rsm', vertices, faces)
print(f"Surface: {len(vertices)} vertices, {len(faces)} triangles")

# Associate a splat with a nearby surface sample. Do not assign distant or
# unsupported splats. Triangle indices stay integral all the way to the shader.
tree = cKDTree(vertices[faces].mean(axis=1))
assigned = 0
for i in range(0, len(g), 65536):
    pos = positions[i:i+65536, :3]
    out = attrs[i:i+65536]
    distance, face = tree.query(pos, distance_upper_bound=.24, workers=4)
    ok = np.isfinite(distance)
    out[:, 6].view("<u4")[ok] = face[ok]+1
    out[ok, 7] = np.exp(-distance[ok]**2/.032)
    assigned += ok.sum()
print("Assigned splats", assigned)
# RSC1 carries only Ray-specific data. The source PLY remains unchanged.
tmp = folder / "bicycle.rsc.part"
with tmp.open('wb') as stream:
    stream.write(b'RSC1')
    np.array([len(g), probe.width], dtype='<u4').tofile(stream)
    stream.write(probe.convert('RGBA').tobytes())
    attrs[:, 6:8].copy().tofile(stream)
    with (folder / 'surface.rsm').open('rb') as mesh:
        shutil.copyfileobj(mesh, stream)
tmp.replace(folder / "bicycle.rsc")
