"""Generate a synchronized, labelled four-view clip without changing the originals."""
from pathlib import Path
from subprocess import run
import sys

def film(folder):
    names={0:'Geometry   /   12 segments',1:'Ellipsoids   /   4 splats',
           3:'Rational cubic   /   2 spans',4:'Gaussian strip   /   4 segments'}
    sources=[]
    steps=[]
    for i,(mode,label) in enumerate(names.items()):
        sources.extend(['-i',str(folder/f'pass{mode}.mp4')])
        steps.append(f"[{i}:v]scale=960:540,drawtext=text='{label}':fontcolor=white:fontsize=21:"
                     f"x=20:y=20:box=1:boxborderw=8:boxcolor=black@0.64[v{i}]")
    steps.append('[v0][v1][v2][v3]xstack=inputs=4:layout=0_0|960_0|0_540|960_540[out]')
    run(['ffmpeg','-v','error','-y',*sources,'-filter_complex',';'.join(steps),
         '-map','[out]','-threads','6','-pix_fmt','yuv420p','-c:v','libx264','-crf','17',
         '-movflags','+faststart',str(folder/'comparison.mp4')],check=True)

if __name__=='__main__':
    film(Path(sys.argv[1]))
