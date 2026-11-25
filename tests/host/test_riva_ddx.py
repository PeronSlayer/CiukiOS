"""Complete NV03 X.Org DDX host gate. No image, emulator or H1 adapter."""
from pathlib import Path
import hashlib
import json
import os
import runpy
import subprocess
import sys
import tempfile
import unittest

ROOT=Path(__file__).resolve().parents[2]
VIDEO=ROOT/'src/kernel/drivers/video'
DDX=ROOT/'third_party/xf86-video-nv-2.1.17'
RECIPE=runpy.run_path(str(VIDEO/'riva128/build.py'))
SAN=['-fsanitize=address,undefined','-fno-sanitize-recover=all','-fno-omit-frame-pointer']

def run(args,**kw):
    return subprocess.run([str(a) for a in args],check=True,**kw)

class RivaDdx(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        folder=ROOT/'build/host';folder.mkdir(exist_ok=True,parents=True)
        cls.tmp=tempfile.TemporaryDirectory(prefix='riva-ddx-',dir=folder)
        cls.out=Path(cls.tmp.name)
    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()
    def build(self,target=False,bits=64):
        out=self.out/('target' if target else 'host32' if bits==32 else 'host');out.mkdir(exist_ok=True)
        build=runpy.run_path(str(ROOT/'scripts/build_kernel.py'))
        objects=[]
        for i,source in enumerate(RECIPE['sources']()):
            obj=out/f'{i}.o'
            if target:
                flags=[*build['CFLAGS'],*RECIPE['flags'](build['KERNEL_FRAME_LIMIT']),*RECIPE['includes']()]
            elif bits==32:
                flags=['-m32','-march=pentiumpro','-ffreestanding','-fno-builtin','-mno-80387',
                       '-mno-sse','-mno-sse2','-mno-mmx','-fno-strict-aliasing','-std=gnu99','-O2','-g',
                       '-Wno-everything',*RECIPE['includes'](),'-DHAVE_CONFIG_H','-DHAVE_XORG_CONFIG_H','-DXDDX_REAL_I2C']
            else:
                flags=['-std=gnu99','-O1','-g',*RECIPE['includes'](False),'-DHAVE_CONFIG_H','-DHAVE_XORG_CONFIG_H','-DXDDX_REAL_I2C']
                imported='gen' in source.parts or 'xorg-server-headers' in source.parts
                flags+=['-w','-fsanitize=address','-fno-omit-frame-pointer'] if imported else [
                    '-Wall','-Wextra','-Werror','-Wno-unused-parameter',*SAN]
            run(['clang',*flags,'-c',source,'-o',obj]);objects.append(obj)
        return objects,out,build
    def test_model(self):
        objects,out,_=self.build()
        binary=out/'model'
        run(['clang','-std=c17','-O1','-g',*SAN,'-Wall','-Wextra','-Werror','-Wno-unused-parameter',
             ROOT/'tests/host/riva_ddx_test.c',*objects,'-o',binary])
        run([binary])
    def test_target_and_symbols(self):
        objects,out,build=self.build(True)
        combined=RECIPE['combine'](lambda a:run(a),objects,out/'riva.o')
        listing=run(['llvm-nm',combined],capture_output=True,text=True).stdout
        exports={l.split()[-1] for l in listing.splitlines() if len(l.split())==3 and l.split()[-2].isupper()}
        self.assertTrue(exports)
        self.assertTrue(all(n.startswith('riva_port_') for n in exports),sorted(exports))
        undefined={l.split()[-1] for l in listing.splitlines() if l.split()[-2]=='U'}
        self.assertLessEqual(undefined,RECIPE['ALLOWED_UNDEFINED'])
        text=run(['llvm-objdump','-d','--no-show-raw-insn',combined],capture_output=True,text=True).stdout
        self.assertEqual(build['audit_disassembly'](text,{}),[])
        for name in ('engine','driver'):
            obj=out/f'glue-{name}.o'
            run(['clang',*build['CFLAGS'],'-I',ROOT/'src/kernel/include','-c',VIDEO/f'riva128/{name}.c','-o',obj])
        run(['ld.lld','-m','elf_i386','-r',combined,out/'glue-engine.o',out/'glue-driver.o','-o',out/'all.o'])
        print(f'NV03 target: {len(objects)} objects, {len(exports)} isolated exports, no FPU/SIMD')
    def test_i386_model(self):
        objects,out,_=self.build(bits=32)
        binary=out/'model'
        run(['clang','-m32','-std=c17','-O1','-g','-Wall','-Wextra','-Werror','-Wno-unused-parameter',
             ROOT/'tests/host/riva_ddx_test.c',*objects,'-o',binary])
        if os.environ.get('CIUKI_SKIP_H1')=='1':
            self.skipTest('i386 H1 linked; execution excluded; lead reruns outside sandbox')
        run([binary])
    def test_generated(self):
        run([sys.executable,'-B',DDX/'ciuki/generate.py','--check'])
        run([sys.executable,'-B',VIDEO/'xddx/i2c_generate.py','--check'])
        record=json.loads((DDX/'UPSTREAM.json').read_text())
        self.assertEqual(record['version'],'2.1.17')
        self.assertEqual(record['commit'],'71321d0ddecf1ab5327c754353d31db5d1f3c6bf')
        actual={str(p.relative_to(DDX)):hashlib.sha256(p.read_bytes()).hexdigest()
                for p in (DDX/'upstream').rglob('*') if p.is_file()}
        self.assertEqual(actual,record['files'])
        for name,expected in record['git_blobs'].items():
            path=DDX/'upstream'/name
            if not path.is_file():
                self.assertIsNotNone(record['archive_sha256'],name)
                continue
            data=path.read_bytes()
            self.assertEqual(hashlib.sha1(b'blob '+str(len(data)).encode()+b'\0'+data).hexdigest(),expected,name)
        if record['archive_sha256']:
            self.assertEqual(hashlib.sha256((DDX/'xf86-video-nv-2.1.17.tar.bz2').read_bytes()).hexdigest(),record['archive_sha256'])
        else:
            print('ADMISSION REMAINS: exact X.Org release archive/SHA-256 unavailable; Git source blobs authenticated')

if __name__=='__main__':
    unittest.main()
