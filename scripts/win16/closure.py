"""Close static/dynamic NE import demands against the executable host.

Input is metadata from census.py and captured demand traces. Payloads and
private paths never enter the output. Authored fixtures cannot be relabelled
as original installer evidence. Missing original media leaves that gate open.
"""
# SPDX-License-Identifier: MIT
import argparse
import hashlib
import json
from pathlib import Path
import re
import sys
if __package__ in (None, ''):
    sys.path.insert(0,str(Path(__file__).resolve().parents[2]))
from scripts.win16 import census

ROOT=Path(__file__).resolve().parents[2]
ROLES={'launcher','engine','helper','uninstaller'}

def module(name):
    name=name.upper().removesuffix('.DLL').removesuffix('.EXE')
    return 'KERNEL' if name in ('KRNL386','KRNL286') else name

def exports():
    rows=json.loads((ROOT/'sdk/win16/ui/exports.json').read_text())['entries']
    result={(module(r['module']),r['name'].upper()):r['ordinal'] for r in rows}
    source=(ROOT/'sdk/win16/host/run.c').read_text()
    for ordinal,name in re.findall(r'K\((\d+),"([^"]+)"',source):result['KERNEL',name.upper()]=int(ordinal)
    for name in re.findall(r'M\("([^"]+)",',source):result['WINMEM32',name.upper()]=0
    # fx-is5win16: the SOUND/KEYBOARD driver rows use their own macros.
    for macro,ordinal,name in re.findall(r'\b(SND|KBD)\((\d+),"([^"]+)"',source):
        result['SOUND' if macro=='SND' else 'KEYBOARD',name.upper()]=int(ordinal)
    # fx-pointprint c28/c29/c30: GDI's Print Manager functions (SPL) and the printer-driver services (BRT: QueryAbort, dm*,
    # the TrueType engine Engine* 300-305).
    for ordinal,name in re.findall(r'\b(?:SPL|BRT)\((\d+),"([^"]+)"',source):result['GDI',name.upper()]=int(ordinal)
    # fx-win16beta round 2: TOOLHELP's host rows (toolhelp16.inc).
    for ordinal,name in re.findall(r'\bTH\((\d+),"([^"]+)"',source):result['TOOLHELP',name.upper()]=int(ordinal)
    for m,name,ordinal in re.findall(r'\{"([A-Z0-9]+)","([^"]+)",(\d+),W16_EXPORT_',source):
        result[module(m),name.upper()]=int(ordinal)
    equates=(ROOT/'sdk/win16/rt/thunk16.c').read_text()
    for name,ordinal in re.findall(r'\{"KERNEL",\s*"([^"]+)",\s*(\d+)',equates):result['KERNEL',name.upper()]=int(ordinal)
    for ordinal,name in re.findall(r'EQU\((\d+),\s*"([^"]+)"',equates):result['KERNEL',name.upper()]=int(ordinal)
    return result

def close(images,traces=(),original=False):
    available=exports();ordinal={(m,'#'+str(o)) for (m,_),o in available.items() if o}
    missing=[];demands=[];roles=set();errors=[]
    hashes=set()
    for image in images:
        digest=image.get('sha256','')
        if not re.fullmatch('[a-f0-9]{64}',digest):errors.append('image-sha256-required');continue
        if digest in hashes:errors.append('duplicate-image-sha256');continue
        hashes.add(digest)
        role=image.get('role');roles.add(role)
        if role not in ROLES:errors.append('image-role-required')
        if original:
            if image.get('provenance')!='owner-local-original':errors.append('original-provenance-required')
            if not re.fullmatch('[a-f0-9]{64}',image.get('archive_sha256','')):errors.append('archive-sha256-required')
            if not image.get('member') or not image.get('extraction'):errors.append('extraction-provenance-required')
        if image.get('format')!='NE' or image.get('load_policy')!='ok':errors.append('image-not-admitted')
        if role=='engine' and image.get('dll') is None:errors.append('engine-format-required')
        for row in image.get('imports',[]):
            for symbol in row['symbols']:demands.append((module(row['dll']),symbol.upper(),'static',digest))
    for row in traces:
        if row.get('sha256') not in hashes:errors.append('trace-image-not-in-census');continue
        symbol=row.get('name') or '#'+str(row.get('ordinal',0))
        demands.append((module(row.get('module','')),symbol.upper(),'dynamic',row['sha256']))
    for m,s,kind,digest in demands:
        if (m,s) not in available and (m,s) not in ordinal:
            missing.append({'module':m,'symbol':s,'kind':kind,'sha256':digest})
    if original:
        if not images:errors.append('original-media-absent')
        if 'engine' not in roles:errors.append('true-win16-engine-absent')
        for image in images:
            if not any(r.get('sha256')==image.get('sha256') for r in traces):errors.append('dynamic-trace-absent')
        if not ROLES<=roles:errors.append('original-chain-incomplete')
    return {'schema':1,'evidence':'original-metadata' if original else 'authored-fixture',
            'closed':not missing and not errors,'images':len(hashes),'static_demands':sum(d[2]=='static' for d in demands),
            'dynamic_demands':sum(d[2]=='dynamic' for d in demands),'missing':missing,'errors':sorted(set(errors))}

def inspect(path,role,**provenance):
    data=Path(path).read_bytes()
    return dict(census.inspect(data),sha256=hashlib.sha256(data).hexdigest(),role=role,**provenance)

def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('census',type=Path);parser.add_argument('--trace',type=Path);parser.add_argument('--original',action='store_true')
    args=parser.parse_args()
    result=close(json.loads(args.census.read_text()),json.loads(args.trace.read_text()) if args.trace else (),args.original)
    print(json.dumps(result,sort_keys=True,indent=2));return 0 if result['closed'] else 1

if __name__=='__main__':raise SystemExit(main())
