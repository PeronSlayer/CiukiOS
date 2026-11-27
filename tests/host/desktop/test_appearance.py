"""G23 appearance behavior, independent of screenshot digests."""
from pathlib import Path
import os
import subprocess
import unittest
ROOT=Path(__file__).resolve().parents[3]
class AppearanceTests(unittest.TestCase):
    def test_glyph_cache(self):
        out=ROOT/'build/host/glyph-cache';out.mkdir(parents=True,exist_ok=True)
        binary=out/'glyph-cache'
        subprocess.run(['clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror',
                        '-fsanitize=address,undefined','-fno-sanitize-recover=all',
                        '-I'+str(ROOT/'apps/desktop'),
                        str(ROOT/'tests/host/desktop/glyph_cache_test.c'),
                        str(ROOT/'apps/desktop/settings.c'),'-o',str(binary)],check=True)
        subprocess.run([binary],check=True)

    def test_i686_glyph_code_has_no_wide_division(self):
        out=ROOT/'build/host/glyph-cache';out.mkdir(parents=True,exist_ok=True)
        obj=out/'theme-i686.o'
        sdk=Path(os.environ.get('CIUKI_SDK',ROOT/'build/tools/ciuki-sdk'))
        self.assertTrue((sdk/'sysroot/include/stdio.h').is_file(),
                        'Installed SDK headers required; set CIUKI_SDK to an existing SDK')
        subprocess.run(['clang','--target=i686-unknown-elf','-march=pentiumpro',
                        '-std=c17','-O2','-ffreestanding','-fno-pic','-fno-pie',
                        '-I'+str(ROOT/'sdk/sysroot-overlay/include'),
                        '-I'+str(sdk/'sysroot/include'),
                        '-I'+str(ROOT/'apps/desktop'),'-c',str(ROOT/'apps/desktop/theme.c'),
                        '-o',str(obj)],check=True)
        symbols=subprocess.run(['nm','-u',str(obj)],check=True,capture_output=True,text=True).stdout
        self.assertNotRegex(symbols,r'__(?:u?div|u?mod|u?divmod)di[34]')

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
    def test_text_zoom(self):
        """fx-ciukigram2: per-application text size through DESK_FONT_ZOOMED font ids."""
        out=ROOT/'build/host/text-zoom';out.mkdir(parents=True,exist_ok=True)
        binary=out/'text-zoom'
        subprocess.run(['clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror',
                        '-fsanitize=address,undefined','-fno-sanitize-recover=all',
                        '-I'+str(ROOT/'apps/desktop'),
                        *[str(ROOT/p) for p in ('tests/host/desktop/text_zoom_test.c','apps/desktop/settings.c','apps/desktop/theme.c')],
                        '-o',str(binary)],check=True)
        result=subprocess.run([binary],check=False,capture_output=True,text=True)
        self.assertEqual(result.returncode,0,result.stderr)
        self.assertIn('PASS text zoom',result.stdout)
if __name__=='__main__': unittest.main()
