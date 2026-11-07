"""Exercise the production DOS sector adapter through a fake DPMI boundary."""
from pathlib import Path
import os
import subprocess
import unittest

ROOT=Path(__file__).resolve().parents[3]


class RescueVolume(unittest.TestCase):
    def test_production_adapter(self):
        out=ROOT/'build/codex/cp-final';out.mkdir(parents=True,exist_ok=True)
        binary=out/'rescue-volume'
        subprocess.run(['clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror',
                        '-fsanitize=address,undefined','-fno-sanitize-recover=all',
                        '-I',str(ROOT/'tests/host/desktop/rescue_mock'),
                        str(ROOT/'tests/host/desktop/rescue_volume_test.c'),'-o',str(binary)],check=True)
        result=subprocess.run([binary],capture_output=True,text=True,env=os.environ)
        self.assertIn('PASS production DOS rescue volume adapter',result.stdout,result.stdout+result.stderr)
        self.assertEqual(result.returncode,0,result.stdout+result.stderr)


if __name__=='__main__':unittest.main()
