"""Compile the actual pinned Wine sources for native renderer conformance.

This does not execute PE32 or qualify its calling convention. The Windows
boundary is the fixture; Wine COM and WineD3D implementation code are retained.
"""
# SPDX-License-Identifier: MIT
import re
import subprocess
from pathlib import Path
from scripts.win32 import wine_d3d

ROOT = wine_d3d.ROOT
HERE = Path(__file__).resolve().parent
OUT = ROOT / 'build/host/win32/d3d/native'
SOURCE = wine_d3d.OUTPUT / 'source'


def build_wine(sanitize=False):
    out = OUT.with_name("native-sanitized") if sanitize else OUT
    out.mkdir(parents=True, exist_ok=True)
    flags = ['-std=c17', '-D_GNU_SOURCE', '-DWINE_NO_TRACE_MSGS', '-D__WINESRC__', '-D_WIN64', '-DWINE_UNIX_LIB',
        '-fshort-wchar', '-ffunction-sections', '-fdata-sections', '-O1', '-g',
        '-Wno-pragma-pack', '-Wno-attributes', '-Wno-macro-redefined', '-Wno-format',
        '-I' + str(wine_d3d.OUTPUT / 'objects/include'), '-I' + str(SOURCE / 'include'),
        '-I' + str(SOURCE / 'libs/vkd3d/include'),
        '-include', str(HERE / 'native_platform.h')]
    if sanitize:
        # COM vtables intentionally alias IUnknown and the concrete interface.
        # Native C cannot use function-type UBSan as a Windows COM ABI oracle.
        flags += ['-fsanitize=address,undefined', '-fno-sanitize=function', '-fno-sanitize-recover=all']
    objects = []
    for module in ('wined3d', 'd3d8', 'd3d9', 'ddraw'):
        source = SOURCE / 'dlls' / module
        files = re.findall(r'^\s*(\w+\.c)(?:\s*\\)?$', (source / 'Makefile.in').read_text(), re.M)
        for name in files:
            obj = out / (module + '-' + name[:-2] + '.o')
            if obj.exists() and obj.stat().st_mtime > max((source / name).stat().st_mtime,
                    (source / ('wined3d_private.h' if module == 'wined3d' else module + '_private.h')).stat().st_mtime,
                    max((HERE / 'native_platform.h').stat().st_mtime, Path(__file__).stat().st_mtime, (SOURCE / 'include/wine/rbtree.h').stat().st_mtime)):
                objects.append(obj)
                continue
            subprocess.run(['clang', *flags, '-I' + str(source),
                '-DDllMain=' + module + '_native_DllMain',
                '-include', str(HERE.parent / 'gl/aliases.h'),
                '-c', str(source / name), '-o', str(obj)], check=True)
            objects.append(obj)
    # Exact upstream shader compiler, including generated parser inputs.
    vkd = SOURCE / 'libs/vkd3d'
    vflags = [*flags, '-DWINE_NO_NAMELESS_EXTENSION', '-DNONAMELESSUNION', '-DHAVE_SYNC_ADD_AND_FETCH=1', '-DHAVE_SYNC_BOOL_COMPARE_AND_SWAP=1', '-DHAVE_SYNC_VAL_COMPARE_AND_SWAP=1', '-DLIBVKD3D_SOURCE', '-DLIBVKD3D_SHADER_SOURCE', '-DLIBVKD3D_UTILS_SOURCE',
        '-I'+str(vkd / 'include/private'), '-I'+str(vkd / 'libs/vkd3d'),
        '-I'+str(vkd / 'libs/vkd3d-shader'),
        '-I'+str(wine_d3d.OUTPUT / 'objects/libs/vkd3d/libs/vkd3d-shader')]
    files = re.findall(r'^\s*(libs/[\w/-]+\.c)(?:\s*\\)?$', (vkd / 'Makefile.in').read_text(), re.M)
    sources = [vkd / n for n in files if '/vkd3d/' not in n]
    sources += sorted((wine_d3d.OUTPUT / 'objects/libs/vkd3d/libs/vkd3d-shader').glob('*.c'))
    for source in sources:
        obj = out / ('vkd3d-' + source.stem + '.o')
        if not obj.exists() or obj.stat().st_mtime < max(source.stat().st_mtime, max((HERE / 'native_platform.h').stat().st_mtime, Path(__file__).stat().st_mtime, (SOURCE / 'include/wine/rbtree.h').stat().st_mtime)):
            subprocess.run(['clang', *vflags, '-c', str(source), '-o', str(obj)], check=True)
        objects.append(obj)
    normalized = []
    for module in ('wined3d', 'd3d8', 'd3d9', 'ddraw'):
        group = [o for o in objects if o.name.startswith(module + '-')]
        symbols = subprocess.check_output(['llvm-nm', '--extern-only', '--defined-only', *map(str, group)], text=True)
        defs = sorted(set(re.findall(r'^[0-9a-f]+ [TDBR] (\w+)$', symbols, re.M)))
        guids = [n for n in defs if n.startswith(('IID_', 'CLSID_', 'GUID_', 'LIBID_', 'DIID_'))]
        mapping = out / (module + '-symbols.txt')
        mapping.write_text(''.join(n + ' ' + module + '_native_' + n + '\n'
            for n in defs if n not in guids and module != 'wined3d'))
        for obj in group:
            dest = obj.with_name(obj.stem + '-normalized.o')
            subprocess.run(['llvm-objcopy', '--redefine-syms=' + str(mapping),
                *['--weaken-symbol=' + n for n in guids], str(obj), str(dest)], check=True)
            normalized.append(dest)
    normalized += [o for o in objects if o.name.startswith('vkd3d-')]
    library = out / 'libwine-native.a'
    library.unlink(missing_ok=True)
    subprocess.run(['llvm-ar', 'rcs', str(library), *map(str, normalized)], check=True)
    return flags, library



