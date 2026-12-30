"""Reproduce held views or a matched camera flight. Uses bench in this directory."""
import argparse
from pathlib import Path
from subprocess import run
from math import cos, pi

poses={
    'root':(0,.18,.65,0,.17,0),
    'blade':(0,.55,.65,0,.59,0),
    'tip':(.15,.92,.67,.24,.94,0),
    'flowers':(.31,1.19,.74,-.14,.54,-.52),
    'stand':(1.1,1.6,1,0,.6,-1),
    'edge':(1.7,2.45,3.8,0,.4,-2.7),
    'patch':(3,6,8,0,.1,-3),
    'far':(4,23,30,0,.1,-3),
    'floor':(.77,1.18,.87,0,.38,-1.1),
    'rib':(1.05,.82,1.92,0,.09,-.64),
    'isolated':(0,.59,2.05,0,.52,0),
}
shots={'prairie':['blade','flowers','stand','edge','patch','far'],
       'groups':['edge','patch','far'],'controls':['isolated'],
       'ridge':['rib'],'forest':['floor']}
# Keep the same sample order for reproducible timing, with separate reference.
cases=[(0,12),(0,1),(0,2),(0,4),(0,6),(0,8),
       (1,1),(1,2),(1,3),(1,4),(1,6),(1,8),
       (2,1),(2,2),(2,3),(2,4),(2,6),
       (3,1),(3,2),(3,3),(3,4),(3,6)]
cases.extend((method,count) for method in [4,5] for count in [2,3,4,6,8])
movie_cases=[(0,12),(1,4),(2,2),(3,2),(4,4)]
def route(t,forest=False):
    # Out and back, same illumination and gust samples on return.
    t=min(t,1.-t)*2
    keys=[(0,'root'),(.22,'tip'),(.34,'flowers'),(.54,'stand'),
          (.69,'edge'),(.84,'patch'),(1.,'far')]
    if forest:
        keys=[(0,'root'),(.5,'floor'),(1.,'stand')]
    for (a,k),(b,j) in zip(keys,keys[1:]):
        if a<=t<=b:
            u=(1.-cos(pi*(t-a)/(b-a)))/2
            pose=[x+(y-x)*u for x,y in zip(poses[k],poses[j])]
            gust=max(0.,min(1.,(t-.22)*12.,(.65-t)*10.))
            return [gust,9*t,.24+.74*min(1.,abs(t-.48)*4),*pose]

def measure(folder,scene,width,height,movie):
    folder.mkdir(exist_ok=True)
    batch=[]
    if movie:
        for mode,n in movie_cases:
            for i in range(movie):
                batch.append([mode,n,0,*route(i/(movie-1),scene=="forest"),folder/f'm{mode}-{i:04}.ppm'])
    else:
        for shot in shots[scene]:
            for mode,n in (cases if scene!='groups' else [(1,1)]):
                # Only the first plot needs a shadow mask per technique.
                altitude=.28 if shot in ('stand','floor','rib') else .92
                batch.append([mode,n,9,.85 if shot=='stand' else 0,.58,altitude,
                              *poses[shot],folder/f'{scene}-{shot}-{mode}-{n}.ppm'])
    stem='movie' if movie else scene
    params=folder/(stem+'.txt')
    params.write_text(''.join(' '.join(map(str,r))+'\n' for r in batch))
    with params.open() as src,(folder/(stem+'.csv')).open('w') as log:
        run(['./bench',scene+'.bin',str(width),str(height)],stdin=src,stdout=log,check=True)
    if movie:
        for mode,_ in movie_cases:
            run(['ffmpeg','-nostdin','-y','-v','error','-framerate','24','-i',
                 str(folder/f'm{mode}-%04d.ppm'),'-pix_fmt','yuv420p','-threads','4',
                 '-c:v','libx264','-crf','15','-preset','veryfast',str(folder/f'pass{mode}.mp4')],check=True)
            for i in range(movie):
                (folder/f'm{mode}-{i:04}.ppm').unlink()
    else:
        for scene_path in folder.glob('*.ppm.pgm'):
            if '-stand-' not in scene_path.name and '-isolated-' not in scene_path.name:
                scene_path.unlink()

if __name__=='__main__':
    cli=argparse.ArgumentParser(description=__doc__)
    cli.add_argument('output',type=Path)
    cli.add_argument('--width',default=960,type=int)
    cli.add_argument('--movie',type=int,default=0)
    cli.add_argument('--scene',choices=list(shots),default=None)
    args=cli.parse_args()
    for name in ([args.scene] if args.scene else (['prairie'] if args.movie else shots)):
        measure(args.output,name,args.width,args.width*9//16,args.movie)
