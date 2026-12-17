"""Boot 181, first-show publication and slow-page recording."""
import os
import re
import subprocess
import unittest

from tests.host.test_hlmenu5 import no_core, old_gdi_sources, old_sources, user_env
from tests.host.win32.test_gdi32 import HERE, ROOT

OUT = ROOT / 'build/codex/hlpaint3'
BASE = '64077716f'
ROUND3 = '774c18bc2'
ROUND4 = '85e6a2d43'
ROUND5 = '4f7bccbc4'
ROUND6 = 'c465b2594'
ROUND7 = 'f1e36c00d'


class Paint3Tests(unittest.TestCase):
    def test_gdi_without_user_paint_clocks(self):
        OUT.mkdir(parents=True, exist_ok=True)
        binary = OUT/'paint-no-user'
        subprocess.run(['clang', '-std=c17', '-D_GNU_SOURCE', '-DW32_HOST_MODEL', '-O2', '-g',
                        '-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined',
                        '-fno-sanitize-recover=all', '-ffunction-sections', '-fdata-sections',
                        '-Wl,--gc-sections', '-I'+str(ROOT/'sdk/win32/include'),
                        '-I'+str(ROOT/'sdk/win32/gdi32'), '-I'+str(ROOT/'src/kernel/include'),
                        HERE/'paint_no_user.c', ROOT/'sdk/win32/services/bytes.c', '-o', binary],
                       check=True)
        subprocess.run([binary], check=True, timeout=10, preexec_fn=no_core)

    def test_boot181(self):
        from tests.host.win32.user32.test_user32 import build_fixture
        (ROOT/'build/host/win32/user32').mkdir(parents=True, exist_ok=True)
        for revision in (ROUND7, 'fixed', ROUND6, ROUND5, ROUND4, ROUND3, BASE):
            old = old_sources(('sdk/win32/user32/display.c',), revision) if revision in (BASE, ROUND4, ROUND5, ROUND6, ROUND7) else {}
            if revision == ROUND3:
                old = old_sources(('sdk/win32/user32/paint.c', 'sdk/win32/user32/windows.c'), ROUND3)
            binary = build_fixture(OUT/revision, extra_sources=[HERE/'animate_bench.c'], substitute=old,
                                   extra_flags=['-DHLMENU9_REPLAY', '-DHLPAINT3_REPLAY', '-DHLPAINT3_USER'])
            if revision in (ROUND6, ROUND7, 'fixed'):
                cases = {}
                if revision != ROUND6:
                    for kind in ('rect', 'mask'):
                        cases['paced-'+kind] = 'gm_scan(x,10)==0x00ff00'
                        cases['renderer-'+kind] = 'gm_scan(hp_accepted.x,hp_accepted.y)==0xff00ff'
                if revision != ROUND7:
                    cases.update({'split64': 'gm_scan(516,180)==0x00ff00', 'gap65': 'gm_scan(532,180)==0x777777'})
                if not old:
                    cases.update({f'property-{depth}': f'depth={depth} seed={0x71c40000+depth:08x} configurations=1024'
                                  for depth in (8, 16, 24, 32)})
                for case, marker in cases.items():
                    with self.subTest(revision=revision, case=case):
                        env = dict(user_env(), CIUKI_HLMENU9_ONLY='paint3', CIUKI_PAINT_CASE=case)
                        p = subprocess.run([binary], env=env, capture_output=True, text=True,
                                           timeout=90, preexec_fn=no_core)
                        print(revision, case, p.stdout+p.stderr, flush=True)
                        if old:
                            self.assertNotEqual(p.returncode, 0)
                            self.assertIn(marker, p.stderr)
                        else:
                            self.assertEqual(p.returncode, 0)
                            self.assertIn(marker if case.startswith('property-') else 'PASS damage ', p.stdout)
                if old:
                    continue
            for scenario, control in (('trees', ROUND4), ('overflow16', ROUND5), ('overflow32', ROUND5)):
                if revision not in (control, 'fixed'):
                    continue
                for path in ('ram', 'resident', 'primary', 'app'):
                    case = f'{scenario}-{path}'
                    with self.subTest(revision=revision, case=case):
                        env = dict(user_env(), CIUKI_HLMENU9_ONLY='paint3', CIUKI_PAINT_CASE=case)
                        p = subprocess.run([binary], env=env, capture_output=True, text=True,
                                           timeout=90, preexec_fn=no_core)
                        print(revision, case, p.stdout+p.stderr, flush=True)
                        if old:
                            self.assertNotEqual(p.returncode, 0)
                            self.assertIn('hm6_pixel(85,45)==green && hm6_pixel(117,45)==green', p.stderr)
                        else:
                            self.assertEqual(p.returncode, 0)
                            self.assertIn('scanout=200ms gap preserved', p.stdout)
            if revision in (ROUND4, ROUND5):
                continue
            if revision != BASE:
                for case in ('lease', 'resident', 'buffered', 'ordinary', 'shows'):
                    with self.subTest(revision=revision, case=case):
                        env = dict(user_env(), CIUKI_HLMENU9_ONLY='paint3', CIUKI_PAINT_CASE=case)
                        p = subprocess.run([binary], env=env, capture_output=True, text=True,
                                           timeout=90, preexec_fn=no_core)
                        print(revision, case, p.stdout+p.stderr, flush=True)
                        if old and case != 'ordinary':
                            self.assertNotEqual(p.returncode, 0)
                            self.assertIn('GetActiveWindow()==other && GetFocus()==focus' if case == 'shows'
                                          else 'u32_paint_hold_due()==200-i*100', p.stderr)
                        else:
                            self.assertEqual(p.returncode, 0)
                            self.assertIn('PASS redundant shows' if case == 'shows'
                                          else 'elapsed=10000ms published=200ms', p.stdout)
            if revision == ROUND3:
                continue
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
        for label in ('old-off', 'old', 'r3', 'r4', 'new'):
            old = old_gdi_sources(BASE) if label.startswith('old') else {}
            flags = ['-DHLPAINT3_OLD'] if old else []
            if label == 'r3':
                old = old_sources(('sdk/win32/gdi32/resident.c',), ROUND3)
                flags = ['-DHLPAINT3_R3']
            if label in ('r4', 'new'):
                # Count the actual scan, including walks that take no sample.
                # Apply the same probe to both host builds only.
                name = 'sdk/win32/gdi32/resident.c'
                unit = ROOT/name
                source = old_sources((name,), ROUND4)[unit] if label == 'r4' else unit
                marker = 'gdi_interval.mask=0;'
                body = source.read_text()
                self.assertEqual(body.count(marker), 1)
                probe = OUT/f'{label}-resident.c'
                probe.write_text(body.replace(marker, 'extern unsigned owner_scans; owner_scans++; '+marker))
                old[unit] = probe
                flags = ['-DHLPAINT3_OWNERS', '-I'+str(unit.parent)]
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
            if label == 'r3':
                before = int(re.search(r'FAST calls=2000 ms=49 ns=(\d+)', log)[1])
            if label in ('r4', 'new'):
                ns, scans, runs = map(int, re.search(
                    r'OWNERS calls=2000 ms=49 ns=(\d+) scans=(\d+) runs=(\d+)', log).groups())
                if label == 'r4':
                    self.assertEqual(scans, 2000*runs)
                    concurrent_before = ns
                else:
                    self.assertLessEqual(scans, runs)
                    print(f'OWNERS before={concurrent_before} after={ns} scans={scans}/{runs}', flush=True)
            if label == 'new':
                self.assertIn('PASS 2000 untimed calls', log)
                after = int(re.search(r'FAST calls=2000 ms=49 ns=(\d+)', log)[1])
                print(f'FAST before={before} after={after} speedup={before/after:.2f}x', flush=True)
                off, on = map(int, re.findall(r'PAGE calls=2197 on=[01] ns=(\d+)', log))
                print(f'RECORDER overhead={100*(on-off)/off:.2f}%', flush=True)
                self.assertLessEqual(on*100, off*102)
