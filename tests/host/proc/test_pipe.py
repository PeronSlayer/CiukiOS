"""Native pipe syscalls; the fixture uses the production kernel queue/FD code."""
import os
from pathlib import Path
import subprocess
import unittest
ROOT=Path(__file__).resolve().parents[3]
class PipeTests(unittest.TestCase):
    def test_kernel_pipes(self):
        out=ROOT/'build/host/proc/pipe';out.mkdir(parents=True,exist_ok=True)
        binary=out/'pipes'
        sources=['tests/host/proc/pipe_test.c','tests/host/proc/signal_legacy.c',
                 'src/kernel/lib/sha256.c','src/kernel/lib/fmt.c','src/kernel/probes/selector.c']
        subprocess.run(['clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror',
                        '-ffunction-sections','-fdata-sections','-Wl,--gc-sections',
                        '-fsanitize=address,undefined','-fno-sanitize-recover=all',
                        '-I',str(ROOT/'src/kernel/include'),*[str(ROOT/s) for s in sources],'-o',str(binary)],check=True)
        result=subprocess.run([binary],capture_output=True,text=True,timeout=60,
                              env=dict(os.environ,ASAN_OPTIONS='detect_leaks=1'))
        self.assertEqual(result.returncode,0,result.stdout+result.stderr)
        self.assertIn('PASS native pipes:',result.stdout);self.assertIn('PASS pipe attachments:',result.stdout)
        # fx-instexit round 3 (design review P2-1, P2-2)
        self.assertIn('PASS pipe attachment waits:',result.stdout);self.assertIn('PASS pipe creator exit:',result.stdout)
        print(result.stdout,end='')
if __name__=='__main__':unittest.main()
