#!/usr/bin/env python3
"""Classic Radeon real libdrm GEM/CS composition and private process transport."""
import importlib.util
import os
import re
import runpy
from pathlib import Path
import subprocess

ROOT = Path(__file__).resolve().parents[2]
spec = importlib.util.spec_from_file_location('mesa_build', ROOT / 'sdk/mesa/build.py')
mesa = importlib.util.module_from_spec(spec)
spec.loader.exec_module(mesa)
out = ROOT / 'build/host/mesa-radeon-gem'
out.mkdir(parents=True, exist_ok=True)
library = mesa.build(ROOT / 'build/host/mesa-r128-sanitize', sanitize='address,undefined')
# Inspect raw archive members before collection/localization. This also
# catches the old bundled CS_SOURCES being linked beside libdrm's copies.
definitions = {}
for line in subprocess.check_output(['nm', '-g', '--defined-only', str(library)], text=True).splitlines():
    fields = line.split()
    if len(fields) == 3 and fields[1] in 'TDBRC' and fields[2] != '___asan_globals_registered':
        assert fields[2] not in definitions, 'duplicate external symbol ' + fields[2]
        definitions[fields[2]] = True
for name in ('radeon_bo_manager_gem_ctor', 'radeon_cs_manager_gem_ctor', 'radeon_cs_emit'):
    assert name in definitions, name
print(f'raw nm: {len(definitions)} strong definitions, no duplicate classic/libdrm external symbol', flush=True)
modern = ROOT / 'third_party/libdrm-2.4.110'
recipe = runpy.run_path(str(ROOT / 'sdk/mesa/drivers/radeon/recipe.py'))
binary = out / 'mesa_radeon_gem_test'
subprocess.run(['clang', '-std=gnu11', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
    '-fsanitize=address,undefined', '-fno-sanitize-recover=undefined', '-D_GNU_SOURCE',
    *recipe['flags'](ROOT, ROOT / 'sdk/mesa/drivers/radeon/gem_transport.c'),
    *[a for p in [modern / 'radeon', modern, mesa.MESA / 'src/mesa/drivers/dri/radeon',
                 mesa.MESA / 'src/mesa/drivers/dri/radeon/server', *mesa.includes()] for a in ('-I', str(p))],
    str(ROOT / 'tests/host/mesa_radeon_gem_test.c'), str(library), '-lm', '-pthread', '-o', str(binary)], check=True)
subprocess.run([str(binary)], check=True, env=dict(os.environ,
    ASAN_OPTIONS=os.environ.get('ASAN_OPTIONS', 'detect_leaks=1'), UBSAN_OPTIONS='print_stacktrace=1'))
loader = out / 'mesa_radeon_kms_loader_test'
subprocess.run(['clang', '-std=gnu11', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
    '-fsanitize=address,undefined', '-fno-sanitize-recover=undefined', '-D_GNU_SOURCE',
    '-I', str(ROOT / 'sdk/mesa'), '-I', str(modern), '-I', str(modern / 'include/drm'),
    str(ROOT / 'tests/host/mesa_radeon_kms_loader_test.c'), str(library), '-lm', '-pthread', '-o', str(loader)], check=True)
subprocess.run([str(loader)], check=True, env=dict(os.environ,
    ASAN_OPTIONS=os.environ.get('ASAN_OPTIONS', 'detect_leaks=1'), UBSAN_OPTIONS='print_stacktrace=1'))
# Compile the same complete Radeon/libdrm source selection for the production
# PE calling convention. This executes no i386 binary and builds no image.
cc, flags, env = mesa.compile_flags(pe=True)
pe = out / 'pe'
pe.mkdir(exist_ok=True)
seen = set()
pooled_constants = {}
units = recipe['sources'](ROOT, mesa.variables)
for index, source in enumerate(units):
    obj = pe / (str(index) + '.obj')
    subprocess.run([cc, *flags, '-std=gnu99', *recipe['flags'](ROOT, source),
                    '-c', str(source), '-o', str(obj)], check=True, env=env)
    # COFF nm labels pooled constant COMDATs as R, although the linker
    # explicitly coalesces them. Verify their section flags and bytes;
    # ordinary driver code/data symbols still require unique definitions.
    literals = {}
    raw = obj.read_bytes()
    section = None
    for line in subprocess.check_output(['objdump', '-h', str(obj)], text=True).splitlines():
        fields = line.split()
        if len(fields) >= 7 and fields[0].isdigit():
            section = (int(fields[5], 16), int(fields[2], 16))
        match = re.search(r'LINK_ONCE_DISCARD \(COMDAT ((?:\?\?_C@|__real@|__xmm@)\S+) \d+\)', line)
        if match:
            attributes = {part.strip() for part in line.split('(', 1)[0].split(',')}
            assert section and {'READONLY', 'DATA'} <= attributes and 'CODE' not in attributes, (obj, line)
            offset, size = section
            assert offset + size <= len(raw)
            literals[match[1]] = raw[offset:offset + size]
    for line in subprocess.check_output(['nm', '-g', '--defined-only', str(obj)], text=True).splitlines():
        fields = line.split()
        if len(fields) == 3 and fields[1] in 'TDBRC':
            if fields[2] in literals:
                value = literals[fields[2]]
                assert fields[2] not in pooled_constants or pooled_constants[fields[2]] == value
                pooled_constants[fields[2]] = value
                continue
            assert fields[2] not in seen, 'duplicate PE external symbol ' + fields[2]
            seen.add(fields[2])
print(f'PE: {len(units)} complete Radeon/libdrm units compiled; raw nm has no duplicate non-COMDAT strong definitions; '
      f'{len(pooled_constants)} pooled constant COMDATs byte-checked', flush=True)
