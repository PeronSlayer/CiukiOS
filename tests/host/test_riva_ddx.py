"""Complete NV03 DDX on the canonical shared server; host compilation only."""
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
XDDX=runpy.run_path(str(VIDEO/'xddx/build.py'))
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
        if target:
            # Use the kernel's actual recipe split, configuration and section
            # flags. No per-port server configuration can reach these units.
            driver,exports,native=build['ddx_port_objects']('drivers/video/riva128/build.py',out,run)
            self.assertTrue(native)
            self.assertEqual(exports,RECIPE['EXPORTS'])
            self.assertEqual(len(driver),len(RECIPE['UPSTREAM'])+1)
            server=build['xddx_server_objects'](out,run)
            self.target_driver,self.target_server=driver,server
            return [*driver,*server],out,build
        objects=[]
        driver=XDDX['driver_sources'](RECIPE['sources']())
        server=XDDX['server_sources']()
        self.assertEqual(len(driver),len(RECIPE['UPSTREAM'])+1)
        self.assertFalse(set(driver)&set(server))
        for i,source in enumerate([*driver,*server]):
            obj=out/f'{i}.o'
            is_server=source in server
            includes=XDDX['server_includes'](bits==32) if is_server else RECIPE['includes'](bits==32)
            defines=list(XDDX['SERVER_DEFINES']) if is_server else []
            if bits==32:
                flags=['-m32','-march=pentiumpro','-ffreestanding','-fno-builtin','-mno-80387',
                       '-mno-sse','-mno-sse2','-mno-mmx','-fno-strict-aliasing','-std=gnu99','-O2','-g',
                       '-Wno-everything',*includes,*defines,'-DHAVE_CONFIG_H','-DHAVE_XORG_CONFIG_H']
            else:
                flags=['-std=gnu99','-O1','-g',*includes,*defines,'-DHAVE_CONFIG_H','-DHAVE_XORG_CONFIG_H']
                imported=('gen' in source.parts or 'xorg-server-headers' in source.parts or
                          'newlib-xddx-math' in source.parts or source in XDDX['NUMERIC'])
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
        combined=XDDX['link_ports'](run,self.target_server,[(self.target_driver,RECIPE['EXPORTS'])],out/'riva.o')
        listing=run(['llvm-nm',combined],capture_output=True,text=True).stdout
        exports={l.split()[-1] for l in listing.splitlines() if len(l.split())==3 and l.split()[-2].isupper()}
        self.assertTrue(exports)
        self.assertTrue(all(n.startswith('riva_port_') for n in exports),sorted(exports))
        undefined={l.split()[-1] for l in listing.splitlines() if l.split()[-2]=='U'}
        self.assertLessEqual(undefined,RECIPE['ALLOWED_UNDEFINED'])
        # link_ports also refuses any driver definition that shadows a server
        # symbol. Included C views must not create a second library instance.
        names=[l.split()[-1] for l in listing.splitlines()]
        for name in ('xddx_current','xddx_open','xf86Screens','vgaHWInit','__adddf3','xddx_driver_i2c'):
            self.assertEqual(names.count(name),1,name)
        raw=out/'driver.o'
        run(['ld.lld','-m','elf_i386','-r',*self.target_driver,'-o',raw])
        size=lambda obj: dict(zip(('text','data','bss'),map(int,
            run(['llvm-size',obj],capture_output=True,text=True).stdout.splitlines()[-1].split()[:3])))
        sizes={'nv03_driver_before_gc':size(raw),'nv03_with_shared_server_after_gc':size(combined)}
        imports={l.split()[-1] for l in run(['llvm-nm','-u',raw],capture_output=True,text=True).stdout.splitlines()}
        collected=XDDX['link_ports'](run,[],[(self.target_driver,RECIPE['EXPORTS'])],out/'driver-collected.o',
                                     allowed=imports)
        sizes['nv03_driver_after_gc']=size(collected)
        text=run(['llvm-objdump','-d','--no-show-raw-insn',combined],capture_output=True,text=True).stdout
        self.assertEqual(build['audit_disassembly'](text,{}),[])
        for name in ('engine','driver'):
            obj=out/f'glue-{name}.o'
            run(['clang',*build['CFLAGS'],'-I',ROOT/'src/kernel/include','-c',VIDEO/f'riva128/{name}.c','-o',obj])
        run(['ld.lld','-m','elf_i386','-r',combined,out/'glue-engine.o',out/'glue-driver.o','-o',out/'all.o'])
        sizes['nv03_platform_glue']={key:sum(size(out/f'glue-{name}.o')[key] for name in ('engine','driver'))
                                     for key in ('text','data','bss')}
        print('NV03 object sizes (bytes): '+json.dumps(sizes,sort_keys=True))
        print(f'NV03 target: {len(self.target_driver)} driver + {len(self.target_server)} shared server objects, '
              f'{len(exports)} isolated exports, no FPU/SIMD')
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
        run([sys.executable,'-B',VIDEO/'xddx/generate.py','--check'])  # shared I2C and vgaHW views
        record=json.loads((DDX/'UPSTREAM.json').read_text())
        self.assertEqual(record['version'],'2.1.17')
        self.assertEqual(record['commit'],'71321d0ddecf1ab5327c754353d31db5d1f3c6bf')
        # Independent upstream oracle: comparing the recipe's object count
        # with its own UPSTREAM list would also pass if both omit a unit.
        makefile=(DDX/'upstream/src/Makefile.am').read_text()
        closure=makefile.split('riva_sources =',1)[1].split('\n\n',1)[0]
        members=closure.replace('\\','').split()
        self.assertTrue(members)
        self.assertEqual(len(members),len(set(members)))
        self.assertEqual(set(RECIPE['UPSTREAM']),{n for n in members if n.endswith('.c')})
        self.assertEqual(len(RECIPE['UPSTREAM']),len(set(RECIPE['UPSTREAM'])))
        for name in members:
            self.assertIn(Path(name).suffix,('.c','.h'),name)
            self.assertTrue((DDX/'ciuki/gen'/name).is_file(),name)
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
