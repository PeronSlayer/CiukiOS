#!/usr/bin/env python3
"""fx-net-scope: Direct Cable Connection host and guest, two processes with
the production serial Dial-Up slot over a virtual null-modem cable
(tests/host/lwip/dcc_test.c). Run sequentially with nice -n 19."""
# SPDX-License-Identifier: MIT
from pathlib import Path
import os, runpy, subprocess
ROOT = Path(__file__).resolve().parents[3]
r = runpy.run_path(str(ROOT / 'src/kernel/net/lwip/build.py'))
source = r['source']()
out = ROOT / 'build/host/dcc'
out.mkdir(parents=True, exist_ok=True)
flags = ['clang', '-std=c17', '-D_DEFAULT_SOURCE', '-DLWIP_HOST', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
         '-Wno-unused-parameter', '-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-pthread',
         *r['includes'](source), '-I' + str(ROOT / 'src/kernel/include'),
         '-idirafter', str(ROOT / 'sdk/sysroot-overlay/include')]
port = ROOT / 'src/kernel/net/lwip'
files = [source / 'src' / n for n in r['SOURCES']] + [port / 'sys_arch.c', port / 'workspace.c', port / 'dialup.c', port / 'pptp.c', port / 'ppp_libc.c', port / 'mppc.c']
# Only the responder (browser.c) and its name helpers (config.c) are reached;
# section GC drops config.c's unused secret-store paths.
apps = [ROOT / 'apps/netshare' / n for n in ('browser.c', 'config.c', 'secrets.c')] + [ROOT / 'apps/accessories/dcc_model.c', ROOT / 'tests/host/lwip/dcc_cable.c']
objects = []
for i, p in enumerate(files + apps + [ROOT / 'tests/host/lwip/dcc_test.c']):
    obj = out / f'{i}.o'
    extra = ['-ffunction-sections', '-fdata-sections'] + ([] if p in files else ['-D_POSIX_C_SOURCE=200809L'])
    subprocess.run([*flags, *extra, '-c', str(p), '-o', str(obj)], check=True)
    objects.append(obj)
subprocess.run([*flags, *map(str, objects), '-Wl,--gc-sections', '-lcrypto', '-o', str(out / 'test')], check=True)
for scenario in ('good', 'refused'):
    subprocess.run([out / 'test', scenario], check=True, timeout=120, env=os.environ)
