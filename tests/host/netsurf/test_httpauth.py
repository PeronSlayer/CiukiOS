"""fx-bc-nw5: HTTP Basic/Digest/NTLM values against RFC 1320, RFC 2617,
RFC 7616 and MS-NLMP 4.2.4 vectors. Run with nice -n 19."""
# SPDX-License-Identifier: MIT
import importlib.util
import os
from pathlib import Path
import subprocess
import unittest

ROOT = Path(__file__).resolve().parents[3]
BASE = ROOT / 'build/external/netsurf-host'
OUT = ROOT / 'build/host/httpauth'


def bearssl():
    """BearSSL headers and library of the pinned host build (the browser's TLS)."""
    spec = importlib.util.spec_from_file_location('netsurf_recipe', ROOT / 'sdk/netsurf/build.py')
    recipe = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(recipe)
    # The TLS library is installed in prefix, not the host-tools prefix.
    # Take the recipe's shared stage lock even when the archive is cached.
    recipe.build(host=True)
    return BASE / 'prefix'


class HttpAuth(unittest.TestCase):
    def test_vectors(self):
        prefix = bearssl()
        OUT.mkdir(parents=True, exist_ok=True)
        binary = OUT / 'httpauth'
        subprocess.run(['clang', '-std=c17', '-D_DEFAULT_SOURCE', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                        '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                        '-I' + str(ROOT / 'sdk/netsurf/port'), '-I' + str(prefix / 'include'),
                        str(ROOT / 'tests/host/netsurf/httpauth_test.c'), str(ROOT / 'sdk/netsurf/port/httpauth.c'),
                        str(prefix / 'lib/libbearssl.a'), '-o', str(binary)], check=True)
        result = subprocess.run([str(binary)], capture_output=True, text=True, timeout=30,
                                env=dict(os.environ, ASAN_OPTIONS='detect_leaks=1'))
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        for line in ('PASS md4', 'PASS digest', 'PASS challenge grammar', 'PASS ntlm'):
            self.assertIn(line, result.stdout)
        print(result.stdout, end='')

    def test_lmv2_independent(self):
        """LMv2 = HMAC-MD5(NTOWFv2, ServerChallenge || ClientChallenge) || ClientChallenge,
        recomputed with Python's hmac from the MS-NLMP 4.2.4.1.1 key."""
        import hmac
        key = bytes.fromhex('0c868a403bfd7a93a3001ef22ef02e3f')
        lm = hmac.new(key, bytes.fromhex('0123456789abcdef') + b'\xaa' * 8, 'md5').digest() + b'\xaa' * 8
        self.assertEqual(lm.hex(), '86c35097ac9cec102554764a57cccc19aaaaaaaaaaaaaaaa')


if __name__ == '__main__':
    unittest.main()
