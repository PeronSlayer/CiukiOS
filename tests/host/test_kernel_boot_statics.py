"""lowmem2: driver and diagnostic buffers stay out of the kernel image.

Every byte of image .data/.bss is resident inside the 16 MiB boot map
(scripts/build_kernel.py check_boot_memory). The translation units below
used to carry static buffers of 16 KiB or more that only the present card's
driver, or one diagnostic, ever uses: the three X.Org DDX arenas (Mach64,
3dfx, S3 ViRGE), ATIPreInit's 64 KiB BIOS image, eighteen display-driver
activation-marker VFS tables, the timing stall record, the USB host records
and the Savage configuration-sweep engine record. They now take NORMAL pages
when used (<ciuki/kpages.h>, fs/vfs_table_pages.h). This test compiles each
unit with the kernel's code-generation flags and fails on any defined data
or bss object of 16 KiB or more, naming it.
docs/validation/lowmem2.md records the sizes and the decisions.
"""
from concurrent.futures import ThreadPoolExecutor
import os
from pathlib import Path
import runpy
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
SRC = ROOT / 'src/kernel'
BUILD = runpy.run_path(str(ROOT / 'scripts/build_kernel.py'))
LIMIT = 16 * 1024
# Resident records of 16 KiB or more these units keep on purpose: the Savage
# 2D owner record is used by the IRQ-side presenter paths and stays in .bss.
KEPT = {'src/kernel/drivers/video/s3savage/owner.c': {'engine'}}

VIDEO = SRC / 'drivers/video'
# The generic kernel units (build_kernel.py compiles them with the lwIP and
# kernel include paths).
GENERIC = [
    SRC / 'core/timing.c',
    SRC / 'usb/usb_core.c',
    VIDEO / 'attempt.c', VIDEO / 'native.c',
    VIDEO / 'mach64/driver.c', VIDEO / 'mach64/ddx.c',
    VIDEO / 'tdfx/driver.c', VIDEO / 'tdfx/ddx.c',
    VIDEO / 's3virge/driver.c', VIDEO / 's3virge/ddx.c',
    VIDEO / 's3savage/owner.c',
    VIDEO / 'chipshiqv/chipshiqv.c', VIDEO / 'cirrus/driver.c', VIDEO / 'intel2d/driver.c',
    VIDEO / 'matrox/driver.c', VIDEO / 'neomagic/driver.c', VIDEO / 'nv2d/adapter.c',
    VIDEO / 'radeon2d/driver.c', VIDEO / 'rage128/driver.c', VIDEO / 'riva128/driver.c',
    VIDEO / 's3legacy/driver.c', VIDEO / 'sis/register.c', VIDEO / 'trident/driver.c',
    VIDEO / 'unichrome/driver.c', VIDEO / 'vmwaresvga/driver.c',
]


def generic_flags():
    lwip = runpy.run_path(str(SRC / 'net/lwip/build.py'))
    includes = lwip['includes'](lwip['source']())
    return [*BUILD['CFLAGS'], *includes, '-I', str(SRC / 'net/lwip/libc'), '-I', str(SRC / 'include')]


def mach64_preinit():
    """The generated ATIPreInit view, compiled as the Mach64 DDX recipe does."""
    recipe = runpy.run_path(str(VIDEO / 'mach64/build.py'))
    source = ROOT / 'third_party/xf86-video-mach64-6.9.7/ciuki/gen/atipreinit.c'
    return source, [*BUILD['CFLAGS'], *recipe['flags'](BUILD['KERNEL_FRAME_LIMIT']), *recipe['includes']()]


def large_objects(obj):
    out = subprocess.run(['llvm-nm', '-S', '--defined-only', str(obj)], capture_output=True, text=True,
                         check=True).stdout
    found = []
    for line in out.splitlines():
        fields = line.split()
        if len(fields) == 4 and fields[2] in 'bBdD' and int(fields[1], 16) >= LIMIT:
            found.append((fields[3], int(fields[1], 16)))
    return found


class KernelBootStaticsTest(unittest.TestCase):
    def test_moved_buffers_are_not_image_storage(self):
        out = ROOT / 'build/host'
        out.mkdir(parents=True, exist_ok=True)
        flags = generic_flags()
        units = [(c, flags) for c in GENERIC] + [mach64_preinit()]
        with tempfile.TemporaryDirectory(prefix='boot-statics-', dir=out) as directory:
            temp = Path(directory)

            def compile_one(item):
                index, (source, cflags) = item
                obj = temp / f'{index}_{source.stem}.o'
                result = subprocess.run(['clang', *cflags, '-c', str(source), '-o', str(obj)],
                                        capture_output=True, text=True)
                if result.returncode:
                    return source, None, result.stderr[-2000:]
                return source, large_objects(obj), ''

            with ThreadPoolExecutor(max_workers=min(8, os.cpu_count() or 1)) as pool:
                results = list(pool.map(compile_one, enumerate(units)))
        for source, found, error in results:
            name = str(source.relative_to(ROOT))
            with self.subTest(unit=name):
                self.assertIsNotNone(found, f'{name} does not compile for the kernel:\n{error}')
                found = [f'{symbol} ({size} bytes)' for symbol, size in found if symbol not in KEPT.get(name, ())]
                self.assertEqual(found, [], f'{name} keeps boot-map image storage of 16 KiB or more')


if __name__ == '__main__':
    unittest.main()
