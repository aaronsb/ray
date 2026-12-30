"""Measure temporal change relative to the same moving reference in decoded clips."""
from pathlib import Path
from subprocess import Popen, PIPE
import numpy as np
import sys


def frames(path):
    # Decode all inputs at the same analysis resolution. Compare matched
    # frame numbers without seeking, including both sides of the turn.
    with Popen(['ffmpeg','-v','error','-threads','3','-i',str(path),'-vf',
                'scale=480:270:flags=area','-pix_fmt','gray','-f','rawvideo','-'],stdout=PIPE) as p:
        while chunk:=p.stdout.read(480*270):
            assert len(chunk)==480*270
            yield np.frombuffer(chunk,np.uint8).astype(np.int16)
        assert p.wait()==0


def compare(folder,series):
    paths=[folder/f'pass{i}.mp4' for i in range(5)]
    if series:
        paths.append(Path('switch'+('1920' if folder.name=='hd' else '960'))/'switch.mp4')
    prev=None
    for i,images in enumerate(zip(*(frames(p) for p in paths),strict=True)):
        residual=np.array(images[1:])-images[0]
        if prev is not None:
            change=np.abs(residual-prev).mean(axis=1)
            print(folder,i,*[round(x,4) for x in change],sep=',')
        prev=residual

if __name__=='__main__':
    switch=Path('switch960').is_dir()
    print('folder,frame,chain,cubic,rational,strip'+(',switch' if switch else ''))
    for name in (['vid','hd'] if switch else ['vid','hd','wood']):
        compare(Path(name),switch)
