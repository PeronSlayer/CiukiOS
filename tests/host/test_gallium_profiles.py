#!/usr/bin/env python3
"""fx-gpuplat round 4: host tier of the Mesa 21.3.9 Gallium core's CiukiOS
i686 profiles and of opengl32's GL module selection
(docs/design/gpu-platform-complete.md 7.2, 7.4, 7.6 and 13.3).

1. Both i686 profiles build (sdk/gallium/build.py --profile ciuki-i686 / pe;
   incremental): every manifest unit unchanged, the profile decisions of
   sdk/gallium/profiles.py.
2. ciuki-i686: the module object's only global definitions are the cm_*
   boundary; tests/host/gallium_native_link.c links against it with the
   installed SDK's ciuki-cc (static, --no-undefined) and without it (the
   baseline), and the sizes are recorded.
3. pe: ciukigl-softpipe.dll (and, round 5, the svga family's
   ciukigl-svga.dll: softpipe + svga, lead decision D1; fx-i915 round 7, the
   gen3 family's ciukigl-i915.dll: softpipe + i915 + libdrm_intel; fx-nv30
   round 8, ciukigl-nv30.dll: softpipe + nv30 + libdrm_nouveau, without the
   NV50+ units of R4-G2; fx-r300 continuation 16, ciukigl-r300.dll: softpipe +
   r300 + the radeon winsys + libdrm_radeon) is an i386 DLL for subsystem 4.0 at the reviewed
   base, exports exactly the boundary, imports only names the existing
   msvcrt.dll exports (sdk/mesa/compat-pe/msvcrt-exports.json) and the
   reviewed kernel32 list (profiles.KERNEL32), and contains only i686 + x87
   instructions: TZCNT encodings (REP BSF) execute as BSF on processors
   without BMI1 (Intel SDM Vol. 2B, TZCNT) and LLVM emits them only where a
   zero input is undefined; XGETBV and FXSAVE appear only in
   util_cpu_detect_once, behind CPUID OSXSAVE and SSE2 (u_cpu_detect.c:729,
   738, 752).
4. The boundary records (sdk/mesa/ciuki_mesa.h, device.h and the abi.h
   records they carry) have the same layout for the module's target
   (i686-pc-windows-gnu -mno-ms-bitfields) and opengl32's
   (i686-pc-windows-msvc): clang's record layout dumps are compared.
5. Wine (when the host has it): tests/host/gallium_pe_wine.c, a Win32
   console program with no C runtime, loads ciukigl-softpipe.dll by name,
   draws a frame and checks it; Wine's msvcrt.dll/kernel32.dll stand for
   CiukiOS's Wine-derived ones. Its msvcrt heap figures are recorded.
6. Module selection (gallium_module_select_test.c + sdk/win32/opengl32/
   module.c, ASan/UBSan): classic families, a Gallium DLL, a missing export,
   an absent DLL, the CIUKI_GL_SOFTWARE option, and the real host twin of
   the module (libciuki-gallium.so of the host profile) selected for
   softpipe; a plain build measures heap and resident set of one context.
7. Platform units: platform/pe_libc.c against the host C library and the
   compiler (i386 and ASan/UBSan), and the C++ subset (compat/cxx) with
   platform/cxx_runtime.cpp linked without any C++ library.

Measurements are written to build/host/gallium-profiles/measurements.json
and printed as MEASURE lines. Options: --no-wine skips step 5; --pe-family
NAME runs steps 3 and 5 for one family only (fx-i915 round 7: step 5 also
loads ciukigl-i915.dll under Wine and draws the softpipe frame through it)."""
from pathlib import Path
import importlib.util
import json
import os
import re
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
sys.dont_write_bytecode = True
spec = importlib.util.spec_from_file_location('gallium_build', ROOT / 'sdk/gallium/build.py')
gallium = importlib.util.module_from_spec(spec)
spec.loader.exec_module(gallium)
profiles = gallium.profiles
sys.path.insert(0, str(ROOT))
from scripts.win32 import opengl32 as wgl  # noqa: E402  (the reviewed i686/x87 opcode sets)

