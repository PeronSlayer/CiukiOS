#!/usr/bin/env python3
"""fx-resolvqual build: the CiukiOS endpoint for the independent-peer name
resolution qualification (tests/host/net/test_resolvqual.py).

The endpoint links the production network units exactly as the focused
real-stack runner does (tests/host/lwip/run.py, host branch: pinned lwIP
2.2.1 with the CiukiOS patches, stack.c DHCP/DNS integration, sockets.c
resolver, syscalls.c), the kernel NetBIOS engine and its lwIP binding
(src/kernel/net/netbios.c, netbios_runtime.c) and the production Winsock
facade (sdk/win32/offline/wsock.c through tests/host/lwip/winsock_facade.c),
under ASan/UBSan. Output: build/host/resolvqual/endpoint.
Imported by test_resolvqual.py; run sequentially with nice -n 19."""
# SPDX-License-Identifier: MIT
from pathlib import Path
import runpy
import subprocess

ROOT = Path(__file__).resolve().parents[3]
OUT = ROOT / 'build/host/resolvqual'
PORT = ROOT / 'src/kernel/net/lwip'
FLAGS = ['-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-Wno-unused-parameter',
         '-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-fno-omit-frame-pointer', '-DLWIP_HOST',
         '-pthread', '-ffunction-sections', '-fdata-sections']


def build():
    OUT.mkdir(parents=True, exist_ok=True)
    recipe = runpy.run_path(str(PORT / 'build.py'))
    source = recipe['source']()
    includes = recipe['includes'](source) + ['-I', str(ROOT / 'src/kernel/include'), '-I', str(ROOT / 'sdk/win32/include')]
    files = [source / 'src' / n for n in recipe['SOURCES']] + [PORT / n for n in (
        'sys_arch.c', 'workspace.c', 'stack.c', 'sockets.c', 'syscalls.c', 'control.c', 'ppp_port.c', 'ppp_libc.c',
        'mppc.c', 'netlog_udp.c')]
    files += [ROOT / 'src/kernel/core/netlog.c', ROOT / 'tests/host/lwip/ipx_port_fixture.c',
              ROOT / 'tests/host/lwip/winsock_facade.c', ROOT / 'sdk/win32/kernel32/core.c',
              ROOT / 'src/kernel/net/bridge.c', ROOT / 'src/kernel/net/packet_pool.c',
              ROOT / 'tests/host/security/subject_fixture.c',
              ROOT / 'src/kernel/net/ipx_config.c', ROOT / 'src/kernel/net/ipx.c', ROOT / 'src/kernel/net/ipx_runtime.c',
              ROOT / 'src/kernel/net/config.c', ROOT / 'src/kernel/lib/fmt.c',
              ROOT / 'src/kernel/net/netbios.c', ROOT / 'src/kernel/net/netbios_runtime.c',
              ROOT / 'tests/host/lwip/resolvqual_test.c']
    objects = []
    for index, path in enumerate(files):
        obj = OUT / f'{index}.o'
        model = []
        if path == ROOT / 'sdk/win32/kernel32/core.c':
            model = ['-DW32_HOST_MODEL']
        elif path == PORT / 'workspace.c':
            model = ['-Dcalloc=cu_test_calloc']
        elif path == ROOT / 'src/kernel/core/netlog.c':
            model = ['-DNETLOG_HOST']
        elif path.name == 'resolvqual_test.c':
            model = ['-D_DEFAULT_SOURCE', '-idirafter', str(ROOT / 'sdk/sysroot-overlay/include')]
        elif path.name == 'netbios_runtime.c':
            model = ['-DFS_HOST']   # fs_port.h: the host allocator declarations (endpoint fixture)
        command = ['clang', *FLAGS, *model, *includes, '-MMD', '-MF', str(obj.with_suffix('.d')), '-c', str(path),
                   '-o', str(obj)]
        subprocess.run(command, check=True)
        objects.append(obj)
    # The POSIX half sees only the host headers (the kernel ABI headers
    # redefine POSIX names).
    posix = OUT / 'posix.o'
    subprocess.run(['clang', *FLAGS, '-c', str(ROOT / 'tests/host/lwip/resolvqual_posix.c'), '-o', str(posix)], check=True)
    objects.append(posix)
    subprocess.run(['clang', *FLAGS, *map(str, objects), '-Wl,--gc-sections', '-o', str(OUT / 'endpoint')], check=True)
    return OUT / 'endpoint'


if __name__ == '__main__':
    print(build())
