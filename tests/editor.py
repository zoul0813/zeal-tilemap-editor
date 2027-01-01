#!/usr/bin/env python3
"""Exercise ZealOS editor UI and inspect native/raw files on a disposable TF."""
import argparse
import json
import os
import struct
import subprocess
from pathlib import Path
from tf import TF
from stack_guard import guard_address

ROOT=Path(__file__).resolve().parents[1]
OUT=ROOT/'tests/out/editor'
OUT.mkdir(parents=True,exist_ok=True)
args=argparse.ArgumentParser()
args.add_argument('--rocket',type=Path,required=True,help='examples directory from the pinned sprite editor')
args=args.parse_args()

base=Path(os.environ['ZEAL_TF_BASE']).read_bytes()
rom=OUT/'editor.img'
rom.unlink(missing_ok=True)
subprocess.run(['zeal-stage',str(ROOT/'bin/ztme.bin'),str(rom)],check=True)

class Scenario:
    def __init__(self,name,volume):
        self.name=name
        self.tf=OUT/f'{name}.tf'
        self.tf.write_bytes(volume.data)
        self.commands=[]
    def send(self,*c): self.commands.extend(c)
    def key(self,k,cycles=35_000_000):
        # Form submission waits for quiet video frames after Enter.
        settle = 'run 1200000' if k == 'ENTER' else 'run 350000'
        ready = f'until _poll {cycles}' if k == 'ENTER' else 'until _poll 1000000'
        self.send('press '+k,'until _dispatch_key 1500000',f'until _poll {cycles}',
                  'release '+k,settle,ready)
    def type(self,text):
        shifted={':':'SEMICOLON','~':'GRAVE'}
        for c in text:
            if c in shifted:
                self.send('press SHIFT','run 350000');self.key(shifted[c]);self.send('release SHIFT','run 350000','until _poll 1000000')
            else: self.key({'/':'SLASH','.':'PERIOD','-':'MINUS',' ':'SPACE'}.get(c,c.upper()))
    def shell(self,text):
        for c in text:
            if c==':': self.send('press SHIFT','run 350000','tap SEMICOLON','run 350000','release SHIFT','run 350000')
            else: self.send('tap '+{'/':'SLASH','.':'PERIOD',' ':'SPACE','\n':'ENTER'}.get(c,c.upper()),'run 650000')
    def boot(self):
        self.send('info','run 20000000')
        self.shell('cd t:/\n')
        self.shell('a:/ztme.bin\n')
        self.send('run 15000000','until _poll 1000000')
    def clear(self):
        self.send('press CTRL','run 350000');self.key('U')
        self.send('release CTRL','run 350000','until _poll 1000000')
    def symbol(self,name,*b): self.send('expect mem _'+name+' '+' '.join(map(str,b)))
    def snap(self,name): self.send(f'frame 1000000 {self.name}-{name}.ppm')
    def run(self):
        script='\n'.join(self.commands+['quit'])+'\n'
        (OUT/f'{self.name}.commands').write_text(script)
        p=subprocess.run(['zeal-headless','--isolated','--rtc-start','946684800','--format=jsonl',
                          '--strict','--rom',str(rom),'--tf',str(self.tf),'--map',str(ROOT/'bin/ztme.map')],
                         cwd=OUT,text=True,input=script,capture_output=True,timeout=180)
        (OUT/f'{self.name}.jsonl').write_text(p.stdout)
        records=[json.loads(s) for s in p.stdout.splitlines()]
        if p.returncode:
            raise AssertionError((self.name,records[-1],p.stderr))
        assert len(records)==len(self.commands)+1 and all(r['ok'] for r in records)
        self.records=records
        return TF(self.tf.read_bytes())

rocket_art=(args.rocket/'rocket.zts').read_bytes()
rocket_pal=(args.rocket/'rocket.ztp').read_bytes()
vol=TF(base)
art=vol.mkdir(0,'art')
vol.write(art,'rocket.zts',rocket_art);vol.write(art,'rocket.ztp',rocket_pal)
vol.write(0,'bad.ztm',b'hi')
s=Scenario('rocket',vol)
s.boot();s.symbol('loaded',0);s.snap('start')
s.key('N');s.symbol('mode',2);s.type('art/rocket.zts');s.key('TAB');s.key('TAB')
# Replace width 80, height 40 and depth 8 with 3x2 at 4bpp; use automatic palette.
for target in ('3','2','4'):
    s.key('BACKSPACE')
    if target!='4': s.key('BACKSPACE')
    s.type(target)
    if target!='4': s.key('TAB')
