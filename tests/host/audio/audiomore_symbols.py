#!/usr/bin/env python3
"""nm oracle for every complete driver/library object and other linked code."""
from collections import defaultdict
from pathlib import Path
import runpy
import subprocess
import sys
root = Path(__file__).resolve().parents[3]
out = Path(sys.argv[1])
units = runpy.run_path(str(root / 'src/kernel/drivers/audiomore/build.py'))['UNITS']
objects = [out / ('audiomore_' + n + '_i686.o') for n in units]
def symbols(paths):
    names = defaultdict(list)
    for p in paths:
        r = subprocess.run(['nm', '-g', '--defined-only', str(p)], text=True, capture_output=True)
        assert not r.returncode, (p, r.stderr)
        for line in r.stdout.splitlines():
            row = line.split()
            if len(row) == 3 and row[1].upper() not in ('U', 'W', 'V'):
                names[row[2]].append(str(p))
    return names
own = symbols(objects)
assert not {k:v for k,v in own.items() if len(v)>1}
assert all(n.startswith('audiomore') for n in own), sorted(n for n in own if not n.startswith('audiomore'))
undefined = set()
for p in objects:
    for line in subprocess.check_output(['nm', '-u', str(p)], text=True).splitlines():
        row = line.split()
        if len(row)==2 and row[1].startswith('audiomore'):
            undefined.add(row[1])
assert undefined <= own.keys(), sorted(undefined-own.keys())
linked = [p for base in (out, out.parent/'f0/obj') for ext in ('*.o','*.a') for p in base.rglob(ext)
          if p.name.startswith('audiomore_integration_') or not p.name.startswith(('audiomore_','isapnp_'))]
other = symbols(linked)
assert not own.keys() & other.keys(), sorted(own.keys() & other.keys())
print(f'audiomore nm PASS: {len(objects)} objects, {len(own)} globals, {len(linked)} other objects/libraries; private references resolved')
