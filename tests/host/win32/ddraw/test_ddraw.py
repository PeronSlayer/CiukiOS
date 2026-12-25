"""Original COM core, real DIB/GDI and independent pinned transfer results."""
# SPDX-License-Identifier: LGPL-2.1-or-later
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess
import unittest
from scripts.win32 import ddraw, gdi32, census
ROOT=Path(__file__).resolve().parents[4]
HERE=Path(__file__).resolve().parent

def pattern(x,y,seed,bpp):
    value=(x*37+y*61+seed*19)^(x*y*13+seed*71)
    return value&255 if bpp==8 else value*149&65535 if bpp==16 else value*0x010307&0xffffff

def oracle(bpp,variant):
    width,height=13,9
    pitch=(width*(bpp//8)+3)&~3
    result=bytearray([0xa5])*(pitch*height)
    # Independent integer arrays; never call production pixel or ROP helpers.
    source=[[pattern(x,y,1,bpp) for x in range(width)] for y in range(height)]
    dest=[[pattern(x,y,3,bpp) for x in range(width)] for y in range(height)]
    before=[row[:] for row in dest]
    src=(1,1,12,8);dr=(0,0,13,9)
    if variant==16:source=before;src=(0,0,10,7);dr=(2,1,12,8)
    if variant==20:dr=(-3,-2,16,11)
    if variant==26:source=before;src=(2,1,12,8)
    for y in range(height):
        for x in range(width):
            if not(dr[0]<=x<dr[2] and dr[1]<=y<dr[3]):continue
            if variant==24 and not(2<=x<8 and 1<=y<6 or 10<=x<13 and 3<=y<9):continue
            sx=(x-dr[0])*(src[2]-src[0])//(dr[2]-dr[0])
            sy=(y-dr[1])*(src[3]-src[1])//(dr[3]-dr[1])
            if variant in (21,23,26):sx=src[2]-src[0]-1-sx
            if variant in (22,23,26):sy=src[3]-src[1]-1-sy
            s=source[src[1]+sy][src[0]+sx];d=before[y][x]
            high=120 if bpp==8 else 30000 if bpp==16 else 0x800000
            if variant==17 and s==pattern(3,2,1,bpp):continue
            if variant==18 and d>high:continue
            if variant==19 and (s<=high or d>high):continue
            if variant==25:value=0x3b4c5d
            elif variant<16:
                # Boolean truth table evaluated one bit at a time, rather
                # than the DIB engine's bit-plane minterm implementation.
                value=sum(((variant>>(((s>>bit)&1)*2+((d>>bit)&1)))&1)<<bit for bit in range(bpp))
            else:value=s
            mask=(1<<min(bpp,24))-1
            dest[y][x]=value&mask
    for y,row in enumerate(dest):
        for x,value in enumerate(row):
            at=y*pitch+x*(bpp//8)
            # XRGB8888 retains the original high-byte canary on every write.
            result[at:at+min(3,bpp//8)]=value.to_bytes(4,'little')[:min(3,bpp//8)]
    return bytes(result)

def game_oracle(bpp,fullscreen):
    width,height=(320,200) if fullscreen else (800,600)
    depth=bpp if fullscreen else 32
    pitch=width*(depth//8)
    result=bytearray(pitch*height)
    for y in range(1,10):
        for x in range(2,15):
            if not fullscreen and not (2<=x<8 and 1<=y<6 or 10<=x<13 and 3<=y<9):continue
            value=pattern(x-2,y-1,1,bpp)
            if value==pattern(3,2,1,bpp):continue
            if not fullscreen:
                if bpp==8:value=value*0x010101
                elif bpp==16:
                    r,g,b=(value>>11)&31,(value>>5)&63,value&31
                    value=((r*8+r//4)<<16)|((g*4+g//16)<<8)|(b*8+b//4)
            offset=y*pitch+x*(depth//8)
            result[offset:offset+depth//8]=value.to_bytes(depth//8,'little')
    at=5*pitch+4*(depth//8)
    result[at:at+depth//8]=((1<<min(depth,24))-1).to_bytes(depth//8,'little')
    return bytes(result)

def worms_cab():
    """data1.cab of the owner's Worms Armageddon CD (local only, never tracked)."""
    configured = os.environ.get('CIUKI_WORMS_CD')
    bases = [Path(configured)] if configured else \
        [base/'legacy/local/worms-cd/full' for base in (ROOT, ROOT.parent/'CiukiOS', Path.home()/'Desktop/CiukiOS')]
    return next((b/'Install/data1.cab' for b in bases if (b/'Install/data1.cab').is_file()), None)

def is5_extract(cab, wanted, root):
    """InstallShield 5 cabinet (header inside data1.cab, as unshield's
    libunshield/header.c and file.c read it: common header, cab descriptor,
    file table of directory then file descriptor offsets; compressed files
    are 16-bit-length chunks of raw deflate). wanted maps (lower-case
    directory, lower-case name) to a path below root. Returns the paths written."""
    import struct, zlib
    data = cab.read_bytes()
    _, _, _, descriptor, _ = struct.unpack_from('<5I', data, 0)
    table = descriptor + struct.unpack_from('<I', data, descriptor + 0x0c)[0]
    directories = struct.unpack_from('<I', data, descriptor + 0x1c)[0]
    files = struct.unpack_from('<I', data, descriptor + 0x28)[0]
    offsets = struct.unpack_from('<%dI' % (directories + files), data, table)
    def text(at):
        return data[at:data.index(b'\0', at)].decode('latin-1')
    names = [text(table + offsets[i]).lower() for i in range(directories)]
    written = []
    for i in range(files):
        at = table + offsets[directories + i]
        name_at, directory, flags, expanded, compressed = struct.unpack_from('<IIHII', data, at)
        offset = struct.unpack_from('<I', data, at + 0x26)[0]
        try:
            key = (names[directory] if directory < len(names) else '', text(table + name_at).lower())
        except ValueError:
            continue
        if key not in wanted:
            continue
        body = data[offset:offset + compressed]
        if flags & 4:
            out, p = b'', 0
            while p < len(body):
                n = struct.unpack_from('<H', body, p)[0]
                out += zlib.decompressobj(-15).decompress(body[p + 2:p + 2 + n])
                p += 2 + n
            body = out
        if len(body) != expanded:
            continue
        target = root/wanted[key]
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_bytes(body)
        written.append(wanted[key])
    return written

def one_image_flags(source):
    """ddraw.dll and gdi32.dll each define the MSVC float marker _fltused (ddraw/d3dbridge.c since fx-d3dquery
    round 2, 9fefc6aa5; gdi32/path.c): separate images in production. These replays link both into one EXE, so
    gdi32's definition is renamed; compiler references to _fltused resolve to ddraw's (fx-integfix11)."""
    return ['-D_fltused=gdi32_replay_fltused'] if Path(source).parent.name == 'gdi32' else []


class DirectDrawTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.out=ROOT/'build/host/win32/ddraw';cls.out.mkdir(parents=True,exist_ok=True)
        cls.binary=cls.out/'engine'
        units=[ROOT/'sdk/win32/ddraw'/s for s in ddraw.SOURCES if s!='native.c']
        units += [ROOT/'sdk/win32/gdi32'/s for s in gdi32.SOURCES if s not in ('compiler.c','compiler.S')]
        units += [ROOT/'sdk/win32/services/bytes.c',HERE/'support.c',ROOT/'tests/host/win32/no_environment.c',HERE/'shim.c',HERE/'replay.c',ROOT/'apps/desktop/protocol.c',HERE/'engine.c']
        units += [ROOT/'apps/desktop/clipboard.c',ROOT/'apps/libdeskui/clipstore.c']
        units += [ROOT/'tests/win32/ddraw/scene.c']
        cls.env=dict(os.environ,ASAN_OPTIONS='detect_leaks=0',TMPDIR=str(cls.out))
        cls.units=units
        cls.flags=['-std=c17','-D_GNU_SOURCE','-DW32_HOST_MODEL','-O2','-g','-fno-builtin','-fno-vectorize','-fno-slp-vectorize','-Wall','-Wextra','-Werror','-ffunction-sections','-fdata-sections','-Wl,--gc-sections','-I'+str(ROOT/'sdk/win32/include'),'-idirafter',str(ROOT/'sdk/sysroot-overlay/include'),'-I'+str(ROOT/'src/kernel/include')]
        subprocess.run(['clang',*cls.flags,'-fsanitize=address,undefined','-fno-sanitize-recover=all',*map(str,units),'-pthread','-o',str(cls.binary)],check=True,env=cls.env)
    def execute(self,mode,*args):
        result=subprocess.run([str(self.binary),mode,*map(str,args)],capture_output=True,text=True,env=self.env,timeout=60)
        self.assertEqual(result.returncode,0,result.stdout+result.stderr)
        self.assertIn('PASS',result.stdout)
        return result.stdout
    def test_com_classes_initialization_and_lifetime(self):self.execute('com')
    def test_public_direct3d_bridge_and_stateblock_identity(self):self.execute('public-bridge')
    def test_private_provider_resource_bridge(self):self.execute('provider-resources')
    def test_direct3d_process_records(self):self.execute('direct3d-records')  # fx-d3dctx
    def test_private_provider_inflight_lifetime_and_detach_wait(self):self.execute('provider-concurrency')
    def test_factory_direct3d_families(self):self.execute('d3d-families')
    def test_creation_interface_surface_parent_and_release_order(self):self.execute('surface-parents')
    def test_creation_interface_palette_parent_and_display_lifetime(self):self.execute('palette-parents')
    def test_exclusive_clipboard_pixels(self):self.execute('clipboard')
    def test_span_blt_matches_the_per_pixel_reference(self):
        # fx-gamesquit: blit.c's span transfer against the earlier per-pixel loop.
        self.assertIn('PASS blt-differential',self.execute('blt-differential'))
    def test_failed_mode_retires_the_old_primary_before_returning(self):self.execute('failed-mode')
    def test_team17_directx2d_close_reopen_cycles(self):
        # fx-wormsrun: Worms Armageddon's DirectX2D.dll display sequence.
        self.assertIn('PASS fx-wormsrun Team17 DirectX2D',self.execute('team17'))
    def test_flip_override_exchanges_front_and_target(self):
        # fx-wormsflick: Wine 9.0 ddraw2 test_flip (Windows-run) and DirectX2D's 3-buffer swaps.
        out=self.execute('flip-override')
        self.assertIn('PASS fx-wormsflick Flip override:',out)
        self.assertIn('Windows-run) replay: 0 wrong buffer contents',out)
        self.assertIn('48 frames, 0 stale element-frames',out)
    def test_palette_goes_with_its_frame(self):
        # fx-wormsflick: StepFade's entries with the Flip that follows, retrace frames at the panel's rate.
        out=self.execute('wormsflick')
        self.assertIn('PASS fx-wormsflick palette with its frame:',out)
        self.assertIn('last change before a present: frame shown with its own entries',out)
        self.assertIn('[ddraw] lease-sync window_ms=2000',out)
    def test_3ddevice_caps_class(self):
        self.assertIn('PASS fx-wormsrun 3DDEVICE caps class',self.execute('caps-class'))
    def test_direct3d_without_hal_after_the_gl_refused_handover(self):
        # fx-d3dsav round 2: Wine's DirectDraw switches it on (lead decision 2).
        self.assertIn('PASS fx-d3dsav Direct3D without a HAL',self.execute('direct3d-no-hal'))
    def test_authored_caps_window_rendering(self):
        # fx-d3dsav round 14 (lead decision 1 on round 13): a DirectDraw-first program's GetCaps asks
        # gl_caps_window as Wine's DirectDraw does (sdk/win32/ddraw/glcaps.c).
        out=self.execute('window-caps')
        self.assertIn('PASS fx-d3dsav authored DDCAPS2_CANRENDERWINDOWED',out)
        self.assertEqual(len(re.findall(r'^GLCAPS ',out,re.M)),7)
    def test_authored_caps_once_per_generation(self):
        # fx-d3dbeta (lead decision 2 of 2026-12-19): one capability probe per process, display
        # generation and depth; opengl32's record answers without a probe; transient refusals
        # and a generation change during the probe keep nothing.
        out=self.execute('window-caps-generation')
        self.assertIn('PASS fx-d3dbeta authored DDCAPS2_CANRENDERWINDOWED once per process',out)
        self.assertEqual(len(re.findall(r'^GLCAPS-GENERATION ',out,re.M)),18)
    def test_authored_adapter_identity(self):
        # fx-d3d89 round 2 item 3: the display adapter's PCI ids and name (opengl32
        # gl_adapter_query, the kernel's display record), the generic name without it.
        out=self.execute('adapter-identity')
        self.assertIn('PASS fx-d3d89 authored GetDeviceIdentifier',out)
        self.assertEqual(len(re.findall(r'^ADAPTER ',out,re.M)),5)
    def test_direct3d_decided_at_queryinterface(self):
        # fx-wormsdd: a 2D session (Worms Armageddon's DirectX2D.dll sequence) never reaches Wine's
        # DirectDraw; QueryInterface(IID_IDirect3D*) on a pristine object hands it over.
        self.assertIn('PASS fx-d3dquery late public QI',self.execute('direct3d-handover'))
    def test_generation_layout_dispatch_refcounts_and_cap_sizes(self):self.execute('abi')
    def test_locks_dc_flip_loss_and_ten_regrants_without_leaks(self):
        session=json.loads((HERE/'session.json').read_text())
        recording=self.out/'session.bin';recording.write_bytes(b''.join(bytes.fromhex(m) for m in session['messages']))
        self.execute('state',recording)
    def test_palette_partial_updates_present_without_flip(self):self.execute('palettes')
    def test_indexed_generations_pixels_ten_focus_reuploads_and_baselines(self):
        from scripts.test import indexed_ddraw_cases
        folder=self.out/'indexed';folder.mkdir(exist_ok=True)
        session=json.loads((HERE/'session.json').read_text())
        recording=folder/'session.bin'
        recording.write_bytes(b''.join(bytes.fromhex(m) for m in session['messages']))
        self.execute('indexed',folder,recording)
        try:
            for generation in (1,2,4,7):
                for width,height in ((320,200),(640,480)):
                    for stage in range(12):
                        actual=(folder/f'indexed-{generation}-{width}-{stage}.rgb').read_bytes()
                        self.assertEqual(actual,indexed_ddraw_cases.logical_pixels(width,height,stage!=0),
                                         (generation,width,stage))
        finally:
            for path in folder.glob('*.rgb'):path.unlink()
    def test_windowed_primary_clipping_and_gamma(self):self.execute('windowed')
    def test_modes_private_data_client_storage_and_bltfast(self):self.execute('operations')
    def test_detected_native_modes_and_indexed_desktop(self):self.execute('edid')
    def test_reentrant_user_publication_release_and_pacing_worker_lifetime(self):self.execute('callback-lifetime')
    def test_concurrent_surface_and_interface_lifetime(self):self.execute('concurrency')
    def test_primary_damage_and_unlocked_frames(self):
        # fx-scperf: Wine 10.0 front-buffer rectangles; the kernel frame
        # runs without the DirectDraw lock; Flip waits for it.
        out=self.execute('damage')
        self.assertIn('PASS fx-scperf primary damage',out)
        self.assertIn('PASS fx-scperf frame without the DirectDraw lock',out)
    def test_resident_primary_driver(self):self.execute('resident')
    def test_pacing_on_the_kernel_grid(self):
        # fx-scperf round 2: ddraw's slot grid is the kernel FRAME's own
        # (cvp_present_deadline, from the completion tick), so no FRAME call
        # sleeps in the kernel's pacing wait; the cadence record.
        out=self.execute('pacing')
        self.assertIn('PASS fx-scperf pacing on the kernel',out)
        self.assertIn('kernel_waits=0 ',out)
    def test_pacing_worker_sleeps_until_work(self):
        # fx-wormsmatch round 2: the pacing worker sleeps until a frame or palette slot with work,
        # a record window's end or a signal (trial upd12r: 1 ms polling, ~980 sleeps a second).
        out=self.execute('worker')
        self.assertIn('PASS fx-wormsmatch pacing worker:',out)
        self.assertIn('TRACE fx-wormsmatch pacing worker, nothing to present for 10 s:',out)
    def test_waiting_calls_wait_for_the_workers_windowed_present(self):
        # fx-d3dsav2d: acc-d3dsav-d3d7-2d (chain20) got DDERR_SURFACEBUSY from a DDBLT_WAIT Blt
        # of the windowed primary while the pacing worker presented it; Microsoft's Blt/Lock
        # documentation: WAIT waits for a busy bitbltter, DONOTWAIT answers DDERR_WASSTILLDRAWING.
        out=self.execute('busy-wait')
        self.assertIn('PASS fx-d3dsav2d windowed primary during the worker',out)
        self.assertIn('source Blt DDBLT_WAIT during the worker\'s present: hr=00000000 waited=1',out)
        self.assertIn('reentrant Blt DDBLT_WAIT from the presenting thread: hr=887601ae',out)
    def test_process_exit_detach_never_calls_application_iunknown(self):self.execute('exit-private')
    def test_process_termination_detach_touches_no_state(self):self.execute('exit-terminate')
    def test_windowed_and_555_shims(self):self.execute('shims')
    def test_555_conversion_exhaustive(self):
        self.assertIn('PASS fx-hlfix 555 shim',self.execute('convert555'))
    def test_memory_exhaustion_recovery_and_allocation_failures(self):self.execute('memory')
    def test_independent_pixels_and_pinned_digests(self):
        folder=self.out/'frames';folder.mkdir(exist_ok=True)
        self.execute('frames',folder)
        pin=json.loads((HERE/'digests.json').read_text())
        for bpp in (8,16,32):
            for variant in range(27):
                name=f'{bpp}-{variant:02d}'
                actual=(folder/(name+'.bin')).read_bytes()
                expected=oracle(bpp,variant)
                self.assertEqual(actual,expected,name)
                self.assertEqual(hashlib.sha256(actual).hexdigest(),pin['frames'][name],name)
    def test_authored_fixture_game_scenes_windowed_fullscreen_all_depths(self):
        folder=self.out/'games';folder.mkdir(exist_ok=True)
        self.execute('games',folder)
        pins=json.loads((HERE/'digests.json').read_text())['games']
        for bpp in (8,16,32):
            for fullscreen in (False,True):
                name=f"game-{'full' if fullscreen else 'window'}-{bpp}"
                path=folder/(name+'.bin');actual=path.read_bytes()
                self.assertEqual(actual,game_oracle(bpp,fullscreen),name)
                self.assertEqual(hashlib.sha256(actual).hexdigest(),pins[name],name)
                path.unlink()

    def test_native_adapter_on_production_user_seam(self):
        # f5-10A amendment 1 item 6: sdk/win32/ddraw/native.c bound through
        # GetProcAddress to the production user32 seam (lease, poll, clip,
        # owner-thread activation, same-mode regrant) and gdi32 publication,
        # on the USER fixture's kernel queues and v3 desktop transport.
        from tests.host.win32.user32 import test_user32
        out=self.out/'user-seam'
        code,output=test_user32.run_fixture(out,test_user32.build_fixture(out))
        self.assertEqual(code,0,output)
        self.assertIn('TRACE ddraw on USER seam',output)
        self.assertIn('TRACE display seam',output)

    def test_scalar_flip_cost_and_exercise_driver(self):
        binary=self.out/'benchmark'
        subprocess.run(['clang',*self.flags,'-mno-sse','-mno-sse2','-mno-mmx',*map(str,self.units),'-pthread','-o',str(binary)],check=True,env=self.env)
        result=subprocess.run([str(binary),'benchmark'],capture_output=True,text=True,env=self.env,check=True)
        self.assertIn('PASS benchmark',result.stdout)
        (ROOT/'build/codex/f5-11-cost.txt').write_text(result.stdout)
        exercise=ddraw.build_exercise(self.out/'exercise')
        self.assertEqual(census.inspect(exercise.read_bytes())['machine'],'i386')

    def test_pe_scalar_instruction_audit_and_provisional_census(self):
        record=ddraw.build(self.out/'builtin')
        parsed=census.inspect((self.out/'builtin/ddraw.dll').read_bytes())
        names={n for export in parsed['exports'] for n in export['names']}
        self.assertTrue(ddraw.PUBLIC<=names)
        self.assertEqual(json.loads((self.out/'builtin/ddraw-audit.json').read_text())['fpu_simd_instructions'],[])
        self.assertEqual(record['name'],'ddraw.dll')
        coverage=json.loads((self.out/'builtin/ddraw-coverage.json').read_text())
        self.assertTrue(coverage['exports'])
        self.assertTrue(all(e['status']=='implemented' for e in coverage['exports']))

    def test_real_team17_directx2d_frontend_and_dxmfc_fonts(self):
        """fx-gworms: the owner's DirectX2D.dll in the i386 PE replay (pe_dx2d.c)."""
        import signal
        import shutil
        from tests.host.win32.adapter import build
        cab = worms_cab()
        if not cab:
            self.skipTest('no local Worms Armageddon CD (legacy/local/worms-cd/full or $CIUKI_WORMS_CD)')
        out = self.out/'dx2d-pe';shutil.rmtree(out, ignore_errors=True);out.mkdir(parents=True)
        run = out/'run'
        try:
            # Private files: extracted under build/ only, removed below.
            wanted = {('', 'directx2d.dll'): 'DirectX2D.dll', ('graphics', 'backdrop.bmp'): 'Graphics/backdrop.bmp',
                      ('graphics\\background stuff', 'stars.bmp'): 'Graphics/Background Stuff/stars.bmp',
                      ('graphics', 'stdfont.bmp'): 'Graphics/StdFont.bmp', ('graphics', 'medfont.bmp'): 'Graphics/MedFont.bmp',
                      ('graphics', 'bigfont.bmp'): 'Graphics/BigFont.bmp', ('graphics', 'smlfont.bmp'): 'Graphics/SmlFont.bmp'}
            found = is5_extract(cab, wanted, run)
            self.assertEqual(sorted(found), sorted(wanted.values()))
            host = build.build(out/'core')
            shutil.copyfile(out/'core/i686-pc-windows-msvc/ntdll.dll', out/'ntdll.dll')
            sources = [ROOT/'sdk/win32/ddraw'/s for s in ddraw.SOURCES if s != 'native.c']
            sources += [ROOT/'sdk/win32/gdi32'/s for s in gdi32.SOURCES if not s.startswith('compiler')]
            sources += [ROOT/'sdk/win32/services/bytes.c', ROOT/'sdk/win32/kernel32/compiler.c',
                        ROOT/'sdk/win32/kernel32/compiler.S', ROOT/'tests/host/win32/no_environment.c',
                        HERE/'shim.c', HERE/'pe_support.c', HERE/'pe_dx2d.c']
            objects = []
            for i, source in enumerate(sources):
                obj = out/f'{i}.obj'
                subprocess.run(['clang', *gdi32.FLAGS, '-ffunction-sections', '-fdata-sections', *one_image_flags(source),
                                '-I'+str(ROOT/'sdk/win32/include'), '-I'+str(ROOT/'src/kernel/include'),
                                '-c', str(source), '-o', str(obj)], check=True)
                objects.append(str(obj))
            image = out/'dx2d-replay.exe'
            # /opt:noref: with reference elimination lld bound the replay's
            # locally defined KERNEL32 stand-ins that gdi32 imports (HeapCreate,
            # MapViewOfFile...) to the image base; CreateDIBSection jumped to 400000h.
            subprocess.run(['lld-link', '/machine:x86', '/entry:entry@0', '/nodefaultlib', '/safeseh:no',
                            '/ignore:4217', '/timestamp:0', '/incremental:no', '/opt:noref', '/base:0x400000',
                            '/subsystem:console,4.0', '/out:'+str(image), *objects,
                            str(out/'core/i686-pc-windows-msvc/ntdll.lib')], check=True)
            probe = subprocess.run([host, 'validate', image], capture_output=True, text=True, timeout=10)
            if probe.returncode == -signal.SIGSYS:
                self.skipTest('Sandbox denies baseline Linux i386 adapter syscall (SIGSYS); PE execution unverified')
            self.assertEqual(probe.returncode, 0, probe.stdout+probe.stderr)
            # The replay opens DirectX2D.dll and Graphics\\... relative to its directory, as wa.exe does.
            result = subprocess.run([host, 'exec-core', image, out], capture_output=True, text=True, timeout=120, cwd=run)
            (self.out/'dx2d-pe.log').write_text(result.stdout+result.stderr)
            self.assertEqual(result.returncode, 0, result.stdout+result.stderr)
            self.assertIn('RESULT 0', result.stdout)
            self.assertIn('PASS fx-gworms real DirectX2D.dll', result.stdout)
            # fx-wormsflick: the real _reDisplaySwapBuffers flips with the back buffer as target.
            self.assertIn('PASS fx-wormsflick real DirectX2D.dll SwapBuffers', result.stdout)
        finally:
            shutil.rmtree(run, ignore_errors=True)

    def test_indexed_actual_pe_replay_loss_order_pixels_and_allocations(self):
        import signal
        import shutil
        from tests.host.win32.adapter import build
        out=self.out/'indexed-pe';out.mkdir(parents=True,exist_ok=True)
        host=build.build(out/'core')
        shutil.copyfile(out/'core/i686-pc-windows-msvc/ntdll.dll',out/'ntdll.dll')
        sources=[ROOT/'sdk/win32/ddraw'/s for s in ddraw.SOURCES if s!='native.c']
        sources += [ROOT/'sdk/win32/gdi32'/s for s in gdi32.SOURCES if not s.startswith('compiler')]
        sources += [ROOT/'sdk/win32/services/bytes.c',ROOT/'sdk/win32/kernel32/compiler.c',
                    ROOT/'sdk/win32/kernel32/compiler.S',ROOT/'tests/host/win32/no_environment.c',
                    ROOT/'tests/win32/ddraw/scene.c',HERE/'shim.c',HERE/'pe_support.c',HERE/'pe_indexed.c']
        objects=[]
        for i,source in enumerate(sources):
            obj=out/f'{i}.obj'
            subprocess.run(['clang',*gdi32.FLAGS,'-ffunction-sections','-fdata-sections',*one_image_flags(source),
                            '-I'+str(ROOT/'sdk/win32/include'),'-I'+str(ROOT/'src/kernel/include'),
                            '-c',str(source),'-o',str(obj)],check=True)
            objects.append(str(obj))
        image=out/'indexed-replay.exe'
        subprocess.run(['lld-link','/machine:x86','/entry:entry@0','/nodefaultlib','/safeseh:no',
                        # The PE replay links its transport stubs into the EXE;
                        # production GDI declarations still mark them dllimport.
                        '/ignore:4217','/timestamp:0','/incremental:no','/base:0x400000','/subsystem:console,4.0',
                        '/out:'+str(image),*objects,str(out/'core/i686-pc-windows-msvc/ntdll.lib')],check=True)
        self.assertEqual(census.inspect(image.read_bytes())['machine'],'i386')
        probe=subprocess.run([host,'validate',image],capture_output=True,text=True,timeout=10)
        if probe.returncode==-signal.SIGSYS:
            self.skipTest('Sandbox denies baseline Linux i386 adapter syscall (SIGSYS); PE execution unverified')
        self.assertEqual(probe.returncode,0,probe.stdout+probe.stderr)
        result=subprocess.run([host,'exec-core',image,out],capture_output=True,text=True,timeout=60)
        (out/'trace.log').write_text(result.stdout+result.stderr)
        self.assertEqual(result.returncode,0,result.stdout+result.stderr)
        self.assertIn('RESULT 0',result.stdout)
        self.assertIn('PASS load',result.stdout)
