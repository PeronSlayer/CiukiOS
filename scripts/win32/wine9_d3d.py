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


# fx-d3dinteg: the Wine 9 graphics lane in the image.
#
# The image build's upper step runs cached_build: the four PEs are rebuilt
# only when the pinned archive, the pristine vendored bytes, the platform
# patch or this recipe change, and a rebuild must reproduce
# config/wine9-d3d.json. stage() then adds them to the image's builtin store:
# wined3d.dll, d3d8.dll and d3d9.dll under their own names, Wine's ddraw.dll
# as wineddraw.dll. The loader gives wineddraw.dll the module name ddraw.dll
# only in processes whose shim set has ddraw-wined3d@1
# (sdk/win32/ldr/loader.c w32_ldr_store_name); with an importer list only
# those modules' static ddraw.dll imports bind to wineddraw.dll. Without the
# shim every module keeps the authored DirectDraw, which hands a pristine
# object to Wine's DirectDraw at the program's QueryInterface(IID_IDirect3D*)
# (fx-wormsdd, sdk/win32/ddraw/direct3d.c); Wine's DirectDraw hands the
# process back when the GL provider refuses WineD3D (platform patch,
# dlls/ddraw/main.c). fx-d3dsav round 14: the record's selection text says so.
RECORD = ROOT / 'config/wine9-d3d.json'
STAGED_NAMES = {'wined3d.dll': 'wined3d.dll', 'd3d8.dll': 'd3d8.dll',
                'd3d9.dll': 'd3d9.dll', 'ddraw.dll': 'wineddraw.dll'}
NOTICES = ('README.md', 'COPYING.LIB', 'LICENSE', 'AUTHORS', 'UPSTREAM.json', 'ciuki-platform.patch')


def recipe_key():
    """SHA-256 over every build input except the archive: the vendored
    manifest, the platform patch, this recipe and the pinned flags/region."""
    import hashlib
    h = hashlib.sha256()
    for part in (wu.sha(VENDOR / 'UPSTREAM.json'), wu.sha(VENDOR / 'ciuki-platform.patch'),
                 wu.sha(Path(__file__)), CROSS_CFLAGS, wu.LDFLAGS, ','.join(MODULES),
                 f'{wine_d3d.BASE:#x}-{wine_d3d.LIMIT:#x}'):
        h.update(part.encode() + b'\0')
    return h.hexdigest()


def archive_sha():
    return json.loads((VENDOR / 'UPSTREAM.json').read_text())['archive_sha256']


def pes_match(output, data):
    pe_dir = Path(output) / 'pe'
    return all((pe_dir / name).is_file() and wu.sha(pe_dir / name) == entry['sha256']
               for name, entry in data['dlls'].items())


def record(output=OUTPUT):
    """Write config/wine9-d3d.json from a finished build (after two identical
    builds). Runtime qualification stays false: the lead's QEMU and hardware
    gate (D3D-4) sets it."""
    built = json.loads((Path(output) / 'build.json').read_text())
    data = {'schema': 1, 'version': 'wine-9.0', 'archive_sha256': built['archive_sha256'],
            'platform_patch_sha256': built['platform_patch_sha256'], 'recipe_sha256': recipe_key(),
            'cflags': built['cflags'], 'ldflags': built['ldflags'],
            'dlls': {name: {'sha256': r['sha256'], 'base': r['base'], 'size_of_image': r['size_of_image'],
                            'staged_name': STAGED_NAMES[name], 'license': r['license']}
                     for name, r in sorted(built['dlls'].items())},
            'selection': 'Direct3D processes: the authored ddraw.dll hands a pristine DirectDraw object to '
                         'wineddraw.dll (Wine\'s DirectDraw) at the program\'s first QueryInterface(IID_IDirect3D, '
                         'IID_IDirect3D2, IID_IDirect3D3 or IID_IDirect3D7), and later DirectDraw objects of that '
                         'process are Wine\'s (fx-wormsdd); d3d8.dll and d3d9.dll are Wine\'s; ddraw-wined3d@1 '
                         '(SHIMS.INI or the AppCompat override) binds the named importers to wineddraw.dll; default: '
                         'the authored ddraw.dll. When the GL provider refuses WineD3D: the authored ddraw.dll with its '
                         'Direct3D object without a HAL, and Direct3D 8/9 objects over the NO3D adapter (device '
                         'creation D3DERR_NOTAVAILABLE). With a 3dfx Voodoo Graphics or Voodoo2 add-in board '
                         '(opengl32 gl_board_query, fx-voodoo12): a second adapter whose GL is the board\'s module, '
                         'DirectDraw\'s non-display device, also beside a primary adapter without 3D',
            'image_staged': True, 'runtime_qualified': False}
    wu.dump(RECORD, data)
    return data


