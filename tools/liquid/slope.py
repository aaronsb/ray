# Does one Gaussian of slopes stand in for the waves inside a pixel?
# Truth: 1,600 facets per pixel of a random sea (spectrum of Elfouhaily et al. 1997, total slope of Cox and Munk 1954).
# The formulas of the waves follow windRipples.js of Aaron Bockelie's project "beach", a coast in three.js.
# Models: (a) the mean slope alone, (b) the mean slope and the covariance of what the pixel cannot resolve.
import numpy as np, sys
G=9.81; KM,CM=370.,.23; rng=np.random.default_rng(3)
def spectrum(u):
    k0=G/u**2; om=.84*np.tanh((k0*1e5/2.2e4)**.4)**-.75; kp=k0*om**2; c=lambda k:np.sqrt(G/k*(1+(k/KM)**2)); cp=c(kp)
    ust=np.sqrt((.8+.065*u)*1e-3)*u; am=max(0,.01*(1+(1 if ust<=CM else 3)*np.log(ust/CM))); ap=.006*np.sqrt(om); gam=1.7 if om<1 else 1.7+6*np.log(om); sig=.08*(1+4*om**-3)
    def B(k):
        r=np.sqrt(k/kp)-1; fp=np.exp(-1.25*(kp/k)**2)*gam**np.exp(-r**2/(2*sig**2))*np.exp(-om/10**.5*r)
        return .5*ap*cp/c(k)*fp+.5*am*CM/c(k)*np.exp(-.25*(k/KM-1)**2)
    D=lambda k:np.tanh(np.log(2)/4+4*(c(k)/cp)**2.5+.13*ust/CM*(CM/c(k))**2.5)
    return B,D
def sea(u,n=3000):
    B,D=spectrum(u); e=np.linspace(np.log(.05),np.log(2000),n+1); lk=(e[:-1]+e[1:])/2+(rng.random(n)-.5)*(e[1]-e[0]); k=np.exp(lk); v=B(k)*(e[1]-e[0]); v*=(.003+5.12e-3*u)/v.sum()
    d=D(k); phi=np.empty(n); left=np.ones(n,bool)
    while left.any():
        t=rng.uniform(-np.pi,np.pi,n); ok=left&(rng.random(n)*(1+d)<1+d*np.cos(2*t)); phi[ok]=t[ok]; left&=~ok
    return k*np.cos(phi),k*np.sin(phi),np.sqrt(2*v),rng.uniform(0,2*np.pi,n),phi
def light(sx,sz,el):
    # Eye looks along +x at elevation el below the horizon. Sky brightens to the horizon, a low sun of 5 degrees stands ahead.
    V=np.array([-np.cos(el),np.sin(el),0.]); n=np.stack([-sx,np.ones_like(sx),-sz],-1); w=np.maximum(n@V,0); l=np.linalg.norm(n,axis=-1,keepdims=True); m=n/l; c=np.clip(m@V,0,1)
    R=2*c[...,None]*m-V; y=np.maximum(R[...,1],0); sky=.25+.75*np.exp(-5*y); sun=np.array([np.cos(np.radians(12)),np.sin(np.radians(12)),0]); glow=40*np.exp((R@sun-1)/.004)
    return w,w*(.02+.98*(1-c)**5)*(sky+glow)
out=[]
for u in (3.,8.):
    kx,kz,a,ph,phi=sea(u)
    for dist in (3,10,30,100,300,1000):
        h=1.7; el=np.arctan(h/dist); r=np.hypot(h,dist); A=r/1000; L=A/np.sin(el); P=160; N=40
        px=np.stack([rng.uniform(0,4000,P),rng.uniform(0,4000,P)],1)
        g=(np.arange(N)+.5)/N-.5; T=[];M0=[];M1=[]
        shx=np.sinc(kx*L/2/np.pi); shz=np.sinc(kz*A/2/np.pi); keep=shx*shz; rest=1-keep**2
        cov=np.array([[np.sum(a**2/2*rest*np.cos(phi)**2),np.sum(a**2/2*rest*np.cos(phi)*np.sin(phi))],[0,np.sum(a**2/2*rest*np.sin(phi)**2)]]); cov[1,0]=cov[0,1]; C=np.linalg.cholesky(cov+1e-12*np.eye(2))
        q=np.linspace(-3.5,3.5,41); qx,qz=np.meshgrid(q,q); W=np.exp(-(qx**2+qz**2)/2)
        ex=np.exp(1j*np.outer(g*L,kx)); ez=np.exp(1j*np.outer(g*A,kz))
        for p in px:
            z=a*np.exp(1j*(kx*p[0]+kz*p[1]+ph)); s=[((ex*(z*f))@ez.T).real for f in (np.cos(phi),np.sin(phi))]
            w,l=light(s[0],s[1],el); T.append(l.sum()/max(w.sum(),1e-9))
            m=[(z*keep*f).sum().real for f in (np.cos(phi),np.sin(phi))]
            w,l=light(np.array(m[0]),np.array(m[1]),el); M0.append(l/max(w,1e-9))
            w,l=light(m[0]+C[0,0]*qx,m[1]+C[1,0]*qx+C[1,1]*qz,el); M1.append((l*W).sum()/max((w*W).sum(),1e-9))
        T,M0,M1=map(np.array,(T,M0,M1)); t=T.mean(); e=lambda m:np.sqrt(np.mean((m-T)**2))/t*100
        print(f"wind {u:.0f} m/s  {dist:5d} m  pixel {A*100:6.1f} x {L*100:9.1f} cm  mean light {t:6.3f}  mean slope only: bias {100*(M0.mean()/t-1):+6.1f} % rms {e(M0):6.1f} %   with covariance: bias {100*(M1.mean()/t-1):+6.1f} % rms {e(M1):6.1f} %",flush=True)
