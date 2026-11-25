#!/usr/bin/env python3
"""Check the actual i686 port objects, included-C namespace and link closure."""
from collections import defaultdict
from pathlib import Path
import runpy
import subprocess
import sys
root = Path(__file__).resolve().parents[3]
out = Path(sys.argv[1])
recipe = runpy.run_path(str(root / 'src/kernel/drivers/audiotrident/build.py'))
objects = [out / ('audiotrident_' + p.stem + '_i686.o') for p in recipe['sources']()]
assert all(p.is_file() for p in objects)
def symbols(paths, strict=True):
    result = defaultdict(list)
    for path in paths:
        run = subprocess.run(['nm', '-g', '--defined-only', str(path)], text=True, capture_output=True)
        if run.returncode != 0 and not strict:
            continue  # other suites' empty or half-written scratch objects (as crystal/maestro3/emu10k1)
        assert run.returncode == 0, (path, run.stderr)
        for line in run.stdout.splitlines():
            row = line.split()
            if len(row) == 3 and row[1].upper() not in ('U', 'W', 'V'):
                result[row[2]].append(str(path))
    return result
own = symbols(objects)
assert not {k: v for k, v in own.items() if len(v) > 1}
assert all(name.startswith('at_') for name in own), sorted(own)
# Compare with already built kernel libraries and other production audio ports.
others = [p for base in (out, out.parent / 'f0/obj') for pattern in ('*.o', '*.a')
          for p in base.rglob(pattern) if not p.name.startswith('audiotrident_')]
# The host monolithic fixture references the exported hooks, but does not define
# them. It is included in this check along with all other libraries.
foreign = symbols(others, strict=False)
assert not (own.keys() & foreign.keys()), sorted(own.keys() & foreign.keys())
undefined = set()
for path in objects:
    for line in subprocess.check_output(['nm', '-u', str(path)], text=True).splitlines():
        row = line.split()
        if len(row) == 2 and row[1].startswith('at_'):
            undefined.add(row[1])
assert undefined <= own.keys(), sorted(undefined - own.keys())
print(f'AudioTrident nm namespace PASS: {len(objects)} units, {len(own)} globals, '
      f'{len(others)} other objects/libraries; internal references resolved')
