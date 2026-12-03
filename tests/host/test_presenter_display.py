"""F5-08 production conversion, lease revocation and -O2 host costs; no VM."""
from pathlib import Path
import os
import subprocess
import unittest
ROOT=Path(__file__).resolve().parents[2]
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
        print(result.stdout,end='')
    def test_window_present_families(self):
        # fx-d3dsav round 5 (lead decision 2026-11-23 02:20 item 1): the
        # kernel refuses a window drawable's OPEN on a family whose DRM driver
        # has no present_window (drm.c drm_window_open_refused). Every kernel
        # drm_driver table is read here: only Savage's presents windows, every
        # family's WGL host test runs the windowed case against that rule, and
        # the WGL tests' mirrored tables agree with the kernel's.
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
        def tables(path):
            text=re.sub(r'/\*.*?\*/|//[^\n]*','',path.read_text(),flags=re.S)
            for m in re.finditer(r'const\s+struct\s+drm_driver\s+(\w+)\s*=\s*\{',text):
                depth,end=1,m.end()
                while depth:
                    depth+={'{':1,'}':-1}.get(text[end],0); end+=1
                parts,depth,cur=[],0,''
                for ch in text[m.end():end-1]:
                    depth+={'(':1,'{':1,'[':1,')':-1,'}':-1,']':-1}.get(ch,0)
                    if ch==',' and not depth: parts.append(cur.strip()); cur=''
                    else: cur+=ch
                if cur.strip(): parts.append(cur.strip())
                fields={p[1:].split('=',1)[0].strip():p.split('=',1)[1].strip() for p in parts if p.startswith('.')}
                if fields and not set(fields)<=members: continue
                value=fields.get('present_window') if fields else (parts[8] if len(parts)>8 else None)
                yield m.group(1),value not in (None,'NULL','0')
        kernel={}
        for path in sorted((ROOT/'src/kernel/drivers/video').rglob('*.c')):
            for name,presents in tables(path):
                kernel[path.relative_to(ROOT).parts[4]]=(name,presents)
        self.assertEqual({k for k,(_,p) in kernel.items() if p},{'s3savage'},kernel)
        tests={'i810':['mesa_i810_wgl_test.c'],'mach64':['mesa_mach64_wgl_test.c'],'matrox':['mesa_mga_wgl_test.c'],
               'nv2d':['mesa_nouveau_wgl_test.c','mesa_nouveau_wgl_kernel_test.c'],'radeon2d':['mesa_radeon_wgl_test.c'],
               'rage128':['mesa_r128_wgl_test.c'],'s3savage':['mesa_wgl_test.c'],'sis':['mesa_sis_wgl_test.c'],
               'tdfx':['mesa_tdfx_wgl_test.c'],'unichrome':['mesa_unichrome_wgl_test.c'],
               # fx-gpuplat round 2: the shared layer's CiukiOS adapter
               # (linuxdrm/adapter.c linuxdrm_ciuki_driver) serves every Linux
               # module; fx-i915's WGL kernel test drives it, windowed case included.
               'linuxdrm':['mesa_i915_wgl_kernel_test.c']}
        self.assertEqual(set(kernel),set(tests))
        for family,files in tests.items():
            for name in files:
                source=ROOT/'tests/host'/name
                text=source.read_text()
                self.assertIn('fx-d3dsav round 5',text,name)
                if family!='s3savage': self.assertIn('window_model_case(',text,name)
                for table,presents in tables(source):
                    self.assertEqual(presents,kernel[family][1],(name,table))
        # fx-d3dsav round 6: opengl32's gl_caps_window (WineD3D's windowed
        # caps) reads the Mesa adapter's cm_driver.window_present (13th field,
        # sdk/mesa/driver.h); it must name exactly the kernel families that
        # present windows.
        adapters={'savage':'s3savage','mga':'matrox','i810':'i810','sis':'sis','unichrome':'unichrome','r128':'rage128',
                  'radeon':'radeon2d','tdfx':'tdfx','mach64':'mach64','nouveau':'nv2d',
                  'i915':'linuxdrm'}   # fx-i915: classic i915 over the layer's adapter
        mesa={}
        for folder in sorted((ROOT/'sdk/mesa/drivers').iterdir()):
            text=re.sub(r'/\*.*?\*/|//[^\n]*','',(folder/(folder.name+'.c')).read_text(),flags=re.S)
            m=re.search(r'const\s+struct\s+cm_driver\s+\w+\s*=\s*\{([^;]*)\};',text)
            fields=[f.strip() for f in m.group(1).split(',')]
            named={f[1:].split('=',1)[0].strip():f.split('=',1)[1].strip() for f in fields if f.startswith('.')}
            if named:   # designated (fx-i915's cm_i915_driver): the member by name
                mesa[folder.name]=named.get('window_present','0') not in ('0','','NULL')
            else:
                mesa[folder.name]=len(fields)>12 and fields[12] not in ('0','')
        self.assertEqual(set(mesa),set(adapters))
        self.assertEqual({adapters[a] for a,w in mesa.items() if w},{k for k,(_,p) in kernel.items() if p},mesa)
        for name in ('mesa_wgl_test.c','mesa_window_refusal.h'):
            self.assertIn('w32_gl_caps_window',(ROOT/'tests/host'/name).read_text(),name)
        print('fx-d3dsav round 5: kernel DRM tables with present_window: s3savage only; '
              f'{len(kernel)} families, each with its windowed WGL case; round 6: Mesa adapters with window_present '
              'the same family (gl_caps_window) PASS')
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
    def test_copy_frames(self):
        # fx-swpresent: production frame() through production fbdev/swdib;
        # pixels against cvp_surface_blit, damage, per-frame lock/read bounds.
        program,env=self.build('tests/host/display_present_frames_test.c',['-fsanitize=address,undefined'])
        result=subprocess.run([program],capture_output=True,text=True,env=env)
        self.assertEqual(result.returncode,0,result.stdout+result.stderr)
        self.assertIn('PASS fx-hlplay page flip (engine)',result.stdout)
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
