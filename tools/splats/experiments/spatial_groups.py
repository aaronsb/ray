# Bicycle capture in Ray coordinates (transform from scenes/lib/park.inc):
# Morton ordering, then connected cells as a test of finding objects by position.
# Usage: python3 spatial_groups.py path/to/point_cloud.ply
import sys,time,numpy as np
from scipy import ndimage as nd
path=sys.argv[1]; f=open(path,'rb'); h=b''
while not h.endswith(b'end_header\n'): h+=f.readline()
L=h.decode().splitlines(); pr=[l.split()[-1] for l in L if l.startswith('property')]
n=int([l for l in L if l.startswith('element vertex')][0].split()[-1])
m=np.memmap(path,dtype='<f4',mode='r',offset=len(h),shape=(n,len(pr)))
io=pr.index('opacity'); a=np.concatenate([np.asarray(m[s:s+500000])[:,[0,1,2,io]].copy() for s in range(0,n,500000)])
B=np.array([[-0.32198051,-0.22194132,0.92036473],[-0.01100217,-0.97119134,-0.23804690],[0.94668270,-0.08677247,0.31026285]])
P=a[:,:3]@B.T*9.09090909+np.array([5.09091229,8.54545455,-5.90909462]); vis=a[:,3]>0
def spread(v):
    v=v.astype(np.uint64)&0x1fffff
    for s,k in((32,0x1f00000000ffff),(16,0x1f0000ff0000ff),(8,0x100f00f00f00f00f),(4,0x10c30c30c30c30c3),(2,0x1249249249249249)): v=(v|(v<<np.uint64(s)))&np.uint64(k)
    return v
lo=np.percentile(P,.5,0); hi=np.percentile(P,99.5,0); t=time.time()
q=np.clip((P-lo)/(hi-lo).max()*1023,0,1023).astype(np.uint64)
key=spread(q[:,0])|(spread(q[:,1])<<np.uint64(1))|(spread(q[:,2])<<np.uint64(2)); o=np.argsort(key,kind='stable')
print(f'{n} splats, Morton key + CPU sort {time.time()-t:.2f}s')
rng=np.random.default_rng(0); i=rng.integers(0,n-1,200000)
print('median gap between consecutive splats: file order %.3f, Morton order %.3f'%(np.median(np.linalg.norm(P[i]-P[i+1],axis=1)),np.median(np.linalg.norm(P[o[i]]-P[o[i+1]],axis=1))))
c0=np.array([-9.,-9.,-9.]); c1=np.array([11.,5.,9.])
Q=P[vis&(P>c0).all(1)&(P<c1).all(1)]
hs,e=np.histogram(Q[:,1],140); g=e[hs.argmax()]; print('opaque splats in crop',len(Q),'densest height',round(g,2))
def run(X,v,tag):
    ijk=((X-c0)/v).astype(int); dim=((c1-c0)/v).astype(int)+2
    cnt=np.zeros(dim,np.int32); np.add.at(cnt,tuple(ijk.T),1)
    lab,k=nd.label(cnt>=2,structure=np.ones((3,3,3))); s=lab[tuple(ijk.T)]; s=s[s>0]
    b=np.sort(np.bincount(s)[1:])[::-1]
    print(f'{tag} cell {v}: components {k}, largest hold', [f'{100*x/len(X):.1f}%' for x in b[:5]])
for v in(.3,.15,.08): run(Q,v,'everything')
for up in(.5,1.):
    for v in(.3,.15,.08): run(Q[Q[:,1]>g+up],v,f'above ground+{up}')
