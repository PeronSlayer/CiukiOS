#!/usr/bin/env python3
"""Pinned Wine Direct3D PE candidates and rendering gates, never OS images.

Shares the upper-DLL build implementation without changing its qualified
module set or replacing the authored DirectDraw builtin. A candidate build
is evidence of compilation only. Import, GL and runtime failures remain
explicit and cannot qualify a binary for the builtin store.
"""
# SPDX-License-Identifier: LGPL-2.1-or-later
import argparse
import json
from pathlib import Path
import re
import shlex
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))
from scripts.win32 import census, upper_dlls, wine_upper as wu

MODULES = ('wined3d', 'd3d8', 'd3d9', 'ddraw')
PATCHES = (*wu.PATCHES, '0019-direct3d-msvcrt.patch', '0020-direct3d-c99-math.patch',
           '0021-direct3d-win98-display.patch', '0022-ciuki-fixed-function-gl.patch')
BASE = 0x75000000
LIMIT = wu.UPPER_LIMIT
OUTPUT = ROOT / 'build/win32/d3d'
RECORD = ROOT / 'config/wine-d3d.json'


def build(output=OUTPUT, archive=wu.ARCHIVE):
    output = Path(output).resolve()
    canonical = wu.CACHE.resolve()
    if output == canonical or canonical in output.parents or output in canonical.parents:
        raise ValueError('Direct3D candidates need an output separate from the qualified upper cache')
    upper = json.loads(wu.RECORD.read_text())
    if any(r['base'] < LIMIT and r['base'] + r['size_of_image'] > BASE
           for r in upper['dlls'].values()):
        raise ValueError('Direct3D candidate region overlaps an existing upper DLL')
    result = wu.build(output, archive, modules=MODULES, patches=PATCHES,
                      base=BASE, limit=LIMIT)
    result['symbol_audit'] = symbol_audit(Path(output) / 'objects')
    result['qualified'] = False
    wu.dump(Path(output) / 'build.json', result)
    return result


def symbol_audit(objects):
    """Check defined externals across the selected upstream static libraries.

    Ignore undefined import references and per-object local symbols. Strong
    duplicate definitions are refused even if the linker could avoid pulling
    both archive members. The CRT import library is intentionally excluded:
    its thunks alias definitions which a static CRT implementation replaces.
    """
    paths = [Path(objects) / f'libs/{name}/i386-windows/lib{name}.a'
             for name in ('vkd3d', 'musl', 'dxguid', 'uuid')]
    paths += [Path(objects) / 'dlls/winecrt0/i386-windows/libwinecrt0.a']
    paths = [p for p in paths if p.is_file()]
    symbols = {}
    pooled = 0
    for path in paths:
        output = subprocess.check_output(
            ['llvm-nm', '--defined-only', '--extern-only', str(path)], text=True)
        for kind, symbol in re.findall(r'^[0-9a-fA-F]+ ([TDBRSC]) (\S+)$', output, re.M):
            # Clang's COFF string/number pools use link-once COMDAT data.
            # Identical literals are intentionally coalesced by lld; these
            # are not public functions or library state definitions.
            if kind == 'R' and symbol.startswith(('??_C@', '__real@', '__xmm@', '__ymm@')):
                pooled += 1
                continue
            if symbol in symbols:
                raise ValueError('duplicate static-library symbol: ' + symbol +
                                 ' in ' + symbols[symbol] + ' and ' + str(path))
            symbols[symbol] = str(path)
    return {'libraries': {str(p.relative_to(objects)): wu.sha(p) for p in paths},
            'strong_external_symbols': len(symbols), 'coalescible_constants': pooled,
            'duplicates': []}


def gl_requirements(source):
    """Read admission requirements from the actual pinned upstream adapter."""
    source = Path(source).read_text()
    start = source.index('static BOOL wined3d_adapter_gl_init(')
    source = source[start:]
    block = re.search(r'required_extensions\[\]\s*=\s*\{(.*?)\n    \};', source, re.S)
    version = re.search(r'gl_info->glsl_version < MAKEDWORD_VERSION\((\d+),\s*(\d+)\)', source)
    if not block or not version:
        raise ValueError('pinned Wine GL admission checks changed')
    extensions = re.findall(r'\{\w+,\s*"([A-Za-z0-9_]+)"\}', block[1])
    if not extensions or 'ARB_texture_non_power_of_two' not in source:
        raise ValueError('pinned Wine GL extension checks changed')
    return {'extensions': ['GL_' + n for n in extensions],
            'texture_alternatives': ['GL_ARB_texture_non_power_of_two', 'normalized texrect'],
            'glsl': [int(n) for n in version.groups()]}


