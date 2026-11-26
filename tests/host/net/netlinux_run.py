#!/usr/bin/env python3
"""Bounded netdev core and original-unit host/target checks; no emulator."""
# SPDX-License-Identifier: GPL-2.0-only
import argparse
from collections import defaultdict
import hashlib
import json
from pathlib import Path
import runpy
import re
import subprocess

ROOT = Path(__file__).resolve().parents[3]
OUT = ROOT / 'build/host/netlinux'
RECIPE = runpy.run_path(str(ROOT / 'src/kernel/drivers/netlinux/build.py'))
ENTRY_POINTS = [ROOT / ('src/kernel/drivers/' + name + '.c')
                for name in ('net_forcedeth', 'net_r8169', 'net_sis900')]


def run(command):
    return subprocess.run([str(x) for x in command], cwd=ROOT, check=True)


def symbols(objects):
    result = defaultdict(list)
    for obj in objects:
        output = subprocess.check_output(['nm', '-g', '--defined-only', str(obj)], text=True)
        for line in output.splitlines():
            fields = line.split()
            if len(fields) == 3 and fields[1] in 'TDBRCGS':
                result[fields[2]].append(obj)
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--symbol-against', type=Path,
                        help='also compare production target-N.o symbols from the lwIP target audit')
    args = parser.parse_args()
    OUT.mkdir(parents=True, exist_ok=True)
    includes = ['-I', ROOT / 'src/kernel/include', *RECIPE['includes'](OUT / 'import')]
    # The expected ordering comes from the immutable donor, separately from
    # the compiled generated input. Add only the two historical restorations.
    donor_text = (ROOT / 'third_party/linux-r8169-6.12/upstream/r8169_main.c').read_text()
    table = donor_text.split('} mac_info[] = {', 1)[1].split('\n\t};', 1)[0]
    active = re.sub(r'/\*.*?\*/', '', table, flags=re.S)
    records = [(int(mask, 16), int(value, 16), int(version))
               for mask, value, version in re.findall(
                   r'\{\s*(0x[0-9a-f]+),\s*(0x[0-9a-f]+),\s*RTL_GIGA_MAC_VER_(\d+)', active)]
    if len(records) != 47:
        raise ValueError('changed Realtek donor XID table')
    expected = []
    for config in range(4096):
        xid = config & 0xfcf
        version = next((v for mask, value, v in records if xid & mask == value), 0)
        result = version if version in (2, 3, 4, 5, 6) else 0
        if not version:
            if not xid & 0xfc8:
                result = 1
            elif xid & 0x7c8 == 0x300:
                result = 11
        expected.append(str(result))
    (OUT / 'import/netlinux_xid_oracle.h').write_text(
        'static const unsigned char xid_expected[4096] = {' + ','.join(expected) + '};\n')
    # Verify the complete firmware unit and its private donor header before
    # compiling; preserving an archive alone is not original-unit evidence.
    vendor = ROOT / 'third_party/linux-r8169-6.12'
    manifest = json.loads((vendor / 'UPSTREAM.json').read_text())
    records = manifest['files']
    if isinstance(records, dict):
        records = [dict(value, path=key) for key, value in records.items()]
    for name in ('r8169_firmware.c', 'r8169_firmware.h'):
        record = next(record for record in records if Path(record['path']).name == name)
        if hashlib.sha256((vendor / 'upstream' / name).read_bytes()).hexdigest() != record['sha256']:
            raise ValueError(f'changed firmware donor: {name}')
    common = ['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
              '-fno-omit-frame-pointer', '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
              '-DFS_HOST', '-D_POSIX_C_SOURCE=200809L', *includes]
    run([*common, ROOT / 'tests/host/net/netlinux_core_test.c',
         ROOT / 'src/kernel/drivers/netlinux/core.c', '-o', OUT / 'core-test'])
    run([OUT / 'core-test'])
    run([*common, '-include', ROOT / 'tests/host/net/netlinux_host.h',
         ROOT / 'tests/host/net/netlinux_original_test.c', *RECIPE['sources'](), *ENTRY_POINTS,
         ROOT / 'src/kernel/lib/fmt.c', '-o', OUT / 'original-test'])
    run([OUT / 'original-test'])
    run([*common, '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections',
         '-include', ROOT / 'tests/host/net/netlinux_host.h',
         ROOT / 'tests/host/net/netlinux_framework_test.c', *RECIPE['sources'](), *ENTRY_POINTS,
         ROOT / 'src/kernel/lib/fmt.c', '-o', OUT / 'framework-test'])
    run([OUT / 'framework-test'])
    flags = runpy.run_path(str(ROOT / 'scripts/build_kernel.py'))['CFLAGS']
    objects = []
    for source in [*RECIPE['sources'](), *ENTRY_POINTS]:
        obj = OUT / ('target-' + source.stem + '.o')
        run(['clang', *flags, *includes, '-c', source, '-o', obj])
        objects.append(obj)
    exported = symbols(objects)
    native_exports = {'net_forcedeth', 'net_r8169', 'net_sis900', 'net_sis900_multicast'}
    escaped = [name for name in exported if not name.startswith('nlc_') and name not in native_exports]
    if escaped:
        raise ValueError(f'unnamespaced Linux exports: {escaped}')
    duplicates = {name: paths for name, paths in exported.items() if len(paths) > 1}
    if args.symbol_against:
        own_sources = {str(p) for p in [*RECIPE['sources'](), *ENTRY_POINTS]}
        other_objects = []
        for obj in sorted(args.symbol_against.glob('target-[0-9]*.o')):
            dep = obj.with_suffix('.d')
            origin = dep.read_text().replace('\\\n', ' ').split(':', 1)[1].split()[0] if dep.exists() else ''
            # The kernel audit also compiles these exact sources. Compare
            # with other libraries, rather than a second copy of ourselves.
            if origin not in own_sources:
                other_objects.append(obj)
        other = symbols(other_objects)
        if not other:
            raise ValueError('no target-N.o objects found for the external symbol comparison')
        duplicates.update({name: paths + other[name] for name, paths in exported.items() if name in other})
    if duplicates:
        raise ValueError(f'duplicate external definitions: {duplicates}')
    run(['ld.lld', '-m', 'elf_i386', '-r', *objects, '-o', OUT / 'target-linked.o'])
    undefined = subprocess.check_output(['nm', '-u', str(OUT / 'target-linked.o')], text=True)
    unresolved = [line.split()[-1] for line in undefined.splitlines()
                  if line.split() and line.split()[-1].startswith('nlc_')]
    if unresolved:
        raise ValueError(f'unresolved private services: {unresolved}')
    print(f'netlinux: {len(objects)} production-flag i686 units, relocatable link; '
          f'nm checked {len(exported)} unique strong exports')
    if args.symbol_against:
        print(f'netlinux: nm comparison with {args.symbol_against} passed')


if __name__ == '__main__':
    main()
