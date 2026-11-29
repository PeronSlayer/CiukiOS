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
import re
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


def package(out, family, driver, core, platform, utilities, profile, runtime=None, extra=(), keep=lambda name: False):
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
    for source in extra:
        copy = members / source.name
        shutil.copyfile(source, copy)
        objects.append(copy)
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
                               for s in sorted(names) if not s.startswith(prefix) and not keep(s)))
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
    if not all(s.startswith(prefix) or keep(s) for s in definitions):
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


# ---- fx-gpuhist round 20: the ViRGE GL module, ciukigl-s3v.dll (PE) -----------------------------------------
# The whole s3v archive of build() plus the cm_* boundary (s3v_module.c), the pinned Expat the original driver's
# xmlconfig.c parses its option table with, and the Windows 98 CRT adapters, linked as one PE DLL by the Gallium
# modules' own link (sdk/gallium/profiles.py link_pe). Nothing is loaded or executed.
MODULE_NAME = 'ciukigl-s3v'
MODULE_FAMILY = 's3v'
# fx-tridentxp round 3: the Trident GL module, ciukigl-trident.dll, built the same way from the trident archive
# (the recovered Mesa 6.5.3 driver, the CiukiOS renderer, the client library and the X-less loader) and its cm_*
# boundary, trident_module.c. family -> (DLL name, boundary unit)
MODULES = {'s3v': ('ciukigl-s3v', 's3v_module.c'), 'trident': ('ciukigl-trident', 'trident_module.c')}
EXPAT_UNITS = ('xcs', 'xmlparse', 'xmltok', 'xmlrole', 'random_getentropy')


def expat_library(out, flags, env):
    """Expat 2.9.0 (the project's pin, config/netsurf.json) compiled for the PE profile: the library sources of the
    archive, byte for byte, with the configure defaults of sdk/netsurf/build.py (XML_DTD, XML_GE, XML_NS, 1024
    context bytes). The hash salt (round 21, lead decision 5): Expat's own high quality provider `getentropy`
    (HAVE_GETENTROPY, lib/random_getentropy.c, unmodified), answered by pe_runtime.c's getentropy over msvcrt's
    `rand_s`, which is Wine 10.0 msvcrt rand_s -> RtlGenRandom -> advapi32 SystemFunction036 -> the kernel's strong
    entropy service CIUKI_SYS_GETENTROPY (sdk/win32/advapi32/security.c; the source the CryptoAPI provider and the
    HTTPS stack use). XML_POOR_ENTROPY (clock and process id) is no longer defined."""
    pin = json.loads((ROOT / 'config/netsurf.json').read_text())['expat']
    archive = ROOT / pin['file']
    if hashlib.sha256(archive.read_bytes()).hexdigest() != pin['sha256']:
        raise ValueError('pinned Expat archive hash mismatch')
    source = out / 'expat-src'
    source.mkdir()
    with tarfile.open(archive) as tar:
        for member in tar.getmembers():
            parts = member.name.split('/')
            if member.isfile() and len(parts) == 3 and parts[1] == 'lib':
                (source / parts[2]).write_bytes(tar.extractfile(member).read())
    version = pin['file'].rsplit('expat-', 1)[1].removesuffix('.tar.xz')
    (source / 'expat_config.h').write_text('\n'.join([
        '#ifndef EXPAT_CONFIG_H', '#define EXPAT_CONFIG_H 1', '#define BYTEORDER 1234', '#define HAVE_MEMMOVE 1',
        '#define HAVE_STDINT_H 1', '#define HAVE_STDLIB_H 1', '#define HAVE_STRING_H 1',
        '#define PACKAGE "expat"', '#define PACKAGE_NAME "expat"', f'#define PACKAGE_VERSION "{version}"',
        f'#define VERSION "{version}"', '#define STDC_HEADERS 1', '#define XML_CONTEXT_BYTES 1024',
        '#define XML_DTD 1', '#define XML_GE 1', '#define XML_NS 1', '#define HAVE_GETENTROPY 1', '#endif', '']))
    (source / 'ciuki_expat_pe.h').write_text(
        '/* CiukiOS glue (not expat): the msvcrt spelling of the process id, and the getentropy that pe_runtime.c defines\n'
        ' * (random_getentropy.c includes <unistd.h>, whose PE profile header does not declare it) */\n'
        '#include <stddef.h>\nint __cdecl _getpid(void);\n#define getpid _getpid\nint getentropy(void *, size_t);\n')
    objects = []
    for unit in EXPAT_UNITS:
        obj = out / ('expat-' + unit + '.o')
        subprocess.run(['clang', *flags, '-w', '-DHAVE_EXPAT_CONFIG_H', '-DXML_STATIC', '-I', str(source),
                        '-include', str(source / 'ciuki_expat_pe.h'), '-c', str(source / (unit + '.c')),
                        '-o', str(obj)], check=True, env=env)
        objects.append(obj)
    return objects, pin['sha256']


