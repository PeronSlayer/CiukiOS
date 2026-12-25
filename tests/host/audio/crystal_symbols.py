#!/usr/bin/env python3
"""Check the included Linux units' full external-symbol namespace with nm."""
from pathlib import Path
import re
import runpy
import subprocess
import sys
from symbol_namespace import (defined_symbols, foreign_hits, foreign_objects, foreign_roots,
                              own_object_filter)
out = Path(sys.argv[1])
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
own, _ = defined_symbols(objects)
assert not {k: v for k, v in own.items() if len(v) > 1}
# All non-platform exports must belong to the upstream Crystal namespaces;
# common ALSA/libc/Linux names here would duplicate other kernel libraries.
assert all(name.startswith(('crystal', 'snd_cs46xx_', 'cs46xx_')) for name in own), sorted(own)
# Include every available compiled library/object in both host and kernel
# outputs; an empty canonical output does not count as a kernel link pass.
linked = foreign_objects(foreign_roots(root, out),
                         is_own=own_object_filter('crystal', [p.stem for p in sources],
                                                  extra_names=('crystal_test.o',)))
others, skipped = foreign_hits(linked, own.keys())
assert not others, {name: paths[:3] for name, paths in sorted(others.items())}
undefined = set()
for path in objects:
    for line in subprocess.check_output(['nm', '-u', str(path)], text=True).splitlines():
        row = line.split()
        if len(row) == 2 and row[1].startswith(('crystal', 'snd_cs46xx_', 'cs46xx_')):
            undefined.add(row[1])
assert undefined <= own.keys(), sorted(undefined - own.keys())
print(f'Crystal nm namespace PASS: {len(objects)} units, {len(included)} upstream units, '
      f'{len(own)} globals, {len(linked)} other objects/libraries ({skipped} unreadable foreign objects skipped); internal references resolved')