OUT = ROOT / 'build/host/gallium-profiles'
NATIVE = ROOT / 'build/host/gallium-ciuki-i686'
PE = ROOT / 'build/host/gallium-pe'
HOST = ROOT / 'build/host/gallium-core'
JOBS = int(os.environ.get('GALLIUM_JOBS', '4'))
BOUNDARY = {'cm_create', 'cm_destroy', 'cm_make_current', 'cm_swap', 'cm_finish', 'cm_get_proc', 'cm_get_cost',
            'cm_share', 'cm_error', 'cm_platform_initialize', 'cm_platform_shutdown', 'cm_swap_control',
            'cm_set_swap_interval', 'cm_wait_swap',
            # fx-intelops round 5: the optional export opengl32 asks after a
            # swap (sdk/gallium/frontend.c cm_flipped).
            'cm_flipped'}
DEVICE = set(re.findall(r'\b(cm_device_[a-z_]+)\(', (ROOT / 'sdk/mesa/device.h').read_text()))
MEASURE = {}


def run(cmd, **kw):
    return subprocess.run([str(c) for c in cmd], check=True, **kw)


def output(cmd, **kw):
    return run(cmd, capture_output=True, text=True, **kw).stdout


def size_of(path, fmt='berkeley'):
    line = output(['llvm-size', '--format=' + fmt, path]).splitlines()[1].split()
    return {'text': int(line[0]), 'data': int(line[1]), 'bss': int(line[2])}


# ---- 1-2: ciuki-i686 --------------------------------------------------------

def native_profile():
    module = gallium.build_profile(NATIVE, 'ciuki-i686', JOBS)
    exported = set((NATIVE / 'exports.txt').read_text().split())
    assert exported == BOUNDARY | DEVICE, sorted(exported ^ (BOUNDARY | DEVICE))
    globals_ = set(output(['llvm-nm', '--defined-only', '--extern-only', '--format=just-symbols', module]).split())
    assert globals_ == exported, sorted(globals_ ^ exported)[:20]
    header = output(['llvm-readelf', '-h', module])
    assert 'ELF32' in header and 'Intel 80386' in header and 'REL (Relocatable file)' in header, header
    sdk = profiles.sdk_root()
    cc = sdk / 'bin/ciuki-cc'
    flags = ['-O2', '-Wall', '-Wextra', '-Werror', '-I', ROOT / 'sdk/mesa']
    base = OUT / 'gallium-native-baseline.elf'
    linked = OUT / 'gallium-native-link.elf'
    run([cc, *flags, '-DCIUKI_GALLIUM_LINK_BASELINE', ROOT / 'tests/host/gallium_native_link.c', '-o', base])
    run([cc, *flags, ROOT / 'tests/host/gallium_native_link.c', module, '-o', linked])
    loads = [line.split() for line in output(['llvm-readelf', '-lW', linked]).splitlines()
             if line.strip().startswith('LOAD')]
    mapped = sum(int(f[5], 16) for f in loads)          # MemSiz of every PT_LOAD
    MEASURE['ciuki-i686'] = {
        'module_object_bytes': module.stat().st_size,
        'program_with_module': size_of(linked), 'program_baseline': size_of(base),
        'program_mapped_bytes': mapped, 'exports': len(exported)}
    m = MEASURE['ciuki-i686']
    added = {k: m['program_with_module'][k] - m['program_baseline'][k] for k in ('text', 'data', 'bss')}
    m['added_by_module'] = added
    print(f'PASS ciuki-i686: {module.name} defines only the {len(exported)} boundary names; '
          f'gallium_native_link.c links with ciuki-cc (--no-undefined); the module adds text {added["text"]} '
          f'data {added["data"]} bss {added["bss"]} bytes; mapped {mapped} bytes', flush=True)


# ---- 3: pe ------------------------------------------------------------------

def text_functions(map_path):
    """(start, end, name) of every .text$<function> section of the lld-link
    map (-ffunction-sections), absolute addresses."""
    base = None
    spans = []
    for line in map_path.read_text().splitlines():
        if base is None:
            m = re.search(r'Preferred load address is ([0-9a-f]+)', line)
            if m:
                base = int(m[1], 16)
            continue
        m = re.match(r'\s*0001:([0-9a-f]{8}) ([0-9a-f]{8})H \.text\$(\S+)\s+CODE', line)
        if m:
            spans.append((int(m[1], 16), int(m[2], 16), m[3]))
    return base, spans


