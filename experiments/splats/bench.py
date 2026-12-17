"""Register the bicycle capture, sample its sky and optionally fit the seat."""
import json
import subprocess
import argparse
from PIL import Image
from scipy.ndimage import gaussian_filter
from pathlib import Path
import numpy as np
from scipy.spatial.transform import Rotation

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('folder', type=Path)
parser.add_argument('--reference', action='store_true', help='Also fit boxes for the offline CPU comparison')
args = parser.parse_args()
folder = args.folder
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
slats = []
if args.reference:
    ply = Path('scenes/assets/bicycle.ply')
    with ply.open('rb') as f:
        offset = f.read(4096).index(b'end_header\n') + 11
    cloud = np.memmap(ply, dtype='<f4', mode='r', offset=offset).reshape(-1, 62)
    p = cloud[:, :3] @ basis.T
    keep = (abs(p[:, 0]) < 1.15) & (abs(p[:, 1]+1.16) < 0.035) & (abs(p[:, 2]-.65) < 0.26)
    p, g = p[keep], cloud[keep]

    # Orthographic splats viewed from above. Along each vertical ray, T = product(1-alpha).
    step = 0.002
    x0, z0 = -1.1, 0.4
    T = np.ones((250, 1100))
    rotation = Rotation.from_quat(g[:, [59, 60, 61, 58]]).as_matrix()
    axes = (basis[[0, 2]] @ rotation) * np.exp(g[:, None, 55:58]) / step
    cov = axes @ axes.transpose(0, 2, 1)
    variance = np.linalg.eigvalsh(cov)
    print(f"{len(p)} seat splats, {(variance[:, 1] > 25*variance[:, 0]).mean():.1%} over 5:1 in plan")
    cov += np.eye(2)*.09
    centers = (p[:, [0, 2]] - [x0, z0]) / step
    radii = 3*np.sqrt(cov.diagonal(axis1=1, axis2=2))
    for (x, z), (rx, rz), Q, opacity in zip(centers, radii, np.linalg.inv(cov), 1/(1+np.exp(-g[:, 54]))):
        i, j = max(0, int(x-rx)), max(0, int(z-rz))
        m, n = min(T.shape[1], int(x+rx+1)), min(T.shape[0], int(z+rz+1))
        if i >= m or j >= n:
            continue
        dx, dz = np.arange(i, m)-x, np.arange(j, n)[:, None]-z
        d2 = Q[0, 0]*dx*dx + 2*Q[0, 1]*dx*dz + Q[1, 1]*dz*dz
        T[j:n, i:m] *= 1 - opacity*np.exp(-0.5*d2)
    with (folder / 'transmission.pgm').open('wb') as f:
        f.write(f'P5\n{T.shape[1]} {T.shape[0]}\n255\n'.encode())
        f.write(np.rint(255*T).astype('uint8').tobytes())
    profile = np.median(T, axis=1)
    edges = np.flatnonzero(np.diff(np.r_[False, profile < 0.5, False])).reshape(-1, 2)
    solid = np.zeros(T.shape[0], dtype=bool)
    for i, j in edges:
        if (j-i)*step < 0.025:
            continue
        solid[i:j] = True
        lo, hi = z0+step*(np.array([i,j])-.5)
        board = (p[:, 2]>lo) & (p[:, 2]<hi) & (abs(p[:, 0]-origin[0])<.28)
        y = np.quantile(p[board, 1], 0.7)
        slats.append([(lo-origin[2])/scale,(hi-origin[2])/scale,(y-origin[1])/scale-2])
    if len(slats) != 7:
        raise ValueError('Expected seven complete boards in the selected crop')
    for label, rows in [('boards',solid),('gaps',~solid)]:
        print(f'{label} mean vertical transmission estimate {T[rows].mean():.3f}')

views = {
    'bench': dict(eye=[2.6, 2.6, 6.4], aim=[0, -1.65, 0], focal=37),
    'wide': dict(eye=[-7.8, 5.5, 11.9], aim=[1, -1, 0], focal=33),
}
world_origin = origin @ basis
basis[0] *= -1
for name, view in views.items():
    config = dict(origin=world_origin.tolist(), basis=basis.tolist(), scale=scale, slats=slats, **view)
    (folder / f'{name}.json').write_text(json.dumps(config, indent=2))

# All six faces come from the same position above the central slat.
size = 256
probe = Image.new('RGB', (size, size*6))
for face in range(6):
    path = folder / f'face{face}.png'
    subprocess.run([folder.resolve() / 'preview', folder, f'face{face}', str(size), path], check=True)
    with Image.open(path) as image:
        probe.paste(image, (0, face*size))
probe.save(folder / 'probe.png')

# Approximate the bright sky by one white source for the photon pass.
# Integrate the upper cube face with the cubemap solid angle and cosine.
sky = (np.asarray(probe)[2*size:3*size] / 255.) ** 2.2
coords = (np.arange(size)+.5)*2/size-1
u, v = np.meshgrid(coords, coords)
cosine = (1+u*u+v*v)**-.5
omega = (2/size)**2 * cosine**3
lum = sky @ [0.2126, 0.7152, 0.0722]
score = gaussian_filter(lum*cosine, size/16)
k = np.unravel_index(score.argmax(), score.shape)
direction = np.array([u[k], 1, v[k]])*cosine[k]
distance = 5.
pos = direction*distance + [0, -1.65, 0]
intensity = (lum*cosine*omega).sum()*distance**2/cosine[k]
pitch = np.degrees(np.arctan2(direction[2], direction[1]))
print('Sky direction', direction, 'relative point intensity', intensity)


def xyz(v):
    return ' '.join(f'{x:.6f}' for x in v)


lib = Path(__file__).resolve().parents[2] / 'scenes/lib'
for name, view in views.items():
    scene = f"""(include "{lib}/gems.inc")
(physics on (gravity 0 -9.81 0) (bands 13) (caustics on))
(camera (at {xyz(view['eye'])}) (target {xyz(view['aim'])}))
(render (focal-length {view['focal']}) (aperture 0) (caustic-grid 512) (caustic-cell-size 0.02))
(projector (at {xyz(pos)}) (intensity {intensity:.6f}) (pitch {pitch:.2f})
           (aperture 0.66 0.43) (pattern solid))
(background 0.001 0.002 0.003)
(sun (intensity 0) (ambient 0))
(body brilliant (shape round-brilliant) (material diamond))
(body rectangle (shape emerald) (material pink-spinel))
(body stepped (shape step-cut) (material aquamarine))
(emitter top (bodies brilliant) (at -0.12 -0.85 0.24) (yaw 14))
(emitter right (bodies rectangle) (at 0.94 -1.1 -0.42) (yaw -17))
(emitter left (bodies stepped) (at -1.12 -1.25 -0.48) (yaw 51))
(on start (emit top) (emit right) (emit left))
"""
    if args.reference:
        scene += "(material seat (type diffuse))\n"
        for lo, hi, y in slats:
            scene += (f'(collider (box (at 0 {y-.09:.6f} {(lo+hi)/2:.6f}) '
                      f'(half 4 0.09 {(hi-lo)/2:.6f})) seat)\n')
        (folder / f'{name}.scene').write_text(scene)
