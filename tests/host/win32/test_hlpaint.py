"""fx-hlpaint: same-host costs and byte-identical fixture raster replay."""
import hashlib
import os
import re
import subprocess
import unittest

from tests.host.win32.test_gdi32 import HERE, ROOT
from tests.host.test_hlmenu5 import old_gdi_sources, old_sources

BASE = 'a63f8c7f2'


class HlpaintTests(unittest.TestCase):
    def test_page_records(self):
        from tests.host.test_hlmenu6_r13 import page_source
        from tests.host.test_testerlogs import build
        out = ROOT/'build/codex/hlpaint2/page'
        out.mkdir(parents=True, exist_ok=True)
        src = (ROOT/'src/kernel/proc/win32/diagnostics.c').read_text()
        (out/'paint_page_production.inc').write_text(page_source(src))
        dispatch = (ROOT/'src/kernel/proc/win32/syscall.c').read_text()
        start = dispatch.index('static int32_t w32_dispatch_record(')
        end = dispatch.index('    if ((tf->edx', start)
        (out/'paint_trap_production.inc').write_text(dispatch[start:end] +
            '    (void)operation; (void)action; abort();\n}\n')
        binary = out/'page'
        subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                        '-DROUND13_TEST', '-DHLPAINT_TEST', '-fsanitize=address,undefined',
                        '-fno-sanitize-recover=all', '-I'+str(out), '-I'+str(ROOT/'src/kernel/include'),
                        str(ROOT/'tests/host/paint_page_r12_test.c'),
                        str(ROOT/'src/kernel/proc/win32/records.c'), str(ROOT/'src/kernel/proc/win32/memory.c'),
                        '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections', '-o', str(binary)], check=True)
        output = subprocess.check_output([binary], text=True)
        self.assertIn('PASS hlpaint bounded', output)
        lines = [line for line in output.splitlines() if line.startswith('[user32]')]
        self.assertEqual(len(lines), 9)
        # Run the emitted records through the tester's actual privacy allow-list.
        build(str(out), ROOT/'tests/host/testerlogs_review4_test.c', out/'filter')
        filtered = subprocess.check_output([out/'filter', '--filter'], text=True, input='\n'.join(lines)+'\n')
        self.assertEqual(filtered.splitlines()[:len(lines)], lines)
        print(output, end='')

    @staticmethod
    def gdi():
        from tests.host.win32.test_gdi32 import Gdi32Tests
        if not hasattr(Gdi32Tests, 'sources'):
            Gdi32Tests.setUpClass()
        return Gdi32Tests

    def test_resident_probe(self):
        gdi = self.gdi()
        out = ROOT/'build/codex/hlpaint2'
        out.mkdir(parents=True, exist_ok=True)
        sources = [s for s in gdi.sources if s.name != 'engine_test.c']
        subprocess.run(['clang', *gdi.flags, '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                        *map(str, sources), str(HERE/'hlpaint_probe.c'), str(gdi.fontlib), '-pthread',
                        '-o', str(out/'probe')], check=True, env=dict(os.environ, TMPDIR=str(out)))
        subprocess.run([out/'probe'], check=True, timeout=30)

    def test_replay(self):
        Gdi32Tests = self.gdi()
        out = ROOT/'build/codex/hlpaint'
        out.mkdir(parents=True, exist_ok=True)
        old = old_gdi_sources(BASE)
        # Pin the included upstream unit too. The PE-only assembly guard
        # and memory clobber are part of what is being compared.
        primitive = 'third_party/wine/dibdrv/primitives.c'
        original = old_sources([primitive], BASE)[ROOT/primitive]
        driver = old[ROOT/'sdk/win32/gdi32/wine_dibdrv.c']
        driver.write_text(driver.read_text().replace(str(ROOT/primitive), str(original)))
        sources = [s for s in Gdi32Tests.sources if s.name != 'engine_test.c']
        sources.append(HERE/'hlpaint_bench.c')
        costs = {}
        env = dict(os.environ, TMPDIR=str(out))
        for label in ('old', 'new', 'sanitized'):
            binary = out/('replay-'+label)
            units = [old.get(s, s) if label == 'old' else s for s in sources]
            flags = (['-fsanitize=address,undefined', '-fno-sanitize-recover=all']
                     if label == 'sanitized' else
                     ['-mno-sse', '-mno-sse2', '-mno-mmx', '-fno-vectorize', '-fno-slp-vectorize'])
            subprocess.run(['clang', *Gdi32Tests.flags, *flags, *map(str, units),
                            str(Gdi32Tests.fontlib), '-pthread', '-o', str(binary)], check=True, env=env)
            if label != 'sanitized':
                p = subprocess.run([binary], check=True, stdout=subprocess.PIPE, text=True,
                                   timeout=180, env=env)
                (out/(label+'.log')).write_text(p.stdout)
                print(label+' '+p.stdout, flush=True)
                costs[label] = {n: int(t) for n, t in re.findall(r'COST (\S+) ns=(\d+)', p.stdout)}
            pixels = subprocess.check_output([binary, 'pixels'], env=env, timeout=120)
            self.assertEqual(len(pixels), 4*7*640*480*4)
            trial = subprocess.check_output([binary, 'trial'], env=env, timeout=120)
            self.assertEqual(len(trial), 4*2*640*480*4)
            if label == 'old':
                expected_trial = trial
                expected = pixels
            else:
                self.assertTrue(trial == expected_trial, label+' resident replay differs from '+BASE)
                self.assertTrue(pixels == expected, label+' replay backing differs from '+BASE)
                subprocess.run([binary, 'resident'], check=True, env=env, timeout=30)
        # Each COST is the best of five timings inside one run of a binary, and the
        # old and new runs come one after the other: under the parallel host sweep a
        # whole run can fall in a busy phase (file-paint measured 5.9x there against
        # 8.9x alone). Both binaries run twice more, alternating, and the lowest
        # cost of each call is kept.
        for _ in range(2):
            for label in ('old', 'new'):
                p = subprocess.run([out/('replay-'+label)], check=True, stdout=subprocess.PIPE, text=True,
                                   timeout=180, env=env)
                for n, t in re.findall(r'COST (\S+) ns=(\d+)', p.stdout):
                    costs[label][n] = min(costs[label][n], int(t))
        print('PASS 8/16/24/32 bpp complete backings, SHA-256 '+hashlib.sha256(expected).hexdigest(),
              flush=True)
        print('PASS primary and shadowed window SHA-256 '+hashlib.sha256(expected_trial).hexdigest(),
              flush=True)
        erase = costs['new']['solid-erase']
        plain = costs['new']['memset']
        print(f'ACCEPT erase/memset={erase/plain:.3f} maximum=3', flush=True)
        self.assertLessEqual(erase, plain*3, 'solid erase exceeds 3x memset')
        old_ns, new_ns = costs['old']['file-paint'], costs['new']['file-paint']
        print(f'ACCEPT file-paint speedup={old_ns/new_ns:.3f} required=8', flush=True)
        self.assertLessEqual(new_ns*8, old_ns, 'file-paint does not meet 8x acceptance')
        # Lead amendment 2026-12-16 13:36 (fx-hlpaint.md): this replay page is
        # not the T23 workload (0.6 ms on the host against 605 ms on the T23),
        # so its 8x criterion is withdrawn. Report the ratio; the menu's speed
        # acceptance uses the paint-call records of the next trial.
        old_ns, new_ns = costs['old']['resource-paint'], costs['new']['resource-paint']
        print(f'MEASURE resource-paint speedup={old_ns/new_ns:.3f} (no host threshold)', flush=True)
        self.assertLessEqual(new_ns, old_ns, 'resource-paint is slower than before')


if __name__ == '__main__':
    unittest.main()
