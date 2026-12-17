#!/usr/bin/env python3
"""Maestro3 namespace oracle: the included unmodified Linux maestro3.c and its
glue export only maestro3_* globals, resolve their own references, and collide
with no other compiled host/kernel object (same method as crystal_symbols.py)."""
from pathlib import Path
import re
import runpy
import subprocess
import sys
from symbol_namespace import (defined_symbols, foreign_hits, foreign_objects, foreign_roots,
                              own_object_filter)
out = Path(sys.argv[1])


root = Path(__file__).resolve().parents[3]
recipe = runpy.run_path(str(root / 'src/kernel/drivers/maestro3/build.py'))
sources = recipe['sources']()
objects = [out / ('maestro3_' + p.stem + '_i686.o') for p in sources]
assert all(p.is_file() for p in objects), objects
included = set()
for source in sources:
    for name in re.findall(r'^#include "([^"]+\.c)"', source.read_text(), re.M):
        included.add((source.parent / name).resolve())
upstream = (root / 'third_party/linux-maestro3/upstream/sound/pci/maestro3.c').resolve()
assert included == {upstream}, included
own, _ = defined_symbols(objects)
assert not {k: v for k, v in own.items() if len(v) > 1}
assert all(name.startswith('maestro3') for name in own), sorted(own)
linked = foreign_objects(foreign_roots(root, out),
                         is_own=own_object_filter('maestro3', [p.stem for p in sources],
                                                  extra_names=('maestro3_test.o',)))
others, skipped = foreign_hits(linked, own.keys())
assert not others, {name: paths[:3] for name, paths in sorted(others.items())}
undefined = set()
for path in objects:
    for line in subprocess.check_output(['nm', '-u', str(path)], text=True).splitlines():
        row = line.split()
        if len(row) == 2 and row[1].startswith('maestro3'):
            undefined.add(row[1])
assert undefined <= own.keys(), sorted(undefined - own.keys())
print(f'Maestro3 nm namespace PASS: {len(objects)} units, 1 upstream unit, {len(own)} globals, '
      f'{len(linked)} other objects/libraries ({skipped} unreadable foreign objects skipped); internal references resolved')
