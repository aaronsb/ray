"""Make the review sheets from measured frames. Run beside the two output folders."""
from pathlib import Path
from PIL import Image, ImageFont, ImageDraw
import csv

out=Path('evidence')
out.mkdir(exist_ok=True)
labels={(0,12):'Geometry  /  12', (0,4):'Geometry  /  4', (1,4):'Ellipsoids  /  4',
        (2,3):'Cubic  /  3', (3,3):'Rational  /  3', (4,6):'Gaussian strip  /  6',
        (1,1):'Aggregate  /  1'}
def sheet(name, root, cases, columns, width=390):
    dims=(width,round(width*9/16))
    rows=list(csv.DictReader((Path(root)/'results.csv').open()))
    image=Image.new('RGB',((width+3)*len(columns)-3,(dims[1]+38)*len(cases)),(23,28,33))
    d=ImageDraw.Draw(image)
    font=ImageFont.truetype("DejaVuSans.ttf",16)
    for j,(scene,shot) in enumerate(cases):
        for i,(m,n) in enumerate(columns):
            plot='groups' if (m,n)==(1,1) else scene
            r=next(r for r in rows if r['width']=='1920' and r['scene']==plot and
                   r['shot']==shot and int(r['mode'])==m and int(r['n'])==n)
            frame=Image.open(Path(root)/'full'/f'{plot}-{shot}-{m}-{n}.ppm')
            x,y=i*(width+3),j*(dims[1]+38)
            image.paste(frame.resize(dims,Image.Resampling.LANCZOS),(x,y+36))
            d.text((x+10,y+8),labels[m,n],font=font,fill='#efe7cf')
            d.text((x+width-12,y+8),f"{float(r['p50_ms']):.2f} ms",anchor='ra',font=font,fill='#a6dbc8')
    image.save(out/(name+'.jpg'),quality=94,subsampling=0)

sheet('prairie','tall',[('prairie',k) for k in ('blade','flowers','stand')],
      [(0,12),(1,4),(3,3),(4,6)])
sheet('transfer','final',[('controls','isolated'),('forest','floor'),('ridge','rib')],
      [(0,12),(1,4),(3,3),(4,6)])
sheet('cover','tall',[('prairie',k) for k in ('patch','far')],
      [(0,4),(4,6),(1,1)],460)
