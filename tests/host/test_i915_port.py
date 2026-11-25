#!/usr/bin/env python3
"""fx-i915 rounds 1-2: the Linux v6.1.100 i915 port (src/kernel/drivers/video/intel2d/i915)
built for the host from the unmodified upstream units and the CiukiOS glue,
run on the gen2/gen3 command-streamer model of tests/host/i915_port_test.c.
Also verifies the vendored upstream bytes against their recorded hashes and
the pinned archive, and that the i686 kernel object (scripts/build_kernel.py
flags) exports only i915_port_* and needs only the kernel's string routines.
Default ASan/UBSan with leak detection; --ubsan for the UBSan-only tier.
--mesa adds round 2's end to end: Mesa 7.11.2 i915 (i830) and libdrm 2.4.33
through the intel2d owner's DRM driver (intel2d/i915_drm.c) into the port.
--no-kernel skips the i686 compile (a quicker host iteration)."""
from pathlib import Path
import hashlib
import importlib.util
import json
import os
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
ENV = dict(os.environ, ASAN_OPTIONS='detect_leaks=1')
PORT = ROOT / 'src/kernel/drivers/video/intel2d/i915'
LINUX = ROOT / 'third_party/linux-i915-6.1.100'
ARCHIVE_SHA256 = 'b9aa6ec1a00f234d6c6f2d428fbb0a6bf459606c259263df978f86685b65a8b9'


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


def check_hashes():
    up = json.loads((LINUX / 'UPSTREAM.json').read_text())
    assert up['archive_sha256'] == ARCHIVE_SHA256, up['archive_sha256']
    assert up['changes'] == {}, up['changes']
    count = 0
    recorded = {}
    for line in filter(None, (LINUX / 'SHA256SUMS').read_text().split('\n')):
        digest, name = line.split()
        assert hashlib.sha256((LINUX / name).read_bytes()).hexdigest() == digest, name
        assert up['files'][name] == digest, name
        recorded[name] = digest
        count += 1
    assert set(recorded) == set(up['files']), sorted(set(up['files']) ^ set(recorded))
    vendored = {str(p.relative_to(LINUX)) for p in LINUX.rglob('*') if p.is_file()}
    assert vendored - set(recorded) == {'SHA256SUMS', 'UPSTREAM.json', 'NOTICE.txt', 'PATCHES.md', 'README.md'}, \
        sorted(vendored - set(recorded))
    recipe = load('i915_port', PORT / 'build.py')
    for unit in recipe.upstream():
        assert str(unit.relative_to(LINUX)) in recorded, unit
    print(f'linux-i915-6.1.100: {count} vendored files match their recorded hashes and archive '
          f'{ARCHIVE_SHA256[:12]} (no upstream change) PASS', flush=True)
    # The client side imported in round 1 (built from P3 on): Mesa 7.11.2
    # i915/intel and libdrm 2.4.33 libdrm_intel.
    mesa = ROOT / 'third_party/mesa-7.11.2'
    pins = json.loads((mesa / 'UPSTREAM.json').read_text())['files']
    n = 0
    for line in filter(None, (mesa / 'I915-SHA256SUMS').read_text().split('\n')):
        digest, name = line.split()
        assert hashlib.sha256((mesa / name).read_bytes()).hexdigest() == digest == pins[name], name
        n += 1
    assert n == 71 and (mesa / 'src/mesa/drivers/dri/i915/i830_vtbl.c').is_file(), n
    drm = ROOT / 'third_party/libdrm-intel'
    up = json.loads((drm / 'UPSTREAM.json').read_text())
    assert up['archive_sha256'] == '2d7b9d94ada0e3a6ede6243509883df2ded01c2983e24322759a366283898fea' and up['changes'] == {}
    m = 0
    for line in filter(None, (drm / 'SHA256SUMS').read_text().split('\n')):
        digest, name = line.split()
        assert hashlib.sha256((drm / name).read_bytes()).hexdigest() == digest == up['files'][name], name
        m += 1
    print(f'mesa-7.11.2 i915/intel: {n} files, libdrm-intel 2.4.33: {m} files match their hashes PASS', flush=True)