def pe_sections(dll):
    """{name: (VirtualSize, VirtualAddress)} of a PE image."""
    return {m[0]: (int(m[1], 16), int(m[2], 16)) for m in re.findall(
        r'Name: (\.\w+) \([0-9A-F ]+\)\s+VirtualSize: (0x[0-9A-F]+)\s+VirtualAddress: (0x[0-9A-F]+)',
        output(['llvm-readobj', '--sections', dll]))}


def audit_pe(dll, map_path):
    base, spans = text_functions(map_path)
    text_rva = pe_sections(dll)['.text'][1]
    spans = sorted((base + text_rva + s, base + text_rva + s + n, name) for s, n, name in spans)
    allowed = wgl.BASE_OPS | wgl.X87_OPS
    guarded = {'xgetbv': 'util_cpu_detect_once', 'fxsave': 'util_cpu_detect_once'}
    tzcnt = 0
    k = 0
    proc = subprocess.Popen(['llvm-objdump', '-d', '--no-show-raw-insn', str(dll)], stdout=subprocess.PIPE, text=True)
    for line in proc.stdout:
        ins = re.match(r'^\s*([0-9a-f]+):\s+(.*)', line)
        if not ins:
            continue
        words = ins[2].split('#', 1)[0].split()
        while words and words[0] in ('rep', 'repe', 'repz', 'repne', 'repnz', 'lock'):
            words.pop(0)
        if not words:
            continue
        op, operands = words[0], ' '.join(words[1:])
        if re.search(r'%[xyz]?mm[0-9]+\b', operands):
            raise AssertionError('vector register in the PE module: ' + line.strip())
        if op in allowed:
            continue
        if op in ('tzcntl', 'tzcntw'):
            tzcnt += 1
            continue
        if op in guarded:
            address = int(ins[1], 16)
            while k < len(spans) and spans[k][1] <= address:
                k += 1
            name = spans[k][2] if k < len(spans) and spans[k][0] <= address else '?'
            assert name == guarded[op], f'{op} outside {guarded[op]}: {line.strip()} in {name}'
            continue
        raise AssertionError('opcode outside the i686/x87 policy: ' + line.strip())
    assert proc.wait() == 0
    return tzcnt


