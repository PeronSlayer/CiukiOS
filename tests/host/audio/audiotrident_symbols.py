#!/usr/bin/env python3
"""Check the actual i686 port objects, included-C namespace and link closure."""
from pathlib import Path
import runpy
import subprocess
import sys
from symbol_namespace import defined_symbols
root = Path(__file__).resolve().parents[3]
out = Path(sys.argv[1])
recipe = runpy.run_path(str(root / 'src/kernel/drivers/audiotrident/build.py'))
objects = [out / ('audiotrident_' + p.stem + '_i686.o') for p in recipe['sources']()]
assert all(p.is_file() for p in objects)
own, _ = defined_symbols(objects)
assert not {k: v for k, v in own.items() if len(v) > 1}
assert all(name.startswith('at_') for name in own), sorted(own)
# Compare with already built kernel libraries and other production audio ports.
others = [p for base in (out, out.parent / 'f0/obj') for pattern in ('*.o', '*.a')
          for p in base.rglob(pattern) if not p.name.startswith('audiotrident_')]
# The host monolithic fixture references the exported hooks, but does not define
# them. It is included in this check along with all other libraries.
foreign, skipped = defined_symbols(others, foreign=True)
assert not (own.keys() & foreign.keys()), sorted(own.keys() & foreign.keys())
undefined = set()
for path in objects:
    for line in subprocess.check_output(['nm', '-u', str(path)], text=True).splitlines():
        row = line.split()
        if len(row) == 2 and row[1].startswith('at_'):
            undefined.add(row[1])
assert undefined <= own.keys(), sorted(undefined - own.keys())
print(f'AudioTrident nm namespace PASS: {len(objects)} units, {len(own)} globals, '
      f'{len(others)} other objects/libraries ({skipped} unreadable foreign objects skipped); internal references resolved')
