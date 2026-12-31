#!/usr/bin/env python3
"""Run the packaged files from TF, not the development ROM or loose binary."""
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
from zipfile import ZipFile
from tf import TF

archive=Path(sys.argv[1])
output=Path(__file__).resolve().parent/'out'/'package'
output.mkdir(parents=True,exist_ok=True)
volume=TF(Path(os.environ['ZEAL_TF_BASE']).read_bytes())
folder=volume.mkdir(0,'ztme')
names={'GUIDE.MD','LICENSE','README.txt','demo.ztme','demo.ztp','demo.zts','ztme.bin'}
with ZipFile(archive) as z:
    assert set(z.namelist())=={'ztme/'+name for name in names}
    assert z.read('ztme/LICENSE')==(Path(__file__).resolve().parents[1]/'LICENSE').read_bytes()
    for name in sorted(names):
        volume.write(folder,name,z.read('ztme/'+name))
(output/'scratch.tf').write_bytes(volume.data)
shutil.copyfile(os.environ['ZEAL_OS_ROM'],output/'rom.img')
commands=['info','run 20000000']
for c in 'cd t:/ztme\n./ztme.bin demo.ztme\n':
    if c==':':
        commands+=['press SHIFT','run 350000','tap SEMICOLON','run 350000','release SHIFT','run 350000']
    else:
        k={'/':'SLASH','.':'PERIOD',' ':'SPACE','\n':'ENTER'}.get(c,c.upper())
        commands+=['tap '+k,'run 650000']
commands+=['run 100000000','frame 1000000 demo.ppm']
def key(k): commands.extend(['press '+k,'run 12000000','release '+k,'run 650000'])
key('F10');commands.append('frame 1000000 file-menu.ppm');key('ESC')
key('F3');key('RIGHT');commands.append('frame 1000000 tile-picker.ppm');key('ENTER')
key('TAB');key('SPACE');commands.append('frame 1000000 painted.ppm')
key('Q');key('Y');commands+=['frame 1000000 shell.ppm','quit']
script='\n'.join(commands)+'\n';(output/'package.commands').write_text(script)
p=subprocess.run(['zeal-headless','--isolated','--rtc-start','946684800','--format=jsonl','--strict',
                  '--rom','rom.img','--tf','scratch.tf'],cwd=output,text=True,input=script,
                  capture_output=True,timeout=40)
(output/'package.jsonl').write_text(p.stdout)
if p.returncode: raise AssertionError((p.stdout[-2000:],p.stderr))
replies=[json.loads(out) for out in p.stdout.splitlines()];assert len(replies)==len(commands)
frames=[r['data'] for r in replies if r['data'] and r['data'].get('reason')=='frame']
assert [(f['width'],f['height']) for f in frames]==[(320,240)]*4+[(640,480)],frames
def cell(path):
    body=(output/path).read_bytes().split(b'\n',3)[3]
    return b''.join(body[(y*320+1)*3:(y*320+15)*3] for y in range(37,51))
assert cell('demo.ppm')!=cell('painted.ppm')
assert len({f['crc32'] for f in frames})==len(frames),frames
print(f'{archive.name} {archive.stat().st_size} bytes {hashlib.sha256(archive.read_bytes()).hexdigest()}')
print('TF ZIP: extracted only shipped files, opened demo, checked top menu, picked a new brush, switched layer and checked the painted cell, discarded and returned to ZShell.')
print('Frame CRCs:',*[f['crc32'] for f in frames])
