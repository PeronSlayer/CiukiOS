#!/usr/bin/env python3
"""Maestro3 namespace oracle: the included unmodified Linux maestro3.c and its
glue export only maestro3_* globals, resolve their own references, and collide
with no other compiled host/kernel object (same method as crystal_symbols.py)."""
from collections import defaultdict
from pathlib import Path
import re
import runpy
import subprocess
import sys
out = Path(sys.argv[1])


def symbols(paths):
    result = defaultdict(list)
    for path in paths:
        run = subprocess.run(['nm', '-g', '--defined-only', str(path)], text=True, capture_output=True)
        if run.returncode != 0:
            continue  # concurrent suites' half-written scratch objects
        for line in run.stdout.splitlines():
            row = line.split()
            if len(row) == 3 and row[1].upper() not in ('U', 'W', 'V'):
                result[row[2]].append(str(path))
    return result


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
own = symbols(objects)
assert not {k: v for k, v in own.items() if len(v) > 1}
assert all(name.startswith('maestro3') for name in own), sorted(own)
linked = [p for base in (out, out.parent / 'f0/obj') for pattern in ('*.o', '*.a')
          for p in base.rglob(pattern)]
linked = [p for p in linked if not p.name.startswith('maestro3_')]
others = symbols(linked)
assert not (own.keys() & others.keys()), sorted(own.keys() & others.keys())
undefined = set()
for path in objects:
    for line in subprocess.check_output(['nm', '-u', str(path)], text=True).splitlines():
        row = line.split()
        if len(row) == 2 and row[1].startswith('maestro3'):
            undefined.add(row[1])
assert undefined <= own.keys(), sorted(undefined - own.keys())
print(f'Maestro3 nm namespace PASS: {len(objects)} units, 1 upstream unit, {len(own)} globals, '
      f'{len(linked)} other objects/libraries; internal references resolved')
