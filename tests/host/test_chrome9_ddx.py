#!/usr/bin/env python3
"""fx-chromeh6 part 3 (decision D2): the X.Org modesetting DDX
(xf86-video-modesetting 0.9.0, third_party/xf86-video-modesetting-0.9.0,
whole and unchanged) on the unified xddx server as Chrome9's presentation,
over the whole Chrome9 module's fixed_iga1 KMS.

Checks:
  sources  every imported release file against SHA256SUMS, the release
           archive's SHA-256 in UPSTREAM.json, the recipe's units equal to
           src/Makefile.am's, the excluded generated autotools files listed;
  i686     the production stage (scripts/build_kernel.py module_port_object,
           kernel flags and frame limit, the one X server imported): the
           port object exports only chrome9_ddx_*, imports only the server's
           names, the layer's DDX entry points and chrome9_port_device, and
           holds no FPU/SIMD instruction;
  host     the DDX composition (release units, libdrm KMS wrappers, glue and
           the one server) compiled for the host and linked as one object
           whose only global names are chrome9_ddx_*, with the whole Chrome9
           module, the layer and the VX900 register model
           (tests/host/chrome9_ddx_test.c): scenarios dvi, clone, cursor.

Default ASan+UBSan with leak detection; --ubsan for UBSan only; --m32 for
the 32-bit (ILP32) host build. At most two parallel compiles. Host evidence
only: no QEMU, no VX900."""
from pathlib import Path
import contextlib
import hashlib
import io
import json
import os
import re
import runpy
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

ROOT = Path(__file__).resolve().parents[2]
HOST = ROOT / 'tests/host'
sys.path.insert(0, str(HOST))
PORT_TEST = runpy.run_path(str(HOST / 'test_chrome9_port.py'))
RECIPE_PATH = 'drivers/video/unichrome/msddx/build.py'
RECIPE = runpy.run_path(str(ROOT / 'src/kernel' / RECIPE_PATH))
DDX = RECIPE['DDX']
MSDDX = ROOT / 'src/kernel/drivers/video/unichrome/msddx'
JOBS = min(2, int(os.environ.get('CHROME9_JOBS', '2')))
SCENARIOS = ('dvi', 'clone', 'cursor')
KERNEL_LIBC = PORT_TEST['KERNEL_LIBC']
ARCHIVE_SHA256 = '90cf085573203dfadd48ea69bd694c4d04ccbe088b6855e9c85c34bb8a95d75c'


def run(cmd, **kw):
    return subprocess.run([str(c) for c in cmd], check=True, **kw)


def nm(path, *options):
    return subprocess.run(['llvm-nm', *options, str(path)], capture_output=True, text=True, check=True).stdout.splitlines()


def check_sources():
    record = json.loads((DDX / 'UPSTREAM.json').read_text())
    assert record['archive_sha256'] == ARCHIVE_SHA256
    listed = []
    for line in (DDX / 'SHA256SUMS').read_text().splitlines():
        digest, name = line.split(None, 1)
        assert hashlib.sha256((DDX / name).read_bytes()).hexdigest() == digest, name
        listed.append(name)
    assert sorted(listed) == sorted(record['paths']), (listed, record['paths'])
    excluded = record['excluded_generated']
    assert not set(excluded) & set(listed)
    makefile = (DDX / 'src/Makefile.am').read_text().split('modesetting_drv_la_SOURCES =', 1)[1]
    units = tuple(re.findall(r'\b[\w-]+\.c\b', makefile))
    assert units == RECIPE['UPSTREAM'], units
    assert {p.name for p in (DDX / 'src').glob('*.c')} == set(units)
    patches = (DDX / 'PATCHES.md').read_text()
    for wrapper in ('native_driver.c', 'native_drmmode.c', 'libdrm_mode.c', 'config.h', 'native_libc.h'):
        assert (DDX / 'ciuki' / wrapper).is_file() and wrapper in patches, wrapper
    print(f'sources: {len(listed)} release files equal to SHA256SUMS (archive {ARCHIVE_SHA256[:16]}...), '
          f'{len(excluded)} generated autotools files listed as excluded, units {units} = src/Makefile.am, '
          'every wrapper recorded in PATCHES.md PASS', flush=True)


