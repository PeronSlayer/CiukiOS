"""fx-u13stfiles: concurrent icon completion without an image or guest."""
from pathlib import Path
import os
import struct
import subprocess
import tempfile
import unittest
ROOT=Path(__file__).resolve().parents[2]

class IconCompletion(unittest.TestCase):
    def test_running_extraction_and_cancellation(self):
        parent=ROOT/'build/host'; parent.mkdir(parents=True,exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='u13stfiles-',dir=parent) as scratch:
            out=Path(scratch)
            images=[]
            for size in (16,32):
                xor=struct.pack('<I',0xff1795c1)*(size*size)
                mask=bytes(((size+31)//32)*4*size)
                images.append(struct.pack('<IiiHHIIiiII',40,size,size*2,1,32,0,len(xor),0,0,0,0)+xor+mask)
            offset=6+16*len(images)
            header=struct.pack('<HHH',0,1,len(images))
            for size,body in zip((16,32),images):
                header+=struct.pack('<BBBBHHII',size,size,0,0,1,32,len(body),offset); offset+=len(body)
            (out/'drive.ico').write_bytes(header+b''.join(images))
            binary=out/'fileicon-wait'
            sources=['tests/host/desktop/fileicon_wait_test.c',*(f'apps/libdeskui/{name}.c' for name in ('fileicon','icons','icon_map','iconx'))]
            subprocess.run(['clang','-std=c17','-D_POSIX_C_SOURCE=200809L','-O1','-g','-Wall','-Wextra','-Werror',
                '-fsanitize=address,undefined','-fno-sanitize-recover=all','-Iapps/libdeskui','-Isrc/kernel/include',
                *sources,'-pthread','-o',str(binary)],cwd=ROOT,check=True)
            result=subprocess.run([binary,out],cwd=ROOT,text=True,capture_output=True,timeout=30,env=dict(os.environ))
            self.assertEqual(result.returncode,0,result.stdout+result.stderr)
            print(result.stdout,end='')

if __name__=='__main__': unittest.main()
