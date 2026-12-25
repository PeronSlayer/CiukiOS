#!/usr/bin/env python3
"""Whole Utah-GLX NV03 module for i686 ELF (CiukiOS SDK) and PE/COFF.

The same 87 units as the host build (sdk/utah-historical/build.py: Mesa 3.2
core, server GLX layer, the four nv units, the CiukiOS glue) compiled for the
two user-space targets with the pinned X11 headers (third_party/
xorg-client-headers), the committed glxdecode output and no host header. Offline:
nothing is executed, registered or admitted. Every external definition other
than the module's public entry points is renamed into the ``gpuhist_riva128_``
namespace so the module cannot interpose the Mesa 6/21 libraries; the unresolved
references that remain are libc/libm (ELF: the SDK's newlib; PE: msvcrt imports).
"""
from pathlib import Path
import argparse
import hashlib
import json
import re
import runpy
import subprocess

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
RECIPE = runpy.run_path(str(HERE / 'build.py'))
MESA = runpy.run_path(str(ROOT / 'sdk/mesa-historical/build.py'))
GALLIUM = runpy.run_path(str(ROOT / 'sdk/gallium/profiles.py'))
# The whole public surface the embedding X server may call.
EXPORT = re.compile(r'_?(GlxExtensionInit|ciuki_riva_(register|capture_count|capture_error|flush|reset|client_create|client_destroy|client_stats|glue_stats)|ciuki_riva_drm_(query|open|close))')
# Round 17: the PE image is ciukigl-riva128.dll, a GL module opengl32 loads by name (module.c
# gl_module_dll(16)): its boundary is the cm_* set of sdk/mesa/ciuki_mesa.h and device.h, and the link's
# entry point. The native ELF library keeps every cm_* inside the namespace (a program linking it
# beside the classic Mesa must not meet two cm_create).
PE_EXPORT = re.compile(r'_?(cm_[a-z_]+|CgDllMain@12)')
MODULE_NAME = 'ciukigl-riva128'
PREFIX = 'gpuhist_riva128_'
# target_pe.h drops _WIN32 after corecrt.h: with it the 2001 gl.h would give every
# gl* entry __stdcall while the Mesa-internal callers in glx_varray.c have no
# prototype (cdecl), a calling-convention mismatch the linker only shows as an
# undecorated name.
PE_DEFINES = ['-DCIUKI_UTAH_PE=1']
# fx-relaudit round 2: -ffile-prefix-map keeps the build-host path of the
# extracted tree (build/apps/win32/glmodules/work/riva128) out of __FILE__.
COMMON = ['-ffreestanding', '-fno-builtin', '-fno-stack-protector', '-march=pentiumpro', '-mno-sse', '-mno-sse2',
          '-mno-mmx', '-fno-vectorize', '-fno-slp-vectorize', '-ffp-contract=off', '-O2', '-nostdinc',
          f'-ffile-prefix-map={ROOT}=.']
# The XFree86 3.3 server headers select the little-endian x86 layout through i386
# and linux (servermd.h); no Linux API is used.
SELECTORS = ['-Di386=1', '-Dlinux=1']


def target_flags(profile, sdk, base):
    resource = subprocess.check_output(['clang', '-print-resource-dir'], text=True).strip()
    flags = [f for f in base if f not in ('-m32', '-O2', '-fno-pic')] + COMMON + SELECTORS
    flags += ['-I', str(HERE / 'compat')]
    if profile == 'native':
        if sdk is None or not (Path(sdk) / 'manifest.json').is_file():
            raise ValueError('native target requires an existing CiukiOS SDK (--sdk)')
        sysroot = Path(sdk).resolve() / 'sysroot'
        flags += ['--target=i686-unknown-none-elf', '--sysroot=' + str(sysroot), '-fno-pic', '-fno-pie',
                  '-isystem', str(sysroot / 'include'), '-D__CIUKIOS__=1', '-D_DEFAULT_SOURCE=1',
                  '-D__DYNAMIC_REENT__']
    elif profile == 'pe':
        flags += ['--target=i686-pc-windows-msvc', '-fgnuc-version=4.2.1', '-U_WIN32', '-U__WIN32__', '-UWIN32',
                  '-D__CIUKIOS__=1', *PE_DEFINES, '-include', str(HERE / 'target_pe.h'),
                  '-I', str(ROOT / 'sdk/mesa/compat-pe'),
                  '-isystem', str(ROOT / 'third_party/wine/mesa-headers')]
    else:
        raise ValueError(('unknown target profile', profile))
    return flags + ['-isystem', resource + '/include']


def nm_lines(path, *args):
    return [line.split() for line in subprocess.check_output(['nm', *args, str(path)], text=True).splitlines()]


def defined_globals(path):
    return {f[-1]: f[1] for f in nm_lines(path, '-g', '--defined-only') if len(f) == 3}


def undefined(path):
    return {f[-1] for f in nm_lines(path, '-u') if len(f) == 2}


def defined_functions(path):
    return {s for s, kind in defined_globals(path).items() if kind == 'T'}


