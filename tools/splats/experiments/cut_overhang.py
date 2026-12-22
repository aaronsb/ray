# Bicycle capture: how far splats kept by center reach into a spherical cut.
# Usage: python3 cut_overhang.py path/to/point_cloud.ply
import sys, numpy as np
path=sys.argv[1]
f=open(path,'rb'); hdr=b''
while not hdr.endswith(b'end_header\n'): hdr+=f.readline()
off=len(hdr); L=hdr.decode().splitlines()
n=int([l for l in L if l.startswith('element vertex')][0].split()[-1])
props=[l.split()[-1] for l in L if l.startswith('property')]
m=np.memmap(path,dtype='<f4',mode='r',offset=off,shape=(n,len(props)))
ix={p:i for i,p in enumerate(props)}
rows=[]
for s in range(0,n,500000):
    b=np.asarray(m[s:s+500000]); rows.append(b[:,[ix[k] for k in ['x','y','z','opacity','scale_0','scale_1','scale_2','rot_0','rot_1','rot_2','rot_3']]].copy())
a=np.concatenate(rows).astype(np.float64)
P=a[:,:3]; al=1/(1+np.exp(-a[:,3])); sc=np.exp(a[:,4:7]); q=a[:,7:]; q/=np.linalg.norm(q,axis=1,keepdims=True)
w,x,y,z=q.T
R=np.stack([1-2*(y*y+z*z),2*(x*y-w*z),2*(x*z+w*y),2*(x*y+w*z),1-2*(x*x+z*z),2*(y*z-w*x),2*(x*z-w*y),2*(y*z+w*x),1-2*(x*x+y*y)],1).reshape(-1,3,3)
vis=al>.1
print('splats',n,'opacity>0.1',vis.sum())
rng=np.random.default_rng(1)
near=np.where(vis&(np.linalg.norm(P,axis=1)<4))[0]
tot=[]
for rad in (.25,.5,1.):
    res=[]
    for c in P[rng.choice(near,20)]:
        d=P-c; dist=np.linalg.norm(d,axis=1); inside=(dist<rad)&vis
        band=vis&(dist>=rad)&(dist<rad*4)
        nrm=d[band]/dist[band,None]
        sig=np.sqrt((((np.einsum('nji,nj->ni',R[band],nrm))*sc[band])**2).sum(1))
        over=2*sig-(dist[band]-rad)
        poke=over>.05*rad
        res.append((inside.sum(),poke.sum(),np.median(over[poke])/rad if poke.any() else 0,poke.sum()/max(1,inside.sum())))
    r=np.array(res)
    print(f'radius {rad}: median removed {np.median(r[:,0]):.0f}, median left poking in >5% of radius {np.median(r[:,1]):.0f}, ratio {np.median(r[:,3]):.3f} (range {r[:,3].min():.3f}-{r[:,3].max():.3f}), median depth/radius {np.median(r[:,2]):.2f}')
