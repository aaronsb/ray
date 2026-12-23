# Compare the linear caustic light stored at Ray's floor Gaussians with the
# independent photon count. Usage: python3 caustic_error.py ref1.bin,ref2.bin light.bin ...
import sys, numpy as np
truth=np.mean([np.fromfile(p,'<f4').reshape(1200,1000,3) for p in sys.argv[1].split(',')],0).astype(float)
def score(path,shift=0):
    d=np.fromfile(path,'<f4').reshape(-1,12); p=d[:,:3]
    k=(abs(p[:,1])<1e-4)&(p[:,0]>-5.5)&(p[:,0]<3.5)&(p[:,2]>-6.5)&(p[:,2]<4.5); p=p[k]; c=d[k,9:12].astype(float)
    fx=(p[:,0]+6)/.01-.5; fz=(p[:,2]+7)/.01-.5; ix=np.floor(fx).astype(int); iz=np.floor(fz).astype(int); u=(fx-ix)[:,None]; v=(fz-iz)[:,None]
    t=(truth[iz,ix]*(1-u)+truth[iz,ix+1]*u)*(1-v)+(truth[iz+1,ix]*(1-u)+truth[iz+1,ix+1]*u)*v
    sharp=t.max(1)>np.percentile(t.max(1)[t.max(1)>.01],95)
    return 100*np.abs(c-t).sum()/t.sum(), 100*np.abs(c-t)[sharp].sum()/t[sharp].sum(), 100*(c.sum()/t.sum()-1), len(p)
if __name__=='__main__':
    print('file'.ljust(22),'error%  brightest5%  total light%   samples')
    for p in sys.argv[2:]:
        e=score(p); print(p.split('/')[-1].ljust(22),f'{e[0]:6.1f} {e[1]:10.1f} {e[2]:+12.1f} {e[3]:10d}')