EXPORTED = {'chrome9_ddx_' + n for n in (
    'cursor_capable', 'cursor_image', 'cursor_move', 'cursor_show', 'destroy', 'dispatch', 'drm_ops', 'enter',
    'fault', 'leave', 'open', 'start', 'surface', 'sync')}


def kernel_object():
    bk = runpy.run_path(str(ROOT / 'scripts/build_kernel.py'))
    out = ROOT / 'build/host/chrome9-ddx-i686'
    out.mkdir(parents=True, exist_ok=True)
    with contextlib.redirect_stdout(io.StringIO()):
        port = bk['module_port_object'](RECIPE_PATH, out, server_dir=out)
    exported = sorted(f[2] for f in (line.split() for line in nm(port, '--defined-only', '-g')) if len(f) == 3)
    # The port's entry points (msddx/ms_port.h) and the provider record
    # (msddx/drm_chrome9.h); every other name stays local to the module.
    assert set(exported) == EXPORTED, sorted(set(exported) ^ EXPORTED)
    undefined = {line.split()[-1] for line in nm(port, '-u') if line.strip()}
    server = set()
    xddx = RECIPE['XDDX']
    for o in bk['xddx_server_objects'](out):
        server |= {f[2] for f in (line.split() for line in nm(o, '--defined-only', '-g')) if len(f) == 3}
    layer = {n for n in undefined if n.startswith('linuxdrm_')}
    module = {n for n in undefined if n.startswith('chrome9_port_')}
    rest = undefined - server - layer - module
    assert layer <= set(RECIPE['ALLOWED_UNDEFINED']), layer
    assert module == set(RECIPE['MODULE_IMPORTS']), module
    assert rest <= set(xddx['ALLOWED_UNDEFINED']), sorted(rest)
    dis = subprocess.run(['llvm-objdump', '-d', '--no-show-raw-insn', str(port)], capture_output=True, text=True,
                         check=True).stdout
    assert bk['audit_disassembly'](dis, {}) == [], 'FPU/SIMD in the DDX port object'
    print(f'i686: module_port_object({RECIPE_PATH}) with kernel flags: exports {len(exported)} chrome9_ddx_* names '
          f'({", ".join(exported)}), imports {len(undefined & server)} server names, the layer {sorted(layer)}, '
          f'the module {sorted(module)}, otherwise {sorted(rest)}; no FPU/SIMD PASS', flush=True)


