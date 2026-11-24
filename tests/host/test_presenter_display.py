"""F5-08 production conversion, lease revocation and -O2 host costs; no VM."""
from pathlib import Path
import os
import subprocess
import unittest
ROOT=Path(__file__).resolve().parents[2]
class PresenterTests(unittest.TestCase):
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
        print(result.stdout,end='')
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
        # fx-scperf: the 8-bpp INDEX8 lease goes direct (no conversion).
        self.assertIn('PASS fx-scperf 640x480x8 INDEX8 lease',result.stdout)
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
            for m in re.finditer(r'\.flip\s*=\s*(\w+)',text):
                flips+=1
                window=text[m.start():m.start()+400]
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
