#!/usr/bin/env python3
"""Whole Mesa 6.5.3 user archives for i686 ELF and PE/COFF.

Offline, no target execution, WGL registration, CKM or image admission.
The target compiler sees only the selected SDK/CRT and matching Mesa headers.
"""
from pathlib import Path
import argparse
import hashlib
import json
import os
import runpy
import shutil
import subprocess
import tarfile

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
RECIPE = runpy.run_path(str(HERE / 'build.py'))
PRIVATE_PREFIXES = ('_mesa_', '_tnl_', '_vbo_', '_swrast_', '_swsetup_', '_glapi_',
                    'dri', '__dri', 'drm', 's3v', 'trident', 'gpuhist_', 'cm_')


def expat_headers(out):
    """Use the project's pinned Expat declarations, never host /usr/include."""
    pin = json.loads((ROOT / 'config/netsurf.json').read_text())['expat']
    archive = ROOT / pin['file']
    if hashlib.sha256(archive.read_bytes()).hexdigest() != pin['sha256']:
        raise ValueError('pinned Expat archive hash mismatch')
    out.mkdir()
    with tarfile.open(archive) as source:
        for name in ('expat.h', 'expat_external.h'):
            members = [m for m in source.getmembers() if m.isfile() and m.name.endswith('/lib/' + name)]
            if len(members) != 1:
                raise ValueError(('Expat header inventory changed', name))
            (out / name).write_bytes(source.extractfile(members[0]).read())
    return pin['sha256']


def compile_flags(mesa, profile, sdk, expat):
    # Reuse the matching core's include inventory and diagnostics, without
    # inheriting its host sanitizer or host code-generation switches.
    original = RECIPE['flags'](mesa)
    flags = [f for f in original if not f.startswith('-fsanitize=') and
             not f.startswith('-fno-sanitize-recover=')]
    flags += ['-ffreestanding', '-fno-builtin', '-fno-stack-protector', '-march=pentiumpro',
              '-mno-sse', '-mno-sse2', '-mno-mmx', '-fno-vectorize', '-fno-slp-vectorize',
              '-ffp-contract=off', '-nostdinc', '-I', str(expat),
              '-I', str(ROOT / 'sdk/mesa/compat'), '-I', str(mesa.parent / 'target-includes')]
    resource = subprocess.check_output(['clang', '-print-resource-dir'], text=True).strip()
    flags += ['-isystem', resource + '/include']
    if profile == 'native':
        if sdk is None or not (Path(sdk) / 'manifest.json').is_file():
            raise ValueError('native target requires an existing CiukiOS SDK (--sdk)')
        sysroot = Path(sdk).resolve() / 'sysroot'
        flags += ['--target=i686-unknown-none-elf', '--sysroot=' + str(sysroot),
                  '-isystem', str(sysroot / 'include'), '-D__CIUKIOS__=1',
                  '-DPTHREADS', '-DHAVE_PTHREAD', '-D__DYNAMIC_REENT__']
    elif profile == 'pe':
        flags += ['--target=i686-pc-windows-msvc', '-fgnuc-version=4.2.1',
                  '-U_WIN32', '-U__WIN32__', '-UWIN32', '-DCIUKI_MESA_PE=1',
                  '-D__CIUKIOS__=1', '-I', str(ROOT / 'sdk/mesa/compat-pe'),
                  '-include', str(HERE / 'target_pe.h'),
                  '-isystem', str(ROOT / 'third_party/wine/mesa-headers')]
    else:
        raise ValueError(('unknown historical target profile', profile))
    return flags


def undefined_symbols(path):
    return {fields[-1] for line in subprocess.check_output(
        ['nm', '-u', str(path)], text=True).splitlines()
            if len(fields := line.split()) == 2 and fields[0] in ('U', 'w', 'v')}


def external_definitions(path):
    # Include weak definitions: they too must not interpose another Mesa
    # library. The host recipe's strong-only duplicate check is insufficient
    # for a target archive namespace audit.
    return {fields[-1] for line in subprocess.check_output(
        ['nm', '-g', '--defined-only', str(path)], text=True).splitlines()
            if len(fields := line.split()) == 3}


