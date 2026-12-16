"""Round 3. Use the same transparent-frame workload in both replays."""
import os
import re
import subprocess
import unittest

from tests.host.test_hlmenu5 import no_core, old_gdi_sources, old_sources, user_env
from tests.host.win32.test_gdi32 import HERE, ROOT

OUT = ROOT / 'build/codex/hlpaint3'
BASE = '64077716f'


class Paint3Tests(unittest.TestCase):
    def test_boot181(self):
        from tests.host.win32.user32.test_user32 import build_fixture
        (ROOT/'build/host/win32/user32').mkdir(parents=True, exist_ok=True)
        for revision in ('fixed', BASE):
            old = old_sources(('sdk/win32/user32/display.c',), BASE) if revision == BASE else {}
            binary = build_fixture(OUT/revision, extra_sources=[HERE/'animate_bench.c'], substitute=old,
                                   extra_flags=['-DHLMENU9_REPLAY', '-DHLPAINT3_REPLAY', '-DHLPAINT3_USER'])
            for native in (False, True):
                with self.subTest(revision=revision, native=native):
                    env = dict(user_env(), CIUKI_HLMENU9_ONLY='paint3')
                    if native:
                        env['CIUKI_PAINT_NATIVE'] = '1'
                    p = subprocess.run([binary], env=env, capture_output=True, text=True,
                                       timeout=90, preexec_fn=no_core)
                    print(p.stdout+p.stderr, flush=True)
                    if old:
                        self.assertNotEqual(p.returncode, 0)
                        self.assertIn('!(hp_seen&(1u<<i))', p.stderr)
                    else:
                        self.assertEqual(p.returncode, 0)
                        self.assertIn('PASS 2197 owner operations', p.stdout)
                        self.assertIn('PASS boot 181', p.stdout)
                        self.assertRegex(p.stdout, r'paint-gdi .*kept=8 .*dib=101:')

    def test_cost(self):
        from tests.host.win32.test_hlpaint import HlpaintTests
        gdi = HlpaintTests.gdi()
        OUT.mkdir(parents=True, exist_ok=True)
        sources = [s for s in gdi.sources if s.name != 'engine_test.c']
        for label in ('old-off', 'old', 'new'):
            old = old_gdi_sources(BASE) if label != 'new' else {}
            flags = ['-DHLPAINT3_OLD'] if old else []
            if label == 'old-off':
                flags.append('-DHLPAINT3_DISABLED')
            binary = OUT/('bench-'+label)
            subprocess.run(['clang', *gdi.flags, *flags, '-DHLPAINT3_REPLAY', '-mno-sse', '-mno-sse2',
                            '-mno-mmx', '-fno-vectorize', '-fno-slp-vectorize',
                            *(str(old.get(s, s)) for s in sources), str(HERE/'animate_bench.c'),
                            str(gdi.fontlib), '-pthread', '-o', str(binary)], check=True,
                           env=dict(os.environ, TMPDIR=str(OUT)))
            log = subprocess.check_output([binary], text=True, timeout=90, preexec_fn=no_core)
            print(label, log, flush=True)
            hashes = re.findall(r'fnv=(\w+)', log)
            self.assertEqual(len(hashes), 3)
            if label == 'old-off':
                expected = hashes
            else:
                self.assertEqual(expected, hashes)
            if label == 'new':
                off, on = map(int, re.findall(r'PAGE calls=2197 on=[01] ns=(\d+)', log))
                print(f'RECORDER overhead={100*(on-off)/off:.2f}%', flush=True)
                self.assertLessEqual(on*100, off*102)
