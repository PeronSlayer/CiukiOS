#!/usr/bin/env python3
"""fx-nv30 rounds 1-2: the Linux stable v6.1.100 nouveau port for NV30/NV40
(src/kernel/drivers/video/nv2d/nouveau61, docs/design/f7-family-nvidia-nv30.md).

1. Verifies every vendored upstream file of the lane (Linux 6.1.100 nouveau,
   libdrm 2.4.110 libdrm_nouveau, xf86-video-nouveau 1.0.1) against its
   SHA256SUMS: no upstream change. The Mesa 21.3.9 nouveau driver lives in
   the shared third_party/mesa-21.3.9 tree since round 2 (its hashes are
   checked by tests/host/test_gallium_nv30.py and test_gallium_core.py).
2. Builds the i686 kernel object with the scripts/build_kernel.py flags:
   every unit compiles, the combined object exports only nv61_* and needs
   only the kernel's memcpy/memset/strlen/strcmp family (so excluded.c
   covers every entry point outside this round).
3. Builds the port for the host with ASan/UBSan (--ubsan: UBSan only) as one
   shared object exporting only nv61_* and linked with -z defs, and runs
   tests/host/nv30_port_test.c on the NV40 and NV34 chips of
   tests/host/nv40_gpu_model.h (bring-up through nvif, DMA channel, objects,
   submission, ring wrap, teardown) plus the refusal of foreign boards.
   Round 2: the VBIOS, devinit, clock, GPIO, I2C (with drivers/i2c/algos/
   i2c-algo-bit.c), thermal, voltage, AGP, MPEG and PM units are compiled;
   the models show a VBIOS image through PROM, the owner's PCI ROM copy or
   the platform shadow and a POSTed VGA CRTC.
4. Round 3: methods.h is the output of gen_methods.py (upstream rnndb
   headers); the verifier unit test (tests/host/nv30_verify_test.c) runs with
   ASan/UBSan; the nv2d platform glue (nv2d/nouveau61_platform.c) compiles
   with the kernel flags and every nv61_* it calls is exported by the
   combined object; the nvkm test now also renders a triangle through the
   channel nvkm created (tests/host/nv30_gr3d_model.h behind the model's
   PGRAPH)."""
from pathlib import Path
import hashlib
import importlib.util
import os
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
ENV = dict(os.environ, ASAN_OPTIONS='detect_leaks=1')
PORT = ROOT / 'src/kernel/drivers/video/nv2d/nouveau61'
VENDORED = ('linux-nouveau-6.1.100', 'libdrm-2.4.110-nouveau', 'xf86-video-nouveau-1.0.1')
ALLOWED_UNDEFINED = {'memcpy', 'memset', 'memmove', 'memcmp', 'strlen', 'strcmp', 'strncmp',
                     '__stack_chk_fail', '__stack_chk_guard'}


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


def check_hashes():
    for name in VENDORED:
        base = ROOT / 'third_party' / name
        count = 0
        for line in filter(None, (base / 'SHA256SUMS').read_text().split('\n')):
            digest, rel = line.split(None, 1)
            assert hashlib.sha256((base / rel).read_bytes()).hexdigest() == digest, f'{name}/{rel}'
            count += 1
        for required in ('NOTICE.txt', 'UPSTREAM.json', 'PATCHES.md'):
            assert (base / required).is_file(), f'{name}/{required} missing'
        print(f'{name}: {count} vendored files match their recorded hashes (no upstream change) PASS', flush=True)


