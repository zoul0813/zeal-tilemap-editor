#!/usr/bin/env python3
"""Zero-gap Space taps must not edit a neighbor, at either depth or layer."""
import struct

from suite import Session, layers, native


def tap(depth, layer, changed):
    # Keep every other cell in both planes occupied with green tile 1.
    # Only the active origin is blue tile 0 for the same-tile cases.
    art = b''.join(bytes((i * (17 if depth == 4 else 1),)) * (depth * 32) for i in (1, 2))
    palette = struct.pack('<3H', 0, 31, 2016)
    planes = [bytearray([1] * 24), bytearray([1] * 24)]
    if not changed:
        planes[layer][0] = 0
    # Leave one FG slot empty; this independently checks occupancy on save.
    fg_slots = planes[1][:-1]
    higher = b'\0' * 3 if depth == 4 else b''
    data = native(12, 2, depth, 2, art, palette,
                  bytes(planes[0]) + higher, b'\xff\xff\x7f' + fg_slots + higher, 1, 2)
    s = Session(f'tap{depth}-{layer}-{int(changed)}', art, palette, data)
    # Hide the other plane so the active plane's rendered pixels are visible.
    if layer:
        s.key('TAB')
        s.key('1')
    else:
        s.key('2')
    s.frame('before')
    s.send('tap SPACE', 'until _dispatch_key 1500000', 'until _poll 30000000',
           'run 350000', 'until _poll 1000000')
    s.expect(held=0, dirty=int(changed), x=0, y=0)
    s.key('RIGHT', 'move')
    s.expect(x=1, y=0)
    s.key('DOWN', 'move')
    s.expect(x=1, y=1, held=0, dirty=int(changed))
    s.frame('moved')
    s.key('F2')
    s.expect(dirty=0)
    s.send('press Q', 'run 12000000', 'release Q', 'run 650000')
    for c in './ztme.bin probe.ztme\n':
        key = {'/':'SLASH', '.':'PERIOD', ' ':'SPACE', '\n':'ENTER'}.get(c,c.upper())
        s.send('tap '+key, 'run 650000')
    s.send('run 100000000', 'until _poll 1000000')
    s.key('1' if layer else '2')
    s.frame('reopened')
    s.expect(dirty=0, held=0, x=0, y=0)
    saved = s.run().read('suite/probe.ztme')
    assert changed or saved == data
    planes[layer][0] = 0
    assert layers(saved) == [list(planes[0]), [*planes[1][:-1], None]]
    blue, green = bytes((0,0,255)), bytes((0,255,0))
    assert s.pixel('before',0,0) == (green if changed else blue)
    for frame in ('moved','reopened'):
        assert s.pixel(frame,0,0) == blue
        for x,y in ((1,0),(0,1),(1,1),(2,1)):
            assert s.pixel(frame,x,y) == green
    print(f'{s.name}: dirty, movement, pixels, complete saved planes and reopen passed')


if __name__ == '__main__':
    for depth in (4,8):
        for layer in (0,1):
            for changed in (False,True):
                tap(depth,layer,changed)
