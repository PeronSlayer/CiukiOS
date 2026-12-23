#!/usr/bin/env python3
"""fx-chromeh6 part 2: the whole VIA Chrome9 HD DRM module of
rxrbln/via-chrome9 f27a5925 (src/kernel/drivers/video/unichrome/chrome9) as
a whole module of the shared Linux DRM layer, booted as the actual VX900
function 1106:7122 against the independent register model of
tests/host/chrome9_vx900_model.h (chrome9_port_test.c), one scenario per
process: command ring prime/append/wrap and PID10 STOP, FE33 markers with
their actual IDs and slots, CR/DP/foreign interrupts and their
acknowledgement, SR6F GART flush paths, job hang -> quarantine -> retained
module and backing, owner lease revocation, sysfs quiesce, module
parameters.

Also checks: that the module parameter table of device.c is every
module_param_named of the twelve upstream units in Makefile order; that the
four listed upstream patches apply exactly (--fuzz=0) to the pristine
import and are recorded in PATCHES.md; that the i686 module object
(scripts/build_kernel.py flags, frame limit included) linked against the
layer object exports only chrome9_port_*, needs nothing but the layer's
names and the kernel's libc/stack-protector/64-bit-division helpers, and
contains no FPU/SIMD instruction.

Default ASan+UBSan with leak detection; --ubsan for UBSan only; --m32 for
the 32-bit (ILP32, i686-like) host build. At most two parallel compiles
(CHROME9_JOBS, default 2). Host evidence only: no QEMU, no VX900."""
from pathlib import Path
import contextlib
import io
import runpy
import importlib.util
import os
import re
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

ROOT = Path(__file__).resolve().parents[2]
PORT = ROOT / 'src/kernel/drivers/video/unichrome/chrome9'
LAYER = ROOT / 'src/kernel/drivers/video/linuxdrm'
UPSTREAM = ROOT / 'third_party/via-chrome9-f27a5925'
CHROME9 = UPSTREAM / 'linux/drivers/gpu/drm/chrome9'
JOBS = min(2, int(os.environ.get('CHROME9_JOBS', '2')))
SCENARIOS = ('params', 'disabled', 'scaffold', 'engine', 'wrap', 'async', 'polled', 'foreign', 'dp', 'hang',
             'prime-hang', 'lease', 'flush-retry', 'flush-traffic', 'flush-stuck', 'quiesce', 'snoop', 'noflush', 'kms',
             'iga1', 'cursor', 'hdmi')
KERNEL_LIBC = {'memcpy', 'memset', 'memmove', 'memcmp', 'strlen', 'strcmp', 'strncmp', '__stack_chk_fail',
               '__stack_chk_guard', '__udivdi3', '__umoddi3', '__divdi3', '__moddi3'}


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


def run(cmd, **kw):
    return subprocess.run([str(c) for c in cmd], check=True, **kw)


def check_params():
    recipe = load('chrome9_port', PORT / 'build.py')
    names = []
    for unit in recipe.CHROME9_UNITS:
        text = (CHROME9 / unit).read_text()
        names += re.findall(r'module_param_named\(\s*(\w+)\s*,', text)
    table = re.search(r'#define CHROME9_PARAMS\(X\)(.*?)\n#define', (PORT / 'device.c').read_text(), re.S).group(1)
    listed = re.findall(r'X\((\w+)\)', table)
    assert listed == names, f'device.c CHROME9_PARAMS differs: missing {sorted(set(names) - set(listed))} ' \
                            f'extra {sorted(set(listed) - set(names))}'
    print(f'module parameters: device.c lists all {len(names)} module_param_named of the twelve units in '
          'Makefile order PASS', flush=True)


def check_patches():
    recipe = load('chrome9_port', PORT / 'build.py')
    record = (UPSTREAM / 'PATCHES.md').read_text()
    for unit, patches in recipe.PATCHES.items():
        out = recipe.patched(unit)
        for patch in patches:
            assert patch in record, f'{patch} not recorded in PATCHES.md'
            assert (PORT / 'patches' / patch).is_file()
        assert out.is_file() and out.read_bytes() != (CHROME9 / unit).read_bytes()
    print(f'upstream patches: {sum(len(p) for p in recipe.PATCHES.values())} apply with --fuzz=0 to the pristine '
          'import and are recorded in PATCHES.md PASS', flush=True)


