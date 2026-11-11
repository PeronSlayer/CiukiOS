#!/usr/bin/env python3
"""fx-bc-nw3 host fixtures (NetBIOS engine, DOS INT 5Ch, netapi32 Netbios,
WINS resolver, sharing-server retarget, SMB volume space, password cache)
and the i686 kernel/native compile of every changed unit. No guests."""
# SPDX-License-Identifier: MIT
from pathlib import Path
import os, runpy, subprocess, sys

ROOT = Path(__file__).resolve().parents[3]
OUT = ROOT / 'build/host/netbios'
OUT.mkdir(parents=True, exist_ok=True)
FLAGS = ['-std=c17', '-D_POSIX_C_SOURCE=200809L', '-D_DEFAULT_SOURCE', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
         '-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-pthread']
# fx-bc-nw6: LeakSanitizer on; every fixture is leak-free.
ENV = dict(os.environ, ASAN_OPTIONS='detect_leaks=1')
ONLY = sys.argv[1:]


def host(name, sources, extra=()):
    if ONLY and name not in ONLY:
        return
    binary = OUT / name
    subprocess.run(['clang', *FLAGS, *extra, *[str(ROOT / s) for s in sources], '-o', str(binary)], check=True)
    subprocess.run([str(binary)], check=True, env=ENV, timeout=300)


host('netbios', ['tests/host/net/netbios_test.c', 'src/kernel/net/netbios.c'])
host('dosvm-netbios', ['tests/host/net/dosvm_netbios_test.c', 'src/kernel/vm/dosvm_netbios.c', 'src/kernel/net/netbios.c'],
     ['-DDOSVM_NETBIOS_HOST'])
host('netapi32', ['tests/host/net/netapi32_test.c', 'sdk/win32/netapi32/netbios.c', 'src/kernel/net/netbios.c'],
     ['-DW32_HOST_MODEL', '-I' + str(ROOT / 'sdk/win32/include'), '-I' + str(ROOT / 'src/kernel/include')])
host('resolver', ['tests/host/net/netbios_resolver_test.c'],
     ['-Wno-macro-redefined', '-I' + str(ROOT / 'src/kernel/include'), '-idirafter', str(ROOT / 'sdk/sysroot-overlay/include')])

if ONLY and 'target' not in ONLY:
    raise SystemExit(0)
lwip = runpy.run_path(str(ROOT / 'src/kernel/net/lwip/build.py'))
# The extracted tree is shared with the main checkout (symbolic link in a
# worktree): compile against it without re-verifying or re-extracting it.
source = ROOT / 'build/external/lwip-2.2.1'
kernel = runpy.run_path(str(ROOT / 'scripts/build_kernel.py'))
units = ['net/netbios.c', 'net/netbios_runtime.c', 'net/lwip/sockets.c', 'vm/dosvm_netbios.c', 'vm/dosvm.c',
         'vm/dosvm_bios.c', 'drivers/net_dev.c', 'proc/fdtable.c', 'proc/win32/files.c', 'fs/network_provider.c',
         'fs/network_smb.c', 'fs/vfs_network.c', 'fs/network_runtime.c', 'net/smb_protocol.c', 'net/network_tcp.c',
         'vm/dos_unified_ifs.c']
objects = []
for unit in units:
    obj = OUT / ('i686_' + unit.replace('/', '_') + '.o')
    subprocess.run(['clang', *kernel['CFLAGS'], *lwip['includes'](source), '-I' + str(ROOT / 'src/kernel/net/lwip/libc'),
                    '-I' + str(ROOT / 'src/kernel/include'), '-c', str(ROOT / 'src/kernel' / unit), '-o', str(obj)], check=True)
    objects.append(obj)
# The IP input hook expands inside upstream ip4.c.
obj = OUT / 'i686_lwip_ip4.o'
subprocess.run(['clang', *kernel['CFLAGS'], *lwip['includes'](source), '-I' + str(ROOT / 'src/kernel/net/lwip/libc'),
                '-I' + str(ROOT / 'src/kernel/include'), '-c', str(source / 'src/core/ipv4/ip4.c'), '-o', str(obj)], check=True)
objects.append(obj)
print('PASS i686 kernel units:', len(objects))
