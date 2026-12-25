"""F5-08 production conversion, lease revocation and -O2 host costs; no VM."""
from pathlib import Path
import os
import subprocess
import sys
import unittest
ROOT=Path(__file__).resolve().parents[2]
# This suite is also invoked directly by the host scripts. Resolve its
# shared fullscreen fixtures from the repository in that invocation too.
sys.path.insert(0,str(ROOT))
# fx-testfix: the 22 families of test_fullscreen_lifecycle_families take about
# 55 s each, more than the 15-minute bound of one host command. A group of
# tests/host/suite_groups.json selects a subset with this variable (comma
# separated family names); unset, the test covers every family as before.
FSLIFE_FAMILIES_ENV='CIUKI_FSLIFE_FAMILIES'


def fslife_families():
    """Every family of the kernel's video registry plus the VESA fallback, in registry order."""
    import re
    source=(ROOT/'src/kernel/drivers/video/registry.c').read_text()
    order=source.split('static const struct',1)[1].split('};',1)[0]
    return re.findall(r'\{"([a-z0-9]+)"\}',order)+['vesa']


class PresenterTests(unittest.TestCase):
    def test_hiqv_firmware_primary(self):
        # Isolate the family fixture's kernel stand-ins, retaining two
        # explicit bridge functions. Only the privileged boundaries differ;
        # both the adapter and the common presenter are production code.
        out=ROOT/'build/host/presenter';out.mkdir(parents=True,exist_ok=True)
        sources=['tests/host/display_hiqv_adapter_fixture.c',
                 'src/kernel/drivers/video/chipshiqv/hiqv_engine.c',
                 'src/kernel/drivers/video/swdib.c','tests/host/display_driver_stubs.c']
        objects=[]
        for i,source in enumerate(sources):
            obj=out/f'hiqv-bridge-{i}.o';objects.append(str(obj))
            subprocess.run(['clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror',
                            '-fsanitize=undefined','-fno-sanitize-recover=all',
                            '-ffunction-sections','-fdata-sections','-I'+str(ROOT/'src/kernel/include'),
                            '-c',str(ROOT/source),'-o',str(obj)],check=True)
        adapter=out/'hiqv-bridge.o'
        subprocess.run(['clang','-nostdlib','-r',*objects,'-o',str(adapter)],check=True)
        exports={'hlaccel_hiqv_adapter','hlaccel_hiqv_pixels'}
        symbols=subprocess.check_output(['nm','-g','--defined-only',str(adapter)],text=True)
        names={line.split()[-1] for line in symbols.splitlines() if len(line.split())==3}
        subprocess.run(['objcopy',*[f'--localize-symbol={n}' for n in sorted(names-exports)],str(adapter)],check=True)
        symbols=subprocess.check_output(['nm','-g','--defined-only',str(adapter)],text=True)
        self.assertEqual({line.split()[-1] for line in symbols.splitlines()},exports)
        program,env=self.build('tests/host/display_hiqv_present_test.c',
                               ['-fsanitize=address,undefined',str(adapter)])
        result=subprocess.run([program],capture_output=True,text=True,env=env)
        self.assertEqual(result.returncode,0,result.stdout+result.stderr)
        print(result.stdout,end='')
    def test_resident_primary_families(self):
        # The common lease/VRAM boundary is executed by test_resident_primary.
        # Its fill/copy/upload/flip endpoints are the same accel_ops exercised
        # by each production family below, including the complete DDX owners.
        # Keep this manifest exhaustive when a display provider is added.
        import re,sys
        families={
            'mach64':('test_mach64_ddx.py','Mach64Ddx.test_driver_fixture'),
            'rage128':('test_r128_ddx.py','R128Ddx.test_model'),
            'radeon2d':('test_radeon2d.py','RadeonTests.test_register_model_and_presenter'),
            'cirrus':('test_cirrus.py','CirrusDriver.test_scenarios'),
            'trident':('test_trident_ddx.py','TridentDdx.test_kernel_glue'),
            'matrox':('test_mga_ddx.py','MgaDdx.test_model'),
            'chipshiqv':('test_chipshiqv.py','HiQVTests.test_registers_pixels_and_lifecycle'),
            'sis300':('test_sis_ddx.py','SisDdx.test_glue'),
            'sis315':('test_sis_ddx.py','SisDdx.test_glue'),
            'neomagic':('test_neomagic.py','NeoMagicTests.test_registers_pixels_and_lifecycle'),
            'nv2d':('test_nv2d.py','NativeTests.test_model','NativeTests.test_ddx_adapter','NativeTests.test_nouveau61_platform'),
            'unichrome':('test_unichrome.py','UniChromeTests.test_registers_and_lifecycle'),
            'tdfx':('test_tdfx.py','TdfxDriver.test_scenarios'),
            'riva128':('test_riva128.py','Riva128.test_adapter'),
            'vmwaresvga':('test_vmwaresvga.py','SvgaTests.test_engine','SvgaTests.test_registry_lifecycle'),
            's3savage':('test_display_driver_model.py','DisplayDriverTests.test_savage_fullscreen_stop'),
            's3trio64':('test_s3legacy.py','S3Tests.test_registers_and_goldens'),
            's3virge':('test_s3virge_ddx.py','S3VirgeDdx.test_kernel_glue'),
            'i740':('test_i740_ddx.py','I740Ddx.test_owner'),
            'i810':('test_intel_legacy_video.py','IntelLegacyTests.test_registers_pixels_and_lifecycle'),
            'intel2d':('test_intel2d.py','IntelTests.test_registers_and_pixels'),
        }
        registry=(ROOT/'src/kernel/drivers/video/registry.c').read_text()
        entries=registry.split('static const struct entry entries[] = {',1)[1].split('};',1)[0]
        self.assertEqual(set(re.findall(r'\{"(\w+)"\}',entries)),set(families))
        seen=set()
        for family,command in families.items():
            if command not in seen:
                seen.add(command)
                print('fx-hlaccel family model: '+family,flush=True)
                subprocess.run([sys.executable,'-B',str(ROOT/'tests/host'/command[0]),*command[1:]],
                               cwd=ROOT,check=True,env=os.environ.copy())
        print(f'PASS fx-hlaccel presenter family gate: {len(families)} providers, {len(seen)} sequential model commands; no H1')
    def test_resident_primary(self):
        program,env=self.build('tests/host/display_resident_test.c',['-fsanitize=address,undefined'])
        result=subprocess.run([program],capture_output=True,text=True,env=env)
        self.assertEqual(result.returncode,0,result.stdout+result.stderr)
        self.assertIn('PASS fx-hlaccel resident primary:',result.stdout)
        self.assertIn('PASS fx-hlblack2 late resident primary:',result.stdout)
        self.assertIn('PASS fx-hlblack3 software pointer on a flipped resident primary',result.stdout)
        self.assertIn('PASS fx-hlblack3 composition handover',result.stdout)
        self.assertIn('PASS fx-hlquit late visible resident primary',result.stdout)
        print(result.stdout,end='')
    def test_grant_handoff(self):
        program,env=self.build('tests/host/display_grant_handoff_test.c',['-fsanitize=address,undefined'])
        result=subprocess.run([program],capture_output=True,text=True,env=env)
        self.assertEqual(result.returncode,0,result.stdout+result.stderr)
        print(result.stdout,end='')
    def test_lease_cursor_admission(self):
        # fx-gamecursor: during a present lease only the granting desktop's
        # cursor requests on the lease generation pass the suspended grant.
        program,env=self.build('tests/host/grant_lease_cursor_test.c',['-fsanitize=address,undefined'])
        result=subprocess.run([program],capture_output=True,text=True,env=env)
        self.assertEqual(result.returncode,0,result.stdout+result.stderr)
        self.assertIn('PASS fx-gamecursor grant admission',result.stdout)
        self.assertIn('PASS fx-gamecursor2 grant admission',result.stdout)
        print(result.stdout,end='')
    def test_lease_pointer_route(self):
        # fx-gamecursor: the routed mouse moves an armed hardware pointer.
        program,env=self.build('tests/host/pointer_track_route_test.c',['-fsanitize=address,undefined'])
        result=subprocess.run([program],capture_output=True,text=True,env=env)
        self.assertEqual(result.returncode,0,result.stdout+result.stderr)
        self.assertIn('PASS fx-gamecursor pointer track route',result.stdout)
        self.assertIn('PASS fx-gamecursor2 pointer track map',result.stdout)
        self.assertIn('PASS fx-hlblack3 pointer mover',result.stdout)
        self.assertIn('PASS fx-hlmenu4 pointer track route',result.stdout)
        self.assertIn('PASS fx-hlmenu4 round 4 pointer track absolute',result.stdout)   # review F2: USB tablet under a route
        print(result.stdout,end='')
    def test_lease_cursor_core(self):
        # fx-gamecursor2: the software lease pointer's pixel core.
        program,env=self.build('tests/host/lease_cursor_core_test.c',['-fsanitize=address,undefined'])
        result=subprocess.run([program],capture_output=True,text=True,env=env)
        self.assertEqual(result.returncode,0,result.stdout+result.stderr)
        self.assertIn('PASS fx-gamecursor2 lease cursor core',result.stdout)
        print(result.stdout,end='')
    def test_gpu_window_drawables(self):
        # fx-glwindow: the kernel's GPU window regions (core/display_drawable.c).
        out=ROOT/'build/host/presenter';out.mkdir(parents=True,exist_ok=True)
        program=out/'display_drawable_test'
        env=dict(os.environ,ASAN_OPTIONS='detect_leaks=0',TMPDIR=str(out))
        subprocess.run(['clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',
                        '-fno-sanitize-recover=undefined','-I',str(ROOT/'src/kernel/include'),
                        str(ROOT/'tests/host/display_drawable_test.c'),'-o',str(program)],check=True,env=env)
        result=subprocess.run([program],capture_output=True,text=True,env=env)
        self.assertEqual(result.returncode,0,result.stdout+result.stderr)
        self.assertIn('PASS fx-glwindow drawable',result.stdout)
        self.assertIn('fx-d3dsav round 5: OPEN refused on a family without window presents',result.stdout)
        self.assertIn('fx-gpuhist round 19: CONTROL of a clip-bound family under the lock',result.stdout)
        print(result.stdout,end='')
    def test_window_present_families(self):
        # fx-d3dsav round 5 (lead decision 2026-11-23 02:20 item 1): the
        # kernel refuses a window drawable's OPEN on a family whose DRM driver
        # has no present_window (drm.c drm_window_open_refused). Every kernel
        # drm_driver table is read here and the WGL tests' mirrored tables
        # must agree with the kernel's.
        # fx-gpuhist round 24 (lead decisions 3 and 4): every family now presents windows (the classic DRI1 owners
        # through their own present_window, the four Gallium families through the one linuxdrm adapter table), so the
        # check is that each table HAS one and that each family's present is really exercised: its window copy runs in a
        # host test (the per-family register/chip-model tests of test_gpuhist_window_present.py, or the family's own
        # window tests named below) and its WGL test runs the acceptance case of mesa_window_refusal.h (a hardware
        # window context whose swaps reach the kernel table), not the refusal.
        import re
        # The CiukiOS driver table is V/drm/drm.h's struct drm_driver. The
        # Linux 6.1.100 units of the shared layer (fx-gpuplat round 2) see
        # upstream's struct drm_driver under the same spelling (renamed
        # drm_driver_linux by linuxdrm/include/ciuki_linuxdrm.h): i915's
        # ciuki_i915_drm_driver (fx-i915) and vmwgfx's placeholder (fx-svga)
        # are not tables of this rule. A designated table belongs to drm.h only
        # when every field it names is a drm.h member; positional tables are
        # drm.h tables, as before.
        header=re.sub(r'/\*.*?\*/|//[^\n]*','',(ROOT/'src/kernel/drivers/video/drm/drm.h').read_text(),flags=re.S)
        body=re.search(r'struct\s+drm_driver\s*\{(.*?)\};',header,flags=re.S).group(1)
        members={m.group(1) for m in re.finditer(r'(\w+)\s*(?:\)\s*\(|;)',body)}
        self.assertTrue({'id','open','present_window','control_ref','control_out'}<=members,members)
        def initializer(text,start):
            depth,end=1,start
            while depth:
                depth+={'{':1,'}':-1}.get(text[end],0); end+=1
            parts,depth,cur=[],0,''
            for ch in text[start:end-1]:
                depth+={'(':1,'{':1,'[':1,')':-1,'}':-1,']':-1}.get(ch,0)
                if ch==',' and not depth: parts.append(cur.strip()); cur=''
                else: cur+=ch
            if cur.strip(): parts.append(cur.strip())
            fields={q[1:].split('=',1)[0].strip():q.split('=',1)[1].strip() for q in parts if q.startswith('.')}
            return parts,fields
        def tables(path):
            text=re.sub(r'/\*.*?\*/|//[^\n]*','',path.read_text(),flags=re.S)
            for m in re.finditer(r'const\s+struct\s+drm_driver\s+(\w+)\s*=\s*\{',text):
                parts,fields=initializer(text,m.end())
                # Linux struct drm_driver tables of whole Linux modules (intel2d/i915 device.c, vmwgfx's placeholder) are
                # not CiukiOS dispatcher tables: they name the module (driver_features, name), never a present.
                if {'driver_features','name','fops'}&set(fields): continue
                if fields and not set(fields)<=members: continue
                value=fields.get('present_window') if fields else (parts[8] if len(parts)>8 else None)
                yield m.group(1),value not in (None,'NULL','0'),set(fields)
        # drm_window_open_refused reads drm.c's own table type
        # (src/kernel/drivers/video/drm/drm.h struct drm_driver). The Linux
        # v6.1.100 ports also define Linux's struct drm_driver
        # (include/drm/drm_drv.h: the DRM core's driver description, which
        # always names the driver), e.g. intel2d/i915 ciuki_i915_drm_driver and
        # vmwgfx's placeholder; drm.c never reads those. A table with a
        # designated member that drm.h's struct lacks is Linux's.
        header=re.sub(r'/\*.*?\*/|//[^\n]*','',(ROOT/'src/kernel/drivers/video/drm/drm.h').read_text(),flags=re.S)
        body=re.search(r'struct\s+drm_driver\s*\{(.*?)\};',header,flags=re.S).group(1)
        members=set(re.findall(r'\(\s*\*\s*(\w+)\s*\)',body))|set(re.findall(r'\b(\w+)\s*;',body))
        self.assertIn('present_window',members)
        kernel,linux_tables={},{}
        # fx-sis315win: a folder may hold the tables of two families: sis/ has the SiS 300's (mesa_owner.c
        # sis_mesa_drm_driver) and the SiS 315/330's (sis315_3d_gl.c sis315_drm_driver). Keyed by the folder
        # alone, the later table hid the earlier one; the SiS 315 is its own family here.
        own_family={'sis315_drm_driver':'sis315'}
        for path in sorted((ROOT/'src/kernel/drivers/video').rglob('*.c')):
            for name,presents,fields in tables(path):
                if fields-members:
                    self.assertIn('name',fields,(path,name))  # Linux's table, never drm.c's
                    linux_tables[name]=path.relative_to(ROOT).parts[4]
                    continue
                family=own_family.get(name,path.relative_to(ROOT).parts[4])
                self.assertNotIn(family,kernel,(path,name))   # one table per family
                kernel[family]=(name,presents)
        # fx-tridentxp round 9: and the Trident (trident_3d_drm.c trident_drm_driver, a present_window since round 3)
        # fx-i740win: and the Intel740 (i740_3d_drm.c i740_drm_driver: its windowed session's present_window)
        # fx-sis315win: and the SiS 315/330 (sis315_3d_gl.c sis315_drm_driver, present_window since fx-sis315win)
        families={'i810','mach64','matrox','nv2d','radeon2d','rage128','s3savage','sis','tdfx','unichrome',
                  'riva128','s3virge','linuxdrm','trident','i740','sis315'}
        self.assertEqual(set(kernel),families,kernel)
        self.assertEqual({k for k,(_,p) in kernel.items() if not p},set(),kernel)
        # The window copy of each family runs in a host test.
        runner=(ROOT/'tests/host/test_gpuhist_window_present.py').read_text()
        copies={'s3savage':('mesa_wgl_test.c','savage_window16'),'riva128':('riva128_adapter_test.c','drm_present_window'),
                's3virge':('test_gpuhist_s3v_module.py',"'window'"),'linuxdrm':('linuxdrm_adapter_test.c','present_window'),
                'trident':('trident_adapter_test.c','drm_present_window')}
        for family in families:
            if family in copies:
                name,needle=copies[family]
                self.assertIn(needle,(ROOT/'tests/host'/name).read_text(),(family,name))
            else:
                self.assertRegex(runner,r"'%s':\s*\('tests/host/\w+_window_present_test\.c'"%family,family)
        # The WGL tests of the classic families (and the i915 one, on the linuxdrm adapter) run the acceptance case.
        tests={'i810':['mesa_i810_wgl_test.c'],'mach64':['mesa_mach64_wgl_test.c'],'matrox':['mesa_mga_wgl_test.c'],
               'nv2d':['mesa_nouveau_wgl_test.c','mesa_nouveau_wgl_kernel_test.c'],'radeon2d':['mesa_radeon_wgl_test.c'],
               'rage128':['mesa_r128_wgl_test.c'],'s3savage':['mesa_wgl_test.c'],'sis':['mesa_sis_wgl_test.c'],
               'tdfx':['mesa_tdfx_wgl_test.c'],'unichrome':['mesa_unichrome_wgl_test.c'],
               # fx-gpuplat round 2: the shared layer's CiukiOS adapter
               # (linuxdrm/adapter.c linuxdrm_ciuki_driver) serves every Linux
               # module; fx-i915's WGL kernel test drives it, windowed case included.
               'linuxdrm':['mesa_i915_wgl_kernel_test.c']}
        # riva128, s3virge and trident have no classic Mesa adapter: their WGL paths are the Utah and Mesa 6.5.3 modules
        # (test_riva_module.py, test_gpuhist_s3v_module.py 'window', test_trident_module.py 'window'), so no mirrored table.
        # fx-i740win: nor has the i740 (its Mesa 6.5.3 module, ciukigl-i740.dll). Each module family's window scenario
        # runs the production opengl32 over its module (the i740's: test_i740_3d.py I740WindowWgl 'window').
        # fx-sis315win: the SiS 315/330 module (ciukigl-sis315.dll, Mesa 6.5.3) exercises its window device through
        # CIUKI_DRM_PRESENT_WINDOW in sis315_wgl_test.c.
        modules={'riva128':('test_riva_module.py',"'window'"),'s3virge':('test_gpuhist_s3v_module.py',"'window'"),
                 'trident':('test_trident_module.py',"'window'"),'i740':('test_i740_3d.py',"'window'"),
                 'sis315':('sis315_wgl_test.c','cm_device_present_window(')}
        for family,(name,needle) in modules.items():
            self.assertIn(needle,(ROOT/'tests/host'/name).read_text(),(family,name))
        self.assertEqual(families-set(modules),set(tests))
        for family,files in tests.items():
            for name in files:
                text=(ROOT/'tests/host'/name).read_text()
                self.assertIn('fx-d3dsav round 5',text,name)
                if family!='s3savage':
                    self.assertIn('window_model_case(',text,name)
                    self.assertIn('window_model_request(',text,name)
                    self.assertIn('window_model_lease(',text,name)
                for table,presents,_ in tables(ROOT/'tests/host'/name):
                    self.assertEqual(presents,kernel[family][1],(name,table))
        header=(ROOT/'tests/host/mesa_window_refusal.h').read_text()
        self.assertIn('static void window_model_accepted(',header)
        self.assertIn('drm_present_window(window_model.service',header)
        # fx-d3dsav round 6: opengl32's gl_caps_window (WineD3D's windowed
        # caps) reads the Mesa adapter's cm_driver.window_present (13th field,
        # sdk/mesa/driver.h); round 24: every adapter says 1.
        adapters={'savage':'s3savage','mga':'matrox','i810':'i810','sis':'sis','unichrome':'unichrome','r128':'rage128',
                  'radeon':'radeon2d','tdfx':'tdfx','mach64':'mach64','nouveau':'nv2d',
                  'i915':'linuxdrm'}   # fx-i915: classic i915 over the layer's adapter
        mesa={}
        for folder in sorted((ROOT/'sdk/mesa/drivers').iterdir()):
            text=re.sub(r'/\*.*?\*/|//[^\n]*','',(folder/(folder.name+'.c')).read_text(),flags=re.S)
            m=re.search(r'const\s+struct\s+cm_driver\s+\w+\s*=\s*\{',text)
            parts,fields=initializer(text,m.end())
            value=fields.get('window_present') if 'window_present' in fields else (parts[12] if len(parts)>12 and not parts[12].startswith('.') else '0')
            mesa[folder.name]=value not in ('0','')
        self.assertEqual(set(mesa),set(adapters))
        self.assertEqual({a for a,w in mesa.items() if not w},set(),mesa)
        for name in ('mesa_wgl_test.c','mesa_window_refusal.h'):
            self.assertIn('w32_gl_caps_window',(ROOT/'tests/host'/name).read_text(),name)
        print(f'fx-gpuhist round 24: {len(kernel)} kernel DRM tables, every one with present_window, each family\'s window '
              'copy and WGL acceptance case exercised; every Mesa adapter reports window_present PASS')
    def build(self,source,flags=()):
        out=ROOT/'build/host/presenter';out.mkdir(parents=True,exist_ok=True)
        program=out/(Path(source).stem+('-bench' if '-O2' in flags else '')+('-vbe' if '-DFLIP_VBE_FIXTURE' in flags else ''))
        env=dict(os.environ,ASAN_OPTIONS='detect_leaks=0',TMPDIR=str(out))
        subprocess.run(['clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror',
                        '-ffunction-sections','-fdata-sections','-Wl,--gc-sections',
                        '-I',str(ROOT/'src/kernel/include'),*flags,str(ROOT/source),
                        str(ROOT/'src/kernel/vm/vga_presenter.c'),str(ROOT/'src/kernel/vm/virtual_vga.c'),
                        '-o',str(program)],check=True,env=env)
        return program,env
    def test_conversion(self):
        program,env=self.build('tests/host/present_surface_test.c',['-fsanitize=address,undefined'])
        result=subprocess.run([program],check=True,capture_output=True,text=True,env=env)
        print(result.stdout,end='')
    def test_revocation(self):
        program,env=self.build('tests/host/display_present_test.c',['-fsanitize=address,undefined','-pthread'])
        result=subprocess.run([program],capture_output=True,text=True,env=env)
        self.assertEqual(result.returncode,0,result.stdout+result.stderr)
        print(result.stdout,end='')
    def test_mode_transactions(self):
        program,env=self.build('tests/host/display_present_modes_test.c',[
            '-fsanitize=address,undefined',str(ROOT/'src/kernel/core/display_present.c')])
        result=subprocess.run([program],capture_output=True,text=True,env=env)
        self.assertEqual(result.returncode,0,result.stdout+result.stderr)
        print(result.stdout,end='')
    def test_retained_dos_session(self):
        program,env=self.build('tests/host/display_session_test.c',['-fsanitize=address,undefined'])
        result=subprocess.run([program],capture_output=True,text=True,env=env)
        self.assertEqual(result.returncode,0,result.stdout+result.stderr)
        print(result.stdout,end='')
    def test_retained_dos_fullscreen_lease(self):
        program,env=self.build('tests/host/display_session_lease_test.c',[
            '-fsanitize=address,undefined','-Wl,--wrap=display_present_session_end',str(ROOT/'src/kernel/core/display_present.c')])
        result=subprocess.run([program],capture_output=True,text=True,env=env)
        self.assertEqual(result.returncode,0,result.stdout+result.stderr)
        print(result.stdout,end='')
    def test_fullscreen_lifecycle_families(self):
        import resource
        from tests.host.fullscreen_models import MODELS,build_model
        from tests.host.win32.user32.test_user32 import build_fixture as build_user
        from tests.host.desktop.test_v3 import build_fixture as build_desktop
        families=fslife_families()
        self.assertEqual(set(families),set(MODELS))
        selected=os.environ.get(FSLIFE_FAMILIES_ENV)
        if selected:
            wanted=[name for name in selected.split(',') if name]
            self.assertEqual(sorted(set(wanted)-set(families)),[],'unknown family in '+FSLIFE_FAMILIES_ENV)
            families=[name for name in families if name in wanted]
        # Each library contains the normal family's actual model and driver
        # objects, with only its privileged transport supplied by the fixture.
        program,env=self.build('tests/host/fullscreen_lifecycle_test.c',[
            '-fsanitize=address,undefined',str(ROOT/'src/kernel/core/display_present.c'),'-ldl'])
        env['ASAN_OPTIONS']=os.environ.get('ASAN_OPTIONS','')
        out=ROOT/'build/host/presenter/fslife';out.mkdir(parents=True,exist_ok=True)
        (ROOT/'build/host/win32/user32').mkdir(parents=True,exist_ok=True)
        user=build_user(out/'user',gl=True)
        desktop=build_desktop(out/'desktop',env)
        def no_core(): resource.setrlimit(resource.RLIMIT_CORE,(0,0))
        for family in families:
            with self.subTest(family=family):
                library=build_model(family,out/'models')
                run_env=dict(env,CIUKI_FSLIFE_MODEL=str(library),CIUKI_FSLIFE_FAMILY=family)
                for name,binary,args,markers in (
                    ('kernel',program,[family,str(library)],('PASS fx-fslife actual family='+family,)),
                    ('user',user,[],('PASS fx-fslife GL dialog:', 'PASS fx-fslife DirectDraw installer model:',
                        'PASS fx-alttab DirectDraw (StarCraft, Worms):','PASS fx-alttab GL (Quake III)',
                        'PASS fx-fslife actual client family='+family)),
                    ('desktop',desktop,['--fslife-only'],('PASS fx-fslife desktop:',
                        'PASS fx-fslife actual client family='+family)),
                ):
                    current=dict(run_env)
                    if name=='user':current['ASAN_OPTIONS']+=':detect_stack_use_after_return=0'
                    # fx-vialand decision 12: 300 s per binary (sis315 exceeded 120 s under load on both sides).
                    result=subprocess.run([str(binary),*args],capture_output=True,text=True,env=current,timeout=300)
                    (out/(family+'-'+name+'.log')).write_text(result.stdout+result.stderr)
                    self.assertEqual(result.returncode,0,result.stdout+result.stderr)
                    for marker in markers:self.assertIn(marker,result.stdout)
                # Rejected names cannot acquire an invented model.
                wrong=subprocess.run([program,'unregistered',str(library)],capture_output=True,text=True,env=env,
                    preexec_fn=no_core,timeout=30)
                self.assertNotEqual(wrong.returncode,0)
                corrupt=subprocess.run([program,family,str(library)],capture_output=True,text=True,
                    env=dict(env,CIUKI_FSLIFE_CORRUPT_FRAME='1'),preexec_fn=no_core,timeout=120)
                self.assertNotEqual(corrupt.returncode,0)
                self.assertIn('have==expected',corrupt.stdout+corrupt.stderr)
                print(f'PASS fx-fslife actual family={family}: common kernel + USER/DD/WGL + desktop, shared model VRAM/callbacks',flush=True)

    def test_fullscreen_console_startup(self):
        from tests.host.test_fullscreen_startup import FullscreenStartupTests
        FullscreenStartupTests.setUpClass()
        FullscreenStartupTests('test_bounded_console_startup_and_injected_regression').test_bounded_console_startup_and_injected_regression()

    def test_copy_frames(self):
        # fx-swpresent: production frame() through production fbdev/swdib;
        # pixels against cvp_surface_blit, damage, per-frame lock/read bounds.
        program,env=self.build('tests/host/display_present_frames_test.c',['-fsanitize=address,undefined'])
        result=subprocess.run([program],capture_output=True,text=True,env=env)
        self.assertEqual(result.returncode,0,result.stdout+result.stderr)
        self.assertIn('PASS fx-hlplay page flip (engine)',result.stdout)
        # fx-hlmenu4 round 2: the lease's pointer during the accelerator's start.
        self.assertIn('PASS fx-hlmenu4 round 2 queued start',result.stdout)
        # fx-q3scanout: a GL swap to the scanout queued inside the 3D claim.
        self.assertIn('PASS fx-q3scanout lease pointer: a swap to the scanout queued inside the claim',result.stdout)
        self.assertIn('PASS fx-hlaccel flip uploads: qualified WC, bounded damage, engine fallback only before writes, failed idle never replayed',result.stdout)
        # fx-scperf: the 8-bpp INDEX8 lease goes direct (no conversion).
        self.assertIn('PASS fx-scperf 640x480x8 INDEX8 lease',result.stdout)
        # fx-scperf round 2: the lease's frame cadence record.
        self.assertIn('PASS fx-scperf present-cadence record',result.stdout)
        # fx-wormsmatch round 2: PALETTE tells DirectDraw whether a frame must follow.
        self.assertIn('PASS fx-wormsmatch PALETTE answer: W32_DISPLAY_PALETTE_SHOWN on the indexed scanout',result.stdout)
        # fx-wormsflick: palette and frame in the same turn, at the lease CRTC's retrace.
        self.assertIn('PASS fx-wormsflick palette with its frame:',result.stdout)
        self.assertIn('TRACE fx-wormsflick fade of 60 steps: 60 frames on 60 consecutive retraces (longest interval 17 ms',result.stdout)
        # fx-wormsflick round 2: the Codex review's four findings.
        self.assertIn('PASS fx-wormsflick round 2 loader against the lease:',result.stdout)
        self.assertIn('PASS fx-wormsflick round 2 frame admission:',result.stdout)
        self.assertIn('PASS fx-wormsflick round 2 failed loads:',result.stdout)
        self.assertIn('PASS fx-wormsflick round 2 checked retrace:',result.stdout)
        self.assertIn('[display] present-palette-sync at=periodic timeouts=1 crtc_off=1 backoff=1 load_err=0',result.stdout)
        self.assertIn('PASS fx-deskaccel refresh query',result.stdout)
        self.assertIn('PASS fx-deskmotion2 markers',result.stdout)
        # fx-gamecursor2: the kernel's software pointer over a lease.
        for name in ('software pointer:','indexed lease:','software pointer with page flips (engine)'):
            self.assertIn('PASS fx-gamecursor2 '+name,result.stdout)
        # fx-glqual: the pointer under a parked Mesa claim (upd12p errors=582).
        self.assertIn('PASS fx-glqual lease pointer under a parked 3D claim:',result.stdout)
        # fx-hlcursor: hardware share and final pointer in the lease record,
        # the pointer through a parked 3D claim.
        self.assertIn('PASS fx-hlcursor lease pointer:',result.stdout)
        # fx-hltrain: the hardware cursor takes over a pointer set before the accelerator was ready.
        self.assertIn('PASS fx-hltrain lease pointer:',result.stdout)
        self.assertIn('PASS fx-hltrain round 2 hardware cursor:',result.stdout)
        self.assertIn('PASS fx-hlmenu4 promotion:',result.stdout)
        # fx-legacydrm round 6 (R5-6): captures and the pointer follow a DRI1 module's flipped plane.
        self.assertIn('PASS fx-legacydrm round 6 (R5-6) module page flip:',result.stdout)
        for source in ('crtc','retrace','edid-range','assumed'):
            self.assertIn('PASS fx-hlplay flip refresh (engine): source='+source,result.stdout)
        print(result.stdout,end='')
    def test_flip_vbe(self):
        # fx-hlplay round 4: the page flip without an accelerator (second page
        # through fbdev's WC alias, display start by VESAAdjustFrame/4F07h).
        program,env=self.build('tests/host/display_present_frames_test.c',['-fsanitize=address,undefined','-DFLIP_VBE_FIXTURE'])
        result=subprocess.run([program],capture_output=True,text=True,env=env)
        self.assertEqual(result.returncode,0,result.stdout+result.stderr)
        self.assertIn('PASS fx-hlplay page flip (vbe)',result.stdout)
        self.assertIn('PASS fx-scperf native-driver 8-bpp lease',result.stdout)
        self.assertIn('PASS fx-gamecursor2 software pointer with page flips (vbe)',result.stdout)
        for source in ('crtc','retrace','edid-range','assumed'):
            self.assertIn('PASS fx-hlplay flip refresh (vbe): source='+source,result.stdout)
        print(result.stdout,end='')
    def test_panic_scanout_order(self):
        # fx-hlplay round 5: every panic (panic, panic_frame, df_handler) goes
        # through console_reclaim, whose first act shows row 0 again; the
        # fatal screen mirrors itself into a VBE flip's second page once it
        # is drawn; every family that flips by register has the panic reset.
        console=(ROOT/'src/kernel/core/console.c').read_text()
        body=console.split('void console_reclaim(void)\n{\n',1)[1]
        self.assertTrue(body.startswith('    if (fbdev_panic_scanout_home) fbdev_panic_scanout_home();\n'))
        output=(ROOT/'src/kernel/core/output.c').read_text()
        for entry in ('void panic(const char *fmt, ...)','void panic_frame(struct trap_frame *tf, const char *why)',
                      'void df_handler(void)'):
            part=output.split(entry,1)[1].split('\n}\n',1)[0]
            self.assertLess(part.index('console_reclaim();'),part.index('fatal_screen(&report);'))
        fatal=(ROOT/'src/kernel/core/fatal.c').read_text().split('void fatal_screen(const struct fatal_report *r)',1)[1]
        self.assertLess(fatal.index('console_write(text, n);'),fatal.index('fbdev_panic_mirror();'))
        self.assertLess(fatal.index('fbdev_panic_mirror();'),fatal.index('restart_after'))
        import re
        flips=0
        for path in (ROOT/'src/kernel/drivers/video').rglob('*.c'):
            text=path.read_text(errors='replace')
            # accel_ops.flip is a function: a numeric value is a verifier
            # config word (fx-legacydrm round 5 config.flip = 1), not a flip.
            for m in re.finditer(r'\.flip\s*=\s*([A-Za-z_]\w*)',text):
                flips+=1
                # Designated initializers may put panic_home before flip.
                # Check the containing ops initializer, not field order.
                start=text.rfind('{',0,m.start())
                end=text.find('}',m.end())
                window=text[start:end]
                self.assertRegex(window,r'\.panic_home\s*=\s*\w+',f'{path}: accel_ops.flip without panic_home')
        self.assertGreaterEqual(flips,1)
    def test_ssh_capture_bands(self):
        # fx-ota ssh review A: display_capture_system at 16/32/8 bpp inside
        # exact band and user buffers under ASan (overran at 16 bpp before).
        program,env=self.build('tests/host/display_capture_system_test.c',['-fsanitize=address,undefined'])
        result=subprocess.run([program],capture_output=True,text=True,env=env)
        self.assertEqual(result.returncode,0,result.stdout+result.stderr)
        self.assertIn('fx-ota ssh capture:',result.stdout)
        self.assertIn('fx-q3stab capture:',result.stdout)
        self.assertIn('fx-areafix capture:',result.stdout)
        self.assertIn('fx-gamesquit DOS full-screen capture:',result.stdout)
        self.assertIn('fx-gamesquit round 4 DOS capture:',result.stdout)
        print(result.stdout,end='')
    def test_copy_frame_cost(self):
        program,env=self.build('tests/host/display_present_frames_test.c',['-O2'])
        result=subprocess.run([program,'--bench'],check=True,capture_output=True,text=True,env=env)
        (ROOT/'build/codex').mkdir(parents=True,exist_ok=True)
        (ROOT/'build/codex/fx-swpresent-costs.txt').write_text(result.stdout)
        print(result.stdout,end='')
    def test_cost(self):
        program,env=self.build('tests/host/present_surface_test.c',['-O2','-mno-sse','-mno-sse2','-mno-mmx','-fno-vectorize','-fno-slp-vectorize'])
        result=subprocess.run([program,'--bench'],check=True,capture_output=True,text=True,env=env)
        (ROOT/'build/codex').mkdir(parents=True,exist_ok=True)
        (ROOT/'build/codex/f5-08-costs.txt').write_text(result.stdout)
        print(result.stdout,end='')
    def test_shared_header(self):
        for name in ('present.h','present_abi.h'):
            self.assertEqual((ROOT/'src/kernel/include/ciuki'/name).read_bytes(),
                             (ROOT/'sdk/sysroot-overlay/include/ciuki'/name).read_bytes())
if __name__=='__main__':unittest.main()