def pe_profile(family='softpipe'):
    """One family's PE module (lead decision D1: one DLL per family; round 5,
    gpu-platform-complete.md 14.9): softpipe's in PE, a hardware family's
    (softpipe + that family) in its own folder."""
    folder = PE if family == 'softpipe' else PE.with_name(PE.name + '-' + family)
    name = profiles.module_name(family)
    dll = gallium.build_profile(folder, 'pe', JOBS, family)
    assert dll.name == name + '.dll', dll
    headers = output(['llvm-readobj', '--file-headers', dll])
    for want in ('Machine: IMAGE_FILE_MACHINE_I386', 'ImageBase: 0x6A000000', 'MajorSubsystemVersion: 4',
                 'MajorOperatingSystemVersion: 4', 'IMAGE_FILE_DLL'):
        assert want in headers, want
    exports = set(re.findall(r'Name: (\S+)', output(['llvm-readobj', '--coff-exports', dll])))
    assert exports == BOUNDARY | DEVICE, sorted(exports ^ (BOUNDARY | DEVICE))
    imports = {}
    current = None
    for line in output(['llvm-readobj', '--coff-imports', dll]).splitlines():
        m = re.match(r'\s*Name: (\S+\.dll)', line)
        if m:
            current = m[1].lower()
            imports[current] = set()
        m = re.match(r'\s*Symbol: (\S+)', line)
        if m and current:
            imports[current].add(m[1])
    assert set(imports) == {'msvcrt.dll', 'kernel32.dll'}, sorted(imports)
    crt = set(json.loads(profiles.MSVCRT_EXPORTS.read_text())['exports'])
    assert imports['msvcrt.dll'] <= crt, sorted(imports['msvcrt.dll'] - crt)
    k32 = {n.split('@')[0] for n in profiles.KERNEL32}
    assert imports['kernel32.dll'] <= k32, sorted(imports['kernel32.dll'] - k32)
    tzcnt = audit_pe(dll, folder / (name + '.map'))
    # The module carries softpipe and its own family only (profiles.FAMILY_*).
    functions = {f for _, _, f in text_functions(folder / (name + '.map'))[1]}
    # libdrm's units keep libdrm's meson flags (no -ffunction-sections): its
    # functions are the map's public symbols, not .text$ sections.
    functions |= set(re.findall(r'^\s*0001:[0-9a-f]{8}\s+_(\w+)\s', (folder / (name + '.map')).read_text(), re.M))
    assert 'softpipe_create_screen' in functions, name
    # fx-i915 round 7: ciukigl-i915.dll carries Mesa's driver_i915 and
    # libdrm 2.4.110 libdrm_intel (profile_libdrm_commands); no other module
    # does. fx-nv30 round 8: the same for nv30 and ciukigl-nv30.dll.
    # fx-r300 continuation 16: ciukigl-r300.dll carries Mesa's driver_r300,
    # the radeon winsys and libdrm_radeon's surface manager; no other does.
    for other, probe in (('svga', 'svga_screen_create'), ('i915', 'i915_screen_create'),
                         ('i915', 'drm_intel_bufmgr_gem_init'), ('i915', 'i915_drm_winsys_create'),
                         ('nv30', 'nv30_screen_create'), ('r300', 'r300_screen_create'),
                         ('r300', 'radeon_drm_winsys_create'), ('r300', 'r300_create_context'),
                         # fx-chromeh6 part 4: the Mesa 26.2.2 chrome9 driver on the 21.3.9 core
                         ('chrome9', 'chrome9_screen_create'), ('chrome9', 'chrome9_context_create')):
        assert (probe in functions) == (other == family), (name, probe)
    if family == 'r300':
        # libdrm 2.4.110 libdrm_radeon (its own meson flags: map symbols of
        # its objects): the winsys' surface manager (radeon_drm_winsys.c
        # radeon_surface_manager_new; r300 surfaces are its legacy path).
        symbols = (folder / (name + '.map')).read_text()
        for f in ('radeon_surface_manager_new', 'radeon_surface_init', 'radeon_surface_best'):
            assert re.search(r'\s_' + f + r'\s.*libdrm_radeon:', symbols), f'{name}: libdrm_radeon {f}'
    if family == 'nv30':
        # fx-nv30 round 8 (R4-G2, profiles.FAMILY_EXCLUDED_UNITS): no NV50+
        # pipe driver, shader compiler or VP3 decoder code; the winsys' two
        # NV50+ entry points are nouveau/nv30_module.c's.
        nv50plus = {f for f in functions if f.startswith(('nv50_', 'nvc0_', 'nv84_', 'nv98_', 'nouveau_vp3_', 'nv50_ir'))}
        assert nv50plus == {'nv50_screen_create', 'nvc0_screen_create'}, sorted(nv50plus)[:12]
        assert 'nouveau_drm_screen_create' in functions, name
        # libdrm_nouveau (its own meson flags: no -ffunction-sections, so its
        # functions are map symbols of its objects, not .text$ sections)
        symbols = (folder / (name + '.map')).read_text()
        for f in ('nouveau_device_new', 'nouveau_pushbuf_kick', 'nouveau_bo_map'):
            assert re.search(r'\s_' + f + r'\s.*libdrm_nouveau:', symbols), f'{name}: libdrm_nouveau {f}'
    sections = {s: size for s, (size, _) in pe_sections(dll).items()}
    image = int(re.search(r'SizeOfImage: (\d+)', headers)[1])
    MEASURE['pe' if family == 'softpipe' else 'pe_' + family] = {
        'dll_file_bytes': dll.stat().st_size, 'size_of_image': image, 'sections': sections,
        'imports': {d: len(v) for d, v in imports.items()}, 'tzcnt_as_bsf': tzcnt}
    print(f'PASS pe ({family}): {dll.name} i386 DLL (subsystem 4.0, base 0x6A000000), exports exactly the '
          f'{len(exports)} boundary names, imports {len(imports["msvcrt.dll"])} msvcrt.dll names (all in Wine '
          f'10.0 msvcrt.spec) and {len(imports["kernel32.dll"])} reviewed kernel32 names; i686/x87 only '
          f'({tzcnt} TZCNT encodings = BSF, XGETBV/FXSAVE only in util_cpu_detect_once); SizeOfImage {image}',
          flush=True)
    return dll


# ---- 4: boundary record layouts --------------------------------------------

RECORDS = ('cm_display', 'cm_cost', 'cm_device_status', 'ciuki_w32_render3d_args', 'ciuki_drm_info')