def kernel_object():
    """The i686 kernel recipe: every unit with the scripts/build_kernel.py
    flags (-Wall -Wextra -Werror, 4 KiB frame limit), combined, and only
    i915_port_* left global."""
    recipe = load('i915_port', PORT / 'build.py')
    kflags = load('bk', ROOT / 'scripts/build_kernel.py').CFLAGS
    out = ROOT / 'build/host/i915-port-i686'
    out.mkdir(parents=True, exist_ok=True)
    objs = []
    for c in recipe.sources():
        o = out / (c.parent.name + '_' + c.stem.replace('-', '_') + '.o')
        subprocess.run(['clang', *kflags, *recipe.flags(c), *recipe.includes(), '-c', str(c), '-o', str(o)], check=True)
        objs.append(o)
    combined = recipe.combine(lambda cmd: subprocess.run(cmd, check=True), objs, out / 'i915_port.o')
    nm = subprocess.run(['llvm-nm', '--defined-only', '-g', str(combined)], capture_output=True, text=True, check=True).stdout
    exported = sorted(l.split()[-1] for l in nm.splitlines() if l.strip())
    undefined = sorted(l.split()[-1] for l in subprocess.run(['llvm-nm', '-u', str(combined)], capture_output=True,
                       text=True, check=True).stdout.splitlines() if l.strip())
    assert exported and all(n.startswith('i915_port_') for n in exported), exported
    # The kernel's string routines and its libgcc 64-bit division
    # (src/kernel/lib/string.c, src/kernel/lib/divdi3.c).
    allowed = {'memcpy', 'memset', 'memmove', 'memcmp', 'strlen', 'strncmp', '__stack_chk_fail', '__stack_chk_guard',
               '__udivdi3', '__umoddi3', '__divdi3', '__moddi3'}
    assert set(undefined) <= allowed, sorted(set(undefined) - allowed)
    print(f'i686 kernel object: {len(objs)} units, exports {exported}, needs only {undefined} PASS', flush=True)
    # The intel2d owner's DRM driver (round 2), a general kernel source:
    # build_kernel.py CFLAGS and the kernel include directory.
    drv = ROOT / 'src/kernel/drivers/video/intel2d/i915_drm.c'
    subprocess.run(['clang', *kflags, '-I', str(ROOT / 'src/kernel/include'), '-c', str(drv), '-o', str(out / 'i915_drm.o')],
                   check=True)
    print('i686 kernel DRM driver intel2d/i915_drm.c (-Wall -Wextra -Werror, 4 KiB frames) PASS', flush=True)


def host_build(san, out):
    recipe = load('i915_port', PORT / 'build.py')
    out.mkdir(parents=True, exist_ok=True)
    common = ['-O1', '-g', '-fsanitize=' + san, '-fno-sanitize-recover=undefined', '-fno-omit-frame-pointer', '-fPIC']
    # Only the port's own headers and the compiler's: no host C library or
    # Linux UAPI header may stand in for a service header (as the kernel's
    # -nostdinc build).
    resource = subprocess.run(['clang', '-print-resource-dir'], capture_output=True, text=True, check=True).stdout.strip()
    isolate = ['-nostdinc', '-isystem', resource + '/include']
    objs = []
    for c in recipe.sources():
        flags = list(recipe.flags(c))
        if c.parent != PORT:
            # GNU C defines left shifts into the sign bit ("1 << 31"), which
            # Linux relies on (gcc.gnu.org/onlinedocs/gcc/Integers-implementation.html);
            # the check stays on for the glue.
            flags.append('-fno-sanitize=shift-base')
            # gt/intel_ring_submission.c vm_alias (143-149) forms
            # &i915_vm_to_ggtt(vm)->alias->vm with no alias on gen2/gen3,
            # NULL under Linux's -fno-delete-null-pointer-checks.
            flags.append('-fno-sanitize=null')
            # include/linux/llist.h llist_for_each_entry_safe forms
            # container_of() of the list's NULL end before testing it
            # (member_address_is_nonnull); Linux builds with
            # -fno-strict-overflow, under which that arithmetic wraps.
            flags.append('-fno-sanitize=pointer-overflow')
        o = out / (c.parent.name + '_' + c.stem.replace('-', '_') + '.o')
        subprocess.run(['clang', *common, *isolate, '-ffreestanding', '-fno-builtin', '-Werror', '-Wall', *flags, *recipe.includes(),
                        '-c', str(c), '-o', str(o)], check=True)
        objs.append(o)
    script = out / 'i915_port.map'
    script.write_text('{ global: i915_port_*; local: *; };\n')
    lib = out / 'libi915_port.so'
    subprocess.run(['clang', *common, '-shared', '-Wl,-Bsymbolic', f'-Wl,--version-script={script}',
                    *map(str, objs), '-o', str(lib)], check=True)
    return common, lib


