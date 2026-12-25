"""fx-os-textaccess review regressions: production native editor boundaries."""
from pathlib import Path
import os
import subprocess
import tempfile
import unittest
from . import icon_assets
from .test_deskui import TOOLKIT
from .test_wordpad import CORE, IMPORT

ROOT = Path(__file__).resolve().parents[3]

class TextAccessReviewTests(unittest.TestCase):
    def build_run(self, name, sources, extra=(), args=()):
        parent=ROOT/'build/host';parent.mkdir(parents=True,exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='textaccess-review-',dir=parent) as tmp:
            work=Path(tmp);(work/'include').mkdir()
            (work/'include/ciuki').symlink_to(ROOT/'sdk/sysroot-overlay/include/ciuki',target_is_directory=True)
            common=[*TOOLKIT,'apps/desktop/protocol.c','apps/libdeskui/clipboard.c','apps/libdeskui/clipstore.c',
                    'tests/host/desktop/resize_transport.c','tests/host/desktop/resize_client.c']
            binary=work/name
            subprocess.run(['clang','-std=c17','-D_POSIX_C_SOURCE=200809L','-O1','-g','-Wall','-Wextra','-Werror',
                '-Wno-unused-function','-Wno-macro-redefined','-fsanitize=address,undefined','-fno-sanitize-recover=all',
                '-ffunction-sections','-fdata-sections','-Wl,--gc-sections','-include',str(ROOT/'tests/host/desktop/replay_base.h'),
                '-I',str(ROOT/'apps/wordpad'),'-I',str(ROOT/'src/kernel/include'),'-I',str(work/'include'),*icon_assets.defines(),
                *(str(ROOT/s) for s in dict.fromkeys([*common,*sources])),*extra,'-pthread','-lm','-o',str(binary)],check=True)
            result=subprocess.run([binary,*args],capture_output=True,text=True,timeout=30,
                                  env=dict(os.environ,ASAN_OPTIONS='detect_leaks=1'))
            print(result.stdout,end='');self.assertEqual(result.returncode,0,result.stdout+result.stderr)

    def test_wordpad_document_caret(self):
        self.build_run('wordpad-caret',[
            *(f'apps/desktop/{n}.c' for n in ('client','input','shell','access','access_desktop','autoplay',
                'autoplay_content','folder','settings','power_policy','wallpaper','keymap','clipboard')),
            'apps/files/model.c','apps/files/transfer.c',*CORE,*IMPORT,'apps/wordpad/app.c','apps/ciuknote/doc.c',
            'apps/wordpad/image.c','apps/libdeskui/metafile.c','apps/libdeskui/mediaobj.c',
            'apps/libprint/print.c', 'tests/host/desktop/print_spawn_stub.c','apps/libprint/render.c','apps/libdeskui/recent.c','apps/libdeskui/keymap.c',
            'tests/host/desktop/wordpad_caret_test.c'])

    def test_ciuknote_font_discovery_after_first_frame(self):
        from .test_ciuknote import load
        ft=load('textaccess_review_ft',ROOT/'sdk/freetype/build.py')
        self.build_run('note-font-startup',[
            'apps/ciuknote/app.c','apps/ciuknote/doc.c','apps/ciuknote/fonts.c',
            'apps/libdeskui/text_ttf.c','sdk/libfont/font.c',
            'tests/host/desktop/ciuknote_font_startup_test.c'],
            extra=[*ft.includes(),str(ft.host()),'-Wl,--wrap=cn_fonts_setup','-Wl,--wrap=opendir','-Wl,--wrap=du_clip_available'],
            args=[str(ROOT/'assets/fonts/liberation')])

if __name__=='__main__':unittest.main()
