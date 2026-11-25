#!/usr/bin/env python3
"""Check the included Linux units' full external-symbol namespace with nm."""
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
        # Other suites' scratch objects under the same output tree can be empty or
        # half-written by a concurrent run; nm cannot read them, and they cannot
        # export a duplicate either (lead, 2026-11-25).
        run = subprocess.run(['nm', '-g', '--defined-only', str(path)], text=True, capture_output=True)
        if run.returncode != 0:
            continue
        text = run.stdout
        for line in text.splitlines():
            row = line.split()
            if len(row) == 3 and row[1].upper() not in ('U', 'W', 'V'):
                result[row[2]].append(str(path))
    return result
root = Path(__file__).resolve().parents[3]
recipe = runpy.run_path(str(root / 'src/kernel/drivers/crystal/build.py'))
sources = recipe['sources']()
objects = [out / ('crystal_' + p.stem + '_i686.o') for p in sources]
assert all(p.is_file() for p in objects), objects
# Match upstream's Makefile: the native probe substitute must not hide an
# uncompiled Linux translation unit. Only read the small wrapper files here.
included = set()
for source in sources:
    for name in re.findall(r'^#include "([^"]+\.c)"', source.read_text(), re.M):
        included.add((source.parent / name).resolve())
upstream = root / 'third_party/linux-crystal/ciuki'
expected = {upstream / 'cs4281.c', *list((upstream / 'cs46xx').glob('*.c'))}
assert included == expected, (included, expected)
own = symbols(objects)
assert not {k: v for k, v in own.items() if len(v) > 1}
# All non-platform exports must belong to the upstream Crystal namespaces;
# common ALSA/libc/Linux names here would duplicate other kernel libraries.
assert all(name.startswith(('crystal', 'snd_cs46xx_', 'cs46xx_')) for name in own), sorted(own)
# Include every available compiled library/object in both host and kernel
# outputs; an empty canonical output does not count as a kernel link pass.
linked = [p for base in (out, out.parent / 'f0/obj') for pattern in ('*.o', '*.a')
          for p in base.rglob(pattern)]
linked = [p for p in linked if not p.name.startswith('crystal_')]
others = symbols(linked)
assert not (own.keys() & others.keys()), sorted(own.keys() & others.keys())
undefined = set()
for path in objects:
    for line in subprocess.check_output(['nm', '-u', str(path)], text=True).splitlines():
        row = line.split()
        if len(row) == 2 and row[1].startswith(('crystal', 'snd_cs46xx_', 'cs46xx_')):
            undefined.add(row[1])
assert undefined <= own.keys(), sorted(undefined - own.keys())
print(f'Crystal nm namespace PASS: {len(objects)} units, {len(included)} upstream units, '
      f'{len(own)} globals, {len(linked)} other objects/libraries; internal references resolved')