def layouts(target):
    probe = OUT / 'layout_probe.c'
    probe.write_text('#include "device.h"\n' + ''.join(
        f'char probe_{r}[sizeof(struct {r})];\n' for r in RECORDS))
    dump = output(['clang', *target, '-ffreestanding', '-nostdinc', '-isystem', profiles.resource_include(),
                   '-I', ROOT / 'sdk/mesa', '-I', ROOT / 'src/kernel/include', '-fsyntax-only',
                   '-Xclang', '-fdump-record-layouts-simple', probe])
    out = {}
    for block in dump.split('\nType: ')[1:]:
        name = block.split('\n', 1)[0].strip()
        # Size, alignment and every field offset (in bits); DataSize is an
        # Itanium-ABI-only line of the dump, not a layout difference.
        size = re.search(r'\bSize:(\d+)', block)
        align = re.search(r'\bAlignment:(\d+)', block)
        offsets = re.search(r'FieldOffsets: \[([^\]]*)\]', block)
        out[name] = (size and size[1], align and align[1], offsets and offsets[1])
    return out


def record_layouts():
    gnu = layouts(['--target=i686-pc-windows-gnu', '-mno-ms-bitfields'])
    msvc = layouts(['--target=i686-pc-windows-msvc'])
    for r in RECORDS:
        key = 'struct ' + r
        assert key in gnu and key in msvc, (r, sorted(gnu)[:10])
        assert gnu[key] == msvc[key], f'{r}: module {gnu[key]} != opengl32 {msvc[key]}'
    print(f'PASS layouts: {", ".join(RECORDS)} identical for the module (i686-pc-windows-gnu '
          f'-mno-ms-bitfields) and opengl32 (i686-pc-windows-msvc)', flush=True)


# ---- 5: Wine ---------------------------------------------------------------

def import_library(stem, dll, names):
    """An i386 import library for `dll` (llvm-dlltool, stdcall @n kept)."""
    definition = stem.with_suffix('.def')
    definition.write_text('LIBRARY ' + dll + '\nEXPORTS\n' + ''.join(' ' + n + '\n' for n in names))
    library = stem.with_suffix('.lib')
    run(['llvm-dlltool', '-m', 'i386', '-k', '-d', definition, '-l', library])
    return library


def wine_run(family='softpipe'):
    if os.environ.get('CIUKI_SKIP_H1') == '1':
        print(f'SKIP H1 Wine execution ({family}): CIUKI_SKIP_H1=1', flush=True)
        return
    wine = shutil.which('wine')
    if not wine or '--no-wine' in sys.argv:
        print('SKIP wine: no wine on this host' if not wine else 'SKIP wine: --no-wine', flush=True)
        return
    # fx-i915 round 7: a hardware family's module (its own PE folder,
    # pe_profile) is loaded by its own name and draws the softpipe frame it
    # also carries; the softpipe module keeps the round-4 names.
    dll = profiles.module_name(family) + '.dll'
    suffix = '' if family == 'softpipe' else '-' + family
    obj = OUT / f'wine-test{suffix}.obj'
    exe = OUT / f'gallium-wine-test{suffix}.exe'
    run(['clang', '--target=i686-pc-windows-msvc', '-O1', '-ffreestanding', '-fno-builtin', '-fno-stack-protector',
         '-mno-sse', '-nostdinc', '-isystem', profiles.resource_include(), '-Wall', '-Wextra', '-Werror',
         f'-DCIUKIGL_DLL="{dll}"', '-I', ROOT / 'sdk/mesa', '-c', ROOT / 'tests/host/gallium_pe_wine.c', '-o', obj])
    k32 = import_library(OUT / 'wtk32', 'kernel32.dll', ['LoadLibraryA@4', 'GetProcAddress@8', 'FreeLibrary@4',
                                                         'GetStdHandle@4', 'WriteFile@20', 'ExitProcess@4'])
    crt = import_library(OUT / 'wtcrt', 'msvcrt.dll', ['_heapwalk'])
    run(['lld-link', '/machine:x86', '/entry:entry@0', '/nodefaultlib', '/safeseh:no', '/subsystem:console,4.0',
         '/out:' + str(exe), obj, k32, crt])
    stage = OUT / f'wine-run{suffix}'
    stage.mkdir(exist_ok=True)
    shutil.copy2((PE if family == 'softpipe' else PE.with_name(PE.name + suffix)) / dll, stage)
    shutil.copy2(exe, stage)
    prefix = ROOT / 'build/host/wine-gallium-prefix'
    prefix.mkdir(parents=True, exist_ok=True)
    env = {k: v for k, v in os.environ.items() if k not in ('DISPLAY', 'WAYLAND_DISPLAY')}
    env.update(WINEPREFIX=str(prefix), WINEDEBUG='-all', WINEDLLOVERRIDES='mscoree,mshtml=')
    result = subprocess.run([wine, exe.name], cwd=stage, env=env, capture_output=True, text=True, timeout=300)
    lines = result.stdout.splitlines()
    print('\n'.join('  wine: ' + l for l in lines if l.startswith(('PASS', 'FAIL', 'HEAP', 'PIXEL'))), flush=True)
    assert result.returncode == 0, result.stdout[-2000:] + result.stderr[-2000:]
    assert sum(l.startswith('PASS') for l in lines) == 5, lines
    heap = {m[1]: int(m[2]) for l in lines for m in [re.match(r'HEAP (\S+) bytes=(\d+)', l)] if m}
    MEASURE['pe_wine_msvcrt_heap' + suffix.replace('-', '_')] = heap
    print(f'PASS wine: {dll} loaded by name, softpipe frame correct; msvcrt heap in use '
          f'after context creation {heap.get("after-context", 0) - heap.get("after-initialize", 0)} bytes',
          flush=True)


