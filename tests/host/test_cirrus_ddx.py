"""fx-ddxcirrus: full upstream DDX, GD5446 QEMU register replay, target audit."""
from pathlib import Path
import hashlib
import json
import os
import re
import runpy
import subprocess
import sys
import tarfile
import tempfile
import unittest
ROOT=Path(__file__).resolve().parents[2]
VIDEO=ROOT/'src/kernel/drivers/video'
DDX=ROOT/'third_party/xf86-video-cirrus-1.5.3'
RECIPE=runpy.run_path(str(VIDEO/'cirrus/build.py'))
XDDX=RECIPE['XDDX']
SAN=['-fsanitize=address,undefined','-fno-sanitize-recover=all','-fno-omit-frame-pointer']
def run(args,**kw):
    return subprocess.run(list(map(str,args)),check=True,**kw)
def model_objects(out,bits):
    """Compile the driver and the one default-configured server separately,
    using the same source/configuration boundary as the kernel build."""
    objects=[]
    for server,sources in ((False,XDDX['driver_sources'](RECIPE['sources']())),
                           (True,XDDX['server_sources']())):
        for i,source in enumerate(sources):
            obj=out/f'model{bits}-{"server" if server else "driver"}-{i}.o'
            includes=XDDX['server_includes'](bits==32) if server else RECIPE['includes'](bits==32)
            defines=list(XDDX['SERVER_DEFINES']) if server else []
            owned=not ({'upstream','gen','xorg-server-headers'} & set(source.parts))
            flags=['-std=gnu99','-g','-DHAVE_CONFIG_H','-DHAVE_XORG_CONFIG_H',*includes,*defines]
            if bits==64:
                flags+=['-O1',*(['-Wall','-Wextra','-Werror','-Wno-unused-parameter',*SAN]
                               if owned and source.name!='monitor.c' else ['-w','-fsanitize=address'])]
            else:
                flags+=['-m32','-march=pentiumpro','-ffreestanding','-fno-builtin','-mno-80387','-mno-sse',
                        '-mno-sse2','-mno-mmx','-fno-strict-aliasing','-O2','-w']
            run(['clang',*flags,'-c',source,'-o',obj]);objects.append(obj)
    return objects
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
        self.assertTrue(record['archive_verified'],'exact official release archive is required')
        archive=DDX/'xf86-video-cirrus-1.5.3.tar.bz2'
        self.assertEqual(hashlib.sha256(archive.read_bytes()).hexdigest(),record['archive_sha256'])
        files={}
        with tarfile.open(archive) as tar:
            for member in tar:
                if not member.isfile():continue
                prefix='xf86-video-cirrus-1.5.3/'
                self.assertTrue(member.name.startswith(prefix),member.name)
                name='upstream/'+member.name[len(prefix):]
                self.assertNotIn(name,files)
                data=tar.extractfile(member).read()
                self.assertEqual((DDX/name).read_bytes(),data,name)
                files[name]=hashlib.sha256(data).hexdigest()
        self.assertEqual(files,record['files'])
        self.assertEqual(set(files),{p.relative_to(DDX).as_posix() for p in (DDX/'upstream').rglob('*') if p.is_file()})
    def model(self,bits):
        objects=model_objects(self.out,bits)
        binary=self.out/f'model{bits}'
        run(['clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror',*(SAN if bits==64 else ['-m32']),
             *XDDX['SERVER_DEFINES'],*RECIPE['includes'](False),ROOT/'tests/host/cirrus_ddx_test.c',*objects,'-o',binary])
        result=subprocess.run([str(binary)],capture_output=True,text=True,timeout=90)
        self.assertEqual(result.returncode,0,result.stderr)
        self.assertIn('Cirrus DDX model: PASS',result.stderr)
        digests=[line for line in result.stderr.splitlines() if line.startswith('GD5446 ')]
        self.assertEqual('\n'.join(digests)+'\n',(ROOT/'tests/host/cirrus_ddx_golden.txt').read_text())
        print(f'{bits}-bit unified server: 13 chip lifecycle paths, GD5446 PIO/MMIO pixels and six golden sequences, EDID PASS')
    def test_model(self):self.model(64)
    @unittest.skipIf(os.environ.get('CIUKI_SKIP_I386')=='1','sandbox seccomp: lead runs i386 model outside')
    def test_model_i386(self):self.model(32)
    def test_target(self):
        build=runpy.run_path(str(ROOT/'scripts/build_kernel.py'))
        objects,exports,native=build['ddx_port_objects']('drivers/video/cirrus/build.py',self.out,run)
        self.assertTrue(native)
        self.assertEqual(len(objects),len(RECIPE['UPSTREAM'])+2)
        server=build['xddx_server_objects'](self.out,run)
        port=XDDX['link_ports'](run,server,[(objects,exports)],self.out/'cirrus.o')
        names={l.split()[-1] for l in run(['llvm-nm','--defined-only','--extern-only',port],capture_output=True,text=True).stdout.splitlines()}
        self.assertTrue(names and all(n.startswith('cirrus_port_') for n in names))
        undefined={l.split()[-1] for l in run(['llvm-nm','-u',port],capture_output=True,text=True).stdout.splitlines()}
        self.assertLessEqual(undefined,RECIPE['ALLOWED_UNDEFINED'])
        listing=run(['llvm-nm',port],capture_output=True,text=True).stdout.splitlines()
        for name in ('xddx_current','xddx_open','xf86Screens','vgaHWInit','__adddf3'):
            self.assertEqual(sum(line.split()[-1]==name for line in listing),1,name)
        dis=run(['llvm-objdump','-d','--no-show-raw-insn',port],capture_output=True,text=True).stdout
        self.assertEqual(build['audit_disassembly'](dis,{}),[])
        glue=[]
        for name in ('driver','ddx'):
            obj=self.out/f'kernel-{name}.o'
            run(['clang',*build['CFLAGS'],'-I',ROOT/'src/kernel/include','-c',
                 VIDEO/f'cirrus/{name}.c','-o',obj]);glue.append(obj)
        run(['ld.lld','-m','elf_i386','-r',port,*glue,'-o',self.out/'cirrus-all.o'])
        driver=self.out/'cirrus-driver-only.o'
        run(['ld.lld','-m','elf_i386','-r',*objects,'-o',driver])
        print(f'Cirrus: {len(objects)} driver units + {len(server)} shared server units, {len(names)} isolated exports, no FPU/SIMD')
        for label,obj in (('driver only (before GC)',driver),('kernel glue',glue[0]),
                          ('DDX glue',glue[1]),('port + common server (after GC)',port),
                          ('port + common server + kernel glue',self.out/'cirrus-all.o')):
            values=run(['llvm-size',obj],capture_output=True,text=True).stdout.splitlines()[-1].split()
            print(f'Cirrus size {label}: text={values[0]} data={values[1]} bss={values[2]} total={values[3]} bytes')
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
