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

fx-bootmap (docs/validation/fx-bootmap.md) extends the class: per-device
display state (i810 2D engine and 3D owner, i740 engine, Mach64, UniChrome,
VMware SVGA and Savage 3D owners), the AGP port's PCI tables, the NIC records,
the socket request table, the signal thread sidecars and every transient
kernel VFS table (struct vfs_table, about 20 KiB each) now take NORMAL pages
at probe or subsystem init. Objects that must exist before the memory
manager (the boot log's protected capture) are listed in KEPT with the reason.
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
# 2D owner record is used by the IRQ-side presenter paths and stays in .bss;
# the bounded UART fallback captures output before pmm_init.
KEPT = {'src/kernel/drivers/video/s3savage/owner.c': {'engine'},
        'src/kernel/core/serial.c': {'early_uart_log'}}

VIDEO = SRC / 'drivers/video'
# The generic kernel units (build_kernel.py compiles them with the lwIP and
# kernel include paths).
GENERIC = [
    SRC / 'core/timing.c', SRC / 'core/console.c', SRC / 'core/serial.c',
    SRC / 'fs/owner_system.c', SRC / 'audio/vm_source.c', SRC / 'proc/lease_input.c',
    SRC / 'core/registry.c', SRC / 'probes/registry_probe.c', SRC / 'fs/mount.c',
    SRC / 'core/display_present.c', SRC / 'core/netlog.c', SRC / 'drivers/ata.c',
    SRC / 'drivers/joystick_settings.c', SRC / 'audio/midi_service.c',
    SRC / 'vm/dosvm_cdaudio.c', SRC / 'vm/dosvm_programs.c',
    SRC / 'probes/play_observer.c', SRC / 'proc/win32/imagecache.c',
    SRC / 'proc/win32/syscall.c',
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
    # fx-bootmap: per-device display state allocated at bind/qualification.
    VIDEO / 'i810/driver.c', VIDEO / 'i810/i8103d_owner.c', VIDEO / 'i740/driver.c',
    VIDEO / 'mach64/mach64_3d_owner.c', VIDEO / 'unichrome/unichrome3d_owner.c',
    VIDEO / 'vmwaresvga/vmwaresvga3d_owner.c', VIDEO / 's3savage/savage3d_owner.c',
    SRC / 'drivers/agpgart.c', SRC / 'drivers/net.c', SRC / 'net/lwip/sockets.c',
    SRC / 'proc/signal.c', SRC / 'net/lwip_handoff.c', SRC / 'net/lwip/sys_arch.c',
    SRC / 'net/lwip/ppp_port.c', SRC / 'vm/dosvm_network.c', SRC / 'core/blackbox.c',
    SRC / 'core/devices.c',
    # fx-bootmap: transient VFS tables (fs/vfs_table_pages.h).
    SRC / 'core/bootlog.c', SRC / 'core/system_settings.c', SRC / 'core/hardware_check_storage.c',
    SRC / 'core/selftest_checks.c', SRC / 'audio/audio_dev.c', SRC / 'audio/registry_master.c',
    SRC / 'drivers/joystick_storage.c', SRC / 'net/settings.c', SRC / 'net/bridge_runtime.c',
    SRC / 'vm/dosvm_selftest.c', SRC / 'vm/dosvm_disk.c', SRC / 'fs/native_activation.c',
    SRC / 'probes/probes.c', SRC / 'probes/fat_probes.c', SRC / 'probes/f3_probes_titles.c',
    SRC / 'probes/f3_probes_dos_conformance.c', SRC / 'probes/f4_probes_media.c',
    SRC / 'probes/selftest.c', SRC / 'probes/f2_probes_files.c', SRC / 'probes/f2_probes_desktop.c',
]


def generic_flags():
    lwip = runpy.run_path(str(SRC / 'net/lwip/build.py'))
    includes = lwip['includes'](lwip['source']())
    # The build identity build_kernel.py passes to every generic unit (the
    # self-test record needs it); payload blobs stay optional (#ifdef).
    identity = ['-DCIUKI_BUILD_ID="statics"', '-DCIUKI_BUILD_HEX8="00000000"', '-DCIUKI_VERSION="0"',
                '-DCIUKI_VERSION_FULL="0"', '-DCIUKI_BUILD_EPOCH=0LL', '-DCIUKI_BUILD_NUMBER=0',
                '-DCIUKI_BUILD_DIRTY=1']
    return [*BUILD['CFLAGS'], *includes, '-I', str(SRC / 'net/lwip/libc'), *identity, '-I', str(SRC / 'include')]


def agp_port():
    """The Linux agpgart platform port, compiled as the AGP recipe does."""
    recipe = runpy.run_path(str(SRC / 'drivers/agp/build.py'))
    source = next(c for c in recipe['sources']() if c.name == 'linux_port.c')
    return source, [*BUILD['CFLAGS'], *recipe['flags'](), *recipe['includes']()]


def acpi_inventory(directory):
    """The ACPI firmware inventory, compiled as the ACPICA recipe does."""
    recipe = runpy.run_path(str(SRC / 'acpi/build.py'))
    out = Path(directory) / 'acpica'
    recipe['prepare'](out)
    return SRC / 'acpi/inventory.c', [*BUILD['CFLAGS'], *recipe['flags'](out)]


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
        units = [(c, flags) for c in GENERIC] + [mach64_preinit(), agp_port()]
        units.append((SRC / 'drivers/audiomore/pnp_port.c',
                      flags + ['-I', str(SRC / 'drivers/audiomore/compat')]))
        with tempfile.TemporaryDirectory(prefix='boot-statics-', dir=out) as directory:
            temp = Path(directory)
            units.append(acpi_inventory(temp))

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
                allowed = KEPT.get(name, set())
                found = [f'{symbol} ({size} bytes)' for symbol, size in found if symbol not in allowed]
                self.assertEqual(found, [], f'{name} keeps boot-map image storage of 16 KiB or more')


if __name__ == '__main__':
    unittest.main()
