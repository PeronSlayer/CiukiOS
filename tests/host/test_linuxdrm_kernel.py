#!/usr/bin/env python3
"""fx-svga round 4: host tier of the kernel's linuxdrm platform
(src/kernel/drivers/video/linuxdrm/kernel.c, gpu-platform-complete.md 12.1)
and of the kernel files that bind the first whole module (the adapter, the
SVGA II 3D owner): the platform on a fake PMM/ledger/linear map under
ASan+UBSan, then every one of them compiled with the scripts/build_kernel.py
flags (-Werror, 4 KiB frame limit), as the kernel build compiles them."""
from pathlib import Path
import os
import runpy
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]
VIDEO = ROOT / 'src/kernel/drivers/video'
SAN = ['-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-fno-omit-frame-pointer']


def run(cmd, **kw):
    return subprocess.run([str(c) for c in cmd], check=True, **kw)


def main():
    folder = ROOT / 'build/host'
    folder.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix='linuxdrm-kernel-', dir=folder) as tmp:
        binary = Path(tmp) / 'linuxdrm_kernel_test'
        run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror', *SAN, '-I', ROOT, '-I',
             ROOT / 'src/kernel/include', ROOT / 'tests/host/linuxdrm_kernel_test.c', VIDEO / 'linuxdrm/kernel.c',
             VIDEO / 'linuxdrm/stolen_kernel.c', VIDEO / 'historical/dma_pool.c',
             '-o', binary])
        run([binary])
        # Review r2 finding 1 (fx-radeonops): the same test as an i686
        # binary with the PC Card port's kernel platform linked, so the
        # CardBus allocator's own pcp_space_busy sees the stolen-memory
        # claim. The port's other entry points (threads, waits, timers,
        # ATA/COM hot-plug) are never called here and stay unresolved.
        pcmcia = Path(tmp) / 'linuxdrm_kernel_test_pcmcia'
        run(['clang', '-m32', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror', *SAN, '-DLDK_TEST_PCMCIA',
             '-I', ROOT, '-I', ROOT / 'src/kernel/include', ROOT / 'tests/host/linuxdrm_kernel_test.c',
             VIDEO / 'linuxdrm/kernel.c', VIDEO / 'linuxdrm/stolen_kernel.c', VIDEO / 'historical/dma_pool.c',
             ROOT / 'src/kernel/drivers/pcmcia/kernel_platform.c', '-Wl,--unresolved-symbols=ignore-all', '-Wl,-z,lazy',
             '-o', pcmcia])
        if os.environ.get('CIUKI_SKIP_I386') == '1':
            print('SKIP linuxdrm i386 PC Card runtime; target compiled, lead reruns outside sandbox', flush=True)
        else:
            run([pcmcia])
        run([binary, 'acpi-unsettled'])          # fx-intelops round 2: the bounded ACPI settle wait
        # Round 6 (N6): the kernel's firmware hook on a model of the
        # FIRMWARE folder, with the kernel's own SHA-256.
        fw = Path(tmp) / 'linuxdrm_firmware_kernel_test'
        run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror', *SAN, '-I', ROOT / 'src/kernel/include',
             ROOT / 'tests/host/linuxdrm_firmware_kernel_test.c', VIDEO / 'linuxdrm/firmware_kernel.c',
             ROOT / 'src/kernel/lib/sha256.c', '-o', fw])
        run([fw])
        # fx-r300 round 8: the kernel platform's AGP seam over a fake
        # agpgart port and PCI registry (a second process: the refused
        # bring-up, the seam's per-boot state).
        agp = Path(tmp) / 'linuxdrm_agp_kernel_test'
        run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror', *SAN, '-I', ROOT / 'src/kernel/include',
             ROOT / 'tests/host/linuxdrm_agp_kernel_test.c', VIDEO / 'linuxdrm/agp_kernel.c', '-o', agp])
        run([agp])
        run([agp, 'refused'])
        for mode in ('bound', 'bound-refused', 'bound-free', 'bound-release'):
            run([agp, mode])
        kflags = runpy.run_path(str(ROOT / 'scripts/build_kernel.py'))['CFLAGS']
        for source in (VIDEO / 'linuxdrm/kernel.c', VIDEO / 'linuxdrm/adapter.c', VIDEO / 'linuxdrm/irq_kernel.c',
                       VIDEO / 'linuxdrm/firmware_kernel.c', VIDEO / 'linuxdrm/agp_kernel.c',
                       VIDEO / 'linuxdrm/stolen_kernel.c',   # fx-gpunv review r1: the shared stolen-memory answer
                       VIDEO / 'linuxdrm/native_ddx.c',
                       VIDEO / 'vmwaresvga/vmwgfx_owner.c',
                       VIDEO / 'vmwaresvga/driver.c', VIDEO / 'vmwaresvga/io.c', VIDEO / 'vmwaresvga/ddx.c'):
            run(['clang', *kflags, '-I', ROOT / 'src/kernel/include', '-c', source, '-o',
                 Path(tmp) / (source.parent.name + '_' + source.stem + '.o')])
        undefined = subprocess.run(['llvm-nm', '-u', Path(tmp) / 'linuxdrm_kernel.o'], capture_output=True, text=True,
                                   check=True).stdout.split()
        assert 'linuxdrm_init' in undefined and 'kmalloc' in undefined and 'pmm_alloc_contig_aligned' in undefined, undefined
        stolen = subprocess.run(['llvm-nm', '-u', Path(tmp) / 'linuxdrm_kernel.o'], capture_output=True, text=True,
                                check=True).stdout.split()
        assert 'display_stolen_memory' in stolen and 'pmm_is_reserved' not in stolen, stolen   # the wrapper only
    print('kernel files of the first whole module (kernel.c, adapter.c, irq_kernel.c, firmware_kernel.c, agp_kernel.c, '
          'stolen_kernel.c, vmwgfx_owner.c, driver.c, io.c, ddx.c) build with the kernel flags PASS')


main()
