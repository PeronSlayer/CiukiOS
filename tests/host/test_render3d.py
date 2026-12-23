"""F7 universal driver service and shared-owner transport. Sequential, no image.

UBSan default, matching display family suites. CIUKI_DISPLAY_ASAN=1 adds ASan
with default leak detection. No sanitizer option is disabled by this runner.
"""
from pathlib import Path
import ast
import os
import re
import subprocess
import runpy
import struct
import tempfile
import unittest
ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / 'build/host/render3d'
VIDEO = ROOT / 'src/kernel/drivers/video'

class RenderTests(unittest.TestCase):
    def test_qualification_deadlines(self):
        self.build_run('qualification-deadlines', ['tests/host/render3d_qualify_test.c'])

    def test_probe_cost_model(self):
        # Actual compiler-helper traffic replaces the former 1400-cycle
        # estimate, which never accounted for the i386 64-step divide loop.
        subprocess.run(['python3', '-B', str(ROOT/'tests/host/test_savage_cost.py')], check=True)

    def test_q3fps_fifo_bulk(self):
        # Production stores/credit and verifier invariants. Synthetic input
        # is labelled explicitly; timing has no platform-dependent gate.
        subprocess.run(['python3', '-B', str(ROOT/'tests/host/q3fps_bench.py'),
                        '--sanitize', '--loops', '2'], check=True)

    def test_probe_cost_record_bounds(self):
        # Exercise the production format strings with the widest counters,
        # independent of the clock/work fixture's ordinary zero fields.
        source=(VIDEO/'s3savage/savage3d_owner.c').read_text()
        formats=re.findall(r'klog\("(\[3d\] probe cost[^"\n]+)"',source)
        self.assertEqual(len(formats),4)
        for fmt in formats:
            expanded=fmt.replace('%s','fullsize_prepare').replace('%llu',str(2**64-1)).replace('%u',str(2**32-1))
            self.assertNotIn('%',expanded)
            self.assertLessEqual(len(expanded),254,expanded)
            print(f'{fmt.split("=")[0]} maximum payload={len(expanded)} PASS')
        fields=' '.join(formats)
        for key in ('elapsed_us','scalar_us','upload_us','engine_us','read_us','compare_us',
                    'yields','yield_us','ref','slices','max_slice_us'):
            self.assertEqual(fields.count(' '+key+'='),1,key)
        costs=re.findall(r'klog\("(\[3d\] mesa cost[^"\n]+)"',source)
        self.assertEqual(len(costs),1)
        expanded=costs[0].replace('%llu',str(2**64-1))
        self.assertNotIn('%',expanded)
        self.assertLessEqual(len(expanded),254,expanded)
        print(f'Mesa runtime cost maximum payload={len(expanded)} PASS')

    def test_submission_cost_model(self):
        # Explicit assumptions, not a host timing extrapolation to silicon.
        # 1 GHz Pentium III, 120 cycles/UC word, 250/status observation,
        # 100 MiB/s readback, 256 triangles/batch. The 3000/4600 lists
        # match the existing single/two-pass Quake-like GL replay workloads.
        mhz = 1000
        self.assertEqual(256*28,7168)
        self.assertLess(28820,65536)
        for triangles in (1024,3000,4600):
            batches=(triangles+255)//256
            # Draw: 17 state, write-mask setup/restore, bitmap restore and events.
            small_words,events=18*2+18*2+5,38
            # Final color-to-linear copy, write mask and complete state restore.
            present_words=9+2+18*2+5+21*2
            words=triangles*28+batches*(small_words+events*2)+present_words
            observations=(triangles*28+7)//8+batches*events*2+19*2
            submit_us=(words*120+observations*250)/mhz
            for w,h in ((640,480),(800,600),(1024,768)):
                # Round 1 read color/D16 back after every geometry job and
                # the linear copy at present. f7-15 review: GPU-resident
                # targets read only sampled guards (16 words per guard page,
                # color/depth/linear/2 textures) on the COPY job and the full
                # guard pages of the native scanout source.
                old_bytes=(batches*6+8)*w*h
                read_bytes=5*2*16*4+2*4096
                self.assertLess(read_bytes*100,w*h*4) # under 1% of one colour attachment
                read_ms=read_bytes/(100*1024*1024)*1000
                print(f'PIII MODEL {w}x{h}: {triangles} triangles/{batches} batches, '
                      f'{words} UC words/frame, submission={submit_us/1000:.3f} ms, '
                      f'readback={read_bytes} bytes/{read_ms:.3f} ms (round 1: {old_bytes} bytes/'
                      f'{old_bytes/(100*1024*1024)*1000:.3f} ms) at assumed 100 MiB/s; '
                      'excludes initial uploads/clear, FIFO stalls, scalar fallback, raster latency and scanout')

    def build_run(self, name, sources, args=(), flags=()):
        OUT.mkdir(parents=True, exist_ok=True)
        sanitizer = 'address,undefined' if os.environ.get('CIUKI_DISPLAY_ASAN') else 'undefined'
        command = ['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                 '-fsanitize='+sanitizer, '-fno-sanitize-recover=undefined',
                 '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections',
                 '-I', str(ROOT/'src/kernel/include'), '-I', str(ROOT/'tests/host'), '-I', str(OUT)]
        if any('savage2d_fixture.inc' in (ROOT/p).read_text() or
               'savage3d_backend_fixture.inc' in (ROOT/p).read_text() for p in sources if str(p).endswith('.c')):
            sources=list(sources)+[str(p.relative_to(ROOT)) for p in runpy.run_path(str(ROOT/'tests/host/test_savage_owner.py'))['sources']()]
        elif any(Path(p).name=='savage3d_owner.c' or 'savage3d_owner.c' in (ROOT/p).read_text() for p in sources if str(p).endswith('.c')):
            sources=list(sources)+['src/kernel/drivers/video/xddx/dri1.c']
        binary = OUT/name
        subprocess.run(command+list(flags)+[str(ROOT/p) for p in sources]+['-lm','-o',str(binary)],check=True)
        subprocess.run([str(binary),*args],check=True)

    def test_service(self):
        self.build_run('test', ['tests/host/render3d_test.c',
            'src/kernel/drivers/video/render3d.c', 'src/kernel/drivers/video/render3d_scalar.c',
            'src/kernel/drivers/video/s3savage/savage3d.c'])

    def test_reset_retirement(self):
        self.build_run('reset-retirement', ['tests/host/render3d_reset_retire_test.c',
            'src/kernel/drivers/video/render3d.c', 'src/kernel/drivers/video/render3d_scalar.c'])

    def test_reset_request_epoch(self):
        self.build_run('reset-request-epoch', ['tests/host/render3d_completion_test.c',
            'src/kernel/drivers/video/drm/drm.c',
            'src/kernel/drivers/video/render3d.c', 'src/kernel/drivers/video/render3d_scalar.c',
            'src/kernel/drivers/video/render3d_transport.c'])

    def test_worker(self):
        self.build_run('worker', ['tests/host/render3d_worker_test.c',
            'tests/host/render3d_no_drm_lease.c','src/kernel/drivers/video/drm/drm.c',
            'src/kernel/drivers/video/render3d.c','src/kernel/drivers/video/render3d_scalar.c',
            'src/kernel/drivers/video/render3d_transport.c'])
        subprocess.run([str(OUT/'worker'),'budget'],check=True)

    def test_admission_atomic_context(self):
        # fx-hlpanic (upd12r T23 boot 73): the production QUERY paths, the
        # production native hook and the production sync.c checks; the
        # owner's admission answer takes the presenter kmutex, as both
        # owners do. 710c8242e stopped here with "sync: blocking operation
        # outside thread context" in all three scenarios.
        self.build_run('admission_atomic', ['tests/host/render3d_atomic_test.c',
            'tests/host/render3d_atomic_sync.c','tests/host/render3d_no_drm_lease.c',
            'src/kernel/drivers/video/drm/drm.c','src/kernel/drivers/video/render3d.c',
            'src/kernel/drivers/video/render3d_scalar.c','src/kernel/drivers/video/render3d_transport.c'])

    def test_worker_scheduling(self):
        self.build_run('scheduling', ['tests/host/render3d_scheduling_test.c',
            'tests/host/render3d_no_drm_lease.c','src/kernel/drivers/video/drm/drm.c',
            'sdk/win32/gdi32/render3d.c','sdk/win32/services/bytes.c',
            'src/kernel/drivers/video/render3d.c','src/kernel/drivers/video/render3d_scalar.c',
            'src/kernel/drivers/video/render3d_transport.c'],
            flags=['-DW32_HOST_MODEL','-I',str(ROOT/'sdk/win32/include')])

    def test_abi_uv_shape(self):
        # Same-byte-size reshape: independent row/component/stride expectations
        # must fail while the enclosing size and every offset still agree.
        expressions=runpy.run_path(str(ROOT/'scripts/test/abi_layout_dump.py'))['expressions']
        header=(ROOT/'src/kernel/include/ciuki/abi.h').read_text()
        keys=['sizeof.ciuki_r3d_draw','offsetof.ciuki_r3d_draw.uv1',
              'offsetof.ciuki_r3d_draw.vertices','rows.ciuki_r3d_draw.uv1',
              'components.ciuki_r3d_draw.uv1','strideof.ciuki_r3d_draw.uv1']
        expected=(28820,1124,7268,768,2,8)
        flags=runpy.run_path(str(ROOT/'scripts/build_kernel.py'))['CFLAGS']
        OUT.mkdir(parents=True,exist_ok=True)
        with tempfile.TemporaryDirectory(dir=OUT) as tmp:
            folder=Path(tmp)
            for shape in ('[768][2]','[384][4]'):
                changed=header.replace('uv1[768][2]','uv1'+shape)
                found=expressions(changed)
                self.assertTrue(set(keys)<=found.keys())
                (folder/'abi.h').write_text(changed)
                (folder/'shape.c').write_text('#include "abi.h"\n'
                    '__attribute__((used,section(".shape"))) const uint32_t shape[] = {'+
                    ','.join(found[k] for k in keys)+'};\n')
                subprocess.run(['clang',*flags,'-I',str(ROOT/'src/kernel/include'),
                    '-c',str(folder/'shape.c'),'-o',str(folder/'shape.o')],check=True)
                subprocess.run(['llvm-objcopy','--dump-section',f'.shape={folder}/shape.bin',str(folder/'shape.o')],check=True)
                actual=struct.unpack('<6I',(folder/'shape.bin').read_bytes())
                self.assertEqual(actual[:3],expected[:3])
                if shape=='[768][2]': self.assertEqual(actual,expected)
                else:
                    self.assertEqual(actual[3:],(384,4,16))
                    self.assertNotEqual(actual[3:],expected[3:])
        print('PASS i686 UV oracle: 768 rows/2 components/8-byte stride; same-size 384x4 mutation rejected')

    def test_encoder_capabilities(self):
        self.build_run('encoder', ['tests/host/render3d_encoder_test.c'])

    def test_scalar_recovery(self):
        self.build_run('scalar_recovery', ['tests/host/render3d_scalar_test.c'])

    def test_sampled_scalar(self):
        self.build_run('scalar_sample', ['tests/host/render3d_scalar_sample_test.c',
            'src/kernel/drivers/video/render3d_scalar.c'])

    def test_shared_transport(self):
        OUT.mkdir(parents=True, exist_ok=True)
        source=(ROOT/'tests/host/savage2d_test.c').read_text()
        signature='\nint main(void)\n'
        self.assertEqual(source.count(signature),1)
        (OUT/'savage2d_fixture.inc').write_text(source.replace(signature,'\nint frozen_2d_main(void)\n'))
        self.build_run('transport',['tests/host/savage3d_transport_test.c','src/kernel/lib/fmt.c'])

    def test_backend(self):
        OUT.mkdir(parents=True, exist_ok=True)
        source=(ROOT/'tests/host/savage2d_test.c').read_text()
        (OUT/'savage2d_fixture.inc').write_text(source.replace('\nint main(void)\n','\nint frozen_2d_main(void)\n'))
        self.build_run('backend',['tests/host/savage3d_backend_test.c','src/kernel/lib/fmt.c',
            'sdk/libgl/software/renderer.c',
            'src/kernel/drivers/video/render3d.c','src/kernel/drivers/video/render3d_scalar.c',
            'src/kernel/drivers/video/render3d_native.c',
            'src/kernel/drivers/video/s3savage/savage3d.c'])

        subprocess.run([str(OUT/'backend'),'gate-policy'],check=True)

    def test_u13anim_recovery_timing(self):
        """Current connected owner/MMIO recovery, with separate fault bounds."""
        OUT.mkdir(parents=True, exist_ok=True)
        source=(ROOT/'tests/host/savage2d_test.c').read_text()
        (OUT/'savage2d_fixture.inc').write_text(source.replace('\nint main(void)\n','\nint frozen_2d_main(void)\n'))
        self.build_run('backend-recovery',['tests/host/savage3d_backend_test.c','src/kernel/lib/fmt.c',
            'sdk/libgl/software/renderer.c',
            'src/kernel/drivers/video/render3d.c','src/kernel/drivers/video/render3d_scalar.c',
            'src/kernel/drivers/video/render3d_native.c',
            'src/kernel/drivers/video/s3savage/savage3d.c'],args=['u13anim-recovery'])

    def test_q3_savage(self):
        # fx-q3-savage (T23 982b2c54): Mesa's heap texture limit, hardware
        # scissor and clip-box clears against the scalar path, and the 640x480
        # colour + D24S8 transfers sliced instead of failing the context.
        OUT.mkdir(parents=True, exist_ok=True)
        source=(ROOT/'tests/host/savage2d_test.c').read_text()
        (OUT/'savage2d_fixture.inc').write_text(source.replace('\nint main(void)\n','\nint frozen_2d_main(void)\n'))
        self.build_run('backend-q3',['tests/host/savage3d_backend_test.c','src/kernel/lib/fmt.c',
            'sdk/libgl/software/renderer.c',
            'src/kernel/drivers/video/render3d.c','src/kernel/drivers/video/render3d_scalar.c',
            'src/kernel/drivers/video/render3d_native.c',
            'src/kernel/drivers/video/s3savage/savage3d.c'],args=['q3'])

    def test_connected_fault_recovery(self):
        OUT.mkdir(parents=True,exist_ok=True)
        source=(ROOT/'tests/host/savage2d_test.c').read_text()
        # The mapping boundary returns the fixture's existing framebuffer;
        # the mode stop, registry transition and commit remain production.
        fbsource=(ROOT/'tests/host/fbdev_test.c').read_text()
        fbsource=fbsource.replace('(void)p; (void)capacity; (void)phys; (void)bytes; return 0;',
                                 '(void)p; (void)capacity; (void)phys; CHECK(bytes==fbdev_get()->size); return p;')
        (OUT/'u13_fbdev_fixture.inc').write_text(fbsource)
        source=source.replace('#include "fbdev_test.c"','#include "u13_fbdev_fixture.inc"')
        source=source.replace('CHECK(marker_thread_running && !probing && !locks);',
                              'CHECK((marker_thread_running || connected_mode_transition || u13_probe_running()) && !probing && !locks);')
        (OUT/'savage2d_fixture.inc').write_text(source.replace('\nint main(void)\n','\nint frozen_2d_main(void)\n'))
        transport=(ROOT/'src/kernel/core/render3d_transport.c').read_text()
        first=transport.index('static int service_open(void)')
        last=transport.index('/* ---- fx-kmod K2:',first)
        # fx-upd13d: the production service can also park a kept DRM client.
        # Extract its result constant with the code rather than duplicating it.
        parked=re.search(r'^#define SERVICE_PARKED .*$',transport,re.M).group(0)
        (OUT/'u13_service_open.inc').write_text(parked+'\n'+transport[first:last])
        self.build_run('connected',['tests/host/savage_connected_test.c','tests/host/savage_connected_owner.c',
            'src/kernel/drivers/video/s3savage/savage3d.c','src/kernel/drivers/video/s3savage/mesa_drm.c',
            'src/kernel/drivers/video/render3d.c','src/kernel/drivers/video/render3d_scalar.c',
            'src/kernel/drivers/video/drm/drm.c','src/kernel/lib/fmt.c'])

    def test_owner(self):
        OUT.mkdir(parents=True, exist_ok=True)
        # The marker deadline is checked through the real block-request scope
        # and its millisecond conversion (blkreq.c, host build).
        sanitizer = 'address,undefined' if os.environ.get('CIUKI_DISPLAY_ASAN') else 'undefined'
        blkreq = OUT/'owner_blkreq.o'
        subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-DFS_HOST',
                        '-D_POSIX_C_SOURCE=200809L', '-pthread', '-fsanitize='+sanitizer,
                        '-fno-sanitize-recover=undefined', '-ffunction-sections', '-fdata-sections',
                        '-I', str(ROOT/'src/kernel/include'), '-I', str(ROOT/'src/kernel/fs'),
                        '-c', str(ROOT/'src/kernel/fs/blkreq.c'), '-o', str(blkreq)], check=True)
        # Variants 21-23 replace the engine gates at link time to test the
        # owner's decisions after a qualified minimum; others call them.
        wraps = ['-Wl,--wrap='+n for n in ('savage3d_probe', 'savage3d_fullsize_probe',
                                           'savage3d_color565_probe', 'savage3d_depth24_probe')]
        # Run a real owner while its real fbdev pin is held, then switch to
        # the lease caller. Localize the second fixture's hardware namespace.
        bridge_objects=[]
        for i,source in enumerate(('tests/host/render3d_mode_bridge.c','tests/host/render3d_cds_bridge.c','src/kernel/core/display_present.c',
                                  'src/kernel/vm/vga_presenter.c','src/kernel/vm/virtual_vga.c','apps/desktop/protocol.c',
                                  'sdk/win32/user32/desktop.c')):
            obj=OUT/f'owner_mode_{i}.o'; bridge_objects.append(str(obj))
            subprocess.run(['clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror',
                '-fsanitize='+sanitizer,'-fno-sanitize-recover=undefined','-ffunction-sections','-fdata-sections',
                # Retain this fixture's instrumented globals: ASan COMDAT
                # signatures precede objcopy's hardware-namespace localization.
                *(['-fno-sanitize-address-globals-dead-stripping'] if 'address' in sanitizer else []),
                # Name the fixture before ASan creates its global/ODR group;
                # objcopy localization alone leaves a colliding COMDAT name.
                *['-D'+n+'=owner_mode_'+n for n in ('g_boot','g_current','g_ticks','g_cpu_tsc','g_tsc_per_ms')],
                *(['-Du32_wire=owner_mode_unused_wire'] if source=='sdk/win32/user32/desktop.c' else []),
                '-DW32_HOST_MODEL','-I',str(ROOT/'sdk/win32/include'),
                '-I',str(ROOT/'src/kernel/include'),'-c',str(ROOT/source),'-o',str(obj)],check=True)
        bridge=OUT/'owner_mode.o'
        subprocess.run(['ld','-r',*bridge_objects,'-o',str(bridge)],check=True)
        definitions=subprocess.run(['nm','--defined-only','--extern-only','-j',str(bridge)],
                                   check=True,capture_output=True,text=True).stdout.split()
        subprocess.run(['objcopy',*['--localize-symbol='+n for n in definitions if not n.startswith('owner_mode_')],str(bridge)],check=True)
        self.build_run('owner',['tests/host/savage3d_owner_test.c','tests/host/render3d_enumeration_test.c',
            'sdk/win32/gdi32/pixelformat.c','sdk/win32/gdi32/render3d.c','sdk/win32/services/bytes.c','src/kernel/lib/fmt.c',
            'src/kernel/drivers/video/attempt.c','src/kernel/drivers/video/render3d.c',
            'src/kernel/drivers/video/render3d_scalar.c','src/kernel/drivers/video/s3savage/savage3d.c',
            'src/kernel/drivers/video/s3savage/savage3d_owner.c',
            'src/kernel/drivers/video/drm/drm.c','src/kernel/drivers/video/s3savage/mesa_drm.c',str(blkreq),str(bridge)], args=['0'],
            flags=['-pthread','-DW32_HOST_MODEL','-I',str(ROOT/'sdk/win32/include'),*wraps])
        # perfgl expiries (31–36), slow UART (37–38,42), early qualification,
        # client waits, pacing, frozen clock and obsolete boot mode (39–44),
        # actual format enumeration (45–46) and CDS during a pinned probe (47).
        # Slow CPU/reference/compare >20 s, with hardware phase/total faults
        # after CPU credit (49–51), real CDS cancellation (52), and populated
        # wide cost counters (53) exercise the production callbacks. Variants
        # 54-56 cover a continuously runnable normal competitor and actual
        # upload/readback cancellation, followed by desktop requalification.
        # fx-t26: 57-58 a genuine hang in the first optional gate, the CR66
        # reset proving idle (minimum kept, re-validated after the 2D
        # recovery) or not (3D off for this boot only).
        # fx-t29: 59-60 the img29 full-size hang whose reset leaves 07c00000:
        # minimum kept, re-run after the 2D recovery (passing / failing).
        # fx-t30: 61 the img30 cached minimum whose first checkpoint yields
        # 86 ms to a loading game (qualified; the 50 ms bound is engine time).
        # fx-t34: 62 the img34 640x480 fullsize_prepare whose 30 yields at
        # P_IDLE took 511 ms (qualified; preparation is CPU work); 63 the
        # 528d22de 1024x768 minimum whose 38 yields took 515 ms (qualified);
        # 64 the 863c29ad minimum spent in yields: contention, deferred, qualified.
        # 65: the owner's 2026-11-10 default, oracles off (trusted targets).
        # fx-q3native: 72 the img55 Quake III DRM_OPEN during the lease's 2D
        # activation (client waits for the display pin, bounded timeout).
        # fx-agpport: 73 runs with both display3d.cfg switches off (no agpgart
        # call); 74 with agp=1 and present_overlap=1 (AGP heap); 75 with agp=1
        # and no bridge. fx-savageagp: 76 with an AGP attempt an earlier boot
        # left (fallback to agp=0, display3d.cfg rewritten).
        # fx-q3cpu round 6: 77 agp=0 with the shadow status page (driver
        # load, durable shadow attempt), 78 a shadow attempt an earlier boot
        # left (shadow=0 written), 79 shadow=0, 80 both fallbacks at once,
        # 81 an attempt left earlier in the same boot with the page on.
        # fx-q3cpu round 7: 82 both fallbacks after a DISPLAY3D change made
        # earlier in the boot (display3d.cfg read back, only their keys).
        # fx-anim3d round 2: 83 the desktop's animation client (lazy texture
        # heap zeroing, write-combined uploads at 1024x768x32).
        # fx-q3cpu round 8: 84 the shadow=1 area's fallback edit (shadow one notch
        # down, 1 -> auto; 0 and auto never raised).
        # fx-q3exit: 85 the trial's Quake III closes (upd12o boot 62): the
        # display worker's reap and the revoke's accelerator stop closing one
        # client in both orders (no re-entry, no quarantine), then a
        # quarantined service whose stop releases its claims on a proven-idle
        # engine (the desktop's framebuffer never held by a dead 3D service).
        # Round 2: the stop's close owes its attempt marker ENDs (written by
        # the next activation, game open or shutdown settle, never under the
        # presenter); a quarantine from a refused close alone is re-qualified
        # at the next mode, a fault keeps 3D off. 86: a 3D fault during the
        # game (device lost, claims quarantined): the stop takes the claims
        # back through the registry's takeover and ends them.
        # fx-glqual: 87 the upd12p order (game 1's exit owing its END, the
        # desktop's stale revalidation, game 2's QUERY before its lease's 2D
        # activation): the worker answers at once, admission_pending says
        # transient until the lease's activation is reported and admitted.
        # fx-q3scanout: 92 the exclusive full-screen lease client whose front
        # buffer is the scanout (one full-screen engine copy a frame, not two).
        # fx-hllight Part 2: 100 the GPU-ordered uploads (the fold) through
        # the production owner at the eight modes of 73 (review r1 finding 1
        # and section 6 step 8).
        # fx-bciwc: 93-99 the owner's step around the write-combining BCI
        # qualification (pass, wrong pixel, an earlier attempt, bciwc=1, a hung
        # burst, bciwc=0, work in flight). Round 2: 93 fault (a runtime fault
        # keeps the open attempt, annotated), 97 control_engine and restore
        # (every hung burst keeps the attempt), 65 bciwc (the SuperSavage
        # probe's call site of the step).
        for variant in range(1,101):
            subprocess.run([str(OUT/'owner'),str(variant)],check=True)
        subprocess.run([str(OUT/'owner'),'76','open-fault'],check=True)
        for variant,arg in (('93','fault'),('97','control_engine'),('97','restore'),('65','bciwc')):
            subprocess.run([str(OUT/'owner'),variant,arg],check=True)
        # Initial service/resources, both full-size services, texture staging,
        # and texture copies all fail once, with bounded heap fidelity active.
        for failure in range(24):
            subprocess.run([str(OUT/'owner'),'23',str(failure)],check=True)

    def test_restore_faults(self):
        self.run_shader_case('restore-faults')

    def test_fullsize(self):
        OUT.mkdir(parents=True, exist_ok=True)
        source=(ROOT/'tests/host/savage2d_test.c').read_text()
        (OUT/'savage2d_fixture.inc').write_text(source.replace('\nint main(void)\n','\nint frozen_2d_main(void)\n'))
        self.build_run('fullsize',['tests/host/savage3d_backend_test.c','src/kernel/lib/fmt.c',
            'sdk/libgl/software/renderer.c',
            'src/kernel/drivers/video/render3d.c','src/kernel/drivers/video/render3d_scalar.c',
            'src/kernel/drivers/video/render3d_native.c',
            'src/kernel/drivers/video/s3savage/savage3d.c'],args=['fullsize'])

    def test_large_batch(self):
        self.run_shader_case("batch")

    def test_optional_formats(self):
        self.run_shader_case("formats")

    def test_mesa_transfers(self):
        self.run_shader_case("mesa-transfer")

    def test_mesa_submission(self):
        self.run_shader_case("mesa-submit")

    def test_mesa_async(self):
        self.run_shader_case("mesa-async")

    def test_glperf2(self):
        # fx-glperf2: one blit per frame (deferred presentation copy, front
        # on the scanout) and native jobs on the retained ring.
        self.run_shader_case("glperf2")

    def test_review4(self):
        self.run_shader_case("review4")

    def test_scanout(self):
        self.run_shader_case("scanout")

    def test_t23_formats(self):
        self.run_shader_case("t23")

    def test_t23_state_block_power(self):
        # fx-savage3d: MM485xx all-ones, MM48C24 vendor clock configuration.
        self.run_shader_case("power")

    def test_t23_probe_command_golden(self):
        self.run_shader_case("probe2")

    def test_color_boundary(self):
        self.run_shader_case("color-boundary")

    def test_t23_img26_admission(self):
        self.run_shader_case("img26")

    def test_t23_img29_stream_windows(self):
        # fx-t29: the 256-triangle full-size list across a 25 ms CPU stall.
        self.run_shader_case("img29")

    def test_t23_img30_edge_and_fence(self):
        # fx-t30: the hardware's sample point on the 256-triangle hypotenuses,
        # a 1024x768 full-screen list drawn for 24 ms after its fence, and
        # (review F1) refused engine entries whose retry yields are enter_us.
        self.run_shader_case("img30")
        self.run_shader_case("img30-power")

    def test_precision_not_gated(self):
        # Owner decision 2026-11-10 (Windows 98 / Mesa savage model): the
        # functional gates decide; precision mismatches are diagnostics.
        self.run_shader_case("nogate")

    def test_t23_img34_unmipped_level(self):
        # fx-t34: T23 img34 read level 2 of a non-mipmapped texture under
        # EML=0 with MAX D LEVEL 15 (precision refused at phase 1, row 0);
        # Mesa's dMax 0 keeps level 0 and the precision gate qualifies.
        self.run_shader_case("img34")

    def test_cache_epoch(self):
        self.run_shader_case("cache")

    def test_background_qualification(self):
        self.run_shader_case("background")

    def test_savprobe_wall_time_is_not_a_fault(self):
        # fx-savprobe (trial machine, upd13d): late CPU windows, a 25 ms gap
        # between completed commands and a 25 ms engine wait qualify; a stuck
        # engine and a stopped bus are still refused.
        self.run_shader_case("savprobe")

    def test_sampled_shaders(self):
        self.run_shader_case("shader")

    def run_shader_case(self, case):
        OUT.mkdir(parents=True, exist_ok=True)
        source=(ROOT/'tests/host/savage2d_test.c').read_text()
        (OUT/'savage2d_fixture.inc').write_text(source.replace('\nint main(void)\n','\nint frozen_2d_main(void)\n'))
        self.build_run('shader',['tests/host/savage3d_backend_test.c','src/kernel/lib/fmt.c',
            'sdk/libgl/software/renderer.c',
            'src/kernel/drivers/video/render3d.c','src/kernel/drivers/video/render3d_scalar.c',
            'src/kernel/drivers/video/render3d_native.c',
            'src/kernel/drivers/video/s3savage/savage3d.c',
            'src/kernel/drivers/video/drm/drm.c'],args=[case],
            flags=['-DSAVAGE_ASYNC_TEST'] if case in ('mesa-async','glperf2') else [])

    def test_registry(self):
        # Backend directive order; registration never implies qualification.
        status = {
            's3savage': 'R3D_UNQUALIFIED',
            'i810': 'R3D_UNQUALIFIED',
            'intel2d': 'R3D_UNQUALIFIED',
            'rage128': 'R3D_UNQUALIFIED',
            'radeon2d': 'R3D_UNQUALIFIED',
            'matrox': 'R3D_UNQUALIFIED',
            'mach64': 'R3D_UNQUALIFIED',
            'tdfx': 'R3D_UNQUALIFIED',
            'sis': 'R3D_UNQUALIFIED',
            'unichrome': 'R3D_UNQUALIFIED',
            'vmwaresvga': 'R3D_UNQUALIFIED',
            'i740': 'R3D_UNQUALIFIED',
            # fx-gpuhist rounds 24-28: the Riva 128 (NV3) and ViRGE register their
            # historical DRI owners' backends, still unqualified.
            'riva128': 'R3D_UNQUALIFIED',
            'nv2d': 'R3D_UNQUALIFIED',
            # fx-tridentxp round 3 (merged in fx-gpumerge round 2): every Trident 3D chip reaches the one
            # Trident owner through the DRM transport; registered, still unqualified (trident/driver.c).
            'trident': 'R3D_UNQUALIFIED',
            's3virge': 'R3D_UNQUALIFIED',
        }
        expected=set(status)
        # Static Mesa family registry (sdk/mesa/drivers.c): nomination requires
        # a backend, but still grants no current-mode hardware qualification.
        mesa_backends = {
            's3savage': 'savage3d_backend',
            'matrox': 'matrox3d_backend',
            'sis': 'sis3d_backend',
            'i810': 'i8103d_backend',
            'unichrome': 'uc3d_backend',
            'rage128': 'r1283d_backend',
            'nv2d': 'family_backend',  # runtime architecture dispatch to classic or NV30 DRM
            'trident': 'trident_3d_backend',
        }
        found=set()
        for folder in expected:
            # The i740 lane installs owner.c. Its retained pre-port driver.c
            # is not in the canonical display module and describes the old backend.
            descriptors=([VIDEO/folder/'owner.c'] if folder=='i740' else
                [p for p in (VIDEO/folder).glob('*.c') if 'render_family =' in p.read_text()])
            self.assertEqual(len(descriptors),1,folder)
            source=descriptors[0].read_text()
            self.assertIn(status[folder], source)
            if folder in mesa_backends:
                self.assertRegex(source, r'render_family\s*=\s*\{\s*(?:/\*.*?\*/\s*)?'
                    r'\.status=R3D_UNQUALIFIED,[^}]*\.backend\s*=\s*'+mesa_backends[folder]+r'\s*\}')
            if folder=='nv2d':
                self.assertIn('board_port==NV2D_3D_NV61',source)
                # fx-kmod K2: NV61 boards reach the Linux 6.1 port's backend through its
                # operation table (nv2d.h nv2d_nv61_port; the hosted table is built from
                # the same entry points), whose .backend is nv2d_nv61_backend.
                self.assertIn('return NV61 && NV61->backend ? NV61->backend() : 0;',source)
                self.assertIn('#define NV61 nv2d_nv61_port',source)
                self.assertIn('.backend = nv2d_nv61_backend,',source)
                self.assertIn('.backend = nv2d_nv61_backend,',(VIDEO/'nv2d/nouveau61_platform.c').read_text())
                self.assertIn('return render3d_nouveau_backend();',source)
            if folder=='intel2d':
                self.assertRegex(source,r'render_family\s*=\s*\{\s*\.status=R3D_UNQUALIFIED,[^}]*\.backend=i915_backend\}')
                # fx-i915 round 5: gen3 registers the same DRM-only backend
                # (the i915 module through intel2d/i915_platform.c), which
                # admits nothing until this boot's hardware probe passed.
                self.assertRegex(source,r'gen3_family\s*=\s*\{\.status=R3D_UNQUALIFIED,[^}]*\.backend=i915_backend\}')
                self.assertIn('.render3d=&family,',source)
                self.assertIn('intel2d_gen2_driver={ADAPTER(gen2_matches,0,render_family)}',source)
                self.assertIn('intel2d_gen3_driver={ADAPTER(gen3_matches,2,gen3_family)}',source)
            elif folder=='unichrome':
                # fx-chromeh6 part 3: the Chrome9 HD owner (chrome9_owner.c, 1106:7122, UNICHROM.CKM
                # provider 1) registers the family's second descriptor, unqualified until this boot's
                # hardware probe passed. Part 4 ported the Chrome9 Gallium driver (obligation 3): the
                # owner's layout leases the Gallium client (family 24) through linuxdrm_ciuki_register,
                # tests/host/test_gallium_chrome9_e2e.py; the native render3d contexts stay software.
                self.assertRegex(source,r'render3d *= *&render_family')
                c9=(VIDEO/'unichrome/chrome9_owner.c').read_text()
                self.assertRegex(c9,r'chrome9_family\s*=\s*\{\s*\.status\s*=\s*R3D_UNQUALIFIED,[^}]*\.backend\s*=\s*backend\s*\}')
                self.assertIn('.render3d = &chrome9_family,',c9)
            elif folder=='sis':
                self.assertIn('"sis300.cfg",&render_family',source)   # fx-folderids: a leaf of the SETTINGS folder
                self.assertIn('"sis315.cfg",&sis315_family',source)
                self.assertRegex(source,r'sis315_family\s*=\s*\{\s*\.status=R3D_UNQUALIFIED')
            else:
                self.assertRegex(source,r'render3d *= *&render_family|S3_RENDER_FAMILY \(&render_family\)')
            found.add(folder)
        self.assertEqual(found,expected)
        for folder in ('cirrus','chipshiqv','neomagic','s3trio64'):
            for p in (VIDEO/folder).glob('*.c'):
                self.assertNotIn('render_family =',p.read_text())
        # Registry nominations never become application hardware capabilities.
        self.assertNotIn('potential_', (VIDEO/'render3d.c').read_text())

    def test_target_objects(self):
        # Compile changed translation units with the real i686 kernel flags,
        # including the stack-frame limit; no linking/build/image invocation.
        tree=ast.parse((ROOT/'scripts/build_kernel.py').read_text())
        env={'ROOT':ROOT}
        for node in tree.body:
            if isinstance(node,ast.Assign) and any(isinstance(t,ast.Name) and t.id in ('KERNEL_FRAME_LIMIT','CFLAGS') for t in node.targets):
                exec(compile(ast.Module(body=[node],type_ignores=[]),'<flags>','exec'),env)
        OUT.mkdir(parents=True,exist_ok=True)
        changed=subprocess.check_output(['git','diff','--name-only'],cwd=ROOT,text=True).splitlines()
        new=['src/kernel/drivers/video/'+n for n in ('render3d.c','render3d_scalar.c','render3d_native.c','render3d_transport.c',
            's3savage/savage3d.c','s3savage/savage3d_owner.c','i810/i8103d.c','i810/i8103d_runtime.c','i810/i8103d_probe.c','i810/i8103d_owner.c')]
        new += ['src/kernel/core/'+n for n in ('render3d_transport.c','display_present.c','display.c')]
        new += ['src/kernel/proc/win32/'+n for n in ('syscall.c','records.c')]
        objects=[]
        # fx-kmod K2: the shared X server's units (xddx/build.py server_sources:
        # xserver.c, server.c, ...) build only with the server recipe's flags and
        # include paths (scripts/build_kernel.py xddx_server_objects);
        # tests/host/test_xddx.py SharedServerTests compiles them so.
        server_units={Path(p).resolve() for p in
                      runpy.run_path(str(ROOT/'src/kernel/drivers/video/xddx/build.py'))['server_sources']()}
        for rel in sorted(set(changed+new)):
            if not rel.startswith('src/kernel/') or not rel.endswith('.c') or not (ROOT/rel).is_file(): continue
            if (ROOT/rel).resolve() in server_units: continue
            # fx-powerdisp: src/kernel/acpi/*.c build only with the ACPICA
            # recipe flags (scripts/build_kernel.py); tests/host/acpi/
            # compile_target.py compiles every one of them with those flags.
            if rel.startswith('src/kernel/acpi/'): continue
            # fx-folderids: the lwIP-facing net sources include lwIP's headers, which
            # only the kernel build's lwip recipe provides (scripts/build_kernel.py).
            if rel == 'src/kernel/net/network_tcp.c': continue
            # fx-bootmap: the same for src/kernel/net/lwip/ (sockets, sys_arch,
            # PPP, workspace); tests/host/lwip/run.py and
            # test_kernel_boot_statics.py compile them with the lwIP recipe.
            if rel.startswith('src/kernel/net/lwip/'): continue
            # fx-gq3b: the AGP port (src/kernel/drivers/agp/) builds only with
            # its recipe's Linux include paths (drivers/agp/build.py);
            # tests/host/test_agpgart.py test_kernel_objects compiles it so.
            if rel.startswith('src/kernel/drivers/agp/'): continue
            # fx-q3cpu round 5: the Linux DRM ports of these directories build
            # only with their recipe's flags and include paths (their build.py,
            # run by scripts/build_kernel.py); test_mesa_radeon.py
            # kernel_objects and test_nouveau_port.py kernel_object compile
            # the radeon2d and nv2d ones so, test_mesa_tdfx.py and
            # test_mesa_mach64.py the others; fx-i915: tests/host/
            # test_i915_port.py kernel_object compiles intel2d/i915/ so;
            # fx-i915 round 4: the shared Linux DRM layer's library units
            # (linuxdrm/build.py GLUE and upstream) likewise, by
            # test_linuxdrm.py and every whole-module runner (adapter.c and
            # kernel.c are ordinary kernel files and stay here).
            if rel.startswith(tuple('src/kernel/drivers/video/'+d for d in
                                    ('radeon2d/mesa/','nv2d/mesa/','tdfx/linux/','mach64/mesa/','intel2d/i915/'))): continue
            if rel.startswith('src/kernel/drivers/video/linuxdrm/') and rel.rsplit('/',1)[1] not in ('adapter.c','kernel.c'): continue
            # fx-gpumerge round 3: the nouveau DDX port (nv2d/ddx/) builds only with its recipe's
            # include paths (nv2d/ddx/build.py, the DDX's ciuki/config.h); test_nouveau_ddx.py and
            # the NVIDIA.CKM family build (test_kmod_build.py) compile it so.
            if rel.startswith('src/kernel/drivers/video/nv2d/ddx/'): continue
            # fx-r300: the staged Linux radeon KMS module (radeon_kms/) includes the pinned Linux units
            # through its recipe's paths; test_radeon_kms.py's kernel tier compiles it so.
            if rel.startswith('src/kernel/drivers/video/radeon_kms/'): continue
            # fx-intelops round 6: the Linux v6.1.100 i810 DRM module (i810/i810_drm/: module.c with
            # core.c in its translation unit) builds only with its recipe's flags and include paths
            # (i810_drm/build.py, staged into INTEL.CKM by scripts/build_kernel.py); test_i810_drm.py
            # kernel_objects compiles it so with the kernel CFLAGS.
            if rel.startswith('src/kernel/drivers/video/i810/i810_drm/'): continue
            # fx-intelops round 3: fbComposite's pixman half and the pixman glue build only with
            # pixman's headers (xddx/build.py server_library_units); test_xddx_pixman.py and test_intel_uxa.py compile them so.
            if rel in ('src/kernel/drivers/video/xddx/render_pixman.c','src/kernel/drivers/video/xddx/pixman_glue.c'): continue
            # fx-chromeh6: the staged Linux Chrome9 module (unichrome/chrome9/, scripts/build_kernel.py
            # stage_chrome9 with chrome9/build.py) and the modesetting DDX glue (unichrome/msddx/,
            # msddx/build.py) build only with their recipes' include paths; test_chrome9_port.py and
            # test_chrome9_ddx.py compile them so. The owner (unichrome/chrome9_owner.c) stays here.
            if rel.startswith(('src/kernel/drivers/video/unichrome/chrome9/',
                               'src/kernel/drivers/video/unichrome/msddx/')): continue
            obj=OUT/(rel.removeprefix('src/kernel/').replace('/','_')+'.o')
            extra=[]
            if rel.startswith('src/kernel/drivers/video/xddx/'):
                # Shared X server units need their own dialect/header view,
                # with the same stack bound as the production recipe.
                recipe=runpy.run_path(str(VIDEO/'xddx/build.py'))
                extra=[*recipe['server_flags'](env['KERNEL_FRAME_LIMIT']),*recipe['server_includes']()]
            elif rel.startswith('src/kernel/drivers/video/unichrome/via_drm/'):
                # The complete VIA module and its OpenChrome master use
                # different canonical header/configuration recipes. Compile
                # changed units with those recipes; keep this audit's
                # object, stack, symbol and no-FPU checks active.
                recipe=runpy.run_path(str(VIDEO/'unichrome/via_drm'/
                    ('ddx_build.py' if rel.endswith('/ddx.c') else 'build.py')))
                extra=[*recipe['flags'](),*recipe['includes']()]
            if rel == 'src/kernel/drivers/video/intelddx/uxa_port.c':
                # The native UXA adapter shares the original DDX's private
                # header view, just as the canonical INTEL.CKM recipe does.
                recipe=runpy.run_path(str(VIDEO/'intelddx/uxa_build.py'))
                extra=recipe['unit_arguments'](ROOT/rel,env['KERNEL_FRAME_LIMIT'],OUT/'uxa-pixman')
            subprocess.run(['clang',*env['CFLAGS'],'-I',str(ROOT/'src/kernel/include'),
                            *extra,'-c',str(ROOT/rel),'-o',str(obj)],check=True)
            objects.append(obj)
        # No FPU/SIMD in new renderer objects, and no duplicated public symbols.
        definitions={}
        for obj in objects:
            output=subprocess.check_output(['nm','--defined-only','--extern-only',str(obj)],text=True)
            for line in output.splitlines():
                parts=line.split()
                if len(parts)!=3 or parts[1].upper()=='W': continue
                self.assertNotIn(parts[2],definitions,(parts[2],obj,definitions.get(parts[2])))
                definitions[parts[2]]=obj
        for name in ('render3d.c','render3d_scalar.c','render3d_native.c','render3d_transport.c','s3savage_savage3d.c','s3savage_savage3d_owner.c','i810_i8103d.c','i810_i8103d_runtime.c','i810_i8103d_probe.c','i810_i8103d_owner.c'):
            obj=OUT/('drivers_video_'+name+'.o')
            dis=subprocess.check_output(['objdump','-d','--no-show-raw-insn',str(obj)],text=True)
            # Inspect the instruction text only: an address column or a
            # branch target is hexadecimal and can spell 'fadd' (fx-t31:
            # precision_search+0xfadd in savage3d.c.o failed the old
            # whole-listing regex with no x87 code present). Any x87/FPU
            # mnemonic (f-prefixed, incl. flds/fstpl/faddp) or MMX/SSE/AVX
            # register is refused.
            for line in dis.splitlines():
                match=re.match(r'^\s*[0-9a-f]+:\t(.*)$',line)
                if not match: continue
                instruction=re.sub(r'<[^>]*>','',match.group(1)).strip()
                mnemonic=instruction.split()[0] if instruction else ''
                self.assertFalse((mnemonic.startswith('f') and mnemonic!='fs') or re.search(r'%[xyz]?mm\d',instruction),
                                 (obj.name,line))
        print(f'i686: {len(objects)} production objects, {len(definitions)} unique external definitions; stack limit and renderer FP/SIMD checks PASS')

