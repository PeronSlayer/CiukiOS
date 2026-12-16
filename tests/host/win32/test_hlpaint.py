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
    def test_replay(self):
        from tests.host.win32.test_gdi32 import Gdi32Tests
        Gdi32Tests.setUpClass()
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
            if label == 'old':
                expected = pixels
            else:
                self.assertTrue(pixels == expected, label+' replay backing differs from '+BASE)
                subprocess.run([binary, 'resident'], check=True, env=env, timeout=30)
        print('PASS 8/16/24/32 bpp complete backings, SHA-256 '+hashlib.sha256(expected).hexdigest(),
              flush=True)
        erase = costs['new']['solid-erase']
        plain = costs['new']['memset']
        print(f'ACCEPT erase/memset={erase/plain:.3f} maximum=3', flush=True)
        self.assertLessEqual(erase, plain*3, 'solid erase exceeds 3x memset')
        for paint in ('file-paint', 'resource-paint'):
            with self.subTest(path=paint):
                old_ns, new_ns = costs['old'][paint], costs['new'][paint]
                print(f'ACCEPT {paint} speedup={old_ns/new_ns:.3f} required=8', flush=True)
                self.assertLessEqual(new_ns*8, old_ns, paint+' does not meet 8x acceptance')


if __name__ == '__main__':
    unittest.main()
