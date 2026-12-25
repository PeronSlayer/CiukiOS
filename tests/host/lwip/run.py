#!/usr/bin/env python3
"""Focused real-stack and target compile checks. Run with nice -n 19."""
# SPDX-License-Identifier: GPL-2.0-only
import argparse
import os
from pathlib import Path
import runpy
import re
import json
import struct
import subprocess
import sys
sys.dont_write_bytecode = True
ROOT = Path(__file__).resolve().parents[3]
recipe = runpy.run_path(str(ROOT / 'src/kernel/net/lwip/build.py'))
source = recipe['source']()
PORT = ROOT / 'src/kernel/net/lwip'
OUT = ROOT / 'build/host/lwip'
OUT.mkdir(parents=True, exist_ok=True)
def backing_geometry(path):
    """Read compiler-evaluated pool sizes from the i686 relocatable ELF.

    These values use the very same declaration as the upstream descriptors,
    including private PPP pools, target sizeof, debug overhead and alignment.
    """
    data = path.read_bytes()
    assert data[:6] == b'\x7fELF\x01\x01'
    shoff = struct.unpack_from('<I', data, 32)[0]
    entsize, count = struct.unpack_from('<HH', data, 46)
    sections = [struct.unpack_from('<10I', data, shoff+i*entsize) for i in range(count)]
    sizes = {}
    for symtab in sections:
        if symtab[1] != 2:
            continue
        strings = sections[symtab[6]]
        names = data[strings[4]:strings[4]+strings[5]]
        for offset in range(symtab[4], symtab[4]+symtab[5], symtab[9]):
            name, value, size, _, _, index = struct.unpack_from('<IIIBBH', data, offset)
            label = names[name:names.index(0, name)].decode()
            if not label.startswith('ciuki_pool_bytes_'):
                continue
            assert size == 4 and index < len(sections)
            assert label not in sizes
            sizes[label] = struct.unpack_from('<I', data, sections[index][4]+value)[0]
    assert 'ciuki_pool_bytes_PBUF_POOL' in sizes and 'ciuki_pool_bytes_PPP_PCB' in sizes
    return sizes


parser = argparse.ArgumentParser()
parser.add_argument('--netctl', action='store_true', help='focused syscall 90 configuration checks')
parser.add_argument('--kernel', action='store_true')
parser.add_argument('--case', choices=('f6-24', 'f6-25', 'fx-beta-winsock', 'fx-q3net', 'q3logoff', 'fx-dialup-ppp', 'fx-ota-netlog', 'fx-sntp', 'fx-bootmap', 'fx-pollherd'), help='run only the selected focused regression')
args = parser.parse_args()
if args.kernel and args.case: parser.error('--case is a host runtime selection')
flags = runpy.run_path(str(ROOT / 'scripts/build_kernel.py'))['CFLAGS'] if args.kernel else [
    '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-Wno-unused-parameter',
    '-fsanitize=address,undefined', '-fno-omit-frame-pointer', '-DLWIP_HOST', '-pthread',
    '-ffunction-sections', '-fdata-sections']
includes = recipe['includes'](source) + ['-I', str(ROOT / 'src/kernel/include')]
if args.kernel:
    includes += ['-I', str(PORT / 'libc')]
files = [source / 'src' / n for n in recipe['SOURCES']] + [PORT / n for n in (
    'sys_arch.c', 'workspace.c', 'stack.c', 'sockets.c', 'syscalls.c', 'control.c', 'ppp_port.c', 'ppp_libc.c', 'mppc.c', 'netlog_udp.c')]
if args.kernel or args.case == 'fx-sntp':
    files += [PORT / 'sntp.c', ROOT / 'src/kernel/lib/sntp_config.c']
# fx-ota netlog: the core queue/format (kernel BSS, not the network budget).
files += [ROOT / 'src/kernel/core/netlog.c']
if not args.kernel:
    files += [ROOT / 'tests/host/lwip/ipx_port_fixture.c']
    files += [ROOT / 'tests/host/lwip/winsock_facade.c']
    files += [ROOT / 'sdk/win32/kernel32/core.c']
    includes += ['-I', str(ROOT / 'sdk/win32/include')]
    files += [ROOT / 'src/kernel/net/bridge.c', ROOT / 'src/kernel/net/packet_pool.c']
if args.kernel:
    files += [PORT / 'dialup.c', PORT / 'pptp.c']
    files += [ROOT / 'src/kernel/net/bridge.c', ROOT / 'src/kernel/net/bridge_runtime.c', ROOT / 'src/kernel/vm/dosvm_ipx.c', ROOT / 'src/kernel/vm/dosvm_network.c']
    files += [ROOT / n for n in ('src/kernel/net/settings.c', 'src/kernel/net/bridge_port.c', 'src/kernel/net/lwip_handoff.c', 'src/kernel/core/syscall.c',
        'src/kernel/proc/fdtable.c', 'src/kernel/proc/channel.c', 'src/kernel/proc/grants.c',
        'src/kernel/proc/surface.c', 'src/kernel/proc/syscalls_file.c',
        'src/kernel/drivers/net.c', 'src/kernel/core/ledger.c')]
    files += [ROOT / ('src/kernel/drivers/' + name + '.c') for name in (
        'net_dev', 'net_arp', 'net_e100', 'net_rtl8139', 'net_ne2000', 'net_e1000',
        'net_pcnet', 'net_tulip', 'net_3c90x', 'net_rhine', 'net_sis900', 'net_forcedeth', 'net_r8169')]
    netlinux = runpy.run_path(str(ROOT / 'src/kernel/drivers/netlinux/build.py'))
    includes += netlinux['includes'](OUT / 'netlinux-import')
    files += netlinux['sources']()
