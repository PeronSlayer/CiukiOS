"""fx-ddxcirrus: full upstream DDX, GD5446 QEMU register replay, target audit."""
from pathlib import Path
import hashlib
import json
import os
import re
import runpy
import subprocess
import sys
import tempfile
import unittest
ROOT=Path(__file__).resolve().parents[2]
VIDEO=ROOT/'src/kernel/drivers/video'
DDX=ROOT/'third_party/xf86-video-cirrus-1.5.3'
RECIPE=runpy.run_path(str(VIDEO/'cirrus/build.py'))
SAN=['-fsanitize=address,undefined','-fno-sanitize-recover=all','-fno-omit-frame-pointer']
def run(args,**kw):
    return subprocess.run(list(map(str,args)),check=True,**kw)
class CirrusDdx(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        folder=ROOT/'build/host';folder.mkdir(parents=True,exist_ok=True)
        cls.tmp=tempfile.TemporaryDirectory(prefix='cirrus-ddx-',dir=folder);cls.out=Path(cls.tmp.name)
    @classmethod
    def tearDownClass(cls): cls.tmp.cleanup()
    def test_integrity(self):
        run([sys.executable,'-B',DDX/'ciuki/generate.py','--check'])
        # Derive coverage from upstream's build specification, including
        # both XAA conditionals, rather than trusting our recipe's list.
        upstream=DDX/'upstream/src'
        listed=re.findall(r'^\s+([A-Za-z0-9_-]+\.[ch])\s*\\?\s*$',
                          (upstream/'Makefile.am').read_text(),re.MULTILINE)
        expected=[name for name in listed if name.endswith('.c')]
        self.assertTrue(expected)
        self.assertCountEqual(expected,[p.name for p in upstream.glob('*.c')])
        compiled=[p for p in RECIPE['sources']() if p.parent in (upstream,DDX/'ciuki/gen')]
        self.assertCountEqual(expected,[p.name for p in compiled])
        for name in listed:
            self.assertTrue((upstream/name).is_file(),name)
        for source in compiled:
            parent=DDX/'ciuki/gen' if source.name in RECIPE['GENERATED'] else upstream
            self.assertEqual(source,parent/source.name)
        payloads=runpy.run_path(str(ROOT/'scripts/build_image.py'))['desktop_license_payloads']()
        for suffix in ('NOTICE.txt','COPYING.txt','UPSTREAM.json'):
            self.assertTrue(payloads[f'/system/licenses/Cirrus-DDX-{suffix}'].is_file())
        self.assertFalse(any('cirrusfb' in name.lower() for name in payloads))
    def test_release_archive(self):
        record=json.loads((DDX/'UPSTREAM.json').read_text())
        if not record['archive_verified']:
            self.skipTest('official release archive unavailable; source admission remains open')
        archive=DDX/'xf86-video-cirrus-1.5.3.tar.bz2'
        self.assertEqual(hashlib.sha256(archive.read_bytes()).hexdigest(),record['archive_sha256'])
    def model(self,bits):
        objects=[]
        for i,source in enumerate(RECIPE['sources']()):
            obj=self.out/f'model{bits}-{i}.o'
            owned=not ({'upstream','gen','xorg-server-headers'} & set(source.parts))
            if bits==64:
                flags=['-std=gnu99','-O1','-g',*RECIPE['includes'](False),'-DHAVE_CONFIG_H','-DHAVE_XORG_CONFIG_H',
                       '-DXDDX_NATIVE_DDC']
                flags += (['-Wall','-Wextra','-Werror','-Wno-unused-parameter',*SAN]
                          if owned and source.name!='monitor.c' else ['-w','-fsanitize=address'])
            else:
                flags=['-m32','-march=pentiumpro','-ffreestanding','-fno-builtin','-mno-80387','-mno-sse',
                       '-mno-sse2','-mno-mmx','-fno-strict-aliasing','-std=gnu99','-O2','-g','-w',
                       *RECIPE['includes'](),'-DHAVE_CONFIG_H','-DHAVE_XORG_CONFIG_H','-DXDDX_NATIVE_DDC']
            run(['clang',*flags,'-c',source,'-o',obj]);objects.append(obj)
        binary=self.out/f'model{bits}'
        run(['clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror',*(SAN if bits==64 else ['-m32']),
             *RECIPE['includes'](False),ROOT/'tests/host/cirrus_ddx_test.c',*objects,'-o',binary])
        result=subprocess.run([str(binary)],capture_output=True,text=True,timeout=90)
        self.assertEqual(result.returncode,0,result.stderr)
        self.assertIn('Cirrus DDX model: PASS',result.stderr)
        digests=[line for line in result.stderr.splitlines() if line.startswith('GD5446 ')]
        self.assertEqual('\n'.join(digests)+'\n',(ROOT/'tests/host/cirrus_ddx_golden.txt').read_text())
        print(f'{bits}-bit: 13 chip lifecycle paths, GD5446 PIO/MMIO pixels and six golden sequences, EDID PASS')
    def test_model(self):self.model(64)
    @unittest.skipIf(os.environ.get('CIUKI_SKIP_I386')=='1','sandbox seccomp: lead runs i386 model outside')
    def test_model_i386(self):self.model(32)
    def test_target(self):
        build=runpy.run_path(str(ROOT/'scripts/build_kernel.py'))
        objects=[]
        for i,source in enumerate(RECIPE['sources']()):
            obj=self.out/f'target-{i}.o'
            run(['clang',*build['CFLAGS'],*RECIPE['flags'](build['KERNEL_FRAME_LIMIT']),*RECIPE['includes'](),
                 '-c',source,'-o',obj]);objects.append(obj)
        port=RECIPE['combine'](run,objects,self.out/'cirrus.o')
        names={l.split()[-1] for l in run(['llvm-nm','--defined-only','--extern-only',port],capture_output=True,text=True).stdout.splitlines()}
        self.assertTrue(names and all(n.startswith('cirrus_port_') for n in names))
        undefined={l.split()[-1] for l in run(['llvm-nm','-u',port],capture_output=True,text=True).stdout.splitlines()}
        self.assertLessEqual(undefined,RECIPE['ALLOWED_UNDEFINED'])
        dis=run(['llvm-objdump','-d','--no-show-raw-insn',port],capture_output=True,text=True).stdout
        self.assertEqual(build['audit_disassembly'](dis,{}),[])
        glue=[]
        for name in ('driver','ddx'):
            obj=self.out/f'kernel-{name}.o'
            run(['clang',*build['CFLAGS'],'-I',ROOT/'src/kernel/include','-c',
                 VIDEO/f'cirrus/{name}.c','-o',obj]);glue.append(obj)
        run(['ld.lld','-m','elf_i386','-r',port,*glue,'-o',self.out/'cirrus-all.o'])
        print(f'Cirrus: {len(objects)} target translation units, {len(names)} isolated exports, no FPU/SIMD')
    def test_single_arithmetic(self):
        binary=self.out/'single'
        run(['clang','-std=c17','-O2','-ffp-contract=off',*SAN,ROOT/'tests/host/xddx_single_test.c',
             VIDEO/'xddx/softfloat.c','-o',binary])
        run([binary],timeout=30)
    def test_reserved_pool(self):
        binary=self.out/'pool'
        run(['clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror',*SAN,'-I',ROOT/'src/kernel/include',
             ROOT/'tests/host/xddx_pool_test.c','-o',binary])
        run([binary],timeout=30)
if __name__=='__main__': unittest.main()