# fx-followups7 (item 7): the suite in parts of at most about 12 minutes each.
# The whole suite takes about 88 minutes on this host (measured 2026-12-07,
# one test at a time, nice 19, with another lane running; per-test and
# per-call times in docs/validation/fx-followups7.md), and two single tests
# (test_fullsize, test_t23_img30_edge_and_fence) exceed 15 minutes alone, so
# the split is by test name and, for the heavy cases, by call: those cases
# are sequences of independent fullsize3d/attachments3d calls, and
# SAVAGE3D_SHARD=first-last (tests/host/savage3d_fullsize.inc) runs only the
# calls in that 0-based range ("first-" runs to the case's last call, so a
# call added later falls into the last range of its test). The content of the
# suite does not change: every test method runs, and every call of every
# sharded case runs, in exactly one part (--check-parts verifies it without
# running anything). Without options the file runs the whole suite as before.
#   python3 tests/host/test_render3d.py --list-parts      part numbers, entries
#   python3 tests/host/test_render3d.py --check-parts     coverage check only
#   python3 tests/host/test_render3d.py --part N          run part N (1..)
# One entry is "test_name" (the whole test) or "test_name@first-last" (only
# those calls of its cases). Entries run in order within a part.
# fx-hostred (2026-12-23): ten parts of at most about 10 minutes. On the
# integration tree a4446a3dd the nine parts took 524-751 s (part 4 751 s,
# alone, nice 19), too close to the bound under load; every entry was timed
# alone (docs/validation/fx-followups7.md, "fx-hostred") and the entries
# repacked by those times, the sum shown per part. Every test builds its own
# binary (build_run), so no entry depends on another part. The largest part
# is now 595 s; the floor is the largest single call, img30 call 1 (566 s).
PARTS = (
    ('test_t23_img30_edge_and_fence@1-1', 'test_cache_epoch', 'test_savprobe_wall_time_is_not_a_fault',
     'test_registry', 'test_target_objects'),                                            # 591 s
    ('test_fullsize@2-2', 'test_t23_img30_edge_and_fence@3-'),                           # 581 s
    ('test_t23_img30_edge_and_fence@2-2', 'test_large_batch'),                           # 582 s
    ('test_background_qualification', 'test_t23_formats'),                               # 580 s
    ('test_t23_img26_admission', 'test_sampled_shaders'),                                # 557 s
    ('test_fullsize@1-1', 'test_t23_img29_stream_windows'),                              # 578 s
    ('test_t23_img34_unmipped_level@2-2', 'test_precision_not_gated'),                   # 595 s
    ('test_fullsize@10-', 'test_fullsize@3-9',
     'test_mesa_transfers', 'test_mesa_submission', 'test_mesa_async', 'test_glperf2'),  # 570 s
    ('test_t23_img34_unmipped_level@0-1', 'test_t23_img34_unmipped_level@3-',
     'test_optional_formats'),                                                           # 561 s
    ('test_t23_img30_edge_and_fence@0-0', 'test_fullsize@0-0',
     'test_qualification_deadlines', 'test_probe_cost_model', 'test_q3fps_fifo_bulk',
     'test_probe_cost_record_bounds', 'test_submission_cost_model', 'test_service',
     'test_reset_retirement', 'test_reset_request_epoch', 'test_worker',
     'test_admission_atomic_context', 'test_worker_scheduling', 'test_abi_uv_shape',
     'test_encoder_capabilities', 'test_scalar_recovery', 'test_sampled_scalar', 'test_shared_transport',
     'test_backend', 'test_u13anim_recovery_timing', 'test_q3_savage', 'test_connected_fault_recovery',
     'test_owner', 'test_restore_faults', 'test_review4', 'test_scanout',
     'test_t23_state_block_power', 'test_t23_probe_command_golden', 'test_color_boundary'),  # 585 s
)

