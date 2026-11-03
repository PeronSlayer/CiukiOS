"""fx-accellost2: six actual owner stops; UBSan; optional ASan retains default leak detection."""
from pathlib import Path
import os
import subprocess
import unittest

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / 'build/host/accellost'


class AccelLostTests(unittest.TestCase):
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
