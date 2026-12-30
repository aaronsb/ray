"""Hard-switch diagnostic. Exactly one representation is drawn per frame."""
from pathlib import Path
from subprocess import run
import sys
from run import route

width=int(sys.argv[1])
folder=Path('switch'+str(width))
folder.mkdir(exist_ok=True)
rows=[]
for i in range(193):
    part=min(i,192-i)
    scene,mode,n=('prairie',0,12) if part<35 else (
        ('prairie',4,4) if part<85 else ('groups',1,1))
    rows.append((scene,[mode,n,0,*route(i/192),folder/f'{i:04}.ppm']))
with (folder/'poses.txt').open('w') as log:
    for scene,r in rows:
        print(scene,*r,file=log)
for key in ['prairie','groups']:
    source=''.join(' '.join(map(str,r))+'\n' for scene,r in rows if scene==key)
    with (folder/(key+'.csv')).open('w') as dest:
        run(['./bench',key+'.bin',str(width),str(width*9//16)],input=source,text=True,stdout=dest,check=True)
run(['ffmpeg','-nostdin','-v','error','-y','-framerate','24','-i',str(folder/'%04d.ppm'),
     '-pix_fmt','yuv420p','-c:v','libx264','-threads','4','-crf','15','-preset','veryfast',
     str(folder/'switch.mp4')],check=True)
for _,r in rows:
    r[-1].unlink()
