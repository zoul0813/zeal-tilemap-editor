#!/usr/bin/env python3
"""Native suite UI: layout frames, pixel/format oracles and key-to-poll budgets."""
import hashlib
import json
import os
import struct
import subprocess
from pathlib import Path

from tf import TF
from stack_guard import guard_address

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / 'tests/out/suite'
OUT.mkdir(parents=True, exist_ok=True)
ROM, BASE = (Path(os.environ[k]).resolve() for k in ('ZEAL_OS_ROM', 'ZEAL_TF_BASE'))
BINARY = ROOT / 'bin/ztme.bin'


def stamp(data):
    a = b = 0
    for x in data:
        a = (a + x) & 65535
        b = (b + a) & 65535
    return b << 16 | a


def native(w, h, d, count, art, pal, bg=b'', fg=b'', be=0, fe=0):
    return (b'ZTME' + bytes([1,w,h,d,0,be,fe,9,9,0]) +
            struct.pack('<HHII', count, 0, stamp(art), stamp(pal)) + b'probe.ztsprobe.ztp' + bg + fg)


def layers(data):
    n = data[5] * data[6]
    off = 26 + data[11] + data[12]
    b = (n + 7) // 8
    result = []
    for enc, default in zip(data[9:11], (int.from_bytes(data[16:18], 'little'), None)):
        ids = [default] * n
        mask = data[off:off+b] if enc == 2 else b''
        off += len(mask)
        places = [i for i in range(n) if enc == 1 or (mask and mask[i//8] >> (i%8) & 1)]
        for k, i in enumerate(places):
            high = data[off+len(places)+k//8] >> (k%8) & 1 if data[7] == 4 else 0
            ids[i] = data[off+k] + 256 * high
        off += len(places) + ((len(places)+7)//8 if data[7] == 4 else 0)
        result.append(ids)
    assert off == len(data)
    return result


def pixels(path):
    header, w, fmt, picture = path.read_bytes().split(b'\n', 3)
    assert (header, w, fmt) == (b'P6', b'320 240', b'255')
    return picture


def rgb(word):
    channels = (word >> 11, word >> 5 & 63, word & 31)
    return bytes((a << s) | (a >> (8 - 2*s)) for a,s in zip(channels,(3,2,3)))


class Session:
    def __init__(self, name, art, pal, content):
        self.name = name
        self.disk = OUT / (name + '.tf')
        self.commands = ['info', 'run 20000000']
        self.samples = []
        self.frames = {}
        volume = TF(BASE.read_bytes())
        folder = volume.mkdir(0, 'suite')
        for name, data in [('ztme.bin', BINARY.read_bytes()), ('probe.zts',art),
                           ('probe.ztp',pal), ('probe.ztme',content)]:
            volume.write(folder, name, data)
        self.disk.write_bytes(volume.data)
        for c in 'cd t:/suite\n./ztme.bin probe.ztme\n':
            if c == ':':
                self.send('press SHIFT','run 350000','tap SEMICOLON','run 350000','release SHIFT','run 350000')
            else:
                key = {'/':'SLASH','.':'PERIOD',' ':'SPACE','\n':'ENTER'}.get(c,c.upper())
                self.send('tap '+key,'run 650000')
        self.send('run 400000000','until _poll 1000000')

    def send(self, *commands): self.commands.extend(commands)

    def press(self, key, operation=None):
        self.send('press '+key,'until _dispatch_key 1500000')
        if operation: self.samples.append((len(self.commands), operation))
        self.send('until _poll 30000000')

    def release(self, key):
        self.send('release '+key,'run 350000','until _poll 1000000')

    def key(self, key, operation=None):
        self.press(key, operation)
        self.release(key)

    def tap_space(self):
        # A short distinct make/break with no movement between the two.
        # Zero-gap console tap drops some breaks on this emulator/ROM pair.
        self.key('SPACE', 'edit')
        self.expect(held=0)

    def expect(self, **values):
        for name, v in values.items():
            data = (v,) if isinstance(v,int) else v
            self.send('expect mem _'+name+' '+' '.join(map(str,data)))

    def frame(self, name):
        path = OUT / f'{self.name}-{name}.ppm'
        self.frames[name] = path
        self.send(f'frame 1000000 {path.name}', 'until _poll 1000000')

    def checkpoint(self, operation):
        guard = ' '.join(['0xa5']*256)
        for addr in (guard_address(),): self.send(f'{operation} {addr:#x} {guard}')

    def run(self):
        self.send('quit')
        script = '\n'.join(self.commands)+'\n'
        (OUT/(self.name+'.commands')).write_text(script)
        proc = subprocess.run(['zeal-headless','--isolated','--rtc-start','946684800',
                               '--format=jsonl','--strict','--rom',str(ROM),'--tf',self.disk.name,
                               '--map',str(BINARY.with_suffix('.map'))], cwd=OUT, input=script,
                              text=True, capture_output=True, timeout=160)
        (OUT/(self.name+'.jsonl')).write_text(proc.stdout)
        logs = [json.loads(line) for line in proc.stdout.splitlines()]
        assert proc.returncode == 0, (logs[-1:], proc.stderr)
        assert len(logs) == len(self.commands) and all(log['ok'] for log in logs)
        metrics = {}
        for index, label in self.samples:
            ms = logs[index]['data']
            assert ms['reason'] == 'target'
            metrics.setdefault(label,[]).append(ms['elapsed_tstates'])
        for label, times in metrics.items():
            limit = 300_000 if label in ('edit','move','menu-row','picker-row') else 10_000_000
            print(f'{self.name} {label}: n={len(times)} max={max(times)} cycles (limit {limit})')
            assert max(times) <= limit
        return TF(self.disk.read_bytes())

    def pixel(self, frame, x, y):
        p = ((36+16*y+8)*320+16*x+8)*3
        return pixels(self.frames[frame])[p:p+3]


def paint(depth):
    # Tile 0 blue, 1 green, 2 opaque red, 3 transparent. Keep whole rows
    # distinct so a wrong-cursor paint or a stroke after release is detectable.
    art = b''.join(bytes([i * (17 if depth==4 else 1)]) * (32*depth) for i in [1,2,3,0])
    pal = struct.pack('<4H',0,31,2016,63488)
    fg = bytes([0xc0,0,0,2,3]) + (b'\0' if depth==4 else b'')
    s = Session(f'paint{depth}',art,pal,native(12,2,depth,4,art,pal,fg=fg,fe=2))
    s.frame('initial');s.tap_space();s.expect(dirty=0);s.frame('no-change')
    s.key('2');s.frame('bg');s.key('1');s.frame('none');s.key('END');s.key('I');s.expect(brush=3)
    s.tap_space();s.key('BACKSPACE');s.expect(dirty=0);s.frame('blocked');s.key('2');s.frame('fg')
    s.key('1');s.key('HOME');s.frame('composite');s.expect(dirty=0,visible=3)
    s.key('HOME');s.key('PAGE_DOWN');s.expect(brush=1)
    s.key('O');s.tap_space();s.key('ESC');s.frame('form-esc');s.expect(x=0,y=0,dirty=0)
    s.tap_space();s.frame('bg-tap');s.key('RIGHT');s.key('RIGHT');s.press('SPACE','edit')
    s.key('RIGHT','move');s.release('SPACE');s.key('RIGHT','move');s.frame('bg-held')
    s.key('RIGHT');s.key('RIGHT');s.key('SPACE','edit');s.frame('occluded');s.key('2');s.frame('occlusion-control');s.key('2')
    s.key('RIGHT');s.key('SPACE','edit');s.frame('transparent')
    s.key('DOWN');s.key('TAB');s.tap_space();s.frame('fg-tap');s.key('RIGHT');s.key('RIGHT')
    s.press('SPACE','edit');s.key('RIGHT','move');s.release('SPACE');s.key('RIGHT','move');s.frame('fg-held')
    # Move after Backspace and after a visibility/focus change while Space
    # remains held. Neither may commit another cell.
    s.key('LEFT');s.key('BACKSPACE','edit');s.key('RIGHT','move');s.frame('backspace')
    s.key('LEFT');s.press('SPACE','edit');s.key('1');s.key('LEFT','move');s.key('LEFT','move');s.release('SPACE')
    s.key('E');s.key('SPACE','edit');s.frame('eraser');s.key('P');s.key('1');s.key('F2');s.expect(dirty=0)
    media = s.run()
    blue,green,red = map(rgb,(31,2016,63488))
    assert s.pixel('initial',6,0) == s.pixel('fg',6,0) == red
    assert s.pixel('bg',6,0) == s.pixel('initial',7,0) == blue
    assert s.pixel('none',6,0) == s.pixel('blocked',6,0) == rgb(0x10c5)
    assert s.pixel('fg',0,0) == rgb(0x10c5)
    assert s.frames['initial'].read_bytes() == s.frames['composite'].read_bytes()
    assert s.pixel('initial',0,0) == s.pixel('form-esc',0,0)
    for frame,x,y,color in [('no-change',0,0,blue),('bg-tap',0,0,green),('bg-held',2,0,green),
                            ('bg-held',3,0,green),('bg-held',4,0,blue),('occluded',6,0,red),
                            ('occlusion-control',6,0,green),('transparent',7,0,green),('fg-tap',7,1,green),
                            ('fg-held',9,1,green),('fg-held',10,1,green),('fg-held',11,1,blue),
                            ('backspace',10,1,blue),('eraser',8,1,rgb(0x10c5))]:
        assert s.pixel(frame,x,y)==color,(frame,s.pixel(frame,x,y),color)
    bg, fg = layers(media.read('suite/probe.ztme'))
    assert bg == [int(i in (0,2,3,6,7)) for i in range(24)], bg
    assert fg == [{6:2,7:3,19:1,21:1,22:1}.get(i) for i in range(24)], fg
    assert media.read('suite/probe.zts') == art and media.read('suite/probe.ztp') == pal
    print(f'paint{depth}: exact frame samples and saved IDs/occupancy; hidden, no-op, focus, stroke release and tools passed')


def dense(depth):
    count = 512 if depth == 4 else 256
    def pixel(tile,x,y):
        return ((x*5+y*11+tile*13) ^ (tile>>(x&7)) ^ (y*x)) & ((1<<depth)-1)
    art = bytearray()
    for tile in range(count):
        pix = [pixel(tile,x,y) for y in range(16) for x in range(16)]
        art.extend(pix if depth==8 else (a<<4|b for a,b in zip(pix[::2],pix[1::2])))
    pal = b''.join(struct.pack('<H',i*251&65535) for i in range(256))
    def ids(mult):
        all_ids = [i*mult%count for i in range(3200)]
        low = bytes(i&255 for i in all_ids)
        high = bytes(sum((i>>8)<<bit for bit,i in enumerate(all_ids[j:j+8]))
                     for j in range(0,3200,8)) if depth==4 else b''
        return low+high
    original = native(80,40,depth,count,art,pal,ids(13),ids(31),1,1)
    s = Session(f'dense{depth}',art,pal,original);s.checkpoint('wb')
    for i in range(16): s.key('RIGHT','scroll' if i==15 else 'move')
    s.expect(x=16,left=1,y=0,visible=3,dirty=0);s.frame('workspace')
    bounds = [(26,75,5),(71,111,3),(116,69,3),(161,129,4),(203,117,4),(251,63,1)]
    for tab, (mx, width, rows) in enumerate(bounds):
        s.key('F10','menu-open')
        for _ in range(tab): s.key('RIGHT','menu-switch')
        s.expect(dropdown=(tab,0))
        s.frame(f'tab{tab}')
        if tab in (0,5):
            forward, back = ('LEFT','RIGHT') if tab == 0 else ('RIGHT','LEFT')
            s.key(forward);s.expect(dropdown=(5-tab,0))
            s.key(back);s.expect(dropdown=(tab,0))
        if tab == 0:
            s.key('UP');s.expect(dropdown=(0,4))
            for _ in range(5): s.key('DOWN','menu-row')
            s.expect(dropdown=(0,4))
        s.key('ESC','menu-dismiss');s.frame(f'restored{tab}')
    s.key('PAGE_UP');s.expect(brush=(0,0))
    s.key('PAGE_DOWN');s.expect(brush=(1,0));s.frame('brush-next')
    s.key('PAGE_UP');s.expect(brush=(0,0));s.frame('brush-prev')
    s.key('END');s.key('PAGE_DOWN');s.expect(brush=(255,1 if depth==4 else 0))
    s.key('HOME');s.expect(x=16,left=1,y=0,dirty=0)
    s.key('F10')
    for _ in range(3): s.key('RIGHT')
    s.key('DOWN');s.key('DOWN');s.key('ENTER');s.expect(brush=(1,0),dirty=0)
    s.key('PAGE_UP');s.expect(brush=(0,0));s.frame('menu-restore')
    s.key('F3','picker-open');s.key('PAGE_DOWN','picker-page');s.key('RIGHT','picker-row')
    s.frame('picker');s.key('ESC','picker-cancel');s.expect(brush=(0,0),x=16,left=1);s.frame('picker-cancel')
    s.key('F3','picker-open')
    for _ in range(3 if depth==4 else 1): s.key('PAGE_DOWN','picker-page')
    s.key('RIGHT','picker-row');s.frame('chosen');s.key('ENTER','picker-enter')
    s.expect(brush=(129,1 if depth==4 else 0),x=16,left=1,dirty=0);s.frame('picker-return')
    s.key('2','visibility');s.frame('bg');s.key('1','visibility');s.frame('none')
    s.key('2','visibility');s.frame('fg');s.key('1','visibility');s.frame('composite')
    # The reference oracle uses the full original palette, including its
    # final six entries; UI palette substitutions must not affect exact mode.
    s.key('F5','exact');s.frame('exact');s.key('ESC','exact');s.frame('exact-return')
    s.key('O','dialog');s.tap_space();s.key('ESC','dialog');s.frame('form-return')
    s.expect(x=16,left=1,visible=3,dirty=0)
    # Queue opposite axes before the next poll to test the ordinary make path.
    s.key('LEFT','move')
    s.send('press RIGHT','press DOWN','run 3000000','until _poll 1000000')
    s.expect(x=16,y=1,left=1);s.send('release RIGHT','release DOWN','run 650000','until _poll 1000000')
    s.checkpoint('expect mem');s.send('regs')
    v = s.run()
    assert v.read('suite/probe.ztme') == original
    workspace = pixels(s.frames['workspace'])
    for tab,(mx,width,rows) in enumerate(bounds):
        assert pixels(s.frames[f'restored{tab}']) == workspace, tab
        dropdown=pixels(s.frames[f'tab{tab}'])
        for y in range(32, 32+12*rows):
            row=y*320*3
            assert dropdown[row:row+3*mx]==workspace[row:row+3*mx], (tab,y,'left')
            assert dropdown[row+3*(mx+width):row+960]==workspace[row+3*(mx+width):row+960], (tab,y,'right')
        assert dropdown[(32+12*rows)*960:]==workspace[(32+12*rows)*960:], (tab,'below')
    assert pixels(s.frames['brush-next']) != workspace
    assert pixels(s.frames['brush-prev']) == workspace
    for name in ('menu-restore','picker-cancel'):
        assert s.frames['workspace'].read_bytes()==s.frames[name].read_bytes(),name
    for name in ('exact-return','form-return'):
        assert s.frames['composite'].read_bytes()==s.frames[name].read_bytes(),name
    exact = pixels(s.frames['exact'])
    for cy in range(10):
        for cx in range(16):
            n = cy*80+cx+1
            fg,bg = n*31%count,n*13%count
            for y in range(16):
                for x in range(16):
                    expected = rgb(((pixel(fg,x,y) or pixel(bg,x,y))*251)&65535)
                    j = ((36+cy*16+y)*320+cx*16+x)*3
                    assert exact[j:j+3] == expected, (depth,cx,cy,x,y,exact[j:j+3],expected)
    print(f'dense{depth}: 40,960 exact RGB pixels, scrolled cancellation/selection, rapid queued keys and stack guard passed')


if __name__ == '__main__':
    for p in (BINARY, BINARY.with_suffix('.map'), ROM, BASE):
        print(f'{p.name} {p.stat().st_size} bytes sha256={hashlib.sha256(p.read_bytes()).hexdigest()}')
    for depth in (4,8):
        paint(depth)
        dense(depth)
