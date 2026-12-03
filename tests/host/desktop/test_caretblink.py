"""Focused production caret checks. Run each sanitizer separately if needed."""
from pathlib import Path
import os
import re
import subprocess
import tempfile
import unittest
from .test_deskui import TOOLKIT
from . import icon_assets

ROOT=Path(__file__).resolve().parents[3]

class CaretBlinkTests(unittest.TestCase):
    def run_site(self,name,sources,defines=(),generated=None):
        parent=ROOT/'build/host';parent.mkdir(parents=True,exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='caretblink-',dir=parent) as tmp:
            work=Path(tmp);(work/'include').mkdir()
            (work/'include/ciuki').symlink_to(ROOT/'sdk/sysroot-overlay/include/ciuki',target_is_directory=True)
            for filename,content in (generated or {}).items():(work/filename).write_text(content)
            binary=work/name
            sanitizer=os.environ.get('CIUKI_CARET_SANITIZER','address,undefined')
            common=[*TOOLKIT,'apps/desktop/protocol.c','apps/libdeskui/clipboard.c','apps/libdeskui/clipstore.c',
                    'tests/host/desktop/resize_transport.c','tests/host/desktop/resize_client.c']
            command=['clang','-std=c17','-D_POSIX_C_SOURCE=200809L','-O1','-g','-Wall','-Wextra','-Werror',
                     '-Wno-unused-function','-Wno-macro-redefined','-fsanitize='+sanitizer,'-fno-sanitize-recover=all',
                     '-ffunction-sections','-fdata-sections','-Wl,--gc-sections','-include',str(ROOT/'tests/host/desktop/replay_base.h'),
                     '-I',str(ROOT/'apps/libdeskui'),'-I',str(ROOT/'apps/wordpad'),'-I',str(ROOT/'src/kernel/include'),
                     '-I',str(work/'include'),'-I',str(work),*icon_assets.defines(),*defines,
                     *(str(ROOT/s) for s in dict.fromkeys([*common,*sources])),'-pthread','-lm','-o',str(binary)]
            subprocess.run(command,check=True)
            names=[line.split()[-1] for line in subprocess.check_output(["nm","-g","--defined-only",str(binary)],text=True).splitlines() if line.split()]
            self.assertEqual(len(names),len(set(names)),"duplicate external symbol")
            result=subprocess.run([binary],capture_output=True,text=True,timeout=30,
                                  env=dict(os.environ,ASAN_OPTIONS='detect_leaks=1'))
            print(result.stdout,end='',flush=True)
            self.assertEqual(result.returncode,0,result.stdout+result.stderr)
            return result.stdout

    def test_toolkit(self):
        out=self.run_site('toolkit',['tests/host/desktop/caretblink_test.c'])
        self.assertIn('PASS fx-sshchk round 7 window loop',out)   # fx-sshchk round 7

    def test_wordpad(self):
        from .test_wordpad import CORE,IMPORT
        self.run_site('wordpad',[*CORE,*IMPORT,'apps/wordpad/image.c','apps/libdeskui/metafile.c',
                      'apps/libdeskui/mediaobj.c','apps/libdeskui/recent.c','apps/libdeskui/keymap.c',
                      'tests/host/desktop/caretblink_sites_test.c'],['-DCARET_SITE=1'])

    def test_terminal(self):
        self.run_site('terminal',['apps/terminal/format.c','apps/files/model.c',
                      'tests/host/desktop/caretblink_sites_test.c'],['-DCARET_SITE=2'])

    def test_paint(self):
        self.run_site('paint',['apps/paint/io.c','apps/paint/stb.c','apps/paint/xform.c',
                      'tests/host/desktop/caretblink_sites_test.c'],['-DCARET_SITE=3'])

    def test_serial(self):
        self.run_site('serial',['apps/serial/screen.c','tests/host/desktop/caretblink_sites_test.c'],['-DCARET_SITE=4'])

    def test_telnet(self):
        self.run_site('telnet',['apps/serial/screen.c','tests/host/desktop/caretblink_sites_test.c'],['-DCARET_SITE=5'])

    def test_browser(self):
        # chrome.c uses the patched hotlist API (patch 0045): refresh the host
        # NetSurf source tree through the recipe, as tests/host/netsurf does.
        import importlib.util
        spec=importlib.util.spec_from_file_location('caretblink_netsurf',ROOT/'sdk/netsurf/build.py')
        recipe=importlib.util.module_from_spec(spec);spec.loader.exec_module(recipe)
        recipe.build(host=True)
        cache=ROOT/'build/external/netsurf-host'
        flags=['-DCIUKI_HOST','-DCIUKI_NETSURF','-Dnsframebuffer',
               '-I'+str(ROOT),'-I'+str(cache/'prefix/include'),'-I'+str(cache/'source/netsurf'),
               '-I'+str(cache/'source/netsurf/include'),'-I'+str(cache/'source/netsurf/frontends'),
               '-I'+str(cache/'source/netsurf/frontends/framebuffer/ciuki')]
        self.run_site('browser',['tests/host/netsurf/caretblink_browser_test.c','sdk/netsurf/port/library.c','sdk/netsurf/port/suggest.c'],flags)

    def test_dos(self):
        self.run_site('dos',['tests/host/desktop/caretblink_dos_test.c'])

    def test_shell(self):
        self.run_site('shell',[
            *(f'apps/desktop/{n}.c' for n in ('client','input','access','access_desktop','autoplay',
                'autoplay_content','folder','settings','power_policy','wallpaper','keymap','clipboard')),
            'apps/files/model.c','apps/files/transfer.c','apps/libdeskui/keymap.c',
            'tests/host/desktop/caretblink_shell_test.c'])

    def test_masked_painters(self):
        def function(source,name):
            match=re.search(r'^static [^\n]*\b'+name+r'\([^;]+?\)\s*\{',source,re.M)
            self.assertIsNotNone(match,name)
            pos=match.end();depth=1
            while depth:
                depth+=(source[pos]=='{')-(source[pos]=='}');pos+=1
            return source[match.start():pos]+'\n'
        parts=[]
        for name,functions in [('users',['user_paint']),('accounts',['accounts_secret_len','accounts_secret_chars','accounts_secret_paint']),
                               ('certificates',['certificates_paint']),('dialup',['dun_paint']),
                               ('provider',['provider_paint']),('network_admin',['np_pw_field','np_paint'])]:
            source=(ROOT/f'apps/control/{name}.inc').read_text()
            if name in ('users','accounts'):parts.append(re.search(r'enum \{[^}]+\};',source).group(0))
            parts.extend(function(source,item) for item in functions)
        source=(ROOT/'apps/files/network_objects.inc').read_text()
        parts.append(re.search(r'^#define FN_LIMIT [^\n]+',source,re.M).group(0)+'\nstruct fn_interface;')
        parts.append(re.search(r'enum \{[^}]+\};',source).group(0))
        parts.append(source[source.index('struct fn_peer {'):source.index('static int fn_cancelled')])
        parts.append(function(source,'fn_paint'))
        self.run_site('masked',['tests/host/desktop/caretblink_masked_test.c'],
                      generated={'caretblink_mask_painters.inc':'\n'.join(parts)})

if __name__=='__main__':unittest.main()