def wine_aligned():
    """fx-i915 round 8: posix_memalign of the PE profile (platform/
    pe_aligned.c, compiled with the module's PE flags) linked alone with a
    msvcrt.dll import library into a console program
    (tests/host/gallium_pe_aligned_wine.c) and run under Wine."""
    if os.environ.get('CIUKI_SKIP_H1') == '1':
        print('SKIP H1 Wine aligned execution: CIUKI_SKIP_H1=1', flush=True)
        return
    wine = shutil.which('wine')
    if not wine or '--no-wine' in sys.argv:
        print('SKIP wine aligned: no wine on this host' if not wine else 'SKIP wine aligned: --no-wine', flush=True)
        return
    unit = OUT / 'pe_aligned.obj'
    run(['clang', *profiles.target_flags('pe', 'c'), '-std=c11', '-Wall', '-Wextra', '-Werror', '-c',
         ROOT / 'sdk/gallium/platform/pe_aligned.c', '-o', unit])
    obj = OUT / 'wine-aligned.obj'
    run(['clang', '--target=i686-pc-windows-msvc', '-O1', '-ffreestanding', '-fno-builtin', '-fno-stack-protector',
         '-mno-sse', '-nostdinc', '-isystem', profiles.resource_include(), '-Wall', '-Wextra', '-Werror',
         '-c', ROOT / 'tests/host/gallium_pe_aligned_wine.c', '-o', obj])
    k32 = import_library(OUT / 'wak32', 'kernel32.dll', ['GetStdHandle@4', 'WriteFile@20', 'ExitProcess@4'])
    crt = import_library(OUT / 'wacrt', 'msvcrt.dll', ['malloc', 'free', 'realloc', 'memcpy', '_aligned_malloc',
                                                       '_aligned_free'])
    exe = OUT / 'gallium-aligned-test.exe'
    run(['lld-link', '-lldmingw', '/machine:x86', '/entry:entry@0', '/nodefaultlib', '/safeseh:no',
         '/subsystem:console,4.0', '/out:' + str(exe), obj, unit, k32, crt])
    stage = OUT / 'wine-aligned'
    stage.mkdir(exist_ok=True)
    shutil.copy2(exe, stage)
    prefix = ROOT / 'build/host/wine-gallium-prefix'
    prefix.mkdir(parents=True, exist_ok=True)
    env = {k: v for k, v in os.environ.items() if k not in ('DISPLAY', 'WAYLAND_DISPLAY')}
    env.update(WINEPREFIX=str(prefix), WINEDEBUG='-all', WINEDLLOVERRIDES='mscoree,mshtml=')
    result = subprocess.run([wine, exe.name], cwd=stage, env=env, capture_output=True, text=True, timeout=300)
    lines = result.stdout.splitlines()
    print('\n'.join('  wine: ' + l for l in lines if l.startswith(('PASS', 'FAIL'))), flush=True)
    assert result.returncode == 0 and 'PASS posix_memalign' in lines, result.stdout[-2000:] + result.stderr[-2000:]
    print('PASS wine aligned: posix_memalign of the PE profile (4096-byte page, 16..8192-byte alignments, free, '
          'realloc, EINVAL) over Wine msvcrt.dll', flush=True)