s.key('ENTER',180_000_000);s.symbol('loaded',1);s.symbol('info',3,2,4,0);s.snap('new')
s.key('F3');s.key('RIGHT');s.key('ENTER');s.symbol('brush',1,0)
s.key('SPACE');s.key('RIGHT');s.key('TAB');s.key('SPACE');s.snap('paint')
s.key('A');s.type('map~1.ztm');s.key('ENTER',100_000_000);s.symbol('dirty',0);s.symbol('mode',0);s.snap('saved')
s.key('O');s.type('map~1.ztm');s.key('ENTER',180_000_000);s.symbol('mode',0);s.symbol('dirty',0)
s.symbol('document',1,0,0,0,0,0)
s.key('F10');s.key('RIGHT');s.key('DOWN')
s.key('ENTER');s.symbol('mode',2);s.key('ENTER',100_000_000);s.symbol('mode',5);s.key('ENTER')
s.send('tap Q','run 4000000');s.snap('shell')
v=s.run()
native=v.read('map~1.ztm');assert native[:9]==b'ZTME\x01\x03\x02\x04\x00'
al,pl=native[11:13];assert native[26:26+al]==b'art/rocket.zts'
assert native[26+al:26+al+pl]==b'art/rocket.ztp'
assert v.read('map~1-bg.ztm')==bytes([1,0,0,0,0,0]);assert v.read('map~1-fg.ztm')==bytes([255,1,255,255,255,255])
assert v.read('art/rocket.zts')==rocket_art and v.read('art/rocket.ztp')==rocket_pal
print('Rocket 4bpp 3x2: shell → new → paint both layers → save → reopen → export pair; verified exact bytes and unchanged assets')

def menu(s,i):
    s.key('F10')
    s.key('RIGHT') # EDIT: import, export, background fill
    for _ in range(i-4): s.key('DOWN')
    s.key('ENTER')


def stamp(data):
    a=b=0
    for v in data:
        a=(a+v)&65535;b=(b+a)&65535
    return (b<<16)|a


def native(w,h,d,count,fill,art,pal,artref,palref='',bg=b'',fg=b'',enc=(0,0),bank=0):
    a=artref.encode();p=palref.encode()
    return (b'ZTME'+bytes((1,w,h,d,bank,*enc,len(a),len(p),0))+
            struct.pack('<HHII',count,fill,stamp(art),stamp(pal))+a+p+bg+fg)


def art_set(depth):
    patterns=512 if depth==4 else 256
    buf=bytearray()
    for tile in range(patterns):
        pixels=[((x*5+y*11+tile*13) ^ (tile>>(x&7)) ^ (y*x)) & ((1<<depth)-1)
                for y in range(16) for x in range(16)]
        buf.extend(pixels if depth==8 else ((a<<4)|b for a,b in zip(pixels[::2],pixels[1::2])))
    return bytes(buf)


def load(s,path,expect=0):
    s.key('O');s.type(path);s.key('ENTER',650_000_000);s.symbol('mode',expect)


def end(s,dirty=False):
    if dirty: s.key('Q');s.send('tap Y')
    else: s.send('tap Q')
    s.send('run 4000000');s.snap('shell')


# Move a complete tree before boot. Paths in the input retain the old relative
# references; Save As to another directory must rebase both asset links.
art8=art_set(8)
art4=art_set(4)
pal8=b''.join(struct.pack('<H',(i*251)&65535) for i in range(256))
vol=TF(base)
moved=vol.mkdir(0,'moved');assets=vol.mkdir(moved,'art');maps=vol.mkdir(moved,'maps');outdir=vol.mkdir(0,'out')
vol.write(assets,'wide.zts',art8);vol.write(assets,'wide.ztp',pal8)
vol.write(maps,'wide.ztme',native(80,40,8,256,0,art8,pal8,'../art/wide.zts','../art/wide.ztp',
                 bytes((i*31)&255 for i in range(3200)),bytes((i*13)&255 for i in range(3200)),(1,1)))