def providers(output, core, upper):
    """An explicit audit universe; the graphics DirectDraw replaces the core
    copy only here. It never writes a production builtin manifest."""
    directory = Path(output) / 'providers'
    directory.mkdir(parents=True, exist_ok=True)
    for path in directory.iterdir():
        if not path.is_symlink():
            raise ValueError('non-symlink in candidate provider directory: ' + str(path))
        path.unlink()
    for folder in (Path(core), Path(upper) / 'pe', Path(output) / 'pe'):
        for path in sorted(folder.iterdir()):
            if path.suffix.lower() not in ('.dll', '.drv', '.acm') or not path.is_file():
                continue
            if folder == Path(upper) / 'pe' and path.name in wu.NOT_REUSED:
                continue
            target = directory / path.name.lower()
            target.unlink(missing_ok=True)
            target.symlink_to(path.resolve())
    return directory


def local_upper_rows(upper=wu.CACHE, names=wu.QUALIFIED):
    """Private H0/H1 candidate providers, checked against their actual build.

    A worktree's local upper build may differ from the qualified P4 record.
    Never borrow that record's base, extent or qualification for different
    bytes. These rows describe the same local PE files the candidate audit
    uses; they are never staged or marked qualified by this function.
    """
    upper = Path(upper)
    build_record = json.loads((upper / 'build.json').read_text())
    pin = json.loads((ROOT / 'config/wine-pin.json').read_text())
    if build_record.get('wine_commit') != pin['commit'] or build_record.get('archive_sha256') != pin['archive_sha256']:
        raise ValueError('local upper provider source pin differs')
    rows = []
    for name in names:
        r = build_record['dlls'][name]
        path = upper / 'pe' / name
        pe = census.PE(path.read_bytes())
        digest = wu.sha(path)
        if (digest, pe.base, pe.size) != (r['sha256'], r['base'], r['size_of_image']):
            raise ValueError('local upper provider differs from its build record: ' + name)
        rows.append((name, str(path), digest, pe.base, pe.size, [0, 0, 0, 0]))
    return rows


def audit(output=OUTPUT, core=wu.CORE_DIR, upper=wu.CACHE):
    output = Path(output)
    universe = providers(output, core, upper)
    rows = upper_dlls.audit_images(universe, [n + '.dll' for n in MODULES])
    wu.dump(output / 'import-audit.json', rows)
    result = {
        'imports': wu.summarize(rows),
        'missing': [{'importer': name, 'provider': item['dll'], 'symbol': symbol,
                     'delayed': item['delayed'], 'resolution': item['resolutions'][symbol],
                     'decision': 'requires implementation/review; no success stub'}
                    for name, row in rows.items() for item in row['imports']
                    for symbol in item['missing']],
        'core_pe_sha256': wu.core_pe_hashes(core),
        'upper_pe_sha256': wu.core_pe_hashes(Path(upper) / 'pe'),
        'w21_bound': wu.w21_bound(rows, wu.core_stub_status(core)),
        'import_closure_passed': upper_dlls.audit_passed(rows),
        'qualified': False,
    }
    wu.dump(output / 'decisions.json', result)
    return result


def fixtures(output=OUTPUT):
    """Compile the same real COM exercise against both pinned Wine ABIs."""
    output = Path(output)
    source = output / 'source'
    work = output / 'objects'
    flags = ['--target=i686-windows', '--no-default-config', *shlex.split(wu.CFLAGS),
             '-ffreestanding', '-fno-builtin', '-fno-stack-protector', '-fshort-wchar',
             '-D__WINE_PE_BUILD', '-D__WINESRC__', '-D_MSVCR_VER=0',
             '-I' + str(work / 'include'), '-I' + str(source / 'include/msvcrt'),
             '-I' + str(source / 'include'), '-Wall', '-Wextra', '-Werror',
             '-Wno-pragma-pack']
    out = output / 'fixtures'
    out.mkdir(parents=True, exist_ok=True)
    subprocess.run(['clang', *flags, '-c', str(ROOT / 'tests/host/win32/d3d/abi.c'),
                    '-o', str(out / 'abi.obj')], check=True)
    results = {}
    for version in (7, 8, 9):
        for linear in (False, True):
            suffix = '-linear' if linear else '-device'
            obj = out / f'd3d{version}{suffix}.obj'
            image = obj.with_suffix('.exe')
            subprocess.run(['clang', *flags, '-DD3D_VERSION=' + str(version),
                            '-DD3D_TEXTURE_EDGE=' + str(64 if linear else 2), '-c',
                            str(ROOT / ('tests/host/win32/d3d/device7.c' if version == 7 else
                                        'tests/host/win32/d3d/device.c')), '-o', str(obj)], check=True)
            subprocess.run(['lld-link', '/machine:x86', '/entry:entry@0', '/nodefaultlib',
                            '/safeseh:no', '/timestamp:0', '/incremental:no', '/base:0x00400000',
                            '/subsystem:windows,4.0', '/osversion:4.0', '/out:' + str(image), str(obj),
                            str(work / 'dlls/kernel32/i386-windows/libkernel32.a'),
                            str(work / 'dlls/user32/i386-windows/libuser32.a'),
                            str(work / 'dlls/gdi32/i386-windows/libgdi32.a'),
                            str(work / 'libs/dxguid/i386-windows/libdxguid.a')], check=True)
            pe = census.PE(image.read_bytes())
            results[image.name] = {'sha256': wu.sha(image), 'machine': 0x14c,
                                   'imports': pe.imports(), 'texture_edge': 64 if linear else 2,
                                   'filter': 'linear-wrap' if linear else 'point-clamp', 'expected_rgb_checksum': expected_checksum()}
    wu.dump(out / 'fixtures.json', results)
    return results


