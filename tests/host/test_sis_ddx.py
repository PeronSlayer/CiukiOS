"""Whole SiS DDX: provenance, real upstream sequences, target and symbol gates."""
from pathlib import Path
import hashlib
import os
import re
import runpy
import subprocess
import tempfile
import signal
import tarfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
VIDEO = ROOT / 'src/kernel/drivers/video'
DDX = ROOT / 'third_party/xf86-video-sis-0.12.0'
RECIPE = runpy.run_path(str(VIDEO / 'sis/build.py'))
BUILD = runpy.run_path(str(ROOT / 'scripts/build_kernel.py'))
SAN = ['-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-fno-omit-frame-pointer']

def run(argv, **kw):
    return subprocess.run(list(map(str, argv)), check=True, **kw)

class SisDdx(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        folder=ROOT/'build/host'
        folder.mkdir(parents=True, exist_ok=True)
        cls.tmp=tempfile.TemporaryDirectory(prefix='sis-ddx-', dir=folder)
        cls.out=Path(cls.tmp.name)

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def test_integrity(self):
        run(['python3','-B',DDX/'ciuki/generate.py','--check'])
        archive=DDX/'xf86-video-sis-0.12.0.tar.bz2'
        self.assertEqual(hashlib.sha256(archive.read_bytes()).hexdigest(),
            '119d3f17d53c862ec4bf891ed696a6f1d32cdf8bd11d944a9f0ad24625333a5b')

        with tarfile.open(archive) as release:
            files={str(Path(m.name).relative_to('xf86-video-sis-0.12.0')):m for m in release if m.isfile()}
            actual={str(p.relative_to(DDX/'upstream')) for p in (DDX/'upstream').rglob('*') if p.is_file()}
            self.assertEqual(set(files),actual)
            for name,member in files.items():
                self.assertEqual(release.extractfile(member).read(),(DDX/'upstream'/name).read_bytes(),name)

    def test_source_composition(self):
        # Derive the native non-X-DRI composition from the pristine release,
        # rather than trusting the recipe's hand-maintained source tuple.
        makefile=(DDX/'upstream/src/Makefile.am').read_text()
        unconditional, dri=makefile.split('\nif DRI\n')
        source_list=unconditional.split('sis_drv_la_SOURCES =',1)[1]
        upstream=re.findall(r'\b\w+\.c\b',source_list)
        self.assertEqual(len(upstream),19)
        self.assertEqual(re.findall(r'\b\w+\.c\b',dri),['sis_dri.c'])
        self.assertCountEqual(RECIPE['UPSTREAM'],upstream)
        compiled=[s.name for s in RECIPE['sources']() if s.parent==DDX/'ciuki/gen']
        self.assertCountEqual(compiled,upstream)
        self.assertEqual(len(compiled),len(set(compiled)))

    def build_model(self, fixture, bits=64):
        objects=[]
        out=self.out/(fixture+str(bits)); out.mkdir(exist_ok=True)
        for n,s in enumerate(RECIPE['sources']()):
            obj=out/f'{n}.o'
            own=not ({'gen','upstream','xorg-server-headers'} & set(Path(s).parts)) and s.name!='math.c'
            # Native DRI helpers use the private DRM command definitions even
            # on a Linux host. Fall back for missing sys/ioccom.h while keeping
            # the host's standard C headers ahead of the freestanding subset.
            flags=['-std=gnu99','-O1','-g','-U__linux__','-Ulinux',*RECIPE['includes'](False),
                   '-idirafter',VIDEO/'xddx/include/libc','-DHAVE_CONFIG_H','-DHAVE_XORG_CONFIG_H']
            flags += ['-Wall','-Wextra','-Werror','-Wno-unused-parameter',*SAN] if own else ['-w','-fsanitize=address']
            if bits==32:
                flags=['-m32','-march=pentiumpro','-ffreestanding','-fno-builtin','-mno-80387',
                    '-mno-sse','-mno-sse2','-mno-mmx','-fno-strict-aliasing','-std=gnu99','-O2',
                    '-Wno-everything','-U__linux__','-Ulinux',*RECIPE['includes'](),'-DHAVE_CONFIG_H','-DHAVE_XORG_CONFIG_H']
            run(['clang',*flags,'-c',s,'-o',obj]); objects.append(obj)
        binary=out/'test'
        extra=[]
        if fixture=='sis_display_test.c':
            extra=[VIDEO/'sis'/n for n in ('engine.c','cursor.c','ddx.c')]
            extra += [VIDEO/'swdib.c',ROOT/'src/kernel/lib/fmt.c',ROOT/'tests/host/display_driver_stubs.c']
        run(['clang','-std=c17','-D_DEFAULT_SOURCE','-O1','-g',*(SAN if bits==64 else ['-m32']),'-Wall','-Wextra','-Werror',
             *RECIPE['includes'](False),'-idirafter',VIDEO/'xddx/include/libc',
             '-I',DDX/'ciuki','-I',ROOT/'src/kernel/include',ROOT/'tests/host'/fixture,*extra,*objects,'-o',binary])
        return binary

    def check_model(self,bits):
        golden=(ROOT/'tests/host/sis_ddx_golden.txt').read_text()
        binary=self.build_model('sis_ddx_test.c',bits)
        done=subprocess.run([str(binary)],timeout=60,capture_output=True,text=True)
        if bits==32 and done.returncode==-signal.SIGSYS:
            self.skipTest('i386 execution denied by sandbox seccomp (SIGSYS); rerun this gate outside sandbox')
        self.assertEqual(done.returncode,0,done.stderr[-6000:])
        self.assertIn('faults PASS',done.stderr)
        print(done.stderr,end='')
        self.assertEqual(done.stdout,golden,f'{bits}-bit upstream register trace differs')
        print(f'SiS {bits}-bit: all {len(golden.splitlines())} golden sequences and model scenarios PASS')

    def test_model(self):
        self.check_model(64)

    @unittest.skipIf(os.environ.get('CIUKI_SKIP_I386') == '1', 'i386 adapter: lead reruns outside sandbox')
    def test_soft_model(self):
        self.check_model(32)

    def test_glue(self):
        model=self.build_model('sis_display_test.c')
        run([model],timeout=60)

    def test_binary32(self):
        binary=self.out/'binary32'
        run(['clang','-std=c17','-O1','-g',*SAN,ROOT/'tests/host/sis_softfloat_test.c',
             VIDEO/'xddx/softfloat.c','-o',binary])
        run([binary])

    def test_target(self):
        objects=[]
        out=self.out/'target'; out.mkdir(exist_ok=True)
        for n,s in enumerate(RECIPE['sources']()):
            obj=out/f'{n}.o'
            run(['clang',*BUILD['CFLAGS'],*RECIPE['flags'](BUILD['KERNEL_FRAME_LIMIT']),*RECIPE['includes'](),'-c',s,'-o',obj])
            objects.append(obj)
        combined=RECIPE['combine'](run,objects,out/'sis.o')
        exports=run(['llvm-nm','--defined-only','--extern-only',combined],capture_output=True,text=True).stdout
        self.assertTrue(exports)
        self.assertTrue(all(l.split()[-1].startswith('sis_port_') for l in exports.splitlines()),exports)
        undefined=run(['llvm-nm','-u',combined],capture_output=True,text=True).stdout
        self.assertLessEqual({l.split()[-1] for l in undefined.splitlines()},RECIPE['ALLOWED_UNDEFINED'])
        asm=run(['llvm-objdump','-d','--no-show-raw-insn',combined],capture_output=True,text=True).stdout
        self.assertEqual(BUILD['audit_disassembly'](asm,{}),[])
        glue=[]
        for name in ('engine.c','cursor.c','ddx.c','register.c','sis3d_owner.c'):
            obj=out/('glue_'+name+'.o')
            run(['clang',*BUILD['CFLAGS'],'-I',ROOT/'src/kernel/include','-c',VIDEO/'sis'/name,'-o',obj])
            glue.append(obj)
        run(['ld.lld','-m','elf_i386','-r',combined,*glue,'-o',out/'sis-glue.o'])
        unresolved=run(['llvm-nm','-u',out/'sis-glue.o'],capture_output=True,text=True).stdout
        # fx-r300 continuation 20: render.c's weak xddx_pixman_composite (fbComposite's pixman half) is
        # resolved by the kernel and module links (xddx/build.py ALLOWED_UNDEFINED, design 21.31).
        weak_allowed={l.split()[-1] for l in unresolved.splitlines() if l.split()[0]=='w' and l.split()[-1] in RECIPE['ALLOWED_UNDEFINED']}
        self.assertFalse(any(l.split()[-1].startswith(('sis_port_','xddx_')) and l.split()[-1] not in weak_allowed
                             for l in unresolved.splitlines()),unresolved)
        print(f'SiS target: {len(objects)} objects, private symbols, undefined and no-FPU audit PASS')

if __name__=='__main__':
    unittest.main()
