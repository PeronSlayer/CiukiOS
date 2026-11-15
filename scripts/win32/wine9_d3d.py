#!/usr/bin/env python3
"""Complete Wine 9 graphics lane; unrelated system DLLs remain Wine 10.

This builds DLL candidates, never an OS image. The lead owns integration and
exact-image qualification. Vendored graphics inputs are checked against their
archive manifest before a fresh source tree is patched.
"""
# SPDX-License-Identifier: LGPL-2.1-or-later
import argparse
import json
import re
import shutil
import sys
import tarfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))
from scripts.win32 import census, wine_d3d, wine_upper as wu

VENDOR = ROOT / 'third_party/wine9-d3d'
OUTPUT = ROOT / 'build/win32/d3d9'
ARCHIVE = ROOT / 'build/downloads/wine9/wine-9.0.tar.xz'
MODULES = ('wined3d', 'd3d8', 'd3d9', 'ddraw')
# Wine 9 probes the cross compiler before appending its target flags.
CROSS_CFLAGS = '--target=i686-windows ' + wu.CFLAGS


def prepare(archive=ARCHIVE, output=OUTPUT):
    archive, output = Path(archive), Path(output)
    manifest = json.loads((VENDOR / 'UPSTREAM.json').read_text())
    wu.verify_archive(archive, manifest)
    for name, digest in manifest['files'].items():
        if wu.sha(VENDOR / name) != digest:
            raise ValueError('changed pristine Wine 9 input: ' + name)
    source = output / 'source'
    if source.exists():
        shutil.rmtree(source)
    source.mkdir(parents=True)
    with tarfile.open(archive, 'r:xz') as tar:
        for member in tar:
            parts = Path(member.name).parts
            if (not parts or parts[0] != 'wine-9.0' or '..' in parts
                    or Path(member.name).is_absolute()
                    or not (member.isfile() or member.isdir())):
                raise ValueError('unsafe Wine 9 archive member: ' + member.name)
            if member.isdir():
                continue
            rel = '/'.join(parts[1:])
            path = source / rel
            path.parent.mkdir(parents=True, exist_ok=True)
            # Compile the identical vendored bytes for the graphics modules.
            data = (VENDOR / rel).read_bytes() if rel in manifest['files'] else tar.extractfile(member).read()
            path.write_bytes(data)
            path.chmod(member.mode & 0o777)
    with (output / 'prepare.log').open('w') as log:
        wu.run(['patch', '--batch', '--fuzz=0', '-p1', '-i', VENDOR / 'ciuki-platform.patch'], source, log)
    return source


def build(archive=ARCHIVE, output=OUTPUT, prepared=False):
    output = Path(output).resolve()
    if output == wu.CACHE.resolve() or wu.CACHE.resolve() in output.parents:
        raise ValueError('Wine 9 graphics needs a separate output')
    upper = json.loads(wu.RECORD.read_text())
    if any(r['base'] < wine_d3d.LIMIT and r['base'] + r['size_of_image'] > wine_d3d.BASE
           for r in upper['dlls'].values()):
        raise ValueError('Wine 9 graphics region overlaps an existing upper DLL')
    if not prepared:
        prepare(archive, output)
    work = output / 'objects'
    if not prepared and work.exists():
        shutil.rmtree(work)
    work.mkdir(parents=True, exist_ok=True)
    pe_dir = output / 'pe'
    pe_dir.mkdir(exist_ok=True)
    base = wine_d3d.BASE
    records = {}
    with (output / 'build.log').open('w') as log:
        if not (work / 'Makefile').exists():
            wu.run(['../source/configure', '--enable-archs=i386', '--disable-win16', '--disable-tests',
                    '--disable-build-id', '--with-mingw=clang', '--without-x', '--without-wayland',
                    '--without-freetype', '--without-fontconfig', '--without-vulkan', '--without-opengl',
                    '--without-gnutls', 'CC=clang', 'CXX=clang++', 'CROSSCFLAGS=' + CROSS_CFLAGS,
                    'CROSSLDFLAGS=' + wu.LDFLAGS], work, log)
        configured = re.search(r'^i386_CFLAGS = (.*)$', (work / 'Makefile').read_text(), re.M)
        if not configured or configured[1].strip() != CROSS_CFLAGS:
            raise ValueError('Wine 9 cross flags differ from the canonical i686 baseline; prepare a fresh build')
        for module in MODULES:
            target = f'dlls/{module}/i386-windows/{module}.dll'
            # make does not track a changed link-command image base.
            (work / target).unlink(missing_ok=True)
            wu.run(['make', '-j1', f'i386_LDFLAGS={wu.LDFLAGS} -Wl,-base:{base:#x}', target], work, log)
            dest = pe_dir / (module + '.dll')
            wu.run(['llvm-objcopy', '--strip-all', work / target, dest], work, log)
            pe = census.PE(dest.read_bytes())
            if pe.base != base:
                raise ValueError('unexpected graphics image base')
            records[dest.name] = {'sha256': wu.sha(dest), 'base': pe.base, 'size_of_image': pe.size,
                                  'qualified': False, 'license': 'LGPL-2.1-or-later'}
            base = (base + pe.size + 0xffff) & ~0xffff
            if base > wine_d3d.LIMIT:
                raise ValueError('graphics DLLs exceed reserved builtin region')
    result = {'version': 'wine-9.0', 'archive_sha256': json.loads((VENDOR / 'UPSTREAM.json').read_text())['archive_sha256'],
              'platform_patch_sha256': wu.sha(VENDOR / 'ciuki-platform.patch'), 'dlls': records,
              'cflags': configured[1].strip(), 'ldflags': wu.LDFLAGS,
              'symbol_audit': wine_d3d.symbol_audit(work), 'qualified': False}
    wu.dump(output / 'build.json', result)
    return result


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--archive', type=Path, default=ARCHIVE)
    parser.add_argument('--output', type=Path, default=OUTPUT)
    args = parser.parse_args()
    print(json.dumps(build(args.archive, args.output), indent=2))
