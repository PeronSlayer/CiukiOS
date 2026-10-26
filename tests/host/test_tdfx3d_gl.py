"""H1 workload through real GL/GDI/copied wire and the 3dfx fake engine.

No game payloads. Uses the GL suite's unchanged ASan/UBSan/leak settings.
"""
import importlib.util
import os
from pathlib import Path
import re
import subprocess
import sys
import unittest
ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))
spec = importlib.util.spec_from_file_location('gl_runner', ROOT/'tests/host/win32/gl/test_gl.py')
runner = importlib.util.module_from_spec(spec)
spec.loader.exec_module(runner)

class TdfxGLTests(unittest.TestCase):
    def test_h1(self):
        runner.GLTests.build.__func__(self.__class__, sanitize=True, family='tdfx')
        for chip in ('5', '9'):
            with self.subTest(chip=chip):
                result = subprocess.run([str(self.binary), '--hardware-quake3'],
                                        env={**os.environ, 'CIUKI_TDFX_CHIP': chip},
                                        capture_output=True, text=True, timeout=900)
                print(result.stdout, end='', flush=True)
                rows = re.findall(r'^GL_TDFX_H1 .*scope=(\S+).*gpu_draws=(\d+).*cpu_draws=(\d+)', result.stdout, re.M)
                self.assertEqual(len(rows), 12, result.stderr)
                self.assertTrue(all(int(cpu)>0 and int(cpu)+int(gpu)==(3000 if scope=='complete' else 4600) for scope, gpu, cpu in rows))
                smoke = re.findall(r'^GL_TDFX_NEAREST .*gpu_draws=(\d+) cpu_draws=(\d+)', result.stdout, re.M)
                self.assertEqual(smoke, [('0', '1') if chip=='5' else ('1', '0')]*2)
                # Audit authored C inclusions as well as linked libraries.
                nm = subprocess.check_output(['nm', '--defined-only', '--extern-only', str(self.binary)], text=True)
                names = [line.split()[-1] for line in nm.splitlines()]
                self.assertEqual(len(names), len(set(names)))
                self.assertEqual(result.returncode, 0, result.stderr)

if __name__ == '__main__':
    unittest.main()
