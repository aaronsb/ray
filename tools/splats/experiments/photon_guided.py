# Does a quick photon pass tell us where Gaussians are needed?
# Splits the caustics-box floor into square patches three ways at equal count,
# gives each patch its true mean light, and measures what detail is lost.
# Usage: python3 photon_guided.py hint.bin reference1.bin [reference2.bin ...]
import sys, heapq, numpy as np
load=lambda p: np.fromfile(p,'<f4').reshape(1200,1000,3).astype(float)
hint=load(sys.argv[1]); refs=[load(p) for p in sys.argv[2:]]; truth=np.mean(refs,0)
S=1024; crop=lambda a: np.pad(a,((0,0),(12,12),(0,0)))[88:88+S,:S]
hint,truth=crop(hint),crop(truth); total=truth.sum()
def pyramid(a):
    out=[a]
    while out[-1].shape[0]>1: b=out[-1]; out.append((b[::2,::2]+b[1::2,::2]+b[::2,1::2]+b[1::2,1::2])/4)
    return out
P=pyramid(hint); T=pyramid(truth); top=5   # start from 32x32-bin patches
def cost(kind,l,y,x):
    area=4**l
    if kind=='most photons': return P[l][y,x].sum()*area
    k=P[l-1][2*y:2*y+2,2*x:2*x+2]          # contrast between the four quarters
    return np.abs(k-k.mean((0,1))).sum()*area/4
def adaptive(kind,budget):
    h=[(-cost(kind,top,y,x),top,y,x) for y in range(S>>top) for x in range(S>>top)]; heapq.heapify(h); done=[]
    while h and len(h)+len(done)<budget:
        c,l,y,x=heapq.heappop(h)
        for dy in (0,1):
            for dx in (0,1):
                q=(l-1,2*y+dy,2*x+dx)
                if l-1==0: done.append(q)
                else: heapq.heappush(h,(-cost(kind,*q),*q))
    return done+[q[1:] for q in h]
def error(leaves):
    e=0
    for l,y,x in leaves:
        b=truth[y<<l:(y+1)<<l,x<<l:(x+1)<<l]; e+=np.abs(b-T[l][y,x]).sum()
    return 100*e/total
print('floor light lost to patch size, % (lower is better)'); print('patches   evenly spaced   most photons   photon contrast')
for l in (4,3,2,1):
    n=(S>>l)**2; even=100*np.abs(truth-np.repeat(np.repeat(T[l],1<<l,0),1<<l,1)).sum()/total
    print(f'{n:7d}   {even:13.1f}   {error(adaptive("most photons",n)):12.1f}   {error(adaptive("photon contrast",n)):15.1f}')
