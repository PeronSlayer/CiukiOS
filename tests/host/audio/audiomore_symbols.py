#!/usr/bin/env python3
"""nm oracle for every complete driver/library object and other linked code."""
from pathlib import Path
import runpy
import subprocess
import sys
from symbol_namespace import defined_symbols
root = Path(__file__).resolve().parents[3]
out = Path(sys.argv[1])
units = runpy.run_path(str(root / 'src/kernel/drivers/audiomore/build.py'))['UNITS']
objects = [out / ('audiomore_' + n + '_i686.o') for n in units]
own, _ = defined_symbols(objects)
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
other, skipped = defined_symbols(linked, foreign=True)
assert not own.keys() & other.keys(), sorted(own.keys() & other.keys())
print(f'audiomore nm PASS: {len(objects)} objects, {len(own)} globals, {len(linked)} other objects/libraries ({skipped} unreadable foreign objects skipped); private references resolved')
