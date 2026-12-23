# CPU model: polished metal over Ray's basic.scene floor (0.5-unit checks, y=-0.01).
# Takes about five minutes on the CPU.
# Fit SH in display space with the exporter's weights and damping; vary rays and degree.
import numpy as np
from scipy.special import sph_harm_y
rng=np.random.default_rng(3)
def basis(d,L):
    th=np.arccos(np.clip(d[:,2],-1,1)); ph=np.arctan2(d[:,1],d[:,0]); c=[]
    for l in range(L+1):
        for m in range(-l,l+1):
            Y=sph_harm_y(l,abs(m),th,ph)
            c.append(Y.real if m==0 else np.sqrt(2)*(Y.imag if m<0 else Y.real))
    return np.stack(c,1)
def tent(x,w):  # box-filtered square wave of period 2, +-1
    F=lambda t: 1-np.abs(np.mod(t,2)-1)
    return (F(x+w/2)-F(x-w/2))/w
def radiance(p,o,n):
    r=2*(o@n)[:,None]*n-o
    sky=np.stack([.45+.0*r[:,1],.62+0*r[:,1],.9+0*r[:,1]],1)*(1-.45*np.clip(r[:,1:2],0,1))
    out=sky.copy(); h=r[:,1]<-1e-4
    t=(p[1]+.01)/-r[h,1]; x=p[0]+t*r[h,0]; z=p[2]+t*r[h,2]
    w=np.maximum(1e-3,.004*t/np.abs(r[h,1]))*2
    k=.5+.5*tent(2*x,w)*tent(2*z,w)
    out[h]=((.1+.8*k)*.75)[:,None]
    return np.clip(out,0,1)**(1/2.2)
def hemi(n,M,phase=0):
    i=np.arange(M); z=(i+.5)/M; ph=phase+i*2.39996323
    a=np.array([0,1.,0]) if abs(n[1])<.9 else np.array([1.,0,0])
    u=np.cross(a,n); u/=np.linalg.norm(u); v=np.cross(n,u); s=np.sqrt(1-z*z)
    return z[:,None]*n+(s*np.cos(ph))[:,None]*u+(s*np.sin(ph))[:,None]*v
def rnd(n,M):
    d=rng.normal(size=(6*M,3)); d/=np.linalg.norm(d,axis=1,keepdims=True); return d[d@n>.25][:M]
pts=[]
for _ in range(24):   # sphere, camera-facing, not underside
    while True:
        n=rng.normal(size=3); n/=np.linalg.norm(n)
        if n[1]>-.3: break
    pts.append(('sphere',np.array([-4,1,2.])+n,n))
for _ in range(24):   # vertical faces of the blue cube
    n=np.array([[0,0,1.],[1.,0,0]][rng.integers(2)]); q=rng.uniform(-.9,.9,3)
    q=np.where(n!=0,.9*n,q); pts.append(('cube',np.array([0,.9,3.])+q,n))
rays=[64,256,4096,16384]; degs=[0,3,6,10,15,22]
tests=[(k,p,n,rnd(n,3000)) for k,p,n in pts]; tests=[(*t,radiance(t[1],t[3],t[2])) for t in tests]
for kind in ('sphere','cube'):
    print(kind,'held-out mean abs error, 0-255. columns = rays per splat',rays)
    for L in degs:
        row=[]
        lw=np.concatenate([[l*(l+1)]*(2*l+1) for l in range(L+1)])
        for M in rays:
            if (L+1)**2>M*1.01: row.append('   - '); continue
            e=[]
            for k,p,n,o,y in tests:
                if k!=kind: continue
                d=hemi(n,M); B=basis(-d,L); w=np.maximum(.01,d@n)
                A=(B*w[:,None]).T@B+np.diag(w.sum()*.0002*lw+1e-9)
                c=np.linalg.solve(A,(B*w[:,None]).T@(radiance(p,d,n)-.5))
                e.append(np.abs(np.clip(.5+basis(-o,L)@c,0,1)-y).mean())
            row.append(f'{255*np.mean(e):5.1f}')
        print(f'  degree {L:2d} ({(L+1)**2:3d} coeffs/channel)',*row)
