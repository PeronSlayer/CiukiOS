"""OLE media persistence fixtures and i686 COM server checks; no OS image."""
# SPDX-License-Identifier: MIT
import os
from pathlib import Path
import subprocess
import tempfile
import unittest
ROOT=Path(__file__).resolve().parents[3]

class MediaObjects(unittest.TestCase):
    def test_storage_clipboard_rtf_and_com(self):
        parent=ROOT/'build/host';parent.mkdir(parents=True,exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='media-objects-',dir=parent) as temp:
            folder=Path(temp)
            flags=['-std=c17','-D_POSIX_C_SOURCE=200809L','-O1','-g','-Wall','-Wextra','-Werror','-Wno-macro-redefined',
                   '-fsanitize=address,undefined','-fno-sanitize-recover=undefined','-ffunction-sections','-fdata-sections','-Wl,--gc-sections',
                   '-I'+str(ROOT/'src/kernel/include'),'-I'+str(ROOT/'sdk/win32/include')]
            sources=['apps/libdeskui/mediaobj.c','apps/libdeskui/clipboard.c','apps/libdeskui/clipstore.c','apps/desktop/protocol.c',
                     'apps/wordpad/ole.c','apps/wordpad/rich.c','apps/wordpad/rtf.c','tests/host/desktop/media_objects_test.c']
            env=dict(os.environ,TMPDIR=str(folder),ASAN_OPTIONS='detect_leaks=0')
            for name,source in [('storage',sources),('com',['tests/host/win32/media/mediaole_test.c','sdk/win32/services/bytes.c'])]:
                binary=folder/name
                subprocess.run(['clang',*flags,*(['-DW32_HOST_MODEL'] if name=='com' else []),*[str(ROOT/s) for s in source],'-o',str(binary)],check=True,env=env)
                result=subprocess.run([str(binary)],env=env,capture_output=True,text=True)
                self.assertEqual(result.returncode,0,result.stdout+result.stderr)
                self.assertIn('PASS',result.stdout);print(result.stdout.strip())
            subprocess.run(['clang','--target=i686-pc-windows-msvc','-march=pentiumpro','-ffreestanding','-fno-builtin','-fno-stack-protector',
                            '-mno-sse','-mno-sse2','-mno-mmx','-Wall','-Wextra','-Werror','-I'+str(ROOT/'sdk/win32/include'),
                            '-I'+str(ROOT/'src/kernel/include'),'-c',str(ROOT/'sdk/win32/audio/mediaole.c'),'-o',str(folder/'mediaole.obj')],check=True)
            print('PASS i686 OLE media server compilation')

if __name__=='__main__':unittest.main()
