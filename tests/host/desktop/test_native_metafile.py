"""Bounded native metafile playback; no images or guest builds."""
from pathlib import Path
import subprocess
import unittest
ROOT = Path(__file__).resolve().parents[3]
class NativeMetafileTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        out = ROOT / 'build/host/metaview'
        out.mkdir(parents=True, exist_ok=True)
        binary = out / 'native-metafile'
        subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                        '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                        '-Wl,--wrap=malloc,--wrap=calloc,--wrap=free', '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections',
                        '-I', str(ROOT / 'src/kernel/include'),
                        *[str(ROOT / s) for s in ('apps/desktop/protocol.c', 'apps/libdeskui/metafile.c', 'apps/libdeskui/clipstore.c',
                                                 'tests/host/desktop/native_metafile_test.c')],
                        '-o', str(binary)], check=True)
        cls.binary = binary

    def test_pixels_and_bounds(self):
        subprocess.run([str(self.binary)], check=True)

    def test_smalltextout_fallback(self):
        subprocess.run([str(self.binary), 'smalltextout'], check=True)

    def test_final_clip_bounds(self):
        subprocess.run([str(self.binary), 'final-clip'], check=True)
if __name__ == '__main__':
    unittest.main()