def ddx_object(out, common):
    """The DDX composition for the host: one object, chrome9_ddx_* global."""
    xddx = RECIPE['XDDX']
    server_sources = set(xddx['server_sources']())
    sources = RECIPE['sources']()
    folder = out / 'ddx'
    folder.mkdir(parents=True, exist_ok=True)
    # The 32-bit host build with large-file support, as libdrm's meson
    # build and Xorg's AC_SYS_LARGEFILE compile (libdrm_macros.h asserts a
    # 64-bit off_t); the kernel profile's own libc has a 64-bit off_t.
    lfs = ['-D_FILE_OFFSET_BITS=64'] if '-m32' in common else []

    def build(item):
        index, source = item
        obj = folder / f'{index:03d}-{source.stem}.o'
        is_server = source in server_sources
        upstream = bool({'gen', 'upstream', 'xorg-server-headers', 'libdrm-2.4.110', 'newlib-xddx-math'} &
                        set(source.parts))
        exempt = ['-fno-sanitize=undefined'] if upstream and source.name not in (
            'native_regions.c', 'native_region16.c', 'native_xvclip.c') else []
        flags = xddx['server_flags'](32768) if is_server else RECIPE['flags'](32768)
        includes = xddx['server_includes'](False) if is_server else RECIPE['includes'](False)
        result = subprocess.run([str(a) for a in ['clang', *common, *lfs, *exempt, '-ffp-contract=off', *flags, *includes,
                                                  '-c', source, '-o', obj]], capture_output=True, text=True)
        if result.returncode:
            sys.stderr.write(result.stderr[-6000:])
            raise subprocess.CalledProcessError(result.returncode, str(source))
        return obj
    with ThreadPoolExecutor(JOBS) as pool:
        objects = list(pool.map(build, enumerate(sources)))
    definitions = {}
    for source, obj in zip(sources, objects):
        for line in nm(obj, '-g', '--defined-only'):
            f = line.split()
            if len(f) != 3 or f[1].upper() in {'W', 'V', 'C'} or f[2].startswith('__asan_'):
                continue
            assert f[2] not in definitions, (f[2], definitions.get(f[2]), str(source))
            definitions[f[2]] = str(source)
    # fx-chromeh6 part 4 item 3: the owner's log service takes "%s" and a
    # finished line; drmMsg (xddx drm.c) would hand it libdrm's raw format
    raw = [str(s) for s, o in zip(sources, objects) if any(l.split()[-1] == 'drmMsg' for l in nm(o, '-u'))]
    assert not raw, ('drmMsg referenced', raw)
    whole = folder / 'ddx.whole.o'
    combined = out / 'chrome9_ddx.o'
    run(['ld.lld', '-m', 'elf_i386' if '-m32' in common else 'elf_x86_64', '-r', '-o', whole, *objects])
    run(['llvm-objcopy', '--wildcard', '--keep-global-symbol=chrome9_ddx_*', whole, combined])
    whole.unlink()
    exported = sorted(f[2] for f in (line.split() for line in nm(combined, '-g', '--defined-only'))
                      if len(f) == 3 and not f[2].startswith('__'))
    assert all(n.startswith('chrome9_ddx_') for n in exported), exported
    print(f'host DDX composition: {len(objects)} objects, no duplicate strong definitions, globals {exported}',
          flush=True)
    return combined


def host_build(san, out, m32=False):
    module, lib, common = PORT_TEST['kernel_side'](san, out, m32)
    ddx = ddx_object(out, common)
    harness = out / 'chrome9_ddx_test.o'
    port = ROOT / 'src/kernel/drivers/video/unichrome/chrome9'
    upstream = ROOT / 'third_party/via-chrome9-f27a5925'
    run(['clang', *common, '-std=gnu11', '-Wall', '-Wextra', '-Werror', '-DCIUKI_CHROME9_HOST_TEST',
         '-I', port, '-I', HOST, '-I', MSDDX, '-I', upstream / 'linux/include/uapi/drm',
         '-I', ROOT / 'third_party/linux-drm-6.1.100/include/uapi/drm',
         '-c', HOST / 'chrome9_ddx_test.c', '-o', harness])
    binary = out / 'chrome9_ddx_test'
    link = [f for f in common if f not in ('-mllvm', '-asan-globals-live-support=0')]
    run(['clang', *link, harness, ddx, module, lib, '-pthread', '-ldl', '-lm', '-o', binary])
    return binary


def main():
    ubsan = '--ubsan' in sys.argv
    m32 = '--m32' in sys.argv
    san = 'undefined' if ubsan else 'address,undefined'
    out = ROOT / 'build/host' / ('chrome9-ddx-' + ('m32-' if m32 else '') + ('ubsan' if ubsan else 'sanitize'))
    only = [a for a in sys.argv[1:] if not a.startswith('-')]
    check_sources()
    if not ubsan and not m32 and not only:
        kernel_object()
    binary = host_build(san, out, m32)
    env = dict(os.environ, ASAN_OPTIONS='detect_leaks=1', UBSAN_OPTIONS='print_stacktrace=1:halt_on_error=1')
    for scenario in SCENARIOS:
        if only and scenario not in only:
            continue
        result = subprocess.run([str(binary), scenario], capture_output=True, text=True, env=env, timeout=600)
        sys.stdout.write(result.stdout[-20000:])
        if result.returncode:
            sys.stdout.write(result.stderr[-20000:])
            raise SystemExit(f'scenario {scenario}: exit {result.returncode}')
    print(f'PASS chrome9 modesetting DDX ({san}{", 32-bit" if m32 else ""}): '
          f'{len(only) if only else len(SCENARIOS)} scenarios', flush=True)


if __name__ == '__main__':
    main()
