#!/usr/bin/env python3
"""fx-pppqual build: the CiukiOS endpoint (production dialup.c/pptp.c on the
pinned lwIP 2.2.1, ASan/UBSan), the pppd kernel-half shim (no sanitizer:
it is preloaded into the host's pppd) and the unit test of the shim's
RFC 1144 codec (pppqual_vj_test.c, round 2). Output: build/host/pppqual/.
Imported by test_pppqual.py; run sequentially with nice -n 19."""
# SPDX-License-Identifier: MIT
from pathlib import Path
import runpy
import subprocess

ROOT = Path(__file__).resolve().parents[3]
OUT = ROOT / 'build/host/pppqual'


def build():
    OUT.mkdir(parents=True, exist_ok=True)
    r = runpy.run_path(str(ROOT / 'src/kernel/net/lwip/build.py'))
    source = r['source']()
    flags = ['clang', '-std=c17', '-D_DEFAULT_SOURCE', '-DLWIP_HOST', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
             '-Wno-unused-parameter', '-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-pthread',
             *r['includes'](source), '-I' + str(ROOT / 'src/kernel/include'),
             '-idirafter', str(ROOT / 'sdk/sysroot-overlay/include')]
    port = ROOT / 'src/kernel/net/lwip'
    files = [source / 'src' / n for n in r['SOURCES']] + [port / n for n in (
        'sys_arch.c', 'workspace.c', 'dialup.c', 'pptp.c', 'ppp_libc.c', 'mppc.c')]
    tests = [ROOT / 'tests/host/lwip/pppqual_posix.c', ROOT / 'tests/host/lwip/pppqual_test.c']
    objects = []
    # The port's configuration headers change every object (lwipopts.h
    # PPP_OUR_NAME, arch/cc.h hooks).
    headers = max((port / n).stat().st_mtime for n in ('lwipopts.h', 'arch/cc.h', 'dialup.h', 'pptp.h'))
    headers = max(headers, (ROOT / 'src/kernel/include/ciuki/abi.h').stat().st_mtime)
    for i, p in enumerate(files + tests):
        obj = OUT / f'{i}.o'
        extra = ['-ffunction-sections', '-fdata-sections'] + ([] if p in files else ['-D_POSIX_C_SOURCE=200809L'])
        # The POSIX half sees only the host headers (the port's poll.h and
        # the kernel ABI headers would shadow them).
        command = ([*flags[:2], *flags[4:13], '-c'] if p == tests[0] else [*flags, *extra, '-c'])
        if not obj.exists() or obj.stat().st_mtime < max(p.stat().st_mtime, headers) or p in tests:
            subprocess.run([*command, str(p), '-o', str(obj)], check=True)
        objects.append(obj)
    subprocess.run([*flags, *map(str, objects), '-Wl,--gc-sections', '-lcrypto', '-o', str(OUT / 'endpoint')], check=True)
    shim = ['clang', '-std=c17', '-O2', '-g', '-Wall', '-Wextra', '-Werror', '-fPIC', '-shared', '-pthread',
            str(ROOT / 'tests/host/lwip/pppqual_kernel.c'), '-ldl', '-lcrypto', '-o', str(OUT / 'pppqual_kernel.so')]
    print('COMMAND:', ' '.join(shim), flush=True)
    subprocess.run(shim, check=True)
    # fx-pppqual round 2: unit test of the shim's RFC 1144 codec.
    vj = ['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined',
          '-fno-sanitize-recover=all', str(ROOT / 'tests/host/lwip/pppqual_vj_test.c'), '-o', str(OUT / 'vj_test')]
    print('COMMAND:', ' '.join(vj), flush=True)
    subprocess.run(vj, check=True)
    return OUT


if __name__ == '__main__':
    print(build())