def build_runner(sanitize=False):
    from tests.host.win32.gl.test_gl import GLTests
    out = OUT.with_name("native-sanitized") if sanitize else OUT
    flags, library = build_wine(sanitize)
    objects = []
    for version in (7, 8, 9):
        for linear in (False, True):
            suffix = '_linear' if linear else ''
            obj = out / f'fixture{version}{suffix}.o'
            source = HERE / ('device7.c' if version == 7 else 'device.c')
            subprocess.run(['clang', *flags, '-DCIUKI_D3D_NATIVE', f'-DD3D_VERSION={version}',
                f'-DD3D_TEXTURE_EDGE={64 if linear else 2}',
                f'-Dentry=d3d{version}_native{suffix}_entry', f'-D_fltused=fixture{version}{suffix}_fltused',
                '-c', str(source), '-o', str(obj)], check=True)
            objects.append(obj)
    for source in (HERE / 'native.c', SOURCE / 'libs/dxguid/dxguid.c', SOURCE / 'libs/uuid/uuid.c'):
        obj = out / (source.stem + '.o')
        subprocess.run(['clang', *flags, '-I' + str(SOURCE / 'dlls/wined3d'),
            '-c', str(source), '-o', str(obj)], check=True)
        if source.stem in ('uuid', 'dxguid'):
            symbols = subprocess.check_output(['llvm-nm', '--extern-only', '--defined-only', str(obj)], text=True)
            names = re.findall(r'^[0-9a-f]+ [RDB] (\w+)$', symbols, re.M)
            subprocess.run(['llvm-objcopy', *['--weaken-symbol=' + n for n in names], str(obj)], check=True)
        objects.append(obj)
    # fx-d3d89 round 4: kernel32's critical sections are the core's (d3d9/core_critical.c builds
    # sdk/win32/ntdll/critical.c with its entry points renamed core_*); native.c calls them.
    obj = out / 'core_critical.o'
    subprocess.run(['clang', '-std=c17', '-O1', '-g', '-D_GNU_SOURCE', '-DW32_HOST_MODEL', '-Wall', '-Wextra', '-Werror',
        *(['-fsanitize=address,undefined', '-fno-sanitize-recover=undefined'] if sanitize else []),
        '-I' + str(ROOT / 'sdk/win32/include'), '-I' + str(ROOT / 'src/kernel/include'),
        '-c', str(HERE.parent / 'd3d9/core_critical.c'), '-o', str(obj)], check=True)
    objects.append(obj)
    GLTests.build(sanitize=sanitize, extra_sources=[*objects, library, HERE / 'native_surface.c'],
        extra_flags=['-DW32_WINE_D3D_NATIVE'], extra_link_flags=['-Wl,--gc-sections'])
    return GLTests.binary


if __name__ == '__main__':
    import argparse
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--sanitize', action='store_true')
    args = parser.parse_args()
    binary = build_runner(args.sanitize)
    failed = False
    for route in ('software', 'savage'):
        for version in (7, 8, 9):
            result = subprocess.run([str(binary), f'--wined3d-native-{version}-{route}'],
                capture_output=True, text=True, timeout=120)
            print(result.stdout, end='')
            if result.stderr:
                print(result.stderr, end='')
            if result.returncode:
                failed = True
    raise SystemExit(1 if failed else 0)
