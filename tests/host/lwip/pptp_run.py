#!/usr/bin/env python3
"""fx-net-scope: actual lwIP PPTP client against the independent RFC 2637
server stub (tests/host/lwip/pptp_test.c). Run sequentially with nice -n 19."""
# SPDX-License-Identifier: MIT
from pathlib import Path
import os, runpy, subprocess
ROOT = Path(__file__).resolve().parents[3]
r = runpy.run_path(str(ROOT / 'src/kernel/net/lwip/build.py'))
source = r['source']()
out = ROOT / 'build/host/pptp'
out.mkdir(parents=True, exist_ok=True)
flags = ['clang', '-std=c17', '-D_DEFAULT_SOURCE', '-DLWIP_HOST', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
         '-Wno-unused-parameter', '-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-pthread',
         *r['includes'](source), '-I' + str(ROOT / 'src/kernel/include')]
port = ROOT / 'src/kernel/net/lwip'
files = [source / 'src' / n for n in r['SOURCES']] + [port / 'sys_arch.c', port / 'workspace.c', port / 'dialup.c', port / 'pptp.c',
         port / 'ppp_libc.c', port / 'mppc.c', ROOT / 'tests/host/lwip/pptp_test.c']
objects = []
for i, p in enumerate(files):
    obj = out / f'{i}.o'
    subprocess.run([*flags, '-c', str(p), '-o', str(obj)], check=True)
    objects.append(obj)
subprocess.run([*flags, *map(str, objects), '-lcrypto', '-o', str(out / 'test')], check=True)
subprocess.run([out / 'test'], check=True, timeout=120, env=os.environ)
