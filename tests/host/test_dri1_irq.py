#!/usr/bin/env python3
"""fx-legacydrm: the shared DRI1 interrupt and vblank core
(src/kernel/drivers/video/drm/dri1_irq.c) against the Linux v6.1.100
drm_irq.c / drm_vblank.c legacy semantics, the kernel platform glue
(dri1_irq_kernel.c) over registry/IRQ-chain/kwait models, ASan/UBSan, then
both units with the canonical kernel flags."""
# SPDX-License-Identifier: MIT
from pathlib import Path
import runpy
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
ubsan = '--ubsan' in sys.argv
san = 'undefined' if ubsan else 'address,undefined'
out = ROOT / 'build/host' / ('dri1-irq-ubsan' if ubsan else 'dri1-irq-sanitize')
out.mkdir(parents=True, exist_ok=True)
binary = out / 'dri1_irq_test'
subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-fsanitize=' + san,
                '-fno-sanitize-recover=undefined', '-I', str(ROOT / 'src/kernel/include'),
                str(ROOT / 'tests/host/dri1_irq_test.c'), str(ROOT / 'src/kernel/drivers/video/drm/dri1_irq.c'),
                '-o', str(binary)], check=True)
subprocess.run([str(binary)], check=True)
# The kernel platform (dri1_irq_kernel.c) over registry, IRQ chain and kwait models.
kbinary = out / 'dri1_irq_kernel_test'
subprocess.run(['clang', '-std=gnu11', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-fsanitize=' + san,
                '-fno-sanitize-recover=undefined', '-I', str(ROOT / 'src/kernel/include'),
                str(ROOT / 'tests/host/dri1_irq_kernel_test.c'), str(ROOT / 'src/kernel/drivers/video/drm/dri1_irq.c'),
                '-o', str(kbinary)], check=True)
subprocess.run([str(kbinary)], check=True)
flags = runpy.run_path(str(ROOT / 'scripts/build_kernel.py'))['CFLAGS']
for unit in ('dri1_irq.c', 'dri1_irq_kernel.c'):
    subprocess.run(['clang', *flags, '-I', str(ROOT / 'src/kernel/include'), '-c',
                    str(ROOT / 'src/kernel/drivers/video/drm' / unit), '-o', str(out / unit.replace('.c', '.o'))],
                   check=True)
print('dri1 interrupt core: kernel objects (dri1_irq.o, dri1_irq_kernel.o) PASS')
