"""fx-accellost2/3: six charged owners and production marker-worker/registry restore.

UBSan by default; optional ASan retains default leak detection.
"""
from pathlib import Path
import os
import re
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / 'build/host/accellost'


class AccelLostTests(unittest.TestCase):
    def worker_families(self, tmp):
        # Read production descriptor metadata, including SiS's macro expansion.
        # The fixture substitutes hardware hooks, never the worker/DM8/registry.
        families = (
            ('radeon2d/driver.c', 'radeon2d', '3d-radeon', 0x1002, 0x5159),
            ('matrox/driver.c', 'matrox', '3d-matrox', 0x102b, 0x0525),
            ('sis/register.c', 'sis300', '3d-sis300', 0x1039, 0x0300),
            ('tdfx/driver.c', 'tdfx', '3d-tdfx', 0x121a, 0x0005),
            ('unichrome/driver.c', 'unichrome', '3d-unichrome', 0x1106, 0x3122),
            ('vmwaresvga/driver.c', 'vmwaresvga', '3d-vmwaresvga', 0x15ad, 0x0405))
        rows = []
        for source, name, three, vendor, device in families:
            text = subprocess.check_output(['clang', '-ffreestanding', '-E', '-P',
                '-I', str(ROOT/'src/kernel/include'),
                str(ROOT/'src/kernel/drivers/video'/source)], text=True)
            body = re.search(r'const struct display_driver\s+' + name + r'_driver\s*=\s*\{(.*?)\};', text, re.S)[1]
            paths = re.search(r'\.attempt_files\s*=\s*\{([^}]+)\}', body)[1]
            mask = re.search(r'\.attempt_3d_mask\s*=\s*([^,]+)', body)[1]
            retire = re.search(r'\.attempt_retire\s*=\s*(\w+)', body)
            self.assertEqual(retire[1] if retire else None,
                             'tdfx3d_owner_retire_marker' if name == 'tdfx' else None)
            rows.append(f'{{"{name}","{three}",{vendor},{device},{{{paths}}},{mask},{int(bool(retire))}}},')
        (Path(tmp)/'accellost_worker_families.inc').write_text('\n'.join(rows)+'\n')

    def run_worker(self, tmp, family=None):
        binary = Path(tmp)/('worker' if family is None else f'healthy-{family}')
        extra = [] if family is None else [f'-DHEALTHY_FAMILY={family}',
            str(ROOT/'tests/host/accellost_healthy_owner_fixture.c'),
            str(ROOT/'src/kernel/drivers/video/render3d.c'),
            str(ROOT/'src/kernel/drivers/video/render3d_scalar.c')]
        if family == 3:
            # Keep the owner's strict unexpected-yield hook, rather than
            # also defining the framebuffer fixture's default no-op hook.
            extra.append('-DFBDEV_FIXTURE_EXTERNAL_PREEMPT')
        subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                '-Wno-unused-function', '-Wno-unused-variable', '-ffunction-sections',
                '-fdata-sections', '-Wl,--gc-sections',
                '-fsanitize=' + ('address,undefined' if os.getenv('CIUKI_DISPLAY_ASAN') else 'undefined'),
                '-fno-sanitize-recover=all', '-I', tmp, '-I', str(ROOT/'src/kernel/include'),
                str(ROOT/'tests/host/accellost_worker_test.c'),
                str(ROOT/'src/kernel/drivers/video/attempt.c'), str(ROOT/'src/kernel/lib/fmt.c'),
                *extra, '-lm', '-o', str(binary)], check=True)
        subprocess.run([str(binary)], check=True)

    def test_marker_worker(self):
        OUT.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='worker-', dir=OUT) as tmp:
            self.worker_families(tmp)
            self.run_worker(tmp)

    def test_healthy_marker_worker(self):
        OUT.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='healthy-worker-', dir=OUT) as tmp:
            self.worker_families(tmp)
            for family in range(6):
                with self.subTest(family=family):
                    self.run_worker(tmp, family)

    def test_charged_owners(self):
        OUT.mkdir(parents=True, exist_ok=True)
        for family in ('RADEON', 'MATROX', 'SIS', 'TDFX', 'UNICHROME', 'VMWARE'):
            with self.subTest(family=family):
                binary = OUT / family.lower()
                subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                    '-Wno-unused-function', '-Wno-unused-variable', '-ffunction-sections',
                    '-fdata-sections', '-Wl,--gc-sections',
                    '-fsanitize=' + ('address,undefined' if os.getenv('CIUKI_DISPLAY_ASAN') else 'undefined'),
                    '-fno-sanitize-recover=all', '-DLOST_' + family,
                    '-I', str(ROOT / 'src/kernel/include'),
                    str(ROOT / 'tests/host/accellost_owner_test.c'), '-o', str(binary)], check=True)
                subprocess.run([str(binary)], check=True)


if __name__ == '__main__':
    unittest.main()