def check_sources():
    """The pristine import (tests/host/chrome9_build.py integrity: every
    file of UPSTREAM.json by size, SHA-256 and git blob, now including the
    research notes the model cites) and the support tree the recipe
    compiles (third_party/linux-chrome9-support/UPSTREAM.json)."""
    import hashlib
    import json
    manifest = load('chrome9_build', ROOT / 'tests/host/chrome9_build.py').integrity()
    notes = [f['path'] for f in manifest['files'] if f['path'].startswith('docs/research/')]
    model = (ROOT / 'tests/host/chrome9_vx900_model.h').read_text()
    for note in notes:
        assert Path(note).name in model, f'{note} imported but not cited by the model'
    support = ROOT / 'third_party/linux-chrome9-support'
    record = json.loads((support / 'UPSTREAM.json').read_text())
    listed = set()
    for item in record['files']:
        data = (support / item['path']).read_bytes()
        assert len(data) == item['bytes'], item['path']
        assert hashlib.sha256(data).hexdigest() == item['sha256'], item['path']
        assert hashlib.sha1(b'blob %d\0' % len(data) + data).hexdigest() == item['git_blob'], item['path']
        listed.add(item['path'])
    present = {f.relative_to(support).as_posix() for f in support.rglob('*') if f.is_file()} - {
        'UPSTREAM.json', 'SHA256SUMS', 'README.md'}
    assert present == listed, f'support tree files not recorded: {sorted(present ^ listed)}'
    recipe = load('chrome9_port', PORT / 'build.py')
    for unit in recipe.HELPER_UNITS:
        assert Path(unit).relative_to(support).as_posix() in listed, unit
    print(f'sources: {len(manifest["files"])} upstream files ({len(notes)} research notes) and {len(listed)} '
          'support files match their records PASS', flush=True)


def upstream_san(source):
    """Linux units run without UBSan's alignment and shift-base checks (as
    tests/host/test_vmwgfx_port.py: x86 Linux builds them without
    UBSAN_ALIGNMENT and GNU C defines left shifts into the sign bit); the
    glue keeps both."""
    if Path(source).parent in (PORT, LAYER):
        return []
    return ['-fno-sanitize=alignment', '-fno-sanitize=shift-base']


def kernel_object():
    """The production stage (scripts/build_kernel.py stage_chrome9: kernel
    CFLAGS, combine against the layer library, exports/imports/large
    statics/FPU checks) on a layer library compiled here with the kernel
    flags, then this test's own import audit of the result."""
    recipe = load('chrome9_port', PORT / 'build.py')
    layer = recipe.layer()
    combine = load('linuxdrm_combine', ROOT / 'scripts/linuxdrm_combine.py')
    bk = runpy.run_path(str(ROOT / 'scripts/build_kernel.py'))
    kflags = bk['CFLAGS']
    out = ROOT / 'build/host/chrome9-port-i686'
    out.mkdir(parents=True, exist_ok=True)

    def compile_unit(c):
        o = out / ('ldrm_' + layer.unit_name(c) + '.o')
        run(['clang', *kflags, *layer.flags(c), *layer.includes(), '-c', c, '-o', o])
        return o
    with ThreadPoolExecutor(JOBS) as pool:
        layer_objs = list(pool.map(compile_unit, layer.sources()))
    lib = layer.combine(lambda cmd: run(cmd), layer_objs, out / 'linuxdrm.o')
    symbols = combine.library_symbols(lib)
    with contextlib.redirect_stdout(io.StringIO()) as commands:
        staged = bk['stage_chrome9'](out / 'stage', (lib, symbols))
    summary = [line for line in commands.getvalue().splitlines() if line.startswith('[build-kernel]')]
    combined = staged['module']
    exported = combine.defined_globals(combined)
    undefined = combine.undefined(combined)
    assert exported == staged['exported'] and all(n.startswith('chrome9_port_') for n in exported), exported
    layer_refs = [n for n in undefined if n.startswith('linuxdrm_')]
    other = sorted(set(undefined) - set(layer_refs))
    assert set(other) <= KERNEL_LIBC, sorted(set(other) - KERNEL_LIBC)
    seam = sorted(n for n in layer_refs if not n.startswith('linuxdrm__'))
    assert set(seam) <= set(combine.defined_globals(lib)), seam
    renamed = [n for n in layer_refs if n.startswith('linuxdrm__')]
    assert all(n[len('linuxdrm__'):] in set(symbols) for n in renamed)
    dis = subprocess.run(['llvm-objdump', '-d', str(combined)], capture_output=True, text=True, check=True).stdout
    assert not re.search(r'%xmm\d|\t(?:fld|fst|fstp|fadd|fmul|fdiv)\w*\s', dis), 'FPU/SIMD in the module object'
    print(*summary, sep='\n')
    print(f'i686 objects: layer {len(layer_objs)} units, module {len(staged["objects"])} units through '
          f'build_kernel.stage_chrome9 (kernel flags, frame limit); module exports {len(exported)} chrome9_port_* '
          f'symbols, uses {len(renamed)} layer names and the seam {seam}, otherwise only {other}; no FPU/SIMD PASS',
          flush=True)


