"""Host-only hardware page and FAT32 cut/recovery model; no QEMU."""
import os
import runpy
from pathlib import Path
import subprocess
import tempfile
import unittest
ROOT = Path(__file__).resolve().parents[2]
class HardwareCheckTests(unittest.TestCase):
    def test_smi_measurement_and_restore(self):
        folder = ROOT / 'build/host'
        folder.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='smi-page-', dir=folder) as directory:
            temp = Path(directory)
            source = (ROOT / 'src/kernel/core/timing.c').read_text()
            begin = source.index('static inline uint64_t rdtsc(void)')
            end = source.index('\nvoid crit_begin(void)', begin)
            (temp / 'latency_timing.inc').write_text(source[:begin] + source[end:])
            binary = temp / 'smi-page'
            subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                            '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections',
                            '-fsanitize=address,undefined', '-fno-sanitize-recover=undefined',
                            '-I', str(ROOT / 'src/kernel/include'), '-I', str(temp),
                            str(ROOT / 'tests/host/hardware_check_smi_test.c'),
                            str(ROOT / 'src/kernel/lib/fmt.c'), '-o', str(binary)], check=True)
            subprocess.run([str(binary)], check=True, env={**os.environ, 'ASAN_OPTIONS':'detect_leaks=0'})

    def test_smi_attribution(self):
        # f1-94: production SMI attribution/mitigation with simulated ports.
        folder = ROOT / 'build/host'
        folder.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='smi-attribution-', dir=folder) as directory:
            binary = Path(directory) / 'smi-attribution'
            subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                            '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections',
                            '-fsanitize=address,undefined', '-fno-sanitize-recover=undefined',
                            '-I', str(ROOT / 'src/kernel/include'),
                            str(ROOT / 'tests/host/smi_attribution_test.c'),
                            str(ROOT / 'src/kernel/lib/fmt.c'), '-o', str(binary)], check=True)
            subprocess.run([str(binary)], check=True, env={**os.environ, 'ASAN_OPTIONS':'detect_leaks=0'})

    def test_serial_transmit_page(self):
        folder = ROOT / 'build/host'
        folder.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='serial-page-', dir=folder) as directory:
            temp = Path(directory)
            source = (ROOT / 'src/kernel/core/hardware_check.c').read_text()
            begin = source.index('static void serial_check(')
            end = source.index('\n/* One DM9 dispatch', begin)
            (temp / 'serial_page.inc').write_text(source[begin:end])
            binary = temp / 'serial-page'
            subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                            '-fsanitize=address,undefined', '-pthread',
                            '-I', str(ROOT / 'src/kernel/include'), '-I', str(temp),
                            str(ROOT / 'tests/host/serial_page_test.c'),
                            str(ROOT / 'src/kernel/lib/fmt.c'), '-o', str(binary)], check=True)
            subprocess.run([str(binary)], check=True, env={**os.environ, 'ASAN_OPTIONS':'detect_leaks=0'})

    def test_live_items(self):
        folder=ROOT/'build/host'; folder.mkdir(parents=True,exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='hwcheck-items-',dir=folder) as temp:
            binary=Path(temp)/'items'
            subprocess.run(['clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror',
                '-DFS_HOST','-D_POSIX_C_SOURCE=200809L','-pthread',
                '-ffunction-sections','-fdata-sections','-Wl,--gc-sections','-fsanitize=address,undefined',
                '-I',str(ROOT/'src/kernel/include'),str(ROOT/'tests/host/hardware_check_runtime_test.c'),
                str(ROOT/'src/kernel/core/hardware_check_model.c'),
                str(ROOT/'src/kernel/probes/cache_status.c'),
                str(ROOT/'src/kernel/core/hardware_check_usb.c'),
                str(ROOT/'src/kernel/lib/fmt.c'),'-o',str(binary)],check=True)
            subprocess.run([str(binary)],check=True,env={**os.environ,'ASAN_OPTIONS':'detect_leaks=0'})

    def test_usb_enumeration_budget(self):
        folder = ROOT / 'build/host'
        folder.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='hwcheck-usb-', dir=folder) as temp:
            binary = Path(temp) / 'check'
            sources = ['tests/host/hardware_check_usb_test.c', 'src/kernel/core/hardware_check_usb.c',
                       'src/kernel/fs/fs_port.c', 'src/kernel/lib/fmt.c']
            subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                            '-DFS_HOST', '-D_POSIX_C_SOURCE=200809L', '-pthread',
                            '-fsanitize=address,undefined', '-fno-sanitize-recover=undefined',
                            '-I', str(ROOT / 'src/kernel/include'), *[str(ROOT / s) for s in sources],
                            '-o', str(binary)], check=True)
            subprocess.run([str(binary)], check=True, env={**os.environ, 'ASAN_OPTIONS':'detect_leaks=0'})

    def test_page_and_crash_volume(self):
        folder = ROOT / 'build/host'
        folder.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='hwcheck-', dir=folder) as temp:
            binary = Path(temp) / 'check'
            sources = ['tests/host/hardware_check_test.c', 'src/kernel/core/hardware_check_model.c',
                       'src/kernel/core/hardware_check_storage.c', 'src/kernel/lib/fmt.c',
                       *(f'src/kernel/fs/{s}.c' for s in ('fs_port', 'blkreq', 'cache', 'fat', 'vfs', 'path', 'fs_ro', 'iso9660'))]
            subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                            '-DFS_HOST', '-D_POSIX_C_SOURCE=200809L', '-pthread',
                            '-fsanitize=address,undefined', '-fno-sanitize-recover=undefined',
                            '-I', str(ROOT / 'src/kernel/include'), *[str(ROOT / s) for s in sources],
                            '-o', str(binary)], check=True)
            subprocess.run([str(binary)], check=True, env={**os.environ, 'ASAN_OPTIONS':'detect_leaks=0'})
    def test_boot_wiring(self):
        menu=(ROOT/'src/boot/ciukldr/menu.inc').read_text()
        self.assertIn('H Hardware / P Probe',menu) # 79-column title; the hint line spells out 'Hardware check'
        self.assertIn('H for Hardware check',menu)
        self.assertIn('je .hardware',menu)
        probes=(ROOT/'src/kernel/probes/probes.c').read_text()
        self.assertLess(probes.index('hardware_check_run();'),probes.index('supervisor_bootstrap();'))
        init=(ROOT/'src/kernel/core/init.c').read_text()
        self.assertIn('fbdev_accel_schedule && !(g_boot.flags & CBI_F_HW_CHECK)',init)