vol.write(0,'bad.ztme',b'ZTME\x01\0')
vol.write(0,'missing.ztme',native(5,2,8,1,0,art8[:256],b'','missing.zts'))
vol.write(0,'bad.ztm',b'hi')
vol.write(0,'literal.ztm',bytes([0,255,5,255,1,0])*533+bytes([255,0]))
s=Scenario('wide',vol);s.boot();load(s,'moved/maps/wide.ztme');s.symbol('info',80,40,8,0,0,1);s.snap('dense')
# Measured actual product near and across the viewport edge.
samples=[]
for i in range(16):
    start=len(s.commands)+1;s.key('RIGHT');samples.append((start,'in-view' if i<15 else 'scroll'))
s.symbol('x',16);s.symbol('left',1)
s.send('press UP','press LEFT','run 350000','until _poll 1000000')
s.symbol('x',15)
s.send('release UP','release LEFT','run 350000','until _poll 1000000')
s.key('RIGHT');s.symbol('x',16)
for _ in range(63): s.key('RIGHT')
for _ in range(39): s.key('DOWN')
s.symbol('x',79);s.symbol('y',39);s.symbol('left',64);s.symbol('top',30);s.snap('far-edge')
# Guard a low stack band with the app pages mapped at a poll boundary.
s.send('until _poll 1000000')
guard=' '.join(['0xA5']*256)
for addr in (guard_address(),): s.send(f'wb {addr:#x} {guard}')
# Failed open and import preserve view/selection and the current map.
load(s,'bad.ztme',5);s.key('ESC');s.symbol('x',79);s.symbol('y',39)
load(s,'missing.ztme',5);s.key('ESC');s.symbol('x',79);s.symbol('y',39)
menu(s,4);s.type('bad.ztm');s.key('ENTER');s.symbol('mode',5);s.key('ESC');s.symbol('dirty',0)
# Literal foreground import and two paths with a deliberately colliding marker.
s.key('TAB');menu(s,4);s.type('literal.ztm');s.key('ENTER',180_000_000);s.symbol('mode',0);s.symbol('dirty',1)
menu(s,5);s.clear()
s.type('lit-bg.ztm');s.key('TAB');s.clear()
s.type('lit-fg.ztm');s.key('ENTER');s.symbol('mode',7);s.key('Y',120_000_000);s.symbol('mode',5);s.key('ENTER');s.symbol('dirty',1)
# Native save/reopen must keep painted 0 and 255 as occupied.
s.key('A');s.clear();s.type('out/literal.ztme');s.key('ENTER',220_000_000);s.symbol('dirty',0)
load(s,'out/literal.ztme');s.key('TAB');s.symbol('layer',1)
# Import the same bytes treating 255 as empty; tile 0 remains occupied.
menu(s,4);s.type('literal.ztm');s.key('TAB');s.type('255');s.key('ENTER',180_000_000);s.symbol('dirty',1)
menu(s,5);s.clear();s.type('alt-bg.ztm');s.key('TAB');s.clear();s.type('alt-fg.ztm')
s.key('TAB');s.clear();s.type('7');s.key('ENTER',150_000_000);s.symbol('mode',5);s.key('ENTER');s.symbol('dirty',1)
# Save As across drives is refused. Save in out/ then reopen normally.
s.key('A');s.clear()
s.type('a:/cross.ztme');s.key('ENTER');s.symbol('mode',5);s.key('ESC');s.symbol('dirty',1)
s.key('A');s.clear()
s.type('out/rebased.ztme');s.key('ENTER',220_000_000);s.symbol('mode',0);s.symbol('dirty',0)
load(s,'out/rebased.ztme');s.symbol('dirty',0);s.snap('rebased')
s.send('until _poll 1000000','regs')
for addr in (guard_address(),): s.send(f'expect mem {addr:#x} {guard}')
end(s)
v=s.run()
a=v.read('out/rebased.ztme');al,pl=a[11:13]
assert a[26:26+al]==b'../moved/art/wide.zts' and a[26+al:26+al+pl]==b'../moved/art/wide.ztp'
assert a[9:11]==bytes([1,2]);prefix=26+al+pl+3200
assert a[prefix]==0b01110101 and a[prefix+400:prefix+405]==bytes([0,5,1,0,0])
assert v.read('lit-fg.ztm')==v.read('literal.ztm')
assert v.read('alt-fg.ztm')==v.read('literal.ztm').replace(bytes([255]),bytes([7]))
assert v.read('alt-bg.ztm')==v.read('lit-bg.ztm')
first=v.read('out/literal.ztme');assert first[10]==1 and first[-3200:]==v.read('literal.ztm')
assert v.read('lit-bg.ztm')==bytes((i*31)&255 for i in range(3200))
assert v.read('moved/art/wide.zts')==art8 and v.read('moved/art/wide.ztp')==pal8
for name in ('in-view','scroll'):
    times=[s.records[i+1]['data']['elapsed_tstates'] for i,k in samples if k==name]
    assert max(times)<=(300_000 if name=='in-view' else 10_000_000),times
    print(f'Product 8bpp dense {name}: n={len(times)} max={max(times)} cycles')
