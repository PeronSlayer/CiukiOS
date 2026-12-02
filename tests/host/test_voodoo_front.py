"""fx-hlupd12u: the front of glide2x.dll/glide3x.dll loads only with a 3dfx board.

  nice -n 19 python3 -B -m unittest tests.host.test_voodoo_front

The production unit sdk/voodoo/glide/front.c is built -m32 for the host
(its pointers travel as 32-bit values through the kernel gate) with
tests/host/voodoo_front_test.c: a fake kernel gate answering
CM_VOODOO_QUERY and a fake loader. Windows 9x had GLIDE2X.DLL/GLIDE3X.DLL
only where a 3dfx kit had installed its board; without a board the front
refuses DLL_PROCESS_ATTACH, so LoadLibrary("glide2x") fails and so does a
module that imports it (Half-Life's gldrv\\3dfxgl.dll), as there.
"""
# SPDX-License-Identifier: MIT
from pathlib import Path
import os
import subprocess
import unittest

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / 'build/host/voodoo-front'


def build(api, source=ROOT / 'sdk/voodoo/glide/front.c'):
    OUT.mkdir(parents=True, exist_ok=True)
    binary = OUT / ('front-' + api)
    subprocess.run(['cc', '-m32', '-std=gnu17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                    '-fsanitize=undefined', '-fno-sanitize-recover=undefined',
                    '-DCG_FRONT_HOST_TEST', '-DCG_FRONT_API="%s"' % api,
                    '-D__declspec(x)=', '-D__stdcall=__attribute__((stdcall))',
                    '-I', str(ROOT / 'src/kernel/include'), '-I', str(ROOT / 'src/kernel/drivers/video/voodoo'),
                    str(source), str(ROOT / 'tests/host/voodoo_front_test.c'), '-o', str(binary)], check=True)
    return binary


@unittest.skipIf(os.environ.get("CIUKI_SKIP_I386") == "1", "i386 front adapter: lead reruns outside sandbox")
class VoodooFrontTests(unittest.TestCase):
    def test_front_loads_only_with_a_board(self):
        for api in ('glide2x', 'glide3x'):
            result = subprocess.run([str(build(api))], capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            for line in ('no board (ENODEV) refuses DLL_PROCESS_ATTACH',
                         'a failed kernel call refuses DLL_PROCESS_ATTACH',
                         'an unknown device refuses DLL_PROCESS_ATTACH',
                         'device 1 attaches, first call loads %s-voodoo1.dll once' % api,
                         'device 2 attaches, first call loads %s-voodoo2.dll once' % api,
                         'a board whose build is missing answers 0 from every export'):
                self.assertIn('PASS front %s: %s' % (api, line), result.stdout)
            print(result.stdout, end='', flush=True)


if __name__ == '__main__':
    unittest.main()
