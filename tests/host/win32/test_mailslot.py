"""fx-gap61 w32r3: kernel32 mailslots (mailslot.c, files.c) and the change notification client (notify.c)
with real threads, i686 (-m32), ASan/UBSan/LSan."""
import os
from pathlib import Path
import subprocess
import unittest
ROOT=Path(__file__).resolve().parents[3]
class Kernel32MailslotTests(unittest.TestCase):
    def test_mailslot_and_change_notification_api(self):
        out=ROOT/'build/host/win32/mailslot';out.mkdir(parents=True,exist_ok=True)
        program=out/'kernel32-mailslot'
        k32='sdk/win32/kernel32/'
        sources=['tests/host/win32/kernel32_mailslot_test.c','tests/host/win32/mailslot_gate.c','tests/host/win32/npipe_unused.c',
                 k32+'mailslot.c',k32+'notify.c',k32+'files.c',k32+'text.c',k32+'wide.c']
        subprocess.run(['clang','-m32','-std=c17','-O1','-g','-Wall','-Wextra','-Werror','-DW32_HOST_MODEL','-pthread',
                        '-ffunction-sections','-fdata-sections','-fuse-ld=lld','-Wl,--gc-sections',
                        '-fsanitize=address,undefined','-fno-sanitize-recover=all',
                        '-I'+str(ROOT/'sdk/win32/include'),'-I'+str(ROOT/'src/kernel/include'),
                        *[str(ROOT/s) for s in sources],'-o',str(program)],check=True)
        result=subprocess.run([program],capture_output=True,text=True,timeout=120,
                              env=dict(os.environ,ASAN_OPTIONS='detect_leaks=1'))
        self.assertEqual(result.returncode,0,result.stdout+result.stderr)
        for part in ('names, parameters','messages:','threads:','change notification client'):
            self.assertIn(part,result.stdout)
        print(result.stdout,end='')
if __name__=='__main__':unittest.main()