if not args.kernel:
    files += [ROOT / 'tests/host/security/subject_fixture.c']
files += [ROOT / 'src/kernel/net/ipx_config.c', ROOT / 'src/kernel/net/ipx.c', ROOT / 'src/kernel/net/ipx_runtime.c']
files += [ROOT / 'src/kernel/net/config.c', ROOT / 'src/kernel/lib/fmt.c']
objects = []
for index, path in enumerate(files):
    obj = OUT / (('target-' if args.kernel else 'host-') + str(index) + '.o')
    model = ['-DW32_HOST_MODEL'] if path == ROOT / 'sdk/win32/kernel32/core.c' else []
    if path == PORT / 'workspace.c' and not args.kernel: model = ['-Dcalloc=cu_test_calloc']
    if path == ROOT / 'src/kernel/core/netlog.c' and not args.kernel: model = ['-DNETLOG_HOST']
    result = subprocess.run(['clang', *flags, *model, *includes, *(['-Xclang', '-fdump-record-layouts'] if args.kernel else []),
        '-MMD', '-MF', str(obj.with_suffix('.d')), '-c', str(path), '-o', str(obj)], capture_output=args.kernel, text=True)
    if result.returncode:
        if args.kernel: sys.stderr.write(result.stdout + result.stderr)
        result.check_returncode()
    if args.kernel:
        with (OUT / 'target-layouts.txt').open('a' if index else 'w') as stream:
            stream.write(result.stdout)
        if result.stderr:
            sys.stderr.write(result.stderr)
    objects.append(obj)
