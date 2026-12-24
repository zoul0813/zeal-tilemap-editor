#!/usr/bin/env python3
"""Run the LAB-77 feasibility preview on disposable ROM/TF copies."""
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / 'tests/out'
OUT.mkdir(exist_ok=True)


def exact_pixels(depth):
    """Independent RGB oracle from the fixture and the one paint at (0,0)."""
    def pixel(tile, x, y):
        v = tile + (x^y)*7 if (x^y)&4 else tile*13 + x*3 + y*5
        return 0 if (x+y+tile)&7 < 2 else v & (15 if depth==4 else 255)
    limit = 512 if depth==4 else 256
    def rgb(i):
        n = (i*181)&255
        native = ((n>>5)*31//7, ((n>>2)&7)*63//7, (n&3)*31//3)
        return tuple((a<<s)|(a>>(8-2*s)) for a,s in zip(native,(3,2,3)))
    # The preview uses 4bpp bank 5. Colors 0 and 250–255 are not special in F5.
    return [rgb((80 if depth==4 else 0) + ((pixel(f, x, y) if f is not None else 0) or pixel(b, x, y)))
            for r in range(10) for y in range(16) for c in range(16) for x in range(16)
            for n in [80*r+c] for b in [(n*17+r*7)&(limit-1)]
            for f in [1 if n==0 else (limit-1-n*3)&(limit-1) if (r+c)%3 else None]
            # Tile zero can have opaque pixels, so absent cells never sample it.
            ]


def check(depth, rom, tf):
    commands = []
    measurements = []
    frames = {}
    def send(*s):
        commands.extend(s)
        return len(commands)-1
    def snapshot(name):
        frames[name] = send(f'frame 1000000 {depth}-{name}.ppm')
    def symbol(name, *values):
        send('expect mem _' + name + ' ' + ' '.join(map(str, values)))
    def key(k, metric=None):
        send('press '+k)
        # A preceding poll checkpoint may be inside the keyboard driver until
        # it returns; start at handler entry and separately report arrival.
        start = send('until _dispatch_key 1000000')
        end = send('until _poll 25000000')
        if metric:
            measurements.append((metric,start,end))
        send('release '+k,'run 350000','until _poll 1000000')  # Drain the release before another tap.

    send('info', 'run 20000000')
    for k in ('Z','T','M','E') + (('SPACE','4') if depth==4 else ()):
        send('tap '+k,'run 650000')
    send('tap ENTER','run 300000000','until _poll 1000000','regs','mmu')
    symbol('depth',depth)
    symbol('x',0); symbol('y',0)
    snapshot('composite')
    key('TAB'); symbol('layer',1)
    key('SPACE','paint'); symbol('dirty',1)
    snapshot('foreground-painted')
    key('F3'); symbol('mode',1)
    for _ in range(3 if depth==4 else 1): key('PAGE_DOWN')
    for _ in range(2 if depth==4 else 6): key('DOWN')
    snapshot('picker')
    key('ENTER'); symbol('mode',0); symbol('brush',255,1 if depth==4 else 0)
    snapshot('picker-return')
    key('O'); symbol('mode',2)
    key('Y'); snapshot('dialog')
    key('ESC'); symbol('mode',0); symbol('layer',1)
    symbol('brush',255,1 if depth==4 else 0)
    snapshot('dialog-return')
    key('F5'); symbol('mode',3); snapshot('exact')
    key('ESC'); symbol('mode',0)
    send('press SPACE','until _dispatch_key 1000000','until _poll 1000000')
    symbol('held',1)
    for i in range(1,80): key('RIGHT','held move' if i<16 else 'horizontal scroll')
    send('release SPACE','run 350000','until _poll 1000000'); symbol('held',0)
    for i in range(1,40): key('DOWN','cursor move' if i<10 else 'vertical scroll')
    symbol('x',79); symbol('y',39); symbol('left',64); symbol('top',30)
    snapshot('far-edge')
    # Queue two make events before the next poll. Both must advance the cursor.
    send('press UP','press LEFT','run 350000','until _poll 1000000')
    symbol('x',78); symbol('y',38)
    send('release UP','release LEFT','run 350000','until _poll 1000000')
    key('BACKSPACE'); symbol('dirty',1)
    send('press Q','run 2000000'); snapshot('shell'); send('quit')
    script = '\n'.join(commands)+'\n'
    (OUT/f'{depth}.commands').write_text(script)
    result = subprocess.run(['zeal-headless','--isolated','--rtc-start','946684800',
                            '--format=jsonl','--strict','--rom',str(rom),'--tf',str(tf),
                            '--map',str(ROOT/'bin/ztme.map')],cwd=OUT,input=script,text=True,
                            capture_output=True,timeout=150)
    (OUT/f'{depth}.jsonl').write_text(result.stdout)
    (OUT/f'{depth}.stderr').write_text(result.stderr)
    records = [json.loads(s) for s in result.stdout.splitlines()]
    if result.returncode:
        raise AssertionError((depth,records[-1],result.stderr))
    assert len(records)==len(commands) and all(r['ok'] for r in records)
    for name,index in frames.items():
        d=records[index]['data']
        assert (d['width'],d['height']) == ((640,480) if name=='shell' else (320,240)), (name,d)
        print(f'{depth}bpp {name}: {d["crc32"]}')
    crc=lambda n: records[frames[n]]['data']['crc32']
    assert crc('composite')!=crc('foreground-painted') and crc('exact')!=crc('dialog-return')
    assert crc('picker-return')==crc('dialog-return')
    ppm=(OUT/f'{depth}-exact.ppm').read_bytes().split(b'\n',3)[3]
    expected=bytes(channel for pixel in exact_pixels(depth) for channel in pixel)
    actual=b''.join(ppm[(r*320)*3:(r*320+256)*3] for r in range(36,196))
    assert actual==expected, next((i for i,(a,b) in enumerate(zip(actual,expected)) if a!=b), None)
    print(f'{depth}bpp exact canvas: 40,960 RGB pixels match independent oracle')
    totals={}
    for name, start, end in measurements:
        a,b=(records[i]['data'] for i in (start,end))
        assert a['reason']==b['reason']=='target'
        totals.setdefault(name,[]).append(b['tstates']-a['tstates'])
    for name,values in totals.items():
        limit=10_000_000 if 'scroll' in name else 300_000
        print(f'{depth}bpp {name}: n={len(values)} min={min(values)} max={max(values)} limit={limit}')
        # Checked after both depths have reported.
        failures.extend([(depth,name,max(values),limit)] if max(values)>limit else [])


failures=[]
with tempfile.TemporaryDirectory(dir=OUT) as tmp:
    rom=Path(tmp)/'preview.img'
    subprocess.run(['zeal-stage',str(ROOT/'bin/ztme.bin'),str(rom)],check=True)
    for item in (ROOT/'bin/ztme.bin',ROOT/'bin/ztme.map',rom,Path(os.environ['ZEAL_TF_BASE'])):
        print(f'{item.name}: {item.stat().st_size} bytes sha256={hashlib.sha256(item.read_bytes()).hexdigest()}')
    for depth in (8,4):
        tf=Path(tmp)/f'{depth}.tf'
        shutil.copyfile(os.environ['ZEAL_TF_BASE'],tf)
        check(depth,rom,tf)

assert not failures, failures