def package(out, family, driver, core, platform, utilities, profile, runtime=None):
    # Rebuild a flat archive without discarding any section. COFF has no
    # ld -r equivalent; llvm-ar/objcopy retain every original object instead.
    members = out / (family + '-members')
    members.mkdir()
    objects = []
    for category, archive in (('driver', driver), ('core', core), ('utilities', utilities)):
        folder = members / category
        folder.mkdir()
        subprocess.run(['llvm-ar', 'x', str(archive.resolve())], cwd=folder, check=True)
        for source in sorted(folder.iterdir()):
            dest = members / (category + '-' + source.name)
            source.rename(dest)
            objects.append(dest)
        folder.rmdir()
    platform_copy = members / 'platform.o'
    shutil.copyfile(platform, platform_copy)
    objects.append(platform_copy)
    if runtime:
        runtime_copy = members / 'runtime.o'
        shutil.copyfile(runtime, runtime_copy)
        objects.append(runtime_copy)
    names = set()
    for obj in objects:
        if profile == 'pe':
            RECIPE['isolate_coff_constants'](obj, obj.stem.replace('-', '_').replace('.', '_'))
        definitions = external_definitions(obj)
        if names & definitions:
            raise ValueError(('target duplicate external definitions', family, sorted(names & definitions)))
        names |= definitions
    decoration = '_' if profile == 'pe' else ''
    mapping = out / (family + '-target-symbols.txt')
    prefix = decoration + 'gpuhist_' + family + '_'
    mapping.write_text(''.join(f'{s} {prefix}{s.removeprefix(decoration)}\n'
                               for s in sorted(names) if not s.startswith(prefix)))
    # Includes references from common DRI utilities to the driver's already
    # namespaced API. Do not mistake those for an external runtime service.
    driver_mapping = out / (family + '-symbols.txt')
    for obj in objects:
        subprocess.run(['llvm-objcopy', '--redefine-syms=' + str(driver_mapping),
                        '--redefine-syms=' + str(mapping), str(obj)], check=True)
    library = out / ('libgpuhist-' + family + ('.lib' if profile == 'pe' else '.a'))
    subprocess.run(['llvm-ar', 'rcs', str(library), *map(str, objects)], check=True)
    RECIPE['strong_symbols'](library)
    definitions = external_definitions(library)
    if not all(s.startswith(prefix) for s in definitions):
        raise ValueError(('unisolated historical target definitions', family))
    unresolved = undefined_symbols(library) - definitions
    missing = sorted(s for s in unresolved if s.removeprefix('__imp_').removeprefix(
        decoration).startswith(PRIVATE_PREFIXES))
    if missing:
        raise ValueError(('unresolved target private ABI', family, missing))
    return library, definitions, sorted(unresolved), len(objects)


def build(out, *, profile, sdk=None):
    out = Path(out).resolve()
    # Fresh directories prevent stale .a members after upstream list changes.
    # The caller owns removal: never erase an existing SDK or other profile.
    out.mkdir(parents=True, exist_ok=False)
    mesa = RECIPE['extract'](out)
    RECIPE['patch_build_copy'](mesa)
    # An installed SDK can predate the current display wire. Overlay only
    # the exact ABI headers; exposing kernel libc headers would mix runtimes.
    abi_includes = out / 'target-includes/ciuki'
    abi_includes.mkdir(parents=True)
    for name in ('abi.h', 'input_abi.h'):
        shutil.copyfile(ROOT / 'src/kernel/include/ciuki' / name, abi_includes / name)
    expat = out / 'expat-headers'
    expat_hash = expat_headers(expat)
    flags = compile_flags(mesa, profile, sdk, expat)
    env = dict(os.environ)
    for name in ('CPATH', 'C_INCLUDE_PATH', 'CPLUS_INCLUDE_PATH', 'LIBRARY_PATH'):
        env.pop(name, None)
    common = out / 'common'
    common.mkdir()
    core, count = RECIPE['build_core'](common, mesa, cflags=flags, env=env)
    if count != 187:
        raise ValueError(('matching core/common inventory changed', count))
    platform = RECIPE['build_platform'](common, mesa, cflags=flags, env=env)
    utilities = RECIPE['build_utilities'](common, mesa, cflags=flags, env=env)
    runtime = None
    if profile == 'pe':
        # The same Windows 98 CRT adapters used by the current Mesa/WGL
        # library, not newer CRT imports that happen to be in Wine headers.
        runtime = common / 'pe-runtime.o'
        subprocess.run(['clang', *flags, '-c', str(ROOT / 'sdk/mesa/pe_runtime.c'),
                        '-o', str(runtime)], check=True, env=env)
    all_symbols = set()
    result = {'profile': profile, 'mesa_sha256': RECIPE['ARCHIVE_SHA256'],
              'abi_sha256': hashlib.sha256((abi_includes / 'abi.h').read_bytes()).hexdigest(),
              'expat_header_sha256': expat_hash, 'core_and_common_units': count,
              'flags': flags, 'platform_runtime_units': int(runtime is not None),
              'runtime_admitted': False, 'families': {}}
    for family, expected in (('s3v', 14), ('trident', 5)):
        folder = out / family
        folder.mkdir()
        driver, count = RECIPE['build'](folder, mesa, family, cflags=flags,
            objcopy='llvm-objcopy', decoration='_' if profile == 'pe' else '', env=env)
        if count != expected:
            raise ValueError(('original family source inventory changed', family, count))
        library, symbols, unresolved, members = package(folder, family, driver, core, platform,
                                                       utilities, profile, runtime)
        if all_symbols & symbols:
            raise ValueError(('target cross-library symbol collision', sorted(all_symbols & symbols)))
        all_symbols |= symbols
        result['families'][family] = {'library': str(library.relative_to(out)),
            'sha256': hashlib.sha256(library.read_bytes()).hexdigest(),
            'original_driver_units': count, 'archive_members': members,
            'external_definitions': len(symbols), 'runtime_dependencies': unresolved}
    (out / 'manifest.json').write_text(json.dumps(result, indent=2, sort_keys=True) + '\n')
    return result


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--out', type=Path, required=True)
    parser.add_argument('--profile', choices=('native', 'pe'), required=True)
    parser.add_argument('--sdk', type=Path)
    args = parser.parse_args()
    print(json.dumps(build(args.out, profile=args.profile, sdk=args.sdk), indent=2))