if args.kernel:
    subprocess.run(['ld.lld', '-r', *map(str, objects), '-o', str(OUT / 'target.o')], check=True)
    layouts = (OUT / 'target-layouts.txt').read_text()
    sizes = {}
    for block in layouts.split('*** Dumping AST Record Layout'):
        name = re.search(r'^\s*0 \| (?:struct|union) (\w+)', block, re.M)
        size = re.search(r'\[sizeof=(\d+), align=(\d+)\]', block)
        if name and size:
            sizes[name[1]] = {'bytes': int(size[1]), 'alignment': int(size[2])}
    wanted = ('pbuf', 'tcp_pcb', 'udp_pcb', 'netconn', 'socket_object', 'cu_mbox',
              'cu_sem', 'cu_mutex', 'cu_sync_backing', 'request', 'user_operation', 'poll_operation',
              'dns_request', 'ethernet_port', 'task', 'mem', 'cu_workspace')
    measured = {n: sizes[n] for n in wanted if n in sizes}
    workspace_layout = re.search(
        r'0 \| struct cu_workspace\n\s*0 \|\s*unsigned char\[(\d+)\] heap\n'
        r'\s*(\d+) \|\s*unsigned char\[(\d+)\]\[(\d+)\] io_buffers', layouts)
    if not workspace_layout:
        raise ValueError('missing target workspace member layout')
    heap_bytes, io_offset, io_slots, io_max = map(int, workspace_layout.groups())
    if io_offset != heap_bytes or io_slots != 8 or io_max != 32768:
        raise ValueError('workspace changed copied I/O capacity or heap layout')
    network_objects = [o for p, o in zip(files, objects) if p.parent == PORT or p.is_relative_to(source) or
        p.parent == ROOT / 'src/kernel/net' or p.parent == ROOT / 'src/kernel/drivers/netlinux' or
        (p.name.startswith('net') and p.parent != ROOT / 'src/kernel/core')]
    subprocess.run(['ld.lld', '-r', *map(str, network_objects),
        '-Map=' + str(OUT / 'network.map'), '-o', str(OUT / 'network.o')], check=True)
    runpy.run_path(str(ROOT / 'scripts/build_kernel.py'))['audit'](OUT / 'network.o')
    nm = subprocess.check_output(['llvm-nm', '--print-size', '--size-sort', *map(str, network_objects)], text=True)
    bss = {match[2]: int(match[1], 16) for match in re.finditer(
        r'^[0-9a-f]+ ([0-9a-f]+) [bB] (\S+)$', nm, re.M)}
    measured['static_objects'] = bss
    measured['static_bss_bytes'] = sum(int(m[1], 16) for m in re.finditer(
        r'^[0-9a-f]+ ([0-9a-f]+) [bB] (\S+)$', nm, re.M))
    size_lines = subprocess.check_output(['llvm-size', str(OUT / 'network.o')], text=True).splitlines()
    text_bytes, data_bytes, bss_bytes = map(int, size_lines[-1].split()[:3])
    measured['linked_sections'] = {'text_rodata': text_bytes, 'data': data_bytes, 'bss': bss_bytes}
    # Eight network tasks plus the Internet Time service, two guarded NIC DMA
    # regions, and the deferred bridge budget.
    # Leave page/alignment and code rounding headroom inside the approved 4 MiB.
    upper = sum((n + 4095) // 4096 * 4096 for n in (text_bytes, data_bytes, bss_bytes))
    workspace_bytes = sizes['cu_workspace']['bytes']
    workspace_pages = (workspace_bytes + 4095) // 4096
    measured['runtime_workspace_pages'] = workspace_pages
    upper += workspace_pages * 4096
    # fx-bootmap3: charge the exact target pool backing and synchronization
    # run, rather than losing their residency when they leave static BSS.
    pool_geometry = backing_geometry(OUT / 'network.o')
    pool_bytes = sum(pool_geometry.values())
    measured['runtime_fixed_pool_geometry'] = pool_geometry
    measured['runtime_fixed_pool_bytes'] = pool_bytes
    upper += (pool_bytes + 4095) // 4096 * 4096
    upper += (48 * sizes['socket_object']['bytes'] + 4095) // 4096 * 4096
    upper += (sizes['cu_sync_backing']['bytes'] + 4095) // 4096 * 4096
    upper += 320 * 1024 + 256 * 1024 + 256 * 1024
    # fx-netport: two bounded original-driver owners. The 64 KiB private
    # allocation cap includes netdev/PHY records; firmware is one optional
    # 64 KiB image plus its length header, page rounded. No budget increase.
    context_pages = (sizes['nlc_linux']['bytes'] + 4095) // 4096
    native_owner_pages = 2 * (context_pages + 16 + 17)
    measured['native_driver_owner_pages'] = native_owner_pages
    upper += native_owner_pages * 4096
    # New common fd generations add 512 bytes/process. Allow a full extra
    # allocator page for each of the 64 process slots, plus one ledger page.
    upper += 64 * 4096 + 4096
    measured['rounded_ceiling_proof_bytes'] = upper
    if upper > 4 * 1024 * 1024:
        raise ValueError('network static/task/DMA/deferred-bridge proof exceeds 4 MiB')
    # The removed BSS is still resident network memory after startup. Account
    # its exact target layout and page rounding instead of dropping the bucket.
    if 'ram_heap' in bss or 'io_buffers' in bss:
        raise ValueError('network workspace returned to static BSS')
    record_bytes = (sizes['mem']['bytes'] + 3) // 4 * 4
    required_heap_bytes = 1048576 + 2 * record_bytes + 3
    if not required_heap_bytes <= heap_bytes <= 1028 * 1024:
        raise ValueError('network heap backing does not fit upstream geometry/bucket')
    if pool_bytes > 508 * 1024:
        raise ValueError('network fixed-pool bucket exceeded')
    if 8 * 32768 + io_slots * io_max != 512 * 1024:
        raise ValueError('copied I/O exceeds the 512 KiB bucket')
    metadata = sum(bss[name] for name in ('sync_backing', 'mboxes', 'threads',
        'sockets', 'lookups', 'operations')) + bss['requests'] + sizes['cu_sync_backing']['bytes'] + 48 * sizes['socket_object']['bytes'] - 8 * 32768 + 4096
    measured['port_metadata_with_global_rounding'] = metadata
    if metadata > 256 * 1024:
        raise ValueError('sys_arch/socket metadata bucket exceeded')
    print('CEILING static/code/rounding + runtime workspace + nine tasks + two DMA regions + deferred bridge + common metadata =', upper, 'bytes < 4194304')
    (OUT / 'target-sizes.json').write_text(json.dumps(measured, indent=2, sort_keys=True) + '\n')
    for name in wanted:
        if name in measured: print('SIZE', name, measured[name]['bytes'])
    print('PASS: production flags,', len(files), 'translation units; relocatable link; i686 sizeof/BSS measurements')
else:
    binary = OUT / 'stack-test'
    subprocess.run(['clang', *flags, *includes, str(ROOT / 'tests/host/lwip/stack_test.c'),
        str(ROOT / 'tests/host/lwip/channel_fixture.c'),
        *map(str, objects), '-Wl,--gc-sections', '-o', str(binary)], check=True)
    # fx-pollherd: poll entries and waits live on the caller's frame; a wake
    # that walks a returned poll frame is reported (netsurf_poll.inc).
    env = dict(os.environ, ASAN_OPTIONS='detect_stack_use_after_return=1' + (':' + os.environ['ASAN_OPTIONS'] if os.environ.get('ASAN_OPTIONS') else ''))
    subprocess.run([str(binary), *(['--netctl'] if args.netctl else []), *(['--'+args.case] if args.case else [])], check=True, timeout=90, env=env)
    if not args.case and not args.netctl:
        # fx-ota netlog runs on a fresh stack (its own process).
        subprocess.run([str(binary), '--fx-ota-netlog'], check=True, timeout=90, env=env)
