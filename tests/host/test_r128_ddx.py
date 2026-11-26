#!/usr/bin/env python3
"""Complete R128 DDX host model and freestanding link audits; no emulator."""
from pathlib import Path
import hashlib
import json
import os
import tarfile
import runpy
import subprocess
import tempfile
import unittest
ROOT=Path(__file__).resolve().parents[2]
HOST=ROOT/'tests/host'; VIDEO=ROOT/'src/kernel/drivers/video'
DDX=ROOT/'third_party/xf86-video-r128-6.12.1'
RECIPE=runpy.run_path(str(VIDEO/'rage128/build.py'))
SANITIZE=['-fsanitize=address,undefined','-fno-sanitize-recover=all','-fno-omit-frame-pointer']
STRICT=['-Wall','-Wextra','-Werror','-Wno-unused-parameter']
def run(argv,**kw):return subprocess.run([str(a) for a in argv],check=True,**kw)
def is_port(source):return not ({'upstream','gen','xorg-server-headers'} & set(Path(source).parts)) and Path(source).name!='i2c.c'
class R128Ddx(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        folder=ROOT/'build/host';folder.mkdir(parents=True,exist_ok=True)
        cls.tmp=tempfile.TemporaryDirectory(prefix='r128-ddx-',dir=folder);cls.out=Path(cls.tmp.name)
    @classmethod
    def tearDownClass(cls):cls.tmp.cleanup()
    def build(self, name, bits, test):
        out = self.out / name
        out.mkdir()
        objects = []
        for source in RECIPE['sources']():
            obj = out / (Path(source).parent.name + '_' + Path(source).stem + '.o')
            if bits == 64:
                flags = ['-std=gnu99', '-O1', '-g', *RECIPE['includes'](False), '-DHAVE_CONFIG_H', '-DHAVE_XORG_CONFIG_H']
                flags += [*STRICT, *SANITIZE] if is_port(source) else ['-w', '-fsanitize=address', '-fno-omit-frame-pointer']
            else:
                flags = ['-m32', '-march=pentiumpro', '-ffreestanding', '-fno-builtin', '-mno-80387', '-mno-sse',
                         '-mno-sse2', '-mno-mmx', '-fno-strict-aliasing', '-std=gnu99', '-O2', '-g', '-Wno-everything',
                         *RECIPE['includes'](True), '-DHAVE_CONFIG_H', '-DHAVE_XORG_CONFIG_H']
            run(['clang', *flags, '-c', source, '-o', obj])
            objects.append(obj)
        binary = out / 'test'
        common = ['-std=c17', '-D_DEFAULT_SOURCE', '-O1', '-g', *STRICT, '-I', DDX / 'ciuki', '-I', DDX / 'upstream/src',
                  '-I', ROOT / 'src/kernel/include', HOST / test, VIDEO/'rage128/ddx.c', VIDEO/'rage128/engine.c', *objects, '-o', binary]
        run(['clang', *(SANITIZE if bits == 64 else ['-m32']), *common])
        return binary

    def test_model(self):
        binary=self.build('model64',64,'r128_ddx_test.c')
        run([binary])
    @unittest.skipUnless(os.environ.get('CIUKI_DDX_I386')=='1', 'i386 execution requires the unrestricted lead environment')
    def test_model_i386(self):
        binary=self.build('model32',32,'r128_ddx_test.c')
        run([binary])
    def test_softfloat(self):
        binary=self.out/'softfloat'
        math=ROOT/'third_party/newlib-xddx-math/upstream/newlib/libm'
        rint=self.out/'rint.o'   # the one rint: newlib s_rint.c (fx-xddxinteg round 2)
        run(['clang','-O1','-g','-w',*SANITIZE,'-I',VIDEO/'xddx/math/include','-I',math/'common','-c',VIDEO/'xddx/math/rint.c','-o',rint])
        run(['clang','-O1','-g',*SANITIZE,HOST/'r128_softfloat_test.c',VIDEO/'xddx/softfloat.c',rint,'-o',binary])
        run([binary])
    def test_target(self):
        k=runpy.run_path(str(ROOT/'scripts/build_kernel.py'))
        out=self.out/'target';out.mkdir();objects=[]
        for idx,p in enumerate(RECIPE['sources']()):
            obj=out/f'{idx}.o'
            run(['clang',*k['CFLAGS'],*RECIPE['flags'](k['KERNEL_FRAME_LIMIT']),'-Werror=implicit-function-declaration',*RECIPE['includes'](),'-c',p,'-o',obj]);objects.append(obj)
        port=RECIPE['combine'](run,objects,out/'r128_ddxport.o')
        names=run(['llvm-nm','--extern-only','--defined-only',port],capture_output=True,text=True).stdout
        self.assertTrue(names);self.assertTrue(all(l.split()[-1].startswith('r128_port_') for l in names.splitlines()))
        undefined=run(['llvm-nm','-u',port],capture_output=True,text=True).stdout
        self.assertLessEqual({l.split()[-1] for l in undefined.splitlines()},RECIPE['ALLOWED_UNDEFINED'])
        dis=run(['llvm-objdump','-d','--no-show-raw-insn',port],capture_output=True,text=True).stdout
        self.assertEqual(k['audit_disassembly'](dis,{}),[])
        glue=[]
        for name in ('driver.c','ddx.c','engine.c','mesa_platform.c','mesa_cce.c','mesa_owner.c','mesa_drm.c','rage3d.c'):
            obj=out/('glue_'+name+'.o')
            run(['clang',*k['CFLAGS'],'-I',ROOT/'src/kernel/include','-c',VIDEO/'rage128'/name,'-o',obj]);glue.append(obj)
        run(['ld.lld','-m','elf_i386','-r',port,*glue,'-o',out/'r128_all.o'])
        linked=run(['llvm-nm','-u',out/'r128_all.o'],capture_output=True,text=True).stdout
        self.assertFalse(any(line.split()[-1].startswith('r128_port_') for line in linked.splitlines()))
        print(f'r128: {len(objects)} i686 DDX objects + {len(glue)} kernel glue objects, nm/undefined/FPU/link audits PASS')
    def test_archive(self):
        archive=DDX/'xf86-video-r128-6.12.1.tar.xz'
        self.assertEqual(hashlib.sha256(archive.read_bytes()).hexdigest(),'7d023c2b171f1664e43d12a1d21674079d8065536f82bb95b448bfce4981c741')
        # Admit every unconditional upstream unit. EXA and X DRI are
        # configure-time alternatives to this XAA/existing-CCE profile.
        makefile=(DDX/'upstream/src/Makefile.am').read_text()
        units=makefile.split('r128_drv_la_SOURCES =',1)[1].split('EXTRA_DIST',1)[0]
        self.assertEqual(tuple(word for word in units.replace('\\',' ').split() if word.endswith('.c')),
                         RECIPE['UPSTREAM'])
        run(['python3','-B',DDX/'ciuki/generate.py','--check'])
        record=json.loads((DDX/'UPSTREAM.json').read_text())
        for name,digest in record['files'].items():
            self.assertEqual(hashlib.sha256((DDX/name).read_bytes()).hexdigest(),digest,name)
        with tarfile.open(archive) as release:
            for member in release.getmembers():
                if member.isfile():
                    relative=Path(member.name).relative_to('xf86-video-r128-6.12.1')
                    self.assertEqual((DDX/'upstream'/relative).read_bytes(),release.extractfile(member).read())
if __name__=='__main__':unittest.main()