def cached_build(output=OUTPUT, archive=ARCHIVE, keep=False, log=print):
    """Build once per input set; refuse output that does not reproduce the
    record. Never downloads. Returns the actions taken."""
    output, archive = Path(output), Path(archive)
    data = json.loads(RECORD.read_text())
    cache_path = output / 'cache.json'
    cache = json.loads(cache_path.read_text()) if cache_path.is_file() else {}
    key = {'archive_sha256': archive_sha(), 'recipe_sha256': recipe_key()}
    if data.get('recipe_sha256') != key['recipe_sha256'] or data.get('archive_sha256') != key['archive_sha256']:
        raise ValueError('config/wine9-d3d.json does not describe the current recipe '
                         '(build twice and run wine9_d3d.py --record)')
    if all(cache.get(k) == v for k, v in key.items()) and pes_match(output, data):
        return ['cached Wine 9 graphics PEs current']
    reason = ('no cached Wine 9 graphics build' if not cache else
              'Wine 9 archive changed' if cache.get('archive_sha256') != key['archive_sha256'] else
              'patch or recipe changed' if cache.get('recipe_sha256') != key['recipe_sha256'] else
              'cached PEs missing or changed')
    if pes_match(output, data):
        actions = [reason + ': the reproduced PEs already present are adopted']
    else:
        if not archive.is_file():
            raise ValueError(reason + ', and the pinned Wine 9 archive is absent (' + str(archive) +
                             '); the build never downloads')
        log('[d3d9] ' + reason + ': rebuilding the Wine 9 graphics DLLs')
        build(archive, output)
        if not pes_match(output, data):
            raise ValueError('the Wine 9 graphics build does not reproduce config/wine9-d3d.json')
        actions = [reason + ': rebuilt ' + str(len(MODULES)) + ' PEs']
    if not keep:
        for name in ('source', 'objects'):
            shutil.rmtree(output / name, ignore_errors=True)
    wu.dump(cache_path, key)
    return actions


def stage(folder, store, candidate=OUTPUT):
    """Add the recorded Wine 9 graphics PEs to the staged builtin store FOLDER
    (after the upper and WSH stages): verified copies, manifest, BUILTIN.BIN."""
    import struct
    from scripts.win32 import upper_dlls
    folder, candidate = Path(folder), Path(candidate)
    data = json.loads(RECORD.read_text())
    dlls = list(store['dlls'])
    names = {d['name'].lower() for d in dlls}
    for name, entry in sorted(data['dlls'].items()):
        source = candidate / 'pe' / name
        if not source.is_file() or wu.sha(source) != entry['sha256']:
            raise ValueError('Wine 9 graphics PE missing or changed: ' + name +
                             ' (run make upper: scripts/win32/wine9_d3d.py --cached)')
        staged = STAGED_NAMES[name]
        if staged in names:
            raise ValueError('Wine 9 graphics PE shadows a builtin: ' + staged)
        raw = source.read_bytes()
        pe = census.PE(raw)
        if pe.base != entry['base'] or not wine_d3d.BASE <= pe.base < pe.base + pe.size <= wine_d3d.LIMIT:
            raise ValueError('Wine 9 graphics PE outside its reserved region: ' + name)
        shutil.copyfile(source, folder / staged)
        dlls.append({'name': staged, 'path': staged, 'base': pe.base, 'size': pe.size,
                     'sha256': entry['sha256'], 'version': upper_dlls.pe_version(raw),
                     'license': entry['license'], 'wine_d3d': True,
                     'origin': 'Wine 9.0 graphics lane (third_party/wine9-d3d)' +
                               (', selected for Direct3D clients and by the ddraw-wined3d shim'
                                if staged != name else '')})
    spans = sorted((d['base'], d['base'] + d['size'], d['name']) for d in dlls)
    if any(a[1] > b[0] for a, b in zip(spans, spans[1:])):
        raise ValueError('Wine 9 graphics builtin address overlap')
    merged = dict(store, dlls=dlls, wine_d3d={'record_sha256': wu.sha(RECORD),
                                              'runtime_qualified': data['runtime_qualified']})
    wu.dump(folder / 'builtin-store.json', merged)
    binary = struct.pack('<II', 1, len(dlls))
    for d in dlls:
        binary += struct.pack('<64s65s3xII4H', d['name'].encode(), d['sha256'].encode(), d['base'], d['size'],
                              *d['version'])
    (folder / 'BUILTIN.BIN').write_bytes(binary)
    return merged


def notice_sources():
    """Licence, notices, the zero-fuzz platform patch and the pin, for the image."""
    return {'/system/licenses/WINE9-D3D-' + name: VENDOR / name for name in NOTICES}


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--archive', type=Path, default=ARCHIVE)
    parser.add_argument('--output', type=Path, default=OUTPUT)
    parser.add_argument('--cached', action='store_true', help='rebuild only on changed inputs')
    parser.add_argument('--keep', action='store_true', help='keep source/objects (host fixtures)')
    parser.add_argument('--record', action='store_true', help='write config/wine9-d3d.json from the build')
    args = parser.parse_args()
    if args.record:
        print(json.dumps(record(args.output), indent=2))
    elif args.cached:
        for action in cached_build(args.output, args.archive, args.keep):
            print('[d3d9] ' + action)
    else:
        print(json.dumps(build(args.archive, args.output), indent=2))
