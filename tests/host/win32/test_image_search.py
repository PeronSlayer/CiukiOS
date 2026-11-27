"""fx-instacc round 4 (finding 4): the shared CreateProcess image resolver (src/shared/w32_image_search.h)."""
import os
from pathlib import Path
import subprocess
import unittest
ROOT=Path(__file__).resolve().parents[3]


class ImageSearchTests(unittest.TestCase):
    def test_kernel_order_and_kernel32_token(self):
        out=ROOT/'build/host/win32/image-search'
        out.mkdir(parents=True,exist_ok=True)
        program=out/'image_search'
        env=dict(os.environ,TMPDIR=str(out))
        subprocess.run(['clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',
                        '-fno-sanitize-recover=all',str(ROOT/'tests/host/win32/image_search_test.c'),'-o',str(program)],
                       check=True,env=env)
        result=subprocess.run([str(program)],capture_output=True,text=True,env=env,timeout=60)
        print(result.stdout,end='')
        self.assertEqual(result.returncode,0,result.stdout+result.stderr)
        self.assertIn('fx-instacc shared image resolver:',result.stdout)


if __name__=='__main__':
    unittest.main()