def expected_checksum():
    colors = (0xffff00, 0x00ffff, 0xff00ff, 0xffffff)
    value = 2166136261
    for y in range(64):
        for x in range(64):
            color = colors[(y >= 32) * 2 + (x >= 32)]
            for shift in (0, 8, 16):
                value = ((value ^ ((color >> shift) & 255)) * 16777619) & 0xffffffff
    return value


def check_reproduction(result, previous):
    # COFF archive members may retain tool metadata stripped from the final
    # PEs. The reproducibility product is the DLL bytes and build inputs,
    # not intermediate .a files. Keep each run's symbol audit separately.
    def product(r):
        return {k: v for k, v in r.items() if k not in ('symbol_audit', 'qualified')}
    if product(result) != product(previous):
        raise ValueError('Direct3D builds did not reproduce')
    for r in (result, previous):
        if not r.get('symbol_audit') or r['symbol_audit']['duplicates']:
            raise ValueError('Direct3D static-library symbol audit missing/failed')


def record(output, other):
    """Record only two identical actual builds; never inherit P4 qualification."""
    output = Path(output)
    result = json.loads((output / 'build.json').read_text())
    previous = json.loads(Path(other).read_text())
    check_reproduction(result, previous)
    result.update({'schema': 1, 'identical_runs': 2, 'modules': list(MODULES),
                   'qualified': False,
                   'reproducibility': 'Final PE bytes and build inputs; intermediate archives are not reproducibility products.',
                   'gl_requirements': gl_requirements(output / 'source/dlls/wined3d/adapter_gl.c'),
                   'qualification': 'GL 1.1 fixed-function adapter implemented; native Wine COM/software and Savage-model evidence in docs/validation/fx-bc-d3d.md; PE32 and physical qualification remain separate gates.'})
    if (output / 'decisions.json').is_file():
        result['audit'] = json.loads((output / 'decisions.json').read_text())
    result['notices'] = {n: wu.sha(ROOT / 'third_party/wine' / n) for n in (
        'LICENSE', 'COPYING.LIB', 'AUTHORS', 'SOURCE-OFFER.txt',
        'vkd3d-AUTHORS.txt', 'vkd3d-COPYING.txt', 'musl-COPYRIGHT.txt')}
    wu.dump(RECORD, result)
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--output', type=Path, default=OUTPUT)
    sub = parser.add_subparsers(dest='command', required=True)
    p = sub.add_parser('build')
    p.add_argument('--archive', type=Path, default=wu.ARCHIVE)
    p = sub.add_parser('audit')
    p.add_argument('--core', type=Path, default=wu.CORE_DIR)
    p.add_argument('--upper', type=Path, default=wu.CACHE)
    sub.add_parser('fixtures')
    p = sub.add_parser('record')
    p.add_argument('other_build', type=Path)
    args = parser.parse_args()
    if args.command == 'build':
        result = build(args.output, args.archive)
    elif args.command == 'audit':
        result = audit(args.output, args.core, args.upper)
    elif args.command == 'fixtures':
        result = fixtures(args.output)
    else:
        result = record(args.output, args.other_build)
    print(json.dumps(result, indent=2, sort_keys=True))
    if args.command == 'audit' and not result['import_closure_passed']:
        sys.exit(1)


if __name__ == '__main__':
    try:
        main()
    except (ValueError, OSError, subprocess.CalledProcessError) as exc:
        sys.exit('wine Direct3D: ' + str(exc))