def _split_entry(entry):
    name, _, shard = entry.partition('@')
    return name, shard

def check_parts():
    """Every test method exactly once, every sharded test's calls exactly once. Returns problems."""
    problems = []
    methods = set(unittest.TestLoader().getTestCaseNames(RenderTests))
    whole, shards = {}, {}
    for number, entries in enumerate(PARTS, 1):
        for entry in entries:
            name, shard = _split_entry(entry)
            if name not in methods:
                problems.append(f'part {number}: {entry}: not a RenderTests method')
            elif shard:
                shards.setdefault(name, []).append((shard, number))
            else:
                whole.setdefault(name, []).append(number)
    for name in sorted(methods):
        if name not in whole and name not in shards:
            problems.append(f'{name}: in no part')
    for name, parts in sorted(whole.items()):
        if len(parts) > 1 or name in shards:
            problems.append(f'{name}: whole test listed more than once or also sharded ({parts})')
    for name, items in sorted(shards.items()):
        ranges = []
        for shard, number in items:
            match = re.fullmatch(r'(\d+)-(\d*)', shard)
            if not match:
                problems.append(f'{name}@{shard} (part {number}): not first-last or first-')
            else:
                ranges.append((int(match.group(1)), int(match.group(2)) if match.group(2) else None, shard))
        expected = 0
        for first, last, shard in sorted(ranges, key=lambda r: r[0]):
            if expected is None:
                problems.append(f'{name}@{shard}: after an open range')
            elif first != expected:
                problems.append(f'{name}@{shard}: starts at call {first}, expected {expected}')
            elif last is not None and last < first:
                problems.append(f'{name}@{shard}: last before first')
            expected = None if last is None else last + 1
        if expected is not None:
            problems.append(f'{name}: the last range must be open ("first-"), so no call is ever left out')
    return problems