def kernel_object():
    recipe = load('nv61_recipe', PORT / 'build.py')
    kflags = load('bk', ROOT / 'scripts/build_kernel.py').CFLAGS
    out = ROOT / 'build/host/nv30-port-i686'
    out.mkdir(parents=True, exist_ok=True)
    objs = []
    for c in recipe.sources():
        o = out / (str(c.relative_to(ROOT)).replace('/', '_') + '.o')
        subprocess.run(['clang', *kflags, *recipe.flags(c), *recipe.includes(), '-c', str(c), '-o', str(o)], check=True)
        objs.append(o)
    combined = recipe.combine(lambda cmd: subprocess.run(cmd, check=True), objs, out / 'nouveau61.o')
    nm = subprocess.run(['llvm-nm', '--defined-only', '-g', str(combined)], capture_output=True, text=True, check=True).stdout
    exported = sorted(line.split()[-1] for line in nm.splitlines() if line.strip())
    undefined = sorted(line.split()[-1] for line in subprocess.run(['llvm-nm', '-u', str(combined)], capture_output=True,
                       text=True, check=True).stdout.splitlines() if line.strip())
    assert exported and all(n.startswith('nv61_') for n in exported), exported
    assert set(undefined) <= ALLOWED_UNDEFINED, sorted(set(undefined) - ALLOWED_UNDEFINED)
    print(f'i686 kernel object: {len(objs)} units ({len(recipe.upstream())} upstream, unmodified), '
          f'exports {len(exported)} nv61_* symbols, needs only {undefined} PASS', flush=True)
    # Round 3: the owner's platform glue against the combined object.
    glue = out / 'nv2d_nouveau61_platform.o'
    subprocess.run(['clang', *kflags, '-I', str(ROOT / 'src/kernel/include'),
                    '-c', str(PORT.parent / 'nouveau61_platform.c'), '-o', str(glue)], check=True)
    wanted = sorted(line.split()[-1] for line in subprocess.run(['llvm-nm', '-u', str(glue)], capture_output=True,
                    text=True, check=True).stdout.splitlines() if line.strip())
    calls = [n for n in wanted if n.startswith('nv61_')]
    assert calls and set(calls) <= set(exported), sorted(set(calls) - set(exported))
    print(f'nv2d/nouveau61_platform.c: kernel flags, calls {len(calls)} nv61_* entry points, all exported PASS', flush=True)


def host_build(san, out):
    recipe = load('nv61_recipe', PORT / 'build.py')
    out.mkdir(parents=True, exist_ok=True)
    # -shared-libsan: the shared object resolves the sanitizer runtime itself,
    # so -z defs can prove it needs nothing but libc beyond its own units.
    runtime = subprocess.run(['clang', '-print-runtime-dir'], capture_output=True, text=True, check=True).stdout.strip()
    common = ['-O1', '-g', '-fsanitize=' + san, '-fno-sanitize-recover=undefined', '-fno-omit-frame-pointer', '-fPIC']
    link = [*common, '-shared-libsan', f'-Wl,-rpath,{runtime}']
    objs = []
    for c in recipe.sources():
        flags = list(recipe.flags(c))
        if c.parent != PORT:
            # GNU C defines left shifts into the sign bit, which Linux relies on
            # (gcc.gnu.org/onlinedocs/gcc/Integers-implementation.html); the
            # check stays on for the glue.
            flags.append('-fno-sanitize=shift-base')
        o = out / (str(c.relative_to(ROOT)).replace('/', '_') + '.o')
        subprocess.run(['clang', *common, '-ffreestanding', '-Werror', '-Wall', *flags, *recipe.includes(),
                        '-c', str(c), '-o', str(o)], check=True)
        objs.append(o)
    script = out / 'nv61.map'
    script.write_text('{ global: nv61_*; local: *; };\n')
    lib = out / 'libnouveau61.so'
    subprocess.run(['clang', *link, '-shared', '-Wl,-Bsymbolic', '-Wl,-z,defs', f'-Wl,--version-script={script}',
                    *map(str, objs), '-o', str(lib)], check=True)
    return link, lib


def check_methods():
    subprocess.run([sys.executable, '-B', str(PORT / 'gen_methods.py'), '--check'], check=True, cwd=ROOT,
                   capture_output=True)
    print('methods.h: identical to gen_methods.py output from the Mesa 21.3.9 rnndb headers PASS', flush=True)


def verifier_test(san, out):
    out.mkdir(parents=True, exist_ok=True)
    binary = out / 'nv30_verify_test'
    subprocess.run(['clang', '-std=gnu11', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-fsanitize=' + san,
                    '-fno-sanitize-recover=undefined', '-I', str(PORT), str(ROOT / 'tests/host/nv30_verify_test.c'),
                    str(PORT / 'verify.c'), '-o', str(binary)], check=True)
    subprocess.run([str(binary)], check=True, cwd=ROOT, env=ENV)


def main():
    ubsan = '--ubsan' in sys.argv
    san = 'undefined' if ubsan else 'address,undefined'
    out = ROOT / 'build/host' / ('nv30-port-ubsan' if ubsan else 'nv30-port-sanitize')
    check_hashes()
    check_methods()
    verifier_test(san, out)
    if not ubsan and '--no-kernel' not in sys.argv:
        kernel_object()
    link, lib = host_build(san, out)
    binary = out / 'nv30_port_test'
    subprocess.run(['clang', *link, '-std=gnu11', '-Wall', '-Wextra', '-Werror', '-I', str(PORT),
                    '-I', str(ROOT / 'tests/host'), str(ROOT / 'tests/host/nv30_port_test.c'), str(lib), '-lm',
                    f'-Wl,-rpath,{out}', '-o', str(binary)], check=True)
    subprocess.run([str(binary)], check=True, cwd=ROOT, env=ENV)


main()
