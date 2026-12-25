#!/usr/bin/env python3
"""Check the actual i686 port objects, included-C namespace and link closure."""
from pathlib import Path
import runpy
import subprocess
import sys
from symbol_namespace import (defined_symbols, foreign_hits, foreign_objects, foreign_roots,
                              own_object_filter)
root = Path(__file__).resolve().parents[3]
out = Path(sys.argv[1])
recipe = runpy.run_path(str(root / 'src/kernel/drivers/audiotrident/build.py'))
objects = [out / ('audiotrident_' + p.stem + '_i686.o') for p in recipe['sources']()]
assert all(p.is_file() for p in objects)
own, _ = defined_symbols(objects)
assert not {k: v for k, v in own.items() if len(v) > 1}
assert all(name.startswith('at_') for name in own), sorted(own)
# Compare with already built kernel libraries and other production audio ports.
others = foreign_objects(foreign_roots(root, out),
                         is_own=own_object_filter('audiotrident', [p.stem for p in recipe['sources']()],
                                                  extra_names=('audiotrident_test.o',)))
# The host monolithic fixture references the exported hooks, but does not define
# them. It is included in this check along with all other libraries.
foreign, skipped = foreign_hits(others, own.keys())
assert not foreign, {name: paths[:3] for name, paths in sorted(foreign.items())}
undefined = set()
for path in objects:
    for line in subprocess.check_output(['nm', '-u', str(path)], text=True).splitlines():
        row = line.split()
        if len(row) == 2 and row[1].startswith('at_'):
            undefined.add(row[1])
assert undefined <= own.keys(), sorted(undefined - own.keys())
print(f'AudioTrident nm namespace PASS: {len(objects)} units, {len(own)} globals, '
      f'{len(others)} other objects/libraries ({skipped} unreadable foreign objects skipped); internal references resolved')