class SavageSweepTests(unittest.TestCase):
    def test_register_matrix(self):
        folder=ROOT/'build/host'; folder.mkdir(parents=True,exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='savage-sweep-',dir=folder) as temp:
            binary=Path(temp)/'sweep'
            source=(ROOT/'tests/host/savage2d_test.c').read_text()
            (Path(temp)/'savage_fullscreen_fixture.inc').write_text(source.replace('\nint main(void)\n','\nint savage_regression_main(void)\n'))
            dependencies=runpy.run_path(str(ROOT/'tests/host/test_savage_owner.py'))['sources']()
            subprocess.run(['clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror',
                '-Wno-unused-parameter','-DFS_HOST','-D_POSIX_C_SOURCE=200809L','-pthread',
                '-ffunction-sections','-fdata-sections','-Wl,--gc-sections','-fsanitize=address,undefined',
                '-I',str(ROOT/'src/kernel/include'),'-I',temp,'-I',str(ROOT/'tests/host'),str(ROOT/'tests/host/savage_sweep_test.c'),
                *map(str,dependencies),str(ROOT/'src/kernel/lib/fmt.c'),'-o',str(binary)],check=True)
            subprocess.run([str(binary)],check=True,env={**os.environ,'ASAN_OPTIONS':'detect_leaks=0'})

if __name__=='__main__': unittest.main()
