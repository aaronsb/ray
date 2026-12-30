"""Make independent feature controls and a reduced population for the far view."""
import numpy as np


def read(name):
    return np.fromfile(name+'.bin', '<f4').reshape(-1,6,4)


def record(points, widths, color, side=(1,0,0), kind=1):
    return np.array([list(p)+[r] for p,r in zip(points,widths)]+
                    [[*side,kind],[*color,0.]],dtype='<f4')


def controls(field):
    palette = [.57,.74,.20]
    ribbons = []
    # Straight, edge-on, folded, isolated blade.
    for x,side in [(-1.15,(1,0,0)),(-.7,(0,0,1))]:
        ribbons.append(record([(x,t/3,0) for t in range(4)],[.036]*4,palette,side))
    ribbons.append(record([(-.38,0,0),(-.45,1.46,0),(.24,1.3,.08),(.14,.1,0)],
                          [.026,.052,.015,.003],palette))
    for kind,x,y in [(1,.42,0),(4,.97,.68),(5,1.06,.36)]:
        rows=field[field[:,4,3]==kind]
        r=rows[0 if kind==1 else np.argmax(rows[:,1,3])].copy()
        p=r[:4,:3]
        if kind!=1:
            scale=.38 / np.linalg.norm(p[3]-p[0])
            p[:]=(p-p[0])*scale
            r[:4,3]*=scale
        p[:]+=[x,y,0]
        ribbons.append(r)
    np.array(ribbons,dtype='<f4').tofile('controls.bin')


def ridge():
    # One repeated narrow rock rib on the ground receiver. Kept visual only.
    ribs=[]
    for i in range(32):
        x=(i-16)*.21
        for j in range(7):
            z=1.25-j*.7
            h=.22+.12*np.sin(i*.31+j*.71)
            ribs.append(record([(x,0,z),(x+.21,h,z-.19),(x-.19,h,z-.55),
                                (x,0,z-.7)],[.03,.12,.085,.018],
                               [.7,.56,.39],kind=8))
    np.array(ribs,dtype='<f4').tofile('ridge.bin')


def aggregate(field):
    # Collapse local groups into stake-like Gaussians. Estimate occupied
    # projected area and colour from the actual ribbon samples.
    u=np.linspace(0,1,7)[:,None]
    basis=np.hstack([(1-u)**3,3*u*(1-u)**2,3*u**2*(1-u),u**3])
    values=basis@field[:,:4].astype(float)
    lengths=np.linalg.norm(np.diff(values[:,:,:3],axis=1),axis=2)
    area=np.maximum(1.e-10,(lengths*(values[:,:-1,3]+values[:,1:,3])).sum(axis=1))
    ids=np.floor(values[:,3,[0,2]]/.24).astype(int)
    # Keep blooms separate from blades and litter.
    bins=np.column_stack([ids, np.isin(field[:,4,3],[4,8]),field[:,4,3]==7])
    _,index=np.unique(bins,axis=0,return_inverse=True)
    index=index.ravel()
    total=np.bincount(index,weights=area)
    def mean(x):
        return np.bincount(index,weights=x*area)/total
    groups=np.zeros((len(total),6,4),'<f4')
    for d in (0,2):
        groups[:,:4,d]=mean(values[:,3,d])[:,None]
    y=mean(values[:,:,1].mean(axis=1))
    height=np.maximum(.08,3.5*np.sqrt(np.maximum(0,mean((values[:,:,1]**2).mean(axis=1))-y*y)))
    groups[:,:4,1]=np.maximum(0,y-.5*height)[:,None]+height[:,None]*u.T[0,::2]
    groups[:,:4,3]=np.minimum(.165,total/(2*height))[:,None]
    groups[:,4,0]=1
    groups[:,4,3]=8
    for d in range(3):
        groups[:,5,d]=mean(field[:,5,d])
    groups.tofile('groups.bin')
    print('Grouped',len(field),'records into',len(total),'ellipsoids')


if __name__=='__main__':
    field=read('prairie')
    controls(field)
    ridge()
    aggregate(field)