# ---- 6: module selection ---------------------------------------------------

def module_selection():
    host = gallium.build(HOST, sanitize=False, jobs=JOBS)
    sources = [ROOT / 'tests/host/gallium_module_select_test.c', ROOT / 'sdk/win32/opengl32/module.c']
    # The WGL host tests' flags (tests/host/test_mesa_wgl.py): TinyGL's
    # headers in internal.h define static helpers this unit does not call.
    common = ['-std=c17', '-g', '-Wall', '-Wextra', '-Werror', '-Wno-unused-function', '-DW32_HOST_MODEL',
              '-DCIUKI_MESA_HOST', '-I', ROOT, '-I', ROOT / 'src/kernel/include', '-I', ROOT / 'sdk/win32/include',
              '-I', ROOT / 'sdk/libgl/vendor/include']
    checked = OUT / 'gallium_module_select_test'
    run(['clang', *common, '-O1', '-fsanitize=address,undefined', '-fno-sanitize-recover=all', *sources, '-ldl',
         '-o', checked])
    plain = OUT / 'gallium_module_select_measure'
    run(['clang', *common, '-O2', *sources, '-ldl', '-o', plain])
    env = dict(os.environ, ASAN_OPTIONS='detect_leaks=0')
    env.pop('GALLIUM_DRIVER', None)
    for scenario in ('classic', 'gallium', 'riva128', 's3v', 'no-flipped', 'no-resize', 'missing', 'absent', 'option-softpipe',
                     'option-other', 'option-short', 'option-unset'):
        print(output([checked, scenario], env=env).strip(), flush=True)
    print(output([checked, 'real', host], env=env).strip(), flush=True)
    stages = {}
    for line in output([plain, 'measure', host], env=env).splitlines():
        m = re.match(r'MEASURE stage=(\S+) heap_bytes=(\d+) resident_bytes=(\d+)', line)
        if m:
            stages[m[1]] = {'heap_bytes': int(m[2]), 'resident_bytes': int(m[3])}
            print('  ' + line, flush=True)
    assert set(stages) == {'start', 'loaded', 'framebuffer', 'context', 'frame', 'destroyed'}, stages
    MEASURE['host_twin_softpipe_640x480'] = stages
    ctx = stages['context']['heap_bytes'] - stages['framebuffer']['heap_bytes']
    rss = stages['frame']['resident_bytes'] - stages['framebuffer']['resident_bytes']
    print(f'PASS module selection: 13 scenarios (owner decision 2026-11-25: softpipe has no RAM floor); host twin softpipe context heap {ctx} bytes, resident growth '
          f'through one 640x480 frame {rss} bytes', flush=True)


# ---- 7: platform units ------------------------------------------------------