def build_module(out, family=MODULE_FAMILY):
    if family not in MODULES:
        raise ValueError(('no GL module recipe for the family', family))
    module_name, module_unit = MODULES[family]
    """The PE image of the ViRGE module. Returns the manifest (also written to out/manifest.json)."""
    out = Path(out).resolve()
    out.mkdir(parents=True, exist_ok=False)
    gallium = runpy.run_path(str(ROOT / 'sdk/gallium/profiles.py'))
    mesa = RECIPE['extract'](out)
    RECIPE['patch_build_copy'](mesa)
    abi_includes = out / 'target-includes/ciuki'
    abi_includes.mkdir(parents=True)
    for name in ('abi.h', 'input_abi.h'):
        shutil.copyfile(ROOT / 'src/kernel/include/ciuki' / name, abi_includes / name)
    expat = out / 'expat-headers'
    expat_hash = expat_headers(expat)
    # XML_STATIC: expat is linked into the module, so its declarations carry no dllimport
    flags = compile_flags(mesa, 'pe', None, expat) + ['-DXML_STATIC']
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
    runtime = common / 'pe-runtime.o'
    # the shared runtime unit's two platform entries are renamed: this module's own cm_platform_* call them
    subprocess.run(['clang', *flags, '-Dcm_platform_initialize=cm_pe_runtime_initialize',
                    '-Dcm_platform_shutdown=cm_pe_runtime_shutdown', '-c', str(ROOT / 'sdk/mesa/pe_runtime.c'),
                    '-o', str(runtime)], check=True, env=env)
    folder = out / family
    folder.mkdir()
    driver, units = RECIPE['build'](folder, mesa, family, cflags=flags, objcopy='llvm-objcopy',
                                    decoration='_', env=env)
    module_obj = folder / (Path(module_unit).stem + '.o')
    subprocess.run(['clang', *flags, '-Wall', '-Wextra', '-Werror', '-Wno-unused-parameter',
                    '-I', str(ROOT / 'sdk/mesa'), '-idirafter', str(ROOT / 'src/kernel/include'),
                    '-c', str(HERE / module_unit), '-o', str(module_obj)], check=True, env=env)
    expat_objects, expat_pin = expat_library(folder, flags, env)
    compiler_runtime = folder / 'pe-compiler-runtime.o'
    subprocess.run(['clang', *flags, '-c', str(HERE / 'pe_runtime.c'), '-o', str(compiler_runtime)], check=True, env=env)
    # the module's boundary: its own cm_* definitions and the link's entry, never the Mesa platform's
    boundary = {s for s in external_definitions(module_obj) if s.startswith(('_cm_', '_CgDllMain'))}
    library, definitions, unresolved, members = package(
        folder, family, driver, core, platform, utilities, 'pe', runtime,
        extra=[module_obj, compiler_runtime, *expat_objects], keep=lambda s: s in boundary)
    image = gallium['link_pe'](folder, library, [], module_name)
    readobj = lambda mode: subprocess.check_output(['llvm-readobj', mode, str(image)], text=True)
    exported = sorted(re.findall(r'^\s*Name: (\S+)\s*$', readobj('--coff-exports'), re.M))
    imports, current = {}, None
    for line in readobj('--coff-imports').splitlines():
        match = re.match(r'^\s*Name: (\S+\.dll)\s*$', line, re.I)
        if match:
            current = match.group(1).lower()
            imports[current] = []
            continue
        match = re.match(r'^\s*Symbol: (\S+)', line)
        if match and current:
            imports[current].append(match.group(1))
    # round 21: whether any Expat function survived lld's /opt:ref (the original driver never reaches its option parser:
    # s3v calls no driParse* function), so whether a hash salt is ever drawn in this image
    link_map = (folder / (module_name + '.map')).read_text(errors='replace')
    expat_in_image = any(name in link_map for name in ('XML_ParserCreate', 'writeRandomBytes_getentropy', 'generate_hash_secret_salt'))
    result = {'profile': 'pe', 'mesa_sha256': RECIPE['ARCHIVE_SHA256'], 'expat_sha256': expat_pin, 'expat_in_image': expat_in_image,
              'expat_header_sha256': expat_hash, 'family': family, 'original_driver_units': units,
              'archive_members': members, 'external_definitions': len(definitions),
              'runtime_dependencies': unresolved, 'runtime_admitted': False,
              'module': {'file': str(image.relative_to(out)), 'sha256': hashlib.sha256(image.read_bytes()).hexdigest(),
                         'bytes': image.stat().st_size, 'exports': exported,
                         'imports': {k: sorted(v) for k, v in sorted(imports.items())}}}
    (out / 'manifest.json').write_text(json.dumps(result, indent=2, sort_keys=True) + '\n')
    return result


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--out', type=Path, required=True)
    parser.add_argument('--profile', choices=('native', 'pe', 'module'), required=True)
    parser.add_argument('--sdk', type=Path)
    parser.add_argument('--family', choices=sorted(MODULES), default=MODULE_FAMILY)
    args = parser.parse_args()
    if args.profile == 'module':
        print(json.dumps(build_module(args.out, args.family), indent=2))
    else:
        print(json.dumps(build(args.out, profile=args.profile, sdk=args.sdk), indent=2))