def kernel_side(san, out, m32=False):
    recipe = load('chrome9_port', PORT / 'build.py')
    layer = recipe.layer()
    combine = load('linuxdrm_combine', ROOT / 'scripts/linuxdrm_combine.py')
    out.mkdir(parents=True, exist_ok=True)
    common = ['-O1', '-g', '-fsanitize=' + san, '-fno-sanitize-recover=undefined', '-fno-omit-frame-pointer']
    if m32:
        common = ['-m32', '-march=pentiumpro', *common]
    if 'address' in san:
        common += ['-mllvm', '-asan-globals-live-support=0']
    linux_side = ['-ffreestanding', '-fno-builtin', '-Wall', '-Werror', '-Wno-unused-parameter',
                  '-DCIUKI_CHROME9_HOST_TEST']

    def compile_with(rec, prefix):
        def compile_unit(c):
            o = out / (prefix + rec.unit_name(c) + '.o')
            run(['clang', *common, *linux_side, *rec.flags(c), *upstream_san(c), *rec.includes(), '-c', c, '-o', o])
            return o
        return compile_unit
    with ThreadPoolExecutor(JOBS) as pool:
        layer_objs = list(pool.map(compile_with(layer, 'ldrm_'), layer.sources()))
        objs = list(pool.map(compile_with(recipe, 'c9_'), recipe.sources()))
    linker = ('ld.lld', '-m', 'elf_i386' if m32 else 'elf_x86_64')
    lib = out / 'linuxdrm.o'
    combine.combine_library(lambda cmd: run(cmd), layer_objs, lib, layer.SEAM, linker)
    symbols = combine.library_symbols(lib)
    module = recipe.combine(lambda cmd: run(cmd), objs, out / 'chrome9_port.o', symbols, linker)
    return module, lib, common


def host_build(san, out, m32=False):
    module, lib, common = kernel_side(san, out, m32)
    harness = out / 'chrome9_port_test.o'
    run(['clang', *common, '-std=gnu11', '-Wall', '-Wextra', '-Werror', '-DCIUKI_CHROME9_HOST_TEST',
         '-I', PORT, '-I', ROOT / 'tests/host', '-I', UPSTREAM / 'linux/include/uapi/drm',
         '-I', ROOT / 'third_party/linux-drm-6.1.100/include/uapi/drm',
         '-c', ROOT / 'tests/host/chrome9_port_test.c', '-o', harness])
    binary = out / 'chrome9_port_test'
    link = [f for f in common if f not in ('-mllvm', '-asan-globals-live-support=0')]
    run(['clang', *link, str(harness), str(module), str(lib), '-pthread', '-ldl', '-o', binary])
    return binary


def main():
    ubsan = '--ubsan' in sys.argv
    m32 = '--m32' in sys.argv
    san = 'undefined' if ubsan else 'address,undefined'
    out = ROOT / 'build/host' / ('chrome9-port-' + ('m32-' if m32 else '') + ('ubsan' if ubsan else 'sanitize'))
    only = [a for a in sys.argv[1:] if not a.startswith('-')]
    check_sources()
    check_params()
    check_patches()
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
    print(f'PASS chrome9 port ({san}{", 32-bit" if m32 else ""}): '
          f'{len(only) if only else len(SCENARIOS)} scenarios', flush=True)


if __name__ == '__main__':
    main()
