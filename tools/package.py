#!/usr/bin/env python3
"""Make the deterministic TF-ready zip from the built ZealOS executable."""
import argparse
import struct
from pathlib import Path
from zipfile import ZIP_DEFLATED, ZipFile, ZipInfo

ROOT=Path(__file__).resolve().parents[1]


def stamp(data):
    a=b=0
    for v in data:
        a=(a+v)&65535
        b=(b+a)&65535
    return (b<<16)|a


def pattern(t,x,y):
    # Water, grass, cobblestone, tree, flowers, reeds, pine shadow, and a bridge.
    if t==0: return 2 if (x*7+y*11)%29==0 else 1
    if t==1: return 4 if y in (4,10) and (x+y)%11<5 else 3
    if t==2: return 6 if y%4==0 or (x+(y//4%2)*3)%8==0 else 5
    if t==3:
        if (x-8)**2+(y-6)**2<40: return 2 if (x+y)%3 else 1
        if 7<=x<=9 and 8<=y<=14: return 7
    if t==4:
        if (x,y) in ((4,5),(9,10),(13,4),(5,6),(12,4),(8,11)): return 8
        if (x,y) in ((4,6),(12,5),(9,11)): return 9
    if t==5:
        if 6<=y<14 and x in (4,5,9,10,12): return 7 if y>=9 else 2
    if t==6:
        if (x-8)**2+4*(y-10)**2<30: return 10
    if t==7: return 6 if y%4==0 else 7 if y&4 else 11
    return 0


def demo():
    w,h=12,8
    art=bytes((pattern(t,x,y)<<4)|pattern(t,x+1,y) for t in range(8)
              for y in range(16) for x in range(0,16,2))
    palette=struct.pack('<16H',0x0000,0x6488,0x962c,0x32d0,0x55b7,0xb5b0,0x7bc9,0x7a87,
                        0xfeb0,0xda6e,0x42e4,0xb4e9,0xd7bc,0xffff,0xfd60,0xf800)
    background=[]
    foreground={}
    for y in range(h):
        for x in range(w):
            water=(x-7)**2+2*(y-4)**2<13
            background.append((7 if water else 2) if y==4 else 1 if water else 0)
            if y==4: continue
            if water and (x+y)%5==0: foreground[y*w+x]=5
            if not water and (x*3+y*7)%11<2: foreground[y*w+x]=3
            elif not water and (x*5+y*7)%6==0: foreground[y*w+x]=4
    occupancy=bytearray((w*h+7)//8)
    for n in foreground: occupancy[n//8]|=1<<(n&7)
    foreground_ids=bytes(foreground[i] for i in sorted(foreground))
    names=b'demo.ztsdemo.ztp'
    content=(b'ZTME'+bytes([1,w,h,4,0,1,2,8,8,0])+struct.pack('<HHII',8,0,stamp(art),stamp(palette))+
             names+bytes(background)+bytes((w*h+7)//8)+occupancy+foreground_ids+bytes((len(foreground_ids)+7)//8))
    return {'demo.zts':art,'demo.ztp':palette,'demo.ztme':content}


def main():
    p=argparse.ArgumentParser();p.add_argument('output',type=Path);args=p.parse_args()
    # The offline TF guide does not ship the repository screenshot.
    guide = (ROOT/'README.md').read_bytes()
    guide = b'\n\n'.join(p for p in guide.split(b'\n\n')
                         if not (p.startswith(b'![') and p.endswith(b'](examples/editor.png)')))
    files={'ztme.bin':(ROOT/'bin/ztme.bin').read_bytes(),
           'LICENSE':(ROOT/'LICENSE').read_bytes(),
           'GUIDE.MD':guide,
           'README.txt':(ROOT/'docs/QUICKSTART.txt').read_bytes()}
    for name, expected in demo().items():
        sample = (ROOT/'examples'/name).read_bytes()
        if sample != expected:
            raise ValueError(f'outdated tilemap example: {name}')
        files[name] = sample
    with ZipFile(args.output,'w',compression=ZIP_DEFLATED,compresslevel=9) as z:
        for name,content in sorted(files.items()):
            zi=ZipInfo('ztme/'+name,date_time=(2000,1,1,0,0,0))
            zi.external_attr=0o644 << 16
            z.writestr(zi,content,compress_type=ZIP_DEFLATED,compresslevel=9)

if __name__=='__main__': main()
