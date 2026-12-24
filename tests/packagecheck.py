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
names={'README.txt','demo.ztme','demo.ztp','demo.zts','ztme.bin'}
with ZipFile(archive) as z:
    assert set(z.namelist())=={'ztme/'+name for name in names}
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
commands+=['run 100000000','frame 1000000 demo.ppm',
           'tap TAB','run 2500000','tap SPACE','run 2500000','frame 1000000 painted.ppm',
           'tap Q','run 2500000','tap Y','run 4000000','frame 1000000 shell.ppm','quit']
script='\n'.join(commands)+'\n';(output/'package.commands').write_text(script)
p=subprocess.run(['zeal-headless','--isolated','--rtc-start','946684800','--format=jsonl','--strict',
                  '--rom','rom.img','--tf','scratch.tf'],cwd=output,text=True,input=script,
                  capture_output=True,timeout=40)
(output/'package.jsonl').write_text(p.stdout)
if p.returncode: raise AssertionError((p.stdout[-2000:],p.stderr))
replies=[json.loads(out) for out in p.stdout.splitlines()];assert len(replies)==len(commands)
frames=[r['data'] for r in replies if r['data'] and r['data'].get('reason')=='frame']
assert [(f['width'],f['height']) for f in frames]==[(320,240),(320,240),(640,480)],frames
assert frames[0]['crc32']!=frames[1]['crc32'],frames
print(f'{archive.name} {archive.stat().st_size} bytes {hashlib.sha256(archive.read_bytes()).hexdigest()}')
print('TF ZIP: extracted only shipped files, opened demo, switched layer and painted, discarded and returned to ZShell.')
print('Frame CRCs:',*[f['crc32'] for f in frames])
