"""G23 appearance behavior, independent of screenshot digests."""
from pathlib import Path
import subprocess
import unittest
ROOT=Path(__file__).resolve().parents[3]
class AppearanceTests(unittest.TestCase):
    def test_appearance(self):
        out=ROOT/'build/host/appearance';out.mkdir(parents=True,exist_ok=True)
        binary=out/'appearance'
        subprocess.run(['clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror',
                        '-fsanitize=address,undefined','-fno-sanitize-recover=all',
                        '-I'+str(ROOT/'apps/desktop'),
                        *[str(ROOT/p) for p in ('tests/host/desktop/appearance_test.c','apps/desktop/settings.c','apps/desktop/theme.c')],
                        '-o',str(binary)],check=True)
        subprocess.run([binary],check=True)
    def test_glyph_scale_keeps_edges(self):
        """fx-shotfix1 item 1: scaled glyphs keep their bottom and top rows under every scheme."""
        out=ROOT/'build/host/glyph-scale';out.mkdir(parents=True,exist_ok=True)
        binary=out/'glyph-scale'
        subprocess.run(['clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror',
                        '-fsanitize=address,undefined','-fno-sanitize-recover=all',
                        '-I'+str(ROOT/'apps/desktop'),
                        *[str(ROOT/p) for p in ('tests/host/desktop/glyph_scale_test.c','apps/desktop/settings.c','apps/desktop/theme.c')],
                        '-o',str(binary)],check=True)
        result=subprocess.run([binary],check=False,capture_output=True,text=True)
        self.assertEqual(result.returncode,0,result.stderr)
        self.assertIn('PASS glyph scale',result.stdout)
if __name__=='__main__': unittest.main()
