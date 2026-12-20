"""NDIS 3 Windows 9x full-MAC lifecycle and binding ownership model."""
import os
import subprocess
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
OUT = ROOT / 'build/host/ndis'


class FullMacTests(unittest.TestCase):
    def build_run(self, sanitizer, name):
        OUT.mkdir(parents=True, exist_ok=True)
        binary = OUT / name
        subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                        '-DCIUKI_NDIS_HOST_MODEL', '-ffunction-sections', '-fdata-sections',
                        '-fsanitize=' + sanitizer, '-fno-sanitize-recover=all',
                        '-I.', '-Isrc/kernel/include', '-Isdk/win32/include',
                        'src/kernel/ndis/fullmac.c', 'src/kernel/ndis/vxd.c', 'src/kernel/ndis/le.c', 'src/kernel/ndis/scan.c',
                        'tests/host/ndis/fullmac_test.c', '-Wl,--gc-sections', '-o', str(binary)],
                       cwd=ROOT, check=True)
        result = subprocess.run([binary], cwd=ROOT, capture_output=True, text=True, timeout=60,
                                env=dict(os.environ, ASAN_OPTIONS='detect_leaks=1'))
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn('PASS full-MAC registration', result.stdout)
        self.assertIn('PASS full-MAC invalid/stale/duplicate completion containment', result.stdout)
        self.assertIn('PASS full-MAC memory-bounded binding growth', result.stdout)
        print(result.stdout.strip())

    def test_address_undefined_leak(self):
        self.build_run('address,undefined', 'fullmac-asan')

    def test_undefined(self):
        self.build_run('undefined', 'fullmac-ubsan')

    def test_native_address_undefined_leak(self):
        OUT.mkdir(parents=True, exist_ok=True)
        binary = OUT / 'fullmac-native-asan'
        subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                        '-DCIUKI_NDIS_HOST_MODEL', '-ffunction-sections', '-fdata-sections',
                        '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                        '-I.', '-Isrc/kernel/include', '-Isdk/win32/include',
                        'src/kernel/ndis/fullmac.c', 'src/kernel/ndis/vxd.c', 'src/kernel/ndis/le.c', 'src/kernel/ndis/scan.c',
                        'src/kernel/ndis/channel.c', 'src/kernel/ndis/packet_ring.c', 'src/kernel/ndis/binding.c',
                        'src/kernel/ndis/sysdma.c',
                        'src/kernel/ndis/activation.c',
                        'tests/host/ndis/fullmac_native_test.c', '-Wl,--gc-sections', '-o', str(binary)],
                       cwd=ROOT, check=True)
        result = subprocess.run([binary], cwd=ROOT, capture_output=True, text=True, timeout=60,
                                env=dict(os.environ, ASAN_OPTIONS='detect_leaks=1'))
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn('PASS full-MAC native startup/OIDs', result.stdout)
        self.assertIn('PASS full-MAC malformed receive/resource lengths', result.stdout)
        print(result.stdout.strip())


if __name__ == '__main__':
    unittest.main()
