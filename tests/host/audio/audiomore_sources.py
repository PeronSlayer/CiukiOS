#!/usr/bin/env python3
"""Byte-exact source, archive, patch and upstream table oracle."""
import difflib
import hashlib
import json
from pathlib import Path
import re
import subprocess
import tarfile
root = Path(__file__).resolve().parents[3]
base = root/'third_party/linux-audiomore'
meta = json.loads((base/'UPSTREAM.json').read_text())
assert meta['tag']=='v6.12'
assert {str(p.relative_to(base)) for p in (base/'upstream').rglob('*') if p.is_file()}=={x['path'] for x in meta['files']}
for row in meta['files']:
    data = (base/row['path']).read_bytes()
    assert hashlib.sha256(data).hexdigest()==row['sha256'], row['path']
    assert hashlib.sha1(b'blob '+str(len(data)).encode()+b'\0'+data).hexdigest()==row['git_blob_sha1']
for row in meta['archives']:
    assert hashlib.sha256((base/row['path']).read_bytes()).hexdigest()==row['sha256']
    with tarfile.open(base/row['path']) as tar:
        assert {x.name for x in tar.getmembers()}=={x['path'] for x in meta['files']}
        for member in tar.getmembers():
            assert member.mtime==member.uid==member.gid==0 and member.mode==0o644
            assert tar.extractfile(member).read()==(base/member.name).read_bytes()
for line in (base/'SHA256SUMS').read_text().splitlines():
    digest,path=line.split('  ',1)
    assert hashlib.sha256((base/path).read_bytes()).hexdigest()==digest,path
changes=[]
for p in sorted((base/'ciuki').rglob('*')):
    if p.is_file():
        q=base/'upstream'/p.relative_to(base/'ciuki')
        assert q.exists(),p
        if p.read_bytes()!=q.read_bytes():
            changes.extend(difflib.unified_diff(q.read_text().splitlines(True),p.read_text().splitlines(True),fromfile=str(q.relative_to(base)),tofile=str(p.relative_to(base))))
assert ''.join(changes)==(base/'ciuki.patch').read_text(), 'ciuki.patch stale'
# Actual numeric production PCI table equals all four pinned upstream roots.
defs={k:int(v,16) for k,v in re.findall(r'^#define\s+(PCI_\w+)\s+(0x[0-9a-fA-F]+)',(base/'upstream/include/linux/pci_ids.h').read_text(),re.M)}
vendors={name:defs['PCI_VENDOR_ID_'+name] for name in ('ESS','AUREAL')}
devices=defs
wanted=set()
for path,name in [('sound/pci/es1938.c','snd_es1938_ids')]+[(f'sound/pci/au88x0/{x}.c','snd_vortex_ids') for x in ('au8820','au8830','au8810')]:
    text=(base/'upstream'/path).read_text()
    body=re.search(name+r'\[\]\s*=\s*\{(.*?)\n\};',text,re.S).group(1)
    for v,d in re.findall(r'PCI_VDEVICE\((\w+),\s*(\w+)\)',body):
        wanted.add((vendors[v],int(d,0) if d.startswith('0x') else devices[d]))
text=(root/'src/kernel/drivers/audiomore/native.c').read_text()
body=re.search(r'audiomore_ids\[\]\s*=\s*\{(.*?)\n\};',text,re.S).group(1)
actual={(int(v,16),int(d,16)) for v,d in re.findall(r'\{(0x\w+),(0x\w+),',body)}
assert actual==wanted,(actual,wanted)
# Byte comparison includes both #ifdef configurations and generic CTLXXXX row.
up=(base/'upstream/sound/isa/sb/sb16.c').read_text()
a=up.index('static const struct pnp_card_device_id snd_sb16_pnpids[]');b=up.index('\n};',a)+3
copied=(root/'src/kernel/drivers/audiomore/sb16_tables.inc').read_text()
assert up[a:b] in copied
for define in ([],['-DSNDRV_SBAWE']):
    cpp=subprocess.check_output(['clang','-E','-P','-x','c',*define,str(root/'src/kernel/drivers/audiomore/sb16_tables.inc')],text=True)
    assert ('CTL0035' in cpp)==bool(define) and ('CTLXXXX' in cpp)==bool(define)
print(f'audiomore source pin/archive/table PASS: {len(meta["files"])} exact files, 4 PCI IDs, both SB16/AWE table builds')
