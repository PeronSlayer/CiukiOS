#!/usr/bin/env python3
"""Nouveau DDX source, runtime link and native server gates. No QEMU or H1.

Source/link/server tests do not by themselves qualify the board's channel.
Sanitizer options are inherited; the lead reruns with leak detection enabled.
"""
from pathlib import Path
import hashlib
import ast
import json
import re
import runpy
import subprocess
import tempfile
import unittest

ROOT=Path(__file__).resolve().parents[2]
RECIPE=runpy.run_path(str(ROOT/'src/kernel/drivers/video/nv2d/ddx/build.py'))

def run(args, **kwargs):
    try:
        return subprocess.run(list(map(str,args)),check=True,**kwargs)
    except subprocess.CalledProcessError as error:
        if error.stderr: print(error.stderr, flush=True)
        raise

class NouveauDdxTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        folder=ROOT/'build/host';folder.mkdir(parents=True,exist_ok=True)
        cls.temp=tempfile.TemporaryDirectory(prefix='nouveau-ddx-',dir=folder)
        cls.out=Path(cls.temp.name)
        cls.server=None

    @classmethod
    def tearDownClass(cls):
        cls.temp.cleanup()

    def test_source_inventory(self):
        ddx=RECIPE['DDX'];record=json.loads((ddx/'UPSTREAM.json').read_text())
        for line in (ddx/'SHA256SUMS').read_text().splitlines():
            digest,name=line.split(None,1)
            self.assertEqual(hashlib.sha256((ddx/name).read_bytes()).hexdigest(),digest,name)
        makefile=(ddx/'src/Makefile.am').read_text().split('nouveau_drv_la_SOURCES =',1)[1].split('EXTRA_DIST',1)[0]
        names=re.findall(r'\b\w+\.c\b',makefile)
        self.assertEqual(tuple(names),RECIPE['UPSTREAM'])
        self.assertEqual(len(names),25)
        self.assertEqual(set(names),{p.name for p in (ddx/'src').glob('*.c')})
        self.assertEqual(record['archive_sha256'],'0b27a3bbbd97e71fb2248864b5c6c769f844d5e6bbb21351baa54f36a5f839f1')
        drm=RECIPE['DRM'];record=json.loads((drm/'UPSTREAM.json').read_text())
        for line in (drm/'SHA256SUMS').read_text().splitlines():
            digest,name=line.split(None,1)
            self.assertEqual(hashlib.sha256((drm/name).read_bytes()).hexdigest(),digest,name)
        self.assertTrue({'xf86drmMode.c','xf86drmMode.h'}<=set(record['paths']))
        self.assertTrue(set(RECIPE['driver_sources']()) <= set(RECIPE['runtime_sources']()))

    def test_ddx_verifier(self):
        port=ROOT/'src/kernel/drivers/video/nv2d/nouveau61'
        run(['python3','-B',port/'gen_methods.py','--check'],capture_output=True,text=True)
        binary=self.out/'ddx-verifier'
        run(['clang','-std=gnu11','-O1','-g','-Wall','-Wextra','-Werror',
             '-fsanitize=address,undefined','-fno-sanitize-recover=undefined',
             '-I',port,ROOT/'tests/host/nv30_ddx_verify_test.c',port/'verify.c','-o',binary])
        run([binary])

    def test_ddx_engine_effects(self):
        binary=self.out/'ddx-engine-effects'
        run(['clang','-std=gnu11','-O1','-g','-Wall','-Wextra','-Werror','-Wno-unused-function',
             '-fsanitize=address,undefined','-fno-sanitize-recover=undefined',
             ROOT/'tests/host/nv30_ddx_model_test.c','-lm','-o',binary])
        run([binary])

    def test_target_compilation(self):
        kernel=runpy.run_path(str(ROOT/'scripts/build_kernel.py'))
        objects=[]
        for source in RECIPE['driver_sources']():
            obj=self.out/(source.stem+'.o');objects.append(obj)
            run(['clang',*kernel['CFLAGS'],*RECIPE['flags'](kernel['KERNEL_FRAME_LIMIT']),
                 *RECIPE['includes'](),'-c',source,'-o',obj],capture_output=True,text=True)
        # Link before localizing: catches duplicate included-C/global symbols.
        whole=self.out/'upstream.o'
        run(['ld.lld','-m','elf_i386','-r',*objects,'-o',whole])
        listing=run(['llvm-nm','--defined-only','--extern-only',whole],capture_output=True,text=True).stdout
        names=[line.split()[-1] for line in listing.splitlines()]
        self.assertEqual(len(names),len(set(names)))
        dis=run(['llvm-objdump','-d','--no-show-raw-insn',whole],capture_output=True,text=True).stdout
        self.assertEqual(kernel['audit_disassembly'](dis,{}),[])
        self.assertIn('NV',names)
        self.assertIn('NV04EXAPrepareSolid',names)
        self.assertIn('NV30EXAPrepareComposite',names)
        self.assertIn('NV40EXAPrepareComposite',names)
        # Missing runtime dependencies stay visible. They are not silently
        # replaced with stubs or accepted as a complete kernel target gate.
        undefined=run(['llvm-nm','-u',whole],capture_output=True,text=True).stdout
        self.assertIn('nouveau_device_open',undefined)
        self.assertIn('DRI2ScreenInit',undefined)
        self.assertIn('drmModeSetCrtc',undefined)
        print('25 upstream units: canonical target compile, relocatable link, nm uniqueness and no-FPU audit PASS',flush=True)

    def test_runtime_target_link(self):
        kernel=runpy.run_path(str(ROOT/'scripts/build_kernel.py'))
        objects=[]
        files=[*RECIPE['runtime_sources'](),*RECIPE['XDDX']['server_sources']()]
        for i,source in enumerate(files):
            obj=self.out/f'runtime-{i}.o';objects.append(obj)
            run(['clang',*kernel['CFLAGS'],*RECIPE['flags'](kernel['KERNEL_FRAME_LIMIT']),
                 *RECIPE['includes'](),'-c',source,'-o',obj],capture_output=True,text=True)
        # Compare definitions before localization, including all wrappers
        # that include a .c file. A duplicate against the one server fails.
        whole=self.out/'runtime-whole.o'
        run(['ld.lld','-m','elf_i386','-r',*objects,'-o',whole])
        listing=run(['llvm-nm','--defined-only','--extern-only',whole],capture_output=True,text=True).stdout
        names=[line.split()[-1] for line in listing.splitlines()]
        self.assertEqual(len(names),len(set(names)))
        # N-DRIMASTER: no runtime unit but dri.c reaches the DRI1 master.
        self.assertEqual(RECIPE['dri1_master_references'](objects),{})
        undefined=run(['llvm-nm','-u',whole],capture_output=True,text=True).stdout
        missing={line.split()[-1] for line in undefined.splitlines()}
        allowed=RECIPE['ALLOWED_UNDEFINED']
        self.assertEqual(missing-allowed,set(),str(missing-allowed))
        localized=self.out/'nouveau-ddx.o'
        RECIPE['combine'](lambda cmd:run(cmd),[whole],localized)
        public=run(['llvm-nm','--defined-only','--extern-only',localized],capture_output=True,text=True).stdout
        self.assertTrue(all(line.split()[-1].startswith('nouveau_ddx_') for line in public.splitlines()))
        self.assertIn('nouveau_ddx_open',public)
        # The integration build splits the port from the single server.
        # Exercise its collision checks before either side is localized.
        count=len(RECIPE['runtime_sources']())
        RECIPE['XDDX']['link_ports'](lambda cmd:run(cmd),objects[count:],
            [(objects[:count],RECIPE['EXPORTS'])],self.out/'one-server.o',allowed=allowed)
        dis=run(['llvm-objdump','-d','--no-show-raw-insn',whole],capture_output=True,text=True).stdout
        self.assertEqual(kernel['audit_disassembly'](dis,{}),[])
        print('Nouveau runtime: all DDX/libdrm/server units, nm uniqueness before localization, bounded imports and no-FPU PASS',flush=True)

    def test_fixture_kms_master(self):
        # fx-nvfslife: the two whole-DDX host clients (test_nv30_port --ddx,
        # test_nouveau_port --ddx-vieux, the nv2d fslife model) reach the
        # screen's DRM master as the DDX does (native_driver.c routes its
        # DRIMasterFD to xddx_kms_master_fd, PATCHES.md N-DRIMASTER). The
        # 1.7.7 DRI1 DRIMasterFD dereferences an entity private that only its
        # own DRIOpenDRMMaster creates (dri.c 130-134), which no nouveau
        # screen runs. The builders' recipe flags, include paths and ABI
        # (-m32 for nv30, LP64 for vieux), without their sanitizers.
        host=ROOT/'tests/host'
        nv30=['-m32','-O1','-D_FILE_OFFSET_BITS=64',*RECIPE['flags'](32768),*RECIPE['includes'](False),
              '-I',ROOT/'src/kernel/drivers/video/nv2d/nouveau61','-I',ROOT/'src/kernel/drivers/video/linuxdrm',
              '-I',host]
        vieux=['-O1','-fPIC',*RECIPE['flags'](32768),*RECIPE['includes'](False),'-I',ROOT]
        clients=(('nv30_ddx_client.c',nv30,'xddx_kms_master_fd(scrn)'),
                 ('nouveau_ddx_vieux_client.c',vieux,'xddx_kms_master_fd(port->current->scrn)'))
        actual=[]
        for name,flags,_ in clients:
            obj=self.out/('kms-master-'+name+'.o');actual.append(obj)
            run(['clang',*flags,'-c',host/name,'-o',obj],capture_output=True,text=True)
        self.assertEqual(RECIPE['dri1_master_references'](actual),{})
        # Control: the fx-intelops merge's state (this fix reverted) is
        # caught by the same audit. The client copies sit beside the
        # reverted rotation header, which their quoted include finds first.
        revert=self.out/'kms-master-revert';revert.mkdir(exist_ok=True)
        header=(host/'nouveau_ddx_rotation.h').read_text()
        self.assertEqual(header.count('xddx_kms_master_fd(scrn)'),1)
        (revert/'nouveau_ddx_rotation.h').write_text(header.replace('xddx_kms_master_fd(scrn)','DRIMasterFD(scrn)'))
        reverted=[]
        for name,flags,call in clients:
            source=(host/name).read_text()
            if name.startswith('nouveau_ddx_vieux'):
                self.assertEqual(source.count(call),1)
                source=source.replace(call,call.replace('xddx_kms_master_fd','DRIMasterFD'))
            (revert/name).write_text(source)
            obj=revert/(name+'.o');reverted.append(obj)
            run(['clang',*flags,'-I',host,'-c',revert/name,'-o',obj],capture_output=True,text=True)
        self.assertEqual(RECIPE['dri1_master_references'](reverted),
                         {str(o):['DRIMasterFD'] for o in reverted})
        print('Nouveau host clients: DDX master through xddx_kms_master_fd, no DRI1 DRIMasterFD '
              '(reverted fixture caught) PASS',flush=True)

    def test_drm_target_glue(self):
        kernel=runpy.run_path(str(ROOT/'scripts/build_kernel.py'))
        for folder,names in (('linuxdrm',('device.c','port.c','map.c')),
                             ('nv2d/nouveau61',('device.c','verify.c'))):
            base=ROOT/'src/kernel/drivers/video'/folder
            recipe=runpy.run_path(str(base/'build.py'))
            for name in names:
                source=base/name;obj=self.out/(folder.replace('/','-')+'-'+name+'.o')
                run(['clang',*kernel['CFLAGS'],*recipe['flags'](source),*recipe['includes'](),
                     '-c',source,'-o',obj],capture_output=True,text=True)
                dis=run(['llvm-objdump','-d','--no-show-raw-insn',obj],capture_output=True,text=True).stdout
                self.assertEqual(kernel['audit_disassembly'](dis,{}),[])
        print('Changed Linux DRM/nouveau glue: canonical i686 flags and frame checks PASS',flush=True)

    def test_host_compilation(self):
        objects=[]
        for source in RECIPE['driver_sources']():
            obj=self.out/('host-'+source.stem+'.o');objects.append(obj)
            run(['clang','-O1','-g','-fsanitize=address,undefined',
                 '-fno-sanitize=function,shift,pointer-overflow','-fno-sanitize-recover=all',
                 *RECIPE['flags'](32768),*RECIPE['includes'](False),
                 '-c',source,'-o',obj],capture_output=True,text=True)
        whole=self.out/'upstream-host.o'
        run(['ld.lld','-r',*objects,'-o',whole])
        print('25 upstream units: ASan/UBSan host compile and relocatable link PASS',flush=True)

    def _server(self):
        cls=type(self)
        if cls.server is not None:return cls.server
        cls.server=[]
        for i,source in enumerate(RECIPE['XDDX']['server_sources']()):
            obj=self.out/f'server-{i}.o';cls.server.append(obj)
            upstream=bool({'gen','upstream','xorg-server-headers'} & set(source.parts))
            san=['-fsanitize=address'] if upstream else ['-fsanitize=address,undefined','-fno-sanitize-recover=all']
            run(['clang','-O1','-g','-ffp-contract=off',*san,
                 *RECIPE['XDDX']['server_flags'](32768),*RECIPE['XDDX']['server_includes'](False),
                 '-c',source,'-o',obj],capture_output=True,text=True)
        return cls.server

    def test_exa_driver_storage(self):
        binary=self.out/'pixmaps'
        run(['clang','-O1','-g','-fsanitize=address,undefined','-fno-sanitize-recover=all',
             '-Wall','-Wextra','-Werror','-std=gnu99',
             *RECIPE['XDDX']['SERVER_DEFINES'],*RECIPE['XDDX']['includes']([],False),
             ROOT/'tests/host/xddx_exa_pixmaps_test.c',*self._server(),
             '-Wl,--gc-sections','-lm','-o',binary],capture_output=True,text=True)
        run([binary],timeout=60)

    def test_native_drm_dri2(self):
        binary=self.out/'dri2'
        run(['clang','-O1','-g','-fsanitize=address,undefined','-fno-sanitize-recover=all',
             '-Wall','-Wextra','-Werror','-std=gnu99',
             *RECIPE['XDDX']['SERVER_DEFINES'],*RECIPE['XDDX']['includes']([],False),
             ROOT/'tests/host/xddx_dri2_test.c',*self._server(),
             '-Wl,--gc-sections','-lm','-o',binary],capture_output=True,text=True)
        run([binary],timeout=60)

    def test_native_provider_release(self):
        binary=self.out/'provider-release'
        run(['clang','-O1','-g','-fsanitize=address,undefined','-fno-sanitize-recover=all',
             '-Wall','-Wextra','-Werror','-std=gnu99',
             *RECIPE['XDDX']['SERVER_DEFINES'],*RECIPE['includes'](False),
             '-I',ROOT/'src/kernel/drivers/video/nv2d/nouveau61',
             '-I',ROOT/'src/kernel/drivers/video/linuxdrm',
             ROOT/'tests/host/nouveau_drm_provider_test.c',
             ROOT/'src/kernel/drivers/video/nv2d/ddx/drm_linux.c',*self._server(),
             '-Wl,--gc-sections','-lm','-o',binary],capture_output=True,text=True)
        run([binary],timeout=60)

    def test_vieux_cursor_errors(self):
        binary=self.out/'vieux-cursor-errors'
        run(['clang','-O1','-g','-fsanitize=address,undefined','-fno-sanitize-recover=all',
             '-Wall','-Wextra','-Werror','-std=c17','-I',ROOT/'src/kernel/include',
             ROOT/'tests/host/nouveau_drm_vieux_provider_test.c',
             ROOT/'src/kernel/drivers/video/nv2d/ddx_vieux.c','-o',binary],capture_output=True,text=True)
        listing=run(['nm','-g','--defined-only',binary],capture_output=True,text=True).stdout
        names=[line.split()[-1] for line in listing.splitlines() if len(line.split())==3]
        self.assertEqual(len(names),len(set(names)))
        run([binary],timeout=60)

    def test_linuxdrm_display_sharing(self):
        # Reuse the canonical host build, without its i386 personality/H1
        # runtime. Do not modify its sanitizer policy or scripts. This test's
        # executions inherit the caller's sanitizer options, like this suite.
        path = ROOT / 'tests/host/test_linuxdrm.py'
        tree = ast.parse(path.read_text(), filename=str(path))
        tree.body = [node for node in tree.body if not (
            isinstance(node, ast.Expr) and isinstance(node.value, ast.Call) and
            isinstance(node.value.func, ast.Name) and node.value.func.id == 'main')]
        ns = {'__file__': str(path), '__name__': 'linuxdrm_ddx_build'}
        exec(compile(tree, str(path), 'exec'), ns)
        binaries = ns['host_build']('address,undefined', self.out/'linuxdrm')
        for mode in ('main', 'bug', 'hang'):
            run([binaries[0], mode], timeout=90)
        run([binaries[2]], timeout=90)

if __name__=='__main__':unittest.main()
