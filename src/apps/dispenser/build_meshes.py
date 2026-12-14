"""Run with Python and NumPy to rebuild the shared WebGL mesh atlas."""
from pathlib import Path
import json
import re
import numpy as np

root = Path.cwd()
assets = Path(__file__).resolve().parents[3] / 'scenes/assets'


def teapot():
    text = (assets / 'teapot-patches.scene').read_text()
    points = np.array([line.split() for line in re.findall(r'\(\s*([-\d. ]+)\)', text)], float)
    patches = np.array([line.split() for line in re.findall(r'\(patch ([\d ]+)\)', text)], int)
    t = np.linspace(0, 1, 9)
    b = np.array([(1-t)**3, 3*t*(1-t)**2, 3*t*t*(1-t), t**3]).T
    grid = np.einsum('ui,vj,pijc->puvc', b, b, points[patches].reshape(-1,4,4,3))
    triangles = []
    def strip(a,b):
        for p,q,r,s in zip(a,a[1:],b,b[1:]):
            triangles.extend([(p,q,r),(r,q,s)])
    for patch in grid:
        for a,c in zip(patch,patch[1:]):
            strip(a,c)
    # Bridge the lid to the body, then close the handle and spout ends.
    for i in range(4):
        strip(grid[24+i,-1],grid[i,0])
    for i,row in [(12,0),(14,-1),(16,0),(18,-1)]:
        loop = np.concatenate([grid[i,row,:-1],grid[i+1,row,:-1]])
        if row == 0:
            loop = loop[::-1]
        for a,c in zip(loop,np.roll(loop,-1,axis=0)):
            triangles.append((loop.mean(0),a,c))
    v,f = np.unique(np.round(np.array(triangles).reshape(-1,3),7),axis=0,return_inverse=True)
    return v[:,[0,2,1]]*[1,1,-1], f.reshape(-1,3)


def dragon():
    with (assets / 'xyzrgb_dragon.obj').open() as src:
        v = np.array([line[2:].split() for line in src if line.startswith('v ')],float)
        src.seek(0)
        f = np.array([line[2:].split() for line in src if line.startswith('f ')],int)-1
    return v,f


atlas = []
models = {}
def build(name,v,f):
    v -= (v.min(0)+v.max(0))/2
    v *= .395 / np.linalg.norm(v,axis=1).max()
    a,b,c = v[f].transpose(1,0,2)
    normals = np.cross(b-a,c-a)
    valid = np.linalg.norm(normals,axis=1)>1e-13
    f,normals = f[valid],normals[valid]
    edges = np.concatenate([f[:,[i,(i+1)%3]] for i in range(3)])
    _,counts = np.unique(np.sort(edges,axis=1),axis=0,return_counts=True)
    print(name,len(f),'triangles,',sum(counts==1),'boundary edges',flush=True)
    n = np.zeros_like(v)
    for indices in f.T:
        np.add.at(n,indices,normals)
    n /= np.maximum(np.linalg.norm(n,axis=1)[:,None],1e-12)
    start = len(atlas)
    for p,d in zip(v,n):
        atlas.extend([(*p,0),(*d,0)])
    triangles = v[f]
    low,high = triangles.min(1), triangles.max(1)
    centers = triangles.mean(1)
    # Preorder traversal. Each node stores a skip address and a leaf count.
    def split(ids):
        i = len(atlas)
        lo,hi = low[ids].min(0)-1e-6,high[ids].max(0)+1e-6
        atlas.extend([None,None])
        leaf = len(ids)<=6
        if leaf:
            atlas.extend([(*row,0) for row in start+2*f[ids]])
        else:
            mid=len(ids)//2
            order=np.argpartition(centers[ids,np.argmax(hi-lo)],mid)
            split(ids[order[:mid]])
            split(ids[order[mid:]])
        atlas[i] = (*lo,len(atlas))
        atlas[i+1] = (*hi,len(ids) if leaf else 0)
    first=len(atlas)
    split(np.arange(len(f)))
    # Sample support points in each lengthwise slice for compound convex collision.
    dirs=np.array(np.meshgrid(*[range(-2,3)]*3)).reshape(3,-1).T
    hulls=[]
    for group in np.array_split(v[v[:,0].argsort()],6):
        ids=np.unique((group@dirs.T).argmax(0))
        hulls.append(group[ids].round(7).flatten().tolist())
    models[name]=dict(root=first,hulls=hulls)


build('Teapot',*teapot())
build('Dragon',*dragon())
atlas.extend([(0,0,0,0)]*(-len(atlas)%1024))
np.asarray(atlas,dtype='<f4').tofile(root/'meshes.bin')
(root/'meshes.json').write_text(json.dumps(models,separators=(',',':')))
