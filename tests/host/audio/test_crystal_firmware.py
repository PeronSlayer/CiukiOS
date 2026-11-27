"""Byte oracle against ALSA's original executable generator, not our parser."""
import runpy
import subprocess
import tempfile
from pathlib import Path
import unittest
ROOT = Path(__file__).resolve().parents[3]
PACKER = runpy.run_path(str(ROOT / 'src/kernel/drivers/crystal/firmware.py'))


class CrystalFirmware(unittest.TestCase):
    def test_upstream_generator_and_committed_bytes(self):
        with tempfile.TemporaryDirectory(prefix='crystal-fw-') as directory:
            scratch = Path(directory)
            generator = scratch / 'generate'
            subprocess.run(['clang', '-O2', str(ROOT / 'third_party/linux-crystal/firmware/cs46xx/cs46xx-fw.c'), '-o', str(generator)], check=True)
            subprocess.run([str(generator)], cwd=scratch, check=True)
            for name in PACKER['NAMES']:
                with self.subTest(module=name):
                    self.assertEqual((scratch / name).read_bytes(), PACKER['pack'](name))
            self.assertEqual((ROOT / 'src/kernel/drivers/crystal/firmware.inc').read_text(), PACKER['render']())


if __name__ == '__main__':
    unittest.main()
