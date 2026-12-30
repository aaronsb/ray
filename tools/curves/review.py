"""Check the recorded view/pose pairing. Score foreground against a 12-strip reference."""
import csv
import json
from pathlib import Path
from statistics import median
from subprocess import check_output
import numpy as np
from PIL import Image
from run import route, movie_cases, poses

def image(p):
    return np.asarray(Image.open(p),dtype=np.int16)

def compare(folder):
    records={}
    for src in sorted(folder.glob('*.csv')):
        with src.open() as f:
            for row in csv.DictReader(f):
                key=Path(row['path'])
                records.setdefault(key,[]).append(row)
    for p,rows in records.items():
        assert len(rows)==10 and int(rows[0]['trial'])==-1
        diag=rows[0]
        scene,shot,mode,count=p.stem.split('-')
        ref=p.with_name(f'{"prairie" if scene=="groups" else scene}-{shot}-0-12.ppm')
        a,b=image(p),image(ref)
        assert a.shape==b.shape==(int(diag['h']),int(diag['w']),3)
        # Fixed central crop avoids diluting far errors with identical empty land.
        h,w,_=a.shape
        x=int(w*.32) if shot=='far' else 0
        y=int(h*.25) if shot=='far' else 0
        delta=a[y:h-y,x:w-x]-b[y:h-y,x:w-x]
        pose=np.array(poses[shot])
        pixel=h/(2*np.tan(np.deg2rad(24))*np.linalg.norm(pose[:3]-pose[3:]))
        times=[[float(r[k+'_ms']) for k in ['shadow','view']] for r in rows[1:]]
        total=np.sum(times,axis=1)
        shadow_iou=''
        if Path(str(p)+'.pgm').exists():
            left=image(str(p)+'.pgm')<128
            right=image(str(ref)+'.pgm')<128
            shadow_iou=round((left & right).sum()/(left | right).sum(),4)
        yield dict(width=w,scene=scene,shot=shot,px_per_m=round(pixel,1),mode=mode,n=count,
                   objects=diag['objects'],draw_quads=int(diag['objects'])*int(count),
                   rmse=round(np.sqrt(np.mean(np.square(delta,dtype=np.float32))),3),
                   mae=round(np.abs(delta).mean(),3),shadow_iou=shadow_iou,
                   p50_ms=round(median(total),4),p90_ms=round(np.percentile(total,90),4),
                   light_ms=round(median(t[0] for t in times),4),
                   view_ms=round(median(t[1] for t in times),4),
                   **{k:diag[k] for k in diag if k.endswith(('_tiles','_boxes','_fragments'))})

def movies(folder):
    with (folder/'movie.csv').open() as f:
        log=list(csv.DictReader(f))
    samples=[r.split() for r in (folder/'movie.txt').read_text().splitlines()]
    assert len(log)==len(samples) and len(samples)%len(movie_cases)==0
    n=len(samples)//len(movie_cases)
    for idx,(mode,m) in enumerate(movie_cases):
        src=folder/f'pass{mode}.mp4'
        probe=json.loads(check_output(['ffprobe','-v','error','-show_streams','-count_frames',
                                       '-of','json',src]))['streams'][0]
        assert int(probe['nb_read_frames'])==n and probe['r_frame_rate']=='24/1'
        poses_log=[]
        for i in range(n):
            r=log[idx*n+i]
            s=samples[idx*n+i]
            assert [int(v) for v in s[:3]]==[mode,m,0]
            assert r['path']==s[-1]==str(folder/f'm{mode}-{i:04d}.ppm')
            assert int(r['w'])==probe['width'] and int(r['h'])==probe['height']
            assert int(r['mode'])==mode and int(r['n'])==m
            pose=list(map(float,s[3:-1]))
            np.testing.assert_allclose(pose,route(i/(n-1),folder.name=="wood"))
            poses_log.append(pose)
            yield dict(scene='forest' if folder.name=='wood' else 'prairie',width=r['w'],mode=mode,n=m,frame=i,seconds=round(i/24,6),
                       **dict(zip('gust phase sun_y eye_x eye_y eye_z aim_x aim_y aim_z'.split(),pose)),
                       light_ms=r['shadow_ms'],view_ms=r['view_ms'])
        np.testing.assert_allclose(poses_log,poses_log[::-1],atol=1e-7)
        print(src,n,'matched')

def save(name,rows):
    with open(name,'w') as f:
        writer=csv.DictWriter(f,fieldnames=rows[0],lineterminator='\n')
        writer.writeheader()
        writer.writerows(rows)

def switches(folder):
    rows={}
    for name in ['prairie','groups']:
        with (folder/(name+'.csv')).open() as f:
            for r in csv.DictReader(f):
                assert r['path'] not in rows
                rows[r['path']]=(name,r)
    poses_log=(folder/'poses.txt').read_text().splitlines()
    info=json.loads(check_output(['ffprobe','-v','error','-count_frames','-show_streams',
                                  '-of','json',folder/'switch.mp4']))['streams'][0]
    assert len(rows)==len(poses_log)==int(info['nb_read_frames'])==193
    for i,line in enumerate(poses_log):
        scene,m,n,_,*pose,key=line.split()
        name,r=rows[key]
        assert name==scene and key==str(folder/f'{i:04d}.ppm')
        assert m==r['mode'] and n==r['n']
        assert int(r['w'])==info['width'] and int(r['h'])==info['height']
        v=list(map(float,pose))
        np.testing.assert_allclose(v,route(i/192))
        yield dict(width=r['w'],scene=scene,mode=m,n=n,frame=i,
                   **dict(zip('gust phase sun_y eye_x eye_y eye_z aim_x aim_y aim_z'.split(),v)),
                   light_ms=r['shadow_ms'],view_ms=r['view_ms'])
    print(folder,193,'matched')


if __name__=='__main__':
    save('results.csv',[v for d in ['small','full'] for v in compare(Path(d))])
    folders=['vid','hd']
    if Path('wood').exists():
        folders.append('wood')
    else:
        save('switch.csv',[r for w in (960,1920) for r in switches(Path('switch'+str(w)))])
    save('flight.csv',[v for d in folders for v in movies(Path(d))])
