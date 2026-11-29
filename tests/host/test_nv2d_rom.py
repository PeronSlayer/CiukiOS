"""Shared PCI ROM assignment/shadow and exclusive whole-BAR BIOS borrowing,
exact decode restoration and retained cleanup faults. The production owners
and family wrapper compile freestanding i686 with unique external definitions.
No guest/image; --ubsan selects the independent sanitizer tier."""
from pathlib import Path
import os
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))
from scripts.build_kernel import CFLAGS

san = 'undefined' if '--ubsan' in sys.argv else 'address,undefined'
out = ROOT / 'build/host' / ('nv2d-rom-' + san.replace(',', '-'))
out.mkdir(parents=True, exist_ok=True)
includes = ['-I', str(ROOT), '-I', str(ROOT / 'src/kernel/include')]
subprocess.run(['clang', *CFLAGS, *includes, '-c', str(ROOT / 'src/kernel/drivers/video/nv2d/rom.c'),
                '-o', str(out / 'rom.o')], check=True)
subprocess.run(['clang', *CFLAGS, *includes, '-c', str(ROOT / 'src/kernel/core/pci_rom.c'),
                '-o', str(out / 'pci_rom.o')], check=True)
subprocess.run(['clang', *CFLAGS, *includes, '-c', str(ROOT / 'src/kernel/core/pci_aperture.c'),
                '-o', str(out / 'pci_aperture.o')], check=True)
# Core and family wrapper must have disjoint global definitions.
symbols = subprocess.check_output(['nm', '-g', '--defined-only', str(out / 'rom.o'), str(out / 'pci_rom.o'),
                                   str(out / 'pci_aperture.o')], text=True)
names = [line.split()[-1] for line in symbols.splitlines() if len(line.split()) == 3]
assert len(names) == len(set(names)), symbols
print(f'shared PCI ROM/aperture + family i686 owners: {len(names)} unique external definitions PASS')
binary = out / 'test'
subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                '-fsanitize=' + san, '-fno-sanitize-recover=all', '-fno-omit-frame-pointer',
                *includes, str(ROOT / 'tests/host/nv2d_rom_test.c'), '-o', str(binary)], check=True)
env = dict(os.environ, ASAN_OPTIONS=os.environ.get('ASAN_OPTIONS', 'detect_leaks=1'))
scenarios = ('normal', 'multi', 'enabled', 'bad-signature', 'bad-pcir', 'zero-length',
             'image-overrun', 'capacity', 'unterminated', 'last-header', 'no-assignment', 'no-size',
             'bad-flags', 'unaligned', 'ram', 'kernel', 'overflow', 'memory-off', 'removed',
             'command-removed', 'requester', 'header', 'recursive', 'conflict', 'map', 'enable',
             'restore', 'activate', 'quiesce', 'release')
for mode in scenarios:
    subprocess.run([str(binary), mode], check=True, env=env)
print(f'nv2d ROM: i686 compilation and {len(scenarios)} {san} scenarios PASS')
shared = out / 'shared'
subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                '-fsanitize=' + san, '-fno-sanitize-recover=all', '-fno-omit-frame-pointer',
                *includes, str(ROOT / 'tests/host/pci_rom_test.c'), '-o', str(shared)], check=True)
shared_scenarios = ('allocate', 'collision', 'reserved', 'no-space', 'no-parent', 'cycle', 'incomplete',
                    'closed-window', 'forward', 'bridge-enable', 'bridge-restore', 'rom-restore',
                    'shadow', 'shadow-not-primary', 'shadow-wrong-fb', 'shadow-no-vga-forward',
                    'shadow-wrong-device', 'shadow-ambiguous', 'shadow-conflict', 'shadow-map', 'shadow-incomplete',
                    'shadow-after-rom', 'shadow-chain-device', 'shadow-cache', 'shadow-replace', 'shadow-pat')
for mode in shared_scenarios:
    subprocess.run([str(shared), mode], check=True, env=env)
print(f'shared PCI ROM: {len(shared_scenarios)} {san} allocation/forwarding/shadow scenarios PASS')
aperture = out / 'aperture'
subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                '-fsanitize=' + san, '-fno-sanitize-recover=all', '-fno-omit-frame-pointer',
                *includes, str(ROOT / 'tests/host/pci_aperture_test.c'), '-o', str(aperture)], check=True)
aperture_scenarios = ('normal', 'requester', 'partial', 'unset', 'ram', 'scanout', 'heap', 'tail',
                      'map', 'activate', 'quiesce', 'release', 'recursive')
for mode in aperture_scenarios:
    subprocess.run([str(aperture), mode], check=True, env=env)
print(f'shared PCI BIOS aperture: {len(aperture_scenarios)} {san} whole-BAR/lifetime scenarios PASS')