print('Wide 8bpp: scrolled to (79,39), moved map, malformed/missing controls, raw literal/collision/marker modes and override, cross-drive refusal and Save As rebase OK; 256-byte guard immediately after linked static data untouched')

# High 4bpp indices and background-fill behavior on a five-cell map.
vol=TF(base)
vol.write(0,'deep.zts',art4)
vol.write(0,'deep.ztme',native(5,1,4,512,0,art4,b'','deep.zts',bg=bytes([0,255,0,255,1,12]),enc=(1,0)))
s=Scenario('deep',vol);s.boot();load(s,'deep.ztme');s.symbol('info',5,1,4,0,0,2)
s.key('RIGHT');s.key('I');s.symbol('brush',255,0);s.key('RIGHT');s.key('I');s.symbol('brush',0,1)
s.key('RIGHT');s.key('I');s.symbol('brush',255,1)
menu(s,6)
for _ in range(3): s.key('PAGE_DOWN')
for _ in range(7): s.key('DOWN')
for _ in range(15): s.key('RIGHT')
s.key('ENTER');s.symbol('info',5,1,4,0,0,2,255,1)
for _ in range(3): s.key('LEFT')
s.key('BACKSPACE');s.symbol('held',0)
for _ in range(3): s.key('RIGHT')
s.key('TAB');s.key('SPACE');s.key('LEFT');s.key('BACKSPACE');s.key('F2',180_000_000)
s.symbol('dirty',0);load(s,'deep.ztme');s.snap('high-ids')
menu(s,5);s.key('ENTER');s.symbol('mode',5);s.snap('range-error');s.key('ESC');end(s)
v=s.run();a=v.read('deep.ztme');assert a[16:18]==b'\xff\x01'
assert a[-8:-3]==bytes([22,255,0,1,2]) # preserve existing 255/256/1, erase x=0 to new fill
assert a[-3:]==bytes([8,255,1]) # occupied cell index 3 contains tile 511
assert {e[1] for e in v.entries(0)}=={'deep.zts','deep.ztme'}
assert v.read('deep.zts')==art4
print('Deep 4bpp: pick 255/256/511, change background fill, save/overwrite/reopen, occupied 511, high-ID export rejected before either output')

# Force a real ZealFS allocation failure after staging two-page new data and
# one-page backup, with no spare pages and a one-page original to truncate.
vol=TF(base)
vol.write(0,'wide.zts',art8)
old=native(1,1,8,256,0,art8,b'','wide.zts')
vol.write(0,'keep.ztme',old)
new=native(80,40,8,256,0,art8,b'','wide.zts',bg=bytes((i*17)&255 for i in range(3200)),enc=(1,0))
vol.write(0,'big.ztme',new)
while vol.u16(vol.base+4)>3:
    vol.alloc()
s=Scenario('disk-full',vol);s.boot();load(s,'big.ztme');s.key('PAGE_DOWN');s.key('SPACE');s.symbol('dirty',1)
s.key('A');s.clear()
s.type('keep.ztme');s.key('ENTER');s.symbol('mode',7);s.key('Y',220_000_000);s.symbol('mode',5);s.symbol('dirty',1)
s.snap('recover');s.key('ESC');end(s,True)
v=s.run()
assert v.read('keep.ztb')==old, 'original map not recoverable byte-for-byte'
assert len(v.read('keep.ztt'))==len(new), 'staged map missing or incomplete'
assert v.read('wide.zts')==art8
print('ZealFS v2 forced write failure: original byte-for-byte in keep.ztb, new native file remains in keep.ztt, editor remains dirty')
