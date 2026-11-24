"""fx-deskspin: layout-1 listing cost on the view table of image d6b4284d.

Builds tests/host/fs/namespace_listing_cost_test.c against the production
native_namespace.c and path.c (sanitized) and checks that the sealed table
answers every listing of the shortcut and Start menu scans exactly as the
unsealed computation, with at most a tenth of its path decoding.
"""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1].parent


class NamespaceListingCostTests(unittest.TestCase):
    def test_sealed_listing_cost(self):
        out = ROOT / 'build/host'
        out.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='nscost-', dir=out) as temp:
            program = Path(temp) / 'namespace_listing_cost'
            subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                            '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                            '-DFS_HOST', '-D_POSIX_C_SOURCE=200809L',
                            '-I', str(ROOT / 'src/kernel/include'), '-I', str(ROOT / 'src/kernel/fs'),
                            '-Wl,--wrap=path_decode,--wrap=path_equal',
                            str(ROOT / 'tests/host/fs/namespace_listing_cost_test.c'),
                            str(ROOT / 'src/kernel/fs/native_namespace.c'), str(ROOT / 'src/kernel/fs/path.c'),
                            '-o', str(program)], check=True, env=dict(os.environ, TMPDIR=temp))
            result = subprocess.run([str(program)], capture_output=True, text=True, timeout=120)
        print(result.stdout, end='')
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn('PASS fx-deskspin cu_unicode_upper', result.stdout)
        self.assertIn('PASS fx-deskspin listing cost', result.stdout)


if __name__ == '__main__':
    unittest.main()
