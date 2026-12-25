"""PICS/Content Advisor through the actual browser DOM and rating consumers."""
# SPDX-License-Identifier: MIT
from pathlib import Path
import os
import subprocess
import tempfile
import unittest
ROOT=Path(__file__).resolve().parents[3]

import runpy
CONTROL_INCLUDES = runpy.run_path(str(ROOT / "tests/host/control_host.py"))["INCLUDES"]
BASE=ROOT/'build/external/netsurf-host'

def setUpModule():
    """fx-redsc: hold the shared NetSurf host-folder lock (sdk/netsurf/build.py,
    fx-redsb) for the whole module. Without it a parallel module's cache-miss
    rebuild deleted build/external/netsurf-host while this one linked against
    it (hostfull6 2026-11-23: missing prefix/lib/libbearssl.a)."""
    import importlib.util
    spec=importlib.util.spec_from_file_location('advisor_netsurf',ROOT/'sdk/netsurf/build.py')
    recipe=importlib.util.module_from_spec(spec);spec.loader.exec_module(recipe)
    recipe.build(host=True)

class AdvisorTests(unittest.TestCase):
    def test_custom_service_review_regression(self):
        parent=ROOT/'build/host';parent.mkdir(parents=True,exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='cp-rating-service-',dir=parent) as directory:
            work=Path(directory)
            for name in ('review-baseline','current'):
                binary=work/name
                extra=['-DCIUKI_RATING_REVIEW_BASELINE'] if name=='review-baseline' else []
                subprocess.run(['clang','-std=c17','-D_POSIX_C_SOURCE=200809L','-DCIUKI_HOST','-O1','-g','-Wall','-Wextra','-Werror',
                    '-fsanitize=address,undefined','-fno-sanitize-recover=all',*extra,'-I'+str(ROOT),'-I'+str(BASE/'prefix/include'),
                    str(ROOT/'tests/host/desktop/rating_service_test.c'),str(ROOT/'src/kernel/lib/sha256.c'),'-L'+str(BASE/'prefix/lib'),
                    '-ldom','-lhubbub','-lparserutils','-lwapcaplet','-lexpat','-o',str(binary)],check=True)
                result=subprocess.run([binary,work],capture_output=True,text=True,env=os.environ)
                if name=='review-baseline':
                    self.assertNotEqual(result.returncode,0);self.assertIn('pics_rating(label',result.stderr)
                    print('PASS review baseline: custom service labels cannot be admitted by prior implementation')
                else:
                    self.assertEqual(result.returncode,0,result.stdout+result.stderr);print(result.stdout.strip())
    def test_multivalue_range_regression(self):
        self.rating_parser_regression(False)
    def test_numeric_label_extension_regression(self):
        self.rating_parser_regression(True)
    def rating_parser_regression(self,extensions):
        parent=ROOT/'build/host';parent.mkdir(parents=True,exist_ok=True)
        baseline=ROOT/'tests/host/desktop/fixtures/rating_range_review/content_advisor.h'
        with tempfile.TemporaryDirectory(prefix='cp-rating-ranges-',dir=parent) as directory:
            work=Path(directory)
            for name in ('before','current'):
                extra=['-DCIUKI_RATING_EXTENSION_ONLY' if extensions else '-DCIUKI_RATING_RANGE_ONLY']
                if name=='before':extra+=['-DCIUKI_RATING_RANGE_BASELINE="'+str(baseline)+'"']
                binary=work/name
                subprocess.run(['clang','-std=c17','-D_POSIX_C_SOURCE=200809L','-DCIUKI_HOST','-O1','-g','-Wall','-Wextra','-Werror',
                    '-fsanitize=address,undefined','-fno-sanitize-recover=all',*extra,'-I'+str(ROOT),'-I'+str(BASE/'prefix/include'),
                    str(ROOT/'tests/host/desktop/rating_service_test.c'),str(ROOT/'src/kernel/lib/sha256.c'),'-L'+str(BASE/'prefix/lib'),
                    '-ldom','-lhubbub','-lparserutils','-lwapcaplet','-lexpat','-o',str(binary)],check=True)
                result=subprocess.run([binary,work],capture_output=True,text=True,env=os.environ)
                if name=='before':
                    self.assertNotEqual(result.returncode,0);self.assertIn('rating(extension_allowed)==1' if extensions else 'rating(range_allowed)==1',result.stderr)
                    print('PASS exact pre-fix evaluator rejects permitted '+('numeric label extension' if extensions else 'inclusive range'))
                else:
                    print(result.stdout,end='');self.assertEqual(result.returncode,0,result.stdout+result.stderr)
    def test_actual_rating_toolkit(self):
        import importlib.util
        def module(name,path):
            spec=importlib.util.spec_from_file_location(name,path);m=importlib.util.module_from_spec(spec);spec.loader.exec_module(m);return m
        # Compile and review frames through the same production toolkit as
        # the other Control Panel fixtures.
        icons=module('ratings_icons',ROOT/'tests/host/desktop/icon_assets.py')
        ft=module('ratings_ft',ROOT/'sdk/freetype/build.py');library=ft.host()
        review=module('ratings_review',ROOT/'tests/host/desktop/frame_review.py')
        sources=['tests/host/desktop/ratings_control_test.c','apps/control/app.c', 'apps/libprint/netware_config.c', 'apps/libprint/pointprint_nds_name.c','apps/desktop/power_policy.c',
                 'apps/systools/devctl.c','apps/systools/profiles.c','apps/control/driver_pack_ui.c',
                 'apps/control/display.c','apps/control/fonts.c','sdk/libfont/font.c','apps/libdeskui/text_ttf.c',
                 'apps/desktop/protocol.c','src/kernel/lib/sha256.c',
                 *(f'apps/desktop/{n}.c' for n in ('settings','sounds','wallpaper','image','compositor','theme')),
                 *(f'apps/libdeskui/{n}.c' for n in ('draw','widgets','list','menu','dialog','controls','commdlg','textarea','icons','icon_map','iconx','fileicon'))]
        parent=ROOT/'build/host';parent.mkdir(parents=True,exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='cp-rating-toolkit-',dir=parent) as directory:
            work=Path(directory);binary=work/'test';frames=work/'frames';frames.mkdir()
            command=['clang','-std=c17','-D_POSIX_C_SOURCE=200809L','-O1','-g','-Wall','-Wextra','-Werror',
                     '-fsanitize=address,undefined','-fno-sanitize-recover=all','-include',str(ROOT/'tests/host/desktop/replay_base.h'),
                     f'-DCP_ROOT="{work / "spool"}"','-DPICS_SERVICE_DIRECTORY=CP_ROOT "/settings"',*icons.defines(),
                     '-I'+str(ROOT/'apps/control'),'-I'+str(ROOT/'tests/host/desktop'),'-I'+str(ROOT/'src/kernel/include'),
                     '-idirafter',str(ROOT/'sdk/sysroot-overlay/include'),*CONTROL_INCLUDES, *ft.includes(),
                     *(str(ROOT/p) for p in sources),str(library),'-pthread','-lm','-o',str(binary)]
            subprocess.run(command,check=True)
            result=subprocess.run([binary,frames],capture_output=True,text=True,env=os.environ)
            for frame in frames.glob('*.xrgb'):review.capture(frame.stem,frame.read_bytes(),560,436)
            self.assertEqual(result.returncode,0,result.stdout+result.stderr);print(result.stdout.strip())
    def test_production_fetch_regression(self):
        parent=ROOT/'build/host';parent.mkdir(parents=True,exist_ok=True)
        source=(ROOT/'sdk/netsurf/port/fetch_ciuki.c').read_text()
        # Baseline: fetch without rating admission. Integration branches that
        # already carry fx-bc-cp name an older revision in CIUKI_CP_FETCH_BASELINE.
        revision=os.environ.get('CIUKI_CP_FETCH_BASELINE','HEAD')
        original=subprocess.check_output(['git','show',revision+':sdk/netsurf/port/fetch_ciuki.c'],cwd=ROOT,text=True)
        def function(text,start):
            at=text.index(start);brace=text.index('{',at);depth=1;i=brace+1
            # These bodies have no brace characters in string literals.
            while depth:
                depth+=(text[i]=='{')-(text[i]=='}');i+=1
            return text[at:i]+'\n'
        with tempfile.TemporaryDirectory(prefix='cp-advisor-fetch-',dir=parent) as directory:
            work=Path(directory)
            # fx-integfix11: the record names port headers as frontends/framebuffer/ciuki/<x>.h. Resolve them
            # from this tree's sdk/netsurf/port (the overlay test_netgaps.py uses), not the prepared host tree's
            # copy, which predates later port headers (fx-netgaps pac.h) until the host recipe is rebuilt.
            (work/'frontends/framebuffer').mkdir(parents=True)
            (work/'frontends/framebuffer/ciuki').symlink_to(ROOT/'sdk/netsurf/port',target_is_directory=True)
            at=source.index('struct ciuki_fetch {');end=source.index('\n};',at)+3
            (work/'fetch_record.inc').write_text(source[at:end]+'\n')
            (work/'fetch_notify.inc').write_text(function(source,'static bool notify('))
            runs=(('old',original),('current',source)) if original!=source else (('current',source),)
            if original==source:print('NOTE baseline: '+revision+' already carries this fetch_ciuki.c; set CIUKI_CP_FETCH_BASELINE to a pre-fx-bc-cp revision')
            for name,text in runs:
                (work/'fetch_event.inc').write_text(function(text,'static bool http_event('))
                (work/'fetch_poll.inc').write_text(function(text,'static void poll_fetch('))
                binary=work/name
                subprocess.run(['clang','-std=c17','-D_POSIX_C_SOURCE=200809L','-DCIUKI_HOST','-O1','-g','-Wall','-Wextra','-Werror',
                    '-fsanitize=address,undefined','-fno-sanitize-recover=all','-I'+str(work),'-I'+str(ROOT),'-I'+str(BASE/'prefix/include'),
                    '-I'+str(BASE/'source/netsurf'),'-I'+str(BASE/'source/netsurf/include'),
                    str(ROOT/'tests/host/desktop/advisor_fetch_test.c'),str(ROOT/'sdk/netsurf/port/http.c'),'-L'+str(BASE/'prefix/lib'),
                    '-ldom','-lhubbub','-lparserutils','-lwapcaplet','-lexpat','-lz','-o',str(binary)],check=True)
                result=subprocess.run([binary],capture_output=True,text=True,env=os.environ)
                if name=='old':
                    self.assertNotEqual(result.returncode,0);self.assertIn('delivered==0',result.stderr)
                    print('PASS baseline: original production fetch leaks page bytes before rating admission')
                else:
                    self.assertEqual(result.returncode,0,result.stdout+result.stderr);print(result.stdout.strip())
    def test_dom_and_policy(self):
        parent=ROOT/'build/host';parent.mkdir(parents=True,exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='cp-advisor-',dir=parent) as directory:
            binary=Path(directory)/'test'
            subprocess.run(['clang','-std=c17','-D_POSIX_C_SOURCE=200809L','-DCIUKI_HOST','-O1','-g','-Wall','-Wextra','-Werror',
                '-fsanitize=address,undefined','-fno-sanitize-recover=all','-I'+str(ROOT),'-I'+str(BASE/'prefix/include'),
                str(ROOT/'tests/host/desktop/content_advisor_test.c'),'-L'+str(BASE/'prefix/lib'),
                '-ldom','-lhubbub','-lparserutils','-lwapcaplet','-lexpat','-o',str(binary)],check=True)
            subprocess.run([binary],check=True,env=os.environ)
if __name__=='__main__':unittest.main()