def build(out, *, profile, sdk=None):
    out = Path(out).resolve()
    out.mkdir(parents=True, exist_ok=False)
    tree = RECIPE['extract'](out)
    RECIPE['patch_build_copy'](tree)
    RECIPE['patch_server_layer'](tree)
    gen = out / 'gen'
    RECIPE['generate_decode'](tree, gen)
    flags = target_flags(profile, sdk, RECIPE['base_flags']() + RECIPE['includes'](tree, out, gen))
    jobs = RECIPE['unit_jobs'](tree, gen)
    if profile == 'pe':
        jobs.append(('ciuki_utah_pe_runtime', HERE / 'pe_runtime.c'))
    decoration = '_' if profile == 'pe' else ''
    obj_dir = out / 'obj'
    obj_dir.mkdir()
    objects = []
    for name, source in jobs:
        obj = obj_dir / (name + '.o')
        subprocess.run(['clang', *flags, *RECIPE['UNIT_FLAGS'].get(name, []), '-c', str(source), '-o', str(obj)], check=True)
        if profile == 'pe':
            MESA['isolate_coff_constants'](obj, name)
        objects.append(obj)
    # cm_get_proc's table of the Mesa 3.2 entry points, from what the units really define.
    functions = set()
    for obj in objects:
        functions |= defined_functions(obj)
    table, _ = RECIPE['write_proc_table'](gen, functions, decoration)
    obj = obj_dir / 'ciuki_riva_procs.o'
    subprocess.run(['clang', *flags, '-c', str(table), '-o', str(obj)], check=True)
    if profile == 'pe':
        MESA['isolate_coff_constants'](obj, 'ciuki_riva_procs')
    objects.append(obj)
    # Namespace: every external definition of the module except its entry points.
    owner, commons = {}, set()
    for obj in objects:
        for symbol, kind in defined_globals(obj).items():
            if kind in ('C', 'c'):
                commons.add(symbol)
            elif kind not in ('W', 'V', 'w', 'v') and symbol in owner:
                raise ValueError(('duplicate external definition', symbol, owner[symbol], obj.name))
            owner.setdefault(symbol, obj.name)
    names = sorted(owner)
    exports = sorted(s for s in names if EXPORT.fullmatch(s) or (profile == 'pe' and PE_EXPORT.fullmatch(s)))
    mapping = out / 'symbols.txt'
    mapping.write_text(''.join(f'{s} {decoration}{PREFIX}{s.removeprefix(decoration)}\n'
                               for s in names if s not in exports and not s.startswith(decoration + PREFIX)))
    for obj in objects:
        subprocess.run(['llvm-objcopy', '--redefine-syms=' + str(mapping), str(obj)], check=True)
    library = out / ('libgpuhist-riva128' + ('.lib' if profile == 'pe' else '.a'))
    subprocess.run(['llvm-ar', 'rcs', str(library), *map(str, objects)], check=True)
    definitions, unresolved = {}, set()
    for obj in objects:
        definitions.update(defined_globals(obj))
        unresolved |= undefined(obj)
    unresolved -= set(definitions)
    foreign = sorted(s for s in definitions if not (s.removeprefix(decoration).startswith(PREFIX) or s in exports)
                     and definitions[s] not in ('W', 'V', 'w', 'v'))
    if foreign:
        raise ValueError(('unisolated Utah-GLX target definitions', foreign[:10]))
    result = {'profile': profile, 'units': len(objects), 'flags': flags,
              'library': library.name, 'sha256': hashlib.sha256(library.read_bytes()).hexdigest(),
              'exports': exports, 'external_definitions': len(definitions), 'commons': len(commons),
              'runtime_dependencies': sorted(unresolved), 'runtime_admitted': False}
    if profile == 'pe':
        result['module'] = link_module(out, library)
    (out / 'manifest.json').write_text(json.dumps(result, indent=2, sort_keys=True) + '\n')
    return result


def link_module(out, library):
    """Round 17: the PE image of the module, ciukigl-riva128.dll, by the Gallium modules' own link
    (sdk/gallium/profiles.py link_pe: lld in MinGW mode, msvcrt.dll for libc, kernel32.dll, base
    0x6A000000, exports from the cm_* definitions). The archive's units are all linked (whole archive).
    Nothing is loaded or executed."""
    folder = out / 'dll'
    folder.mkdir()
    image = GALLIUM['link_pe'](folder, library, [], MODULE_NAME)
    readobj = lambda mode: subprocess.check_output(['llvm-readobj', mode, str(image)], text=True)
    exported = sorted(re.findall(r'^\s*Name: (\S+)\s*$', readobj('--coff-exports'), re.M))
    imports = {}
    current = None
    for line in readobj('--coff-imports').splitlines():
        match = re.match(r'^\s*Name: (\S+\.dll)\s*$', line, re.I)
        if match:
            current = match.group(1).lower()
            imports[current] = []
            continue
        match = re.match(r'^\s*Symbol: (\S+)', line)
        if match and current:
            imports[current].append(match.group(1))
    return {'file': 'dll/' + image.name, 'sha256': hashlib.sha256(image.read_bytes()).hexdigest(),
            'bytes': image.stat().st_size, 'exports': exported,
            'imports': {k: sorted(v) for k, v in sorted(imports.items())}}


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--out', type=Path, required=True)
    parser.add_argument('--profile', choices=('native', 'pe'), required=True)
    parser.add_argument('--sdk', type=Path)
    args = parser.parse_args()
    print(json.dumps(build(args.out, profile=args.profile, sdk=args.sdk), indent=2))
