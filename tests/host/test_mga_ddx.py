"""Whole MGA DDX host and canonical target compile gates; no image or guest."""
from pathlib import Path
import runpy
import json
import re
import sys
import tarfile
import subprocess
import tempfile
import unittest
ROOT=Path(__file__).resolve().parents[2]
RECIPE=runpy.run_path(str(ROOT/'src/kernel/drivers/video/matrox/build.py'))
class MgaDdx(unittest.TestCase):
    def test_integrity(self):
        ddx=ROOT/'third_party/xf86-video-mga-2.0.1'
        subprocess.run([sys.executable,'-B',str(ddx/'ciuki/generate.py'),'--check'],check=True)
        record=json.loads((ddx/'UPSTREAM.json').read_text())
        self.assertEqual(record['archive_sha256'],'27a33b70837965bb4a5f27fd260be085ca5bba837a4e62907f093c2f205603ab')
        with tarfile.open(ddx/record['archive']) as archive:
            files={m.name.split('/',1)[1]:archive.extractfile(m).read() for m in archive.getmembers() if m.isfile()}
        pristine={str(p.relative_to(ddx/'upstream')):p.read_bytes() for p in (ddx/'upstream').rglob('*') if p.is_file()}
        self.assertEqual(files,pristine)

    def test_source_configuration(self):
        # Every release C file must be built or belong to an explicit
        # upstream configure alternative. Catch silently omitted sources.
        source=ROOT/'third_party/xf86-video-mga-2.0.1/upstream/src'
        makefile=(source/'Makefile.am').read_text()
        common=makefile.split('mga_drv_la_SOURCES =',1)[1].split('if DRI',1)[0]
        selected=set(re.findall(r'\b(mga_\w+\.c)\b',common))|{'mga_arc.c'}
        self.assertEqual(set(RECIPE['UPSTREAM']),selected|{'mga_exa.c'})
        alternatives={name:set(re.findall(r'\b(mga_\w+\.c)\b',
            makefile.split('if '+name+'\n',1)[1].split('endif',1)[0]))
            for name in ('DRI','USE_EXA')}
        self.assertEqual(alternatives,{'DRI':{'mga_dri.c'},'USE_EXA':{'mga_exa.c'}})
        self.assertEqual({p.name for p in source.glob('*.c')},selected|set.union(*alternatives.values()))

    def test_softfloat(self):
        folder=ROOT/'build/host';folder.mkdir(parents=True,exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='mga-float-',dir=folder) as temp:
            binary=Path(temp)/'test'
            subprocess.run(['clang','-O2','-g','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',
                '-fno-sanitize-recover=all',str(ROOT/'tests/host/mga_softfloat_test.c'),
                str(ROOT/'src/kernel/drivers/video/xddx/softfloat.c'),'-o',str(binary)],check=True)
            subprocess.run([str(binary)],check=True)

    def test_target(self):
        build=runpy.run_path(str(ROOT/'scripts/build_kernel.py'))
        folder=ROOT/'build/host';folder.mkdir(parents=True,exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='mga-target-',dir=folder) as temp:
            out=Path(temp);objects=[]
            for i,source in enumerate(RECIPE['sources']()):
                obj=out/f'{i}.o';objects.append(obj)
                subprocess.run(['clang',*build['CFLAGS'],*RECIPE['flags'](build['KERNEL_FRAME_LIMIT']),
                    *RECIPE['includes'](),'-c',str(source),'-o',str(obj)],check=True)
            run=lambda argv:subprocess.run(list(map(str,argv)),check=True)
            port=RECIPE['combine'](run,objects,out/'mga_ddx.o')
            listing=subprocess.check_output(['llvm-nm','--defined-only','--extern-only',str(port)],text=True)
            names={l.split()[-1] for l in listing.splitlines()}
            self.assertTrue(names and all(n.startswith('mga_port_') for n in names))
            undefined=subprocess.check_output(['llvm-nm','-u',str(port)],text=True)
            self.assertLessEqual({l.split()[-1] for l in undefined.splitlines()},RECIPE['ALLOWED_UNDEFINED'])
            dis=subprocess.check_output(['llvm-objdump','-d','--no-show-raw-insn',str(port)],text=True)
            self.assertEqual(build['audit_disassembly'](dis,{}),[])
            glue=[]
            for name in ('driver','engine','ddx','matrox3d','matrox3d_owner','mesa_drm','mesa_owner'):
                obj=out/(name+'.o');glue.append(obj)
                run(['clang',*build['CFLAGS'],'-I',ROOT/'src/kernel/include','-c',
                     ROOT/'src/kernel/drivers/video/matrox'/f'{name}.c','-o',obj])
                if name=='ddx':
                    sizes=subprocess.check_output(['llvm-size',str(obj)],text=True).splitlines()[-1].split()[:3]
                    print(f'MGA kernel platform glue ddx.c: text={sizes[0]} data={sizes[1]} bss={sizes[2]} total={sum(map(int,sizes))} bytes')
            run(['ld.lld','-m','elf_i386','-r',port,*glue,'-o',out/'whole.o'])
            unresolved=subprocess.check_output(['llvm-nm','-u',str(out/'whole.o')],text=True)
            self.assertFalse(any(l.split()[-1].startswith('mga_port_') for l in unresolved.splitlines()))
            print(f'MGA: {len(objects)} target DDX/server objects + seven glue/DRM objects; nm link and no-FPU audit PASS')

    def test_model(self):
        folder=ROOT/'build/host';folder.mkdir(parents=True,exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='mga-ddx-',dir=folder) as temp:
            out=Path(temp);objects=[]
            for i,source in enumerate(RECIPE['sources']()):
                obj=out/f'{i}.o';objects.append(obj)
                own=not ({'upstream','gen','xorg-server-headers'} & set(source.parts))
                checks=['-Wall','-Wextra','-Werror','-Wno-unused-parameter','-fsanitize=address,undefined','-fno-sanitize-recover=all'] if own else ['-w','-fsanitize=address']
                subprocess.run(['clang','-O1','-g','-std=gnu99',*checks,
                    *RECIPE['includes'](False),'-DHAVE_CONFIG_H','-DHAVE_XORG_CONFIG_H',
                    '-c',str(source),'-o',str(obj)],check=True)
            binary=out/'test'
            for fixture in ('mga_ddx_test.c','mga_ddx_platform_test.c'):
                extras=[str(ROOT/'src/kernel/drivers/video/matrox/engine.c'),str(ROOT/'src/kernel/lib/fmt.c')] if 'platform' in fixture else []
                subprocess.run(['clang','-O1','-g','-Wall','-Wextra','-Werror','-Wno-unused-function','-fsanitize=address,undefined',
                    '-fno-sanitize-recover=all','-I',str(ROOT/'src/kernel/include'),
                    str(ROOT/'tests/host'/fixture),*extras,*map(str,objects),'-o',str(binary)],check=True)
                subprocess.run([str(binary)],check=True,timeout=60)

    def test_unified_target(self):
        # Use production's one-server composition and GC roots, without
        # linking a kernel/image. Per-port combine above is an isolation gate.
        build=runpy.run_path(str(ROOT/'scripts/build_kernel.py'))
        xddx=RECIPE['XDDX']
        folder=ROOT/'build/host';folder.mkdir(parents=True,exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='mga-unified-',dir=folder) as temp:
            out=Path(temp)
            run=lambda argv:subprocess.run(list(map(str,argv)),capture_output=True,text=True,check=True)
            server=build['xddx_server_objects'](out,run)
            objects,exports,native=build['ddx_port_objects']('drivers/video/matrox/build.py',out,run)
            self.assertTrue(native)
            self.assertEqual(len(objects),len(RECIPE['UPSTREAM'])+len(RECIPE['PORT']))
            # link_ports refuses any port export duplicating server code.
            linked=xddx['link_ports'](run,server,[(objects,exports)],out/'mga-server.o')
            dis=run(['llvm-objdump','-d','--no-show-raw-insn',linked]).stdout
            self.assertEqual(build['audit_disassembly'](dis,{}),[])
            raw=out/'mga-only.o';run(['ld.lld','-m','elf_i386','-r',*objects,'-o',raw])
            shared=out/'server-only.o';run(['ld.lld','-m','elf_i386','-r',*server,'-o',shared])
            for label,obj in (('MGA port before GC',raw),('shared server before GC',shared),('MGA plus one server after GC',linked)):
                sizes=run(['llvm-size',obj]).stdout.splitlines()[-1].split()[:3]
                print(f'{label}: text={sizes[0]} data={sizes[1]} bss={sizes[2]} total={sum(map(int,sizes))} bytes')
if __name__=='__main__':unittest.main()
