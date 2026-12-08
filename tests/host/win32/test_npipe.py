"""fx-bc-ax8 round 4: kernel32 named pipes (npipe.c, files.c) with real threads, i686 (-m32), ASan/UBSan/LSan."""
import os
from pathlib import Path
import subprocess
import unittest
ROOT=Path(__file__).resolve().parents[3]
class Kernel32NamedPipeTests(unittest.TestCase):
    def test_named_pipe_api(self):
        out=ROOT/'build/host/win32/npipe';out.mkdir(parents=True,exist_ok=True)
        program=out/'kernel32-npipe'
        k32='sdk/win32/kernel32/'
        sources=['tests/host/win32/kernel32_npipe_test.c','tests/host/win32/npipe_gate.c','tests/host/win32/npipe_unused.c',
                 k32+'npipe.c',k32+'files.c',k32+'text.c',k32+'wide.c']
        subprocess.run(['clang','-m32','-std=c17','-O1','-g','-Wall','-Wextra','-Werror','-DW32_HOST_MODEL','-DNPIPE_TEST_TICK','-pthread',
                        '-ffunction-sections','-fdata-sections','-fuse-ld=lld','-Wl,--gc-sections',
                        '-fsanitize=address,undefined','-fno-sanitize-recover=all',
                        '-I'+str(ROOT/'sdk/win32/include'),'-I'+str(ROOT/'src/kernel/include'),
                        *[str(ROOT/s) for s in sources],'-o',str(program)],check=True)
        result=subprocess.run([program],capture_output=True,text=True,timeout=120,
                              env=dict(os.environ,ASAN_OPTIONS='detect_leaks=1'))
        self.assertEqual(result.returncode,0,result.stdout+result.stderr)
        for part in ('parameters','TransactNamedPipe','overlapped','workers='):
            self.assertIn('PASS kernel32 npipe '+part,result.stdout)
        self.assertIn('PASS fx-oopcom kernel32 npipe during DLL detach',result.stdout)
        self.assertIn('PASS fx-followups8 kernel32 npipe during DLL detach',result.stdout)
        print(result.stdout,end='')
if __name__=='__main__':unittest.main()
