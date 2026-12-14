"""fx-d3d89 round 2: the display adapter's identity for Direct3D (opengl32
gl_adapter_query) and its generated name table."""
# SPDX-License-Identifier: MIT
import json
import re
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[4]
HERE = Path(__file__).resolve().parent


class AdapterQueryTests(unittest.TestCase):
    def test_table_matches_its_sources(self):
        p = subprocess.run([sys.executable, '-B', str(ROOT / 'scripts/win32/adapter_names.py'), '--check'],
                           capture_output=True, text=True, timeout=120)
        self.assertEqual(p.returncode, 0, p.stdout + p.stderr)
        sys.path.insert(0, str(ROOT / 'scripts/win32'))
        try:
            import adapter_names
        finally:
            sys.path.pop(0)
        rows = dict(adapter_names.rows())
        support = json.loads((ROOT / 'config/hardware-support.json').read_text())
        hwids = json.loads((ROOT / 'assets/hwids/pci-ids.json').read_text())
        for family in support['families']:
            if family['class'] != 'display':
                continue
            for ident in family['ids']:
                if ident.get('bus') == 'pci' and 'vendor' in ident and 'device' in ident:
                    key = (int(ident['vendor'], 16), int(ident['device'], 16))
                    self.assertIn(key, rows)
                    self.assertEqual(rows[key], hwids.get(f'{key[0]:04x}:{key[1]:04x}', rows[key]))
        # The trial machine's adapter and no substitute vendor's name.
        self.assertEqual(rows[(0x5333, 0x8c2e)], 'S3 Graphics SuperSavage IX/C SDR')
        self.assertFalse([k for k, v in rows.items() if k[0] != 0x10de and re.search(r'GeForce|RIVA TNT', v)])

    def test_query(self):
        flags = ['clang', '-std=c17', '-O1', '-g', '-D_GNU_SOURCE', '-D__user=', '-DW32_HOST_MODEL',
                 '-Wall', '-Wextra', '-Werror', '-Wno-unused-function', '-fsanitize=address,undefined', '-fno-sanitize-recover=undefined',
                 '-I' + str(ROOT), '-I' + str(ROOT / 'src/kernel/include'), '-I' + str(ROOT / 'sdk/win32/include')]
        out = ROOT / 'build/host/win32-gl-adapter'
        out.mkdir(parents=True, exist_ok=True)
        binary = out / 'adapter_query_test'
        subprocess.run([*flags, str(HERE / 'adapter_query_test.c'), str(ROOT / 'sdk/win32/opengl32/adapter.c'),
                        '-o', str(binary)], check=True, timeout=300)
        p = subprocess.run([str(binary)], capture_output=True, text=True, timeout=60)
        print(p.stdout, end='')
        self.assertEqual(p.returncode, 0, p.stdout + p.stderr)
        self.assertIn('PASS fx-d3d89 gl_adapter_query', p.stdout)
        table = int(re.search(r'^ADAPTER table=(\d+)$', p.stdout, re.M).group(1))
        self.assertEqual(table, (ROOT / 'sdk/win32/opengl32/adapter_names.inc').read_text().count('{0x'))


if __name__ == '__main__':
    unittest.main()
