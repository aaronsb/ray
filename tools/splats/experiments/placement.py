# Render 18 views the sweep never used, live and from each bake, then score them.
# Bake first, with the same scene and --splat-views 24 --frames 64 --splat-out:
#   A.ply  no extra settings            today's sweep
#   B.ply  RAY_SPLAT_LATE=3000          sweep points, light settled at the points
#   C.ply  RAY_SPLAT_LATE=3000 RAY_SPLAT_PLACE=count   points taken from geometry
# Usage: python3 placement.py folder-with-plys build-folder A,B,C
import subprocess,sys,os,math,re
from concurrent.futures import ThreadPoolExecutor
import numpy as np
from PIL import Image
O,B,arms=sys.argv[1],sys.argv[2],sys.argv[3].split(',')
O,B=os.path.abspath(O),os.path.abspath(B)
repo=os.path.abspath(os.path.dirname(__file__)+'/../../..')
def orb(az,el,d,t=(0,2.5,0)):
    a,e=math.radians(az),math.radians(el); return ((t[0]+d*math.sin(a)*math.cos(e),t[1]+d*math.sin(e),t[2]+d*math.cos(a)*math.cos(e)),t)
V={'front':[orb(11,4,9.1),orb(-17,9,8.3),orb(22,-7,9.6),orb(-6,-12,11.2),orb(3,17,8),orb(-27,2,10.4)],
 'inside':[((0.3,2.4,2.3),(0,1.5,-2)),((-2.1,3.8,2.1),(1,0.8,-1)),((2.1,1.1,2.2),(-1.4,1.2,-0.6)),((-2.2,1.2,-1.9),(1.2,1.4,1.2)),((1.9,4.3,-1.9),(-1,0.6,1.6)),((0.1,3.9,0.4),(0.2,0.2,-0.3))],
 'close':[((-1.2,2.3,2.4),(-1.0,1.4,0.8)),((-0.1,1.0,1.3),(-0.9,0.5,0.6)),((0.2,0.5,1.4),(0.9,1.4,-0.5)),((-2.0,0.6,2.1),(-2.4,0.9,0.3)),((2.0,3.9,0.6),(0.9,3.1,-0.7)),((-0.3,0.35,0.2),(-0.6,0.0,-1.6))]}
src=re.sub(r'\(camera [^\n]*\n','',open(repo+'/scenes/showcase/radiosity.scene').read()).replace('../lib/',repo+'/scenes/lib/')
f=lambda v:' '.join(f'{x:.5f}' for x in v)
def job(a):
    arm,g,i,(eye,tgt)=a; out=f'{O}/{arm}-{g}{i}.png'
    if arm=='ref' and os.path.exists(out): return
    cam=f'(camera (at {f(eye)}) (target {f(tgt)}))\n'
    body=src+cam if arm=='ref' else f'(splat-set "{O}/{arm}.ply")\n(render (focal-length 36))\n'+cam
    p=f'{O}/{arm}-{g}{i}.scene'; open(p,'w').write(body)
    r=subprocess.run([B+'/ray','--scene',p,'--frames','400' if arm=='ref' else '4','--screenshot',out],cwd=repo,capture_output=True,text=True,timeout=60)
    if r.returncode: print('FAILED',out,r.stdout[-300:],r.stderr[-300:])
jobs=[(arm,g,i,c) for arm in ['ref']+arms for g in V for i,c in enumerate(V[g])]
with ThreadPoolExecutor(4) as ex: list(ex.map(job,jobs))
L=lambda p:np.asarray(Image.open(p).convert('RGB')).astype(float)
def edge(r):
    g=r.mean(2); e=np.zeros(g.shape,bool); d=np.abs(np.diff(g,axis=1))>12; e[:,1:]|=d; e[:,:-1]|=d; d=np.abs(np.diff(g,axis=0))>12; e[1:]|=d; e[:-1]|=d
    k=e.copy()
    for s in (1,2,3): k[s:]|=e[:-s]; k[:-s]|=e[s:]; k[:,s:]|=e[:,:-s]; k[:,:-s]|=e[:,s:]
    return k
print(f"{'group':8s}"+''.join(f'{a:>8s} MAE  flat  edge  bad%' for a in arms))
for g in V:
    row=[]
    for a in arms:
        m=[]
        for i in range(len(V[g])):
            r=L(f'{O}/ref-{g}{i}.png'); d=np.abs(r-L(f'{O}/{a}-{g}{i}.png')).mean(2); k=edge(r)
            m.append((d.mean(),d[~k].mean(),d[k].mean(),100*(d>25).mean()))
        row.append(np.nanmean(m,0))
    print(f'{g:8s}'+''.join(f'{x[0]:12.2f} {x[1]:5.2f} {x[2]:5.2f} {x[3]:5.2f}' for x in row))