def platform_units():
    """pe_libc.c (renamed to cg_* so the host C library stays the
    reference) for i386 and under ASan/UBSan; the C++ subset with its
    runtime and no C++ library, plain and under UBSan (ASan's C++ runtime
    needs libstdc++)."""
    skip_h1 = os.environ.get('CIUKI_SKIP_H1') == '1' or os.environ.get('CIUKI_SKIP_I386') == '1'
    renames = [f'-D{a}=cg_{b}' for a, b in (('strtok_r', 'strtok_r'), ('strndup', 'strndup'), ('qsort_r', 'qsort_r'),
               ('__udivmoddi4', 'udivmoddi4'), ('__udivdi3', 'udivdi3'), ('__umoddi3', 'umoddi3'),
               ('__divdi3', 'divdi3'), ('__moddi3', 'moddi3'))]
    sources = [ROOT / 'tests/host/gallium_pe_libc_test.c', ROOT / 'sdk/gallium/platform/pe_libc.c']
    common = ['-std=c11', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-D_GNU_SOURCE', *renames]
    for name, extra in (('gallium_pe_libc_test32', ['-m32']),
                        ('gallium_pe_libc_test', ['-fsanitize=address,undefined', '-fno-sanitize-recover=all'])):
        run(['clang', *common, *extra, *sources, '-o', OUT / name])
        if skip_h1 and '-m32' in extra:
            print(f'SKIP H1 execution ({name}): CIUKI_SKIP_H1=1', flush=True)
        else:
            out = output([OUT / name])
            assert out.count('PASS') == 4, out
    # pe_math.c as the PE profile compiles it (i386 pentiumpro, x87, no SSE,
    # -fno-builtin), renamed to cg_*, against glibc's libm.
    names = ('trunc truncf round roundf lroundf llround rintf lrint lrintf llrint llrintf rint fmax fmin fmaxf fminf '
             'log2 log2f exp2f fmaf fma _dclass _fdclass _dsign _fdsign _copysignf').split()
    math_obj = OUT / 'pe_math32.o'
    run(['clang', '-m32', '-march=pentiumpro', '-mno-sse', '-mno-sse2', '-mno-mmx', '-O2', '-fno-builtin', '-Wall',
         '-Wextra', '-Werror', *[f'-D{n}=cg_{n}' for n in names], '-c', ROOT / 'sdk/gallium/platform/pe_math.c',
         '-o', math_obj])
    run(['clang', '-m32', '-std=c11', '-O1', '-g', '-Wall', '-Wextra', '-Werror', ROOT / 'tests/host/gallium_pe_math_test.c',
         math_obj, '-lm', '-o', OUT / 'gallium_pe_math_test32'])
    for precision in ('pc53', 'pc64'):
        if skip_h1:
            print(f'SKIP H1 x87 execution ({precision}): CIUKI_SKIP_H1=1', flush=True)
        else:
            assert 'PASS' in output([OUT / 'gallium_pe_math_test32', precision])
    cxx = ['clang++', '-std=c++14', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-nostdinc++', '-isystem',
           ROOT / 'sdk/gallium/compat/cxx', '-fno-exceptions', '-fno-rtti', '-fno-threadsafe-statics', '-nostdlib++',
           '-DCIUKI_GALLIUM_PE=1', ROOT / 'tests/host/gallium_cxx_subset_test.cpp', ROOT / 'sdk/gallium/platform/cxx_runtime.cpp']
    for name, extra in (('gallium_cxx_subset_test', []),
                        ('gallium_cxx_subset_test_ubsan', ['-fsanitize=undefined', '-fno-sanitize=vptr,function',
                                                           '-fno-sanitize-recover=all'])):
        run([*cxx, *extra, '-o', OUT / name])
        assert output([OUT / name]) == 'CXX    7 -3 2.5 text\n'
    print(('PASS platform units: native ASan/UBSan libc; i386/x87 compiled, execution skipped; '
           'C++ subset + runtime (plain and UBSan)' if skip_h1 else
          'PASS platform units: pe_libc.c (i386 and ASan/UBSan: 64-bit division, strtok_r, strndup, qsort_r); '
          'pe_math.c (i386 x87 against glibc libm); '
          'C++ subset + cxx_runtime.cpp without a C++ library (plain and UBSan)'), flush=True)


def main():
    OUT.mkdir(parents=True, exist_ok=True)
    # fx-i915 round 7: --pe-family NAME builds and audits one family's PE
    # module only (the focused run of a family lane); the default runs every
    # step below.
    if '--pe-family' in sys.argv:
        family = sys.argv[sys.argv.index('--pe-family') + 1]
        assert family in profiles.MODULE_FAMILIES, family
        pe_profile(family)
        wine_run(family)
        if family == 'i915':
            wine_aligned()                       # round 8: libdrm_intel's posix_memalign
        print('MEASURE ' + json.dumps(MEASURE, sort_keys=True), flush=True)
        print(f'PASS test_gallium_profiles (pe {family} only)', flush=True)
        return
    native_profile()
    pe_profile()
    pe_profile('svga')
    pe_profile('i915')
    pe_profile('nv30')
    pe_profile('r300')
    pe_profile('chrome9')                    # fx-chromeh6 part 4
    record_layouts()
    wine_run()
    wine_run('i915')
    wine_aligned()
    module_selection()
    platform_units()
    (OUT / 'measurements.json').write_text(json.dumps(MEASURE, indent=1, sort_keys=True) + '\n')
    print('MEASURE ' + json.dumps(MEASURE, sort_keys=True), flush=True)
    print('PASS test_gallium_profiles', flush=True)


if __name__ == '__main__':
    main()
