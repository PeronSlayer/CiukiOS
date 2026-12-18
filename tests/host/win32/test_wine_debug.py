"""fx-gtad3d (directive item 4): ntdll's Wine debug boundary (sdk/win32/ntdll/wine_debug.c) records the text of
WineD3D's adapter-creation WARN/ERR messages, sanitized, one per distinct line, bounded; ASan/UBSan."""
import os
from pathlib import Path
import subprocess
import unittest
ROOT=Path(__file__).resolve().parents[3]
class WineDebugTests(unittest.TestCase):
    def test_wined3d_adapter_creation_text(self):
        out=ROOT/'build/host/win32/wine-debug';out.mkdir(parents=True,exist_ok=True)
        program=out/'wine-debug'
        subprocess.run(['clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror',
            '-DW32_HOST_MODEL','-fsanitize=address,undefined','-fno-sanitize-recover=all',
            '-I'+str(ROOT/'sdk/win32/include'),'-I'+str(ROOT/'src/kernel/include'),
            str(ROOT/'tests/host/win32/wine_debug_test.c'),str(ROOT/'sdk/win32/ntdll/wine_debug.c'),
            '-o',str(program)],check=True,timeout=300)
        result=subprocess.run([program],capture_output=True,text=True,timeout=120,env=os.environ)
        self.assertEqual(result.returncode,0,result.stdout+result.stderr)
        self.assertIn('PASS fx-gtad3d ntdll wine-text',result.stdout)
if __name__=='__main__':
    unittest.main()