def main():
    ubsan = '--ubsan' in sys.argv
    san = 'undefined' if ubsan else 'address,undefined'
    out = ROOT / 'build/host' / ('i915-port-ubsan' if ubsan else 'i915-port-sanitize')
    check_hashes()
    if not ubsan and '--no-kernel' not in sys.argv:
        kernel_object()
    common, lib = host_build(san, out)
    binary = out / 'i915_port_test'
    # The hand-over scenario runs the real 2D owner (intel2d/engine.c) on the
    # same model, as the kernel's intel2d driver leases the engine.
    subprocess.run(['clang', *common, '-std=gnu11', '-Wall', '-Wextra', '-Werror', '-Wno-unused-parameter',
                    '-D__user=', '-I', str(ROOT / 'src/kernel/include'), '-I', str(LINUX / 'include/uapi'),
                    str(ROOT / 'tests/host/i915_port_test.c'),
                    str(ROOT / 'src/kernel/drivers/video/intel2d/engine.c'), str(ROOT / 'tests/host/display_driver_stubs.c'),
                    str(lib), f'-Wl,-rpath,{out}', '-o', str(binary)], check=True)
    subprocess.run([str(binary)], check=True, cwd=ROOT, env=ENV)
    if '--mesa' in sys.argv:
        mesa_end_to_end(san, ubsan, common, lib, out)


def mesa_end_to_end(san, ubsan, common, lib, out):
    """Round 2: the complete Mesa 7.11.2 classic i915 driver and libdrm 2.4.33
    libdrm_intel (sdk/mesa/drivers/i915) through the copied ioctl records
    into this port on the same model (tests/host/mesa_i915_kernel_test.c)."""
    mesa = load('mesa_build', ROOT / 'sdk/mesa/build.py')
    i915 = load('i915_recipe', ROOT / 'sdk/mesa/drivers/i915/recipe.py')
    mlib = mesa.build(ROOT / 'build/host' / ('mesa-r128-ubsan' if ubsan else 'mesa-r128-sanitize'), sanitize=san)
    includes = [a for p in [str(ROOT), str(ROOT / 'tests/host'), *mesa.includes(), *i915.i915_includes(ROOT)] for a in ('-I', p)]
    e2e = out / 'mesa_i915_kernel_test'
    subprocess.run(['clang', *common, '-std=gnu11', '-Wall', '-Wextra', '-Werror', '-D_GNU_SOURCE', '-D__user=',
                    '-Wno-unused-parameter', '-Wno-unused-function', *includes,
                    str(ROOT / 'tests/host/mesa_i915_kernel_test.c'), str(ROOT / 'src/kernel/drivers/video/intel2d/engine.c'),
                    str(ROOT / 'src/kernel/drivers/video/intel2d/i915_drm.c'),
                    str(ROOT / 'tests/host/display_driver_stubs.c'), str(lib), f'-Wl,-rpath,{out}', str(mlib), '-lm', '-pthread',
                    '-o', str(e2e)], check=True)
    subprocess.run([str(e2e)], check=True, cwd=ROOT, env=ENV)


main()