def run_part(number):
    if not 1 <= number <= len(PARTS):
        print(f'no part {number}: 1..{len(PARTS)}'); return 2
    problems = check_parts()
    if problems:
        print('\n'.join(problems)); return 2
    runner = unittest.TextTestRunner(verbosity=2)
    ok = True
    saved = os.environ.get('SAVAGE3D_SHARD')
    try:
        for entry in PARTS[number - 1]:
            name, shard = _split_entry(entry)
            if shard: os.environ['SAVAGE3D_SHARD'] = shard
            else: os.environ.pop('SAVAGE3D_SHARD', None)   # a whole test never inherits a shard
            ok = runner.run(unittest.TestSuite([RenderTests(name)])).wasSuccessful() and ok
    finally:
        if saved is None: os.environ.pop('SAVAGE3D_SHARD', None)
        else: os.environ['SAVAGE3D_SHARD'] = saved
    return 0 if ok else 1

if __name__=='__main__':
    import sys
    if sys.argv[1:2] == ['--list-parts']:
        for number, entries in enumerate(PARTS, 1): print(number, *entries)
    elif sys.argv[1:2] == ['--check-parts']:
        found = check_parts()
        print('\n'.join(found) if found else f'render3d parts: {len(PARTS)} parts cover every test and call once')
        sys.exit(1 if found else 0)
    elif sys.argv[1:2] == ['--part'] and len(sys.argv) == 3 and sys.argv[2].isdigit():
        sys.exit(run_part(int(sys.argv[2])))
    else:
        unittest.main()
