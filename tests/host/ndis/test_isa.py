"""fx-ndis round 33 (agent E, lead decision 6): the non-PCI NDIS device path.

The Windows 98 Configuration Manager model (src/kernel/ndis/isa_cm.c) under
UBSan and ASan+UBSan, with the Windows 98 SE INFs and the owner's driver
pack as ignored, read-only LogConfig corpora when present."""
import os
from pathlib import Path
import subprocess
import unittest

ROOT = Path(__file__).resolve().parents[3]
OUT = ROOT / 'build/host/ndis/isa'
WIN98SE_INF = Path(os.environ.get('CIUKI_WIN98SE_INF', '/home/peronslayer/Desktop/CiukiOS/build/win98se/inf'))


def corpora():
    folders = [str(WIN98SE_INF)]
    pack = os.environ.get('CIUKI_DRIVER_PACK')
    pack = pack and os.path.realpath(pack)   # the pack reader refuses linked roots
    if pack:
        folders += [str(Path(pack) / 'UIU'), str(Path(pack) / 'Driver/D')]
    return folders


class IsaConfigurationManagerTests(unittest.TestCase):
    def test_firmware_resources(self):
        OUT.mkdir(parents=True, exist_ok=True)
        for sanitizers in ('undefined', 'address,undefined'):
            binary = OUT / ('firmware-' + sanitizers.replace(',', '-'))
            subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                            '-fsanitize=' + sanitizers, '-fno-sanitize-recover=all',
                            '-I.', '-Isrc/kernel/include', 'src/kernel/ndis/isa_cm.c',
                            'src/kernel/ndis/firmware_resources.c', 'tests/host/ndis/firmware_resources_test.c',
                            '-o', str(binary)], cwd=ROOT, check=True)
            result = subprocess.run([binary], cwd=ROOT, capture_output=True, text=True, timeout=30,
                                    env=dict(os.environ, ASAN_OPTIONS='detect_leaks=1'))
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn('PASS firmware resource streams', result.stdout)

    def run_cm(self, sanitizers):
        OUT.mkdir(parents=True, exist_ok=True)
        binary = OUT / ('isa-cm-' + sanitizers.replace(',', '-'))
        subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                        '-fsanitize=' + sanitizers, '-fno-sanitize-recover=all', '-I.', '-Isrc/kernel/include',
                        'src/kernel/ndis/isa_cm.c', 'src/kernel/ndis/pnp_resources.c',
                        'tests/host/ndis/isa_cm_test.c', '-o', str(binary)], cwd=ROOT, check=True)
        result = subprocess.run([binary, *corpora()], cwd=ROOT, capture_output=True, text=True, timeout=120,
                                env=dict(os.environ, ASAN_OPTIONS='detect_leaks=1'))
        self.assertEqual(result.returncode, 0, result.stdout[-4000:] + result.stderr[-4000:])
        for line in ('PASS round 33 LogConfig parsing and Configuration Manager allocation',
                     'PASS round 33 Resources tab values and resc parameters',
                     'PASS round 33 ISA resource lists',
                     'PASS round 33 persistent configuration record',
                     'PASS round 33 non-PCI device identities and ranking',
                     'PASS round 33 LogConfig corpora'):
            self.assertIn(line, result.stdout)
        if WIN98SE_INF.is_dir():
            self.assertIn('corpus %s: ' % WIN98SE_INF, result.stdout)
        return result.stdout

    def test_inventory_syscall(self):
        OUT.mkdir(parents=True, exist_ok=True)
        binary = OUT / 'isa-syscall'
        subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                        '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                        '-I.', '-Isrc/kernel/include', 'tests/host/ndis/isa_syscall_test.c',
                        '-o', str(binary)], cwd=ROOT, check=True)
        result = subprocess.run([binary], cwd=ROOT, capture_output=True, text=True, timeout=30,
                                env=dict(os.environ, ASAN_OPTIONS='detect_leaks=1'))
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn('PASS round 34 call 109', result.stdout)

    def test_cm_undefined(self):
        print(self.run_cm('undefined')[-1500:])

    def test_cm_sanitizers(self):
        self.run_cm('address,undefined')

    # The kernel glue (isa_kernel.c) with model registry and inventories.
    def run_kernel_glue(self, sanitizers):
        OUT.mkdir(parents=True, exist_ok=True)
        binary = OUT / ('isa-kernel-' + sanitizers.replace(',', '-'))
        subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                        '-fsanitize=' + sanitizers, '-fno-sanitize-recover=all', '-I.', '-Isrc/kernel/include',
                        'src/kernel/ndis/isa_cm.c', 'apps/control/driver_pack.c', 'apps/control/driver_pack_io.c',
                        'src/kernel/ndis/package.c', 'src/kernel/lib/sha256.c',
                        'tests/host/ndis/isa_kernel_test.c', '-o', str(binary)],
                       cwd=ROOT, check=True)
        result = subprocess.run([binary], cwd=ROOT, capture_output=True, text=True, timeout=60,
                                env=dict(os.environ, ASAN_OPTIONS='detect_leaks=1'))
        self.assertEqual(result.returncode, 0, result.stdout[-4000:] + result.stderr[-4000:])
        self.assertIn('PASS round 33 non-PCI candidates, allocation and claims', result.stdout)
        self.assertIn('PASS round 33 legacy devices from installed packages, LogConfig to the CM, attempt keys', result.stdout)

    # The importer (apps/control/driver_pack.c) for non-PCI devices.
    def run_importer(self, sanitizers):
        OUT.mkdir(parents=True, exist_ok=True)
        binary = OUT / ('isa-importer-' + sanitizers.replace(',', '-'))
        subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                        '-fsanitize=' + sanitizers, '-fno-sanitize-recover=all', '-I.', '-Isrc/kernel/include',
                        'apps/control/driver_pack.c', 'apps/control/driver_pack_io.c', 'src/kernel/ndis/package.c',
                        'src/kernel/lib/sha256.c', 'src/kernel/ndis/isa_cm.c', 'tests/host/ndis/isa_importer_test.c',
                        '-o', str(binary)], cwd=ROOT, check=True)
        pack = os.environ.get('CIUKI_DRIVER_PACK')
        pack = pack and os.path.realpath(pack)
        result = subprocess.run([binary, str(WIN98SE_INF), *([pack] if pack else [])], cwd=ROOT, capture_output=True, text=True, timeout=60,
                                env=dict(os.environ, ASAN_OPTIONS='detect_leaks=1'))
        self.assertEqual(result.returncode, 0, result.stdout[-4000:] + result.stderr[-4000:])
        self.assertIn('PASS round 33 non-PCI importer', result.stdout)
        self.assertIn('PASS round 34 Infrared class importer', result.stdout)
        if (WIN98SE_INF / 'netnovel.inf').exists():
            self.assertIn('PASS round 33 Windows 98 SE netnovel.inf NE2000 Compatible', result.stdout)
        return result.stdout

    def test_importer_undefined(self):
        print(self.run_importer('undefined')[-600:])

    def test_importer_sanitizers(self):
        self.run_importer('address,undefined')

    def test_kernel_glue_undefined(self):
        self.run_kernel_glue('undefined')

    def test_kernel_glue_sanitizers(self):
        self.run_kernel_glue('address,undefined')


if __name__ == '__main__':
    unittest.main()
