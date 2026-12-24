"""Original USER facade through the production kernel queues and v3 parser."""
import json
import re
import os
from pathlib import Path
import subprocess
import unittest
from scripts.win32 import user32
ROOT=Path(__file__).resolve().parents[4]
HERE=Path(__file__).resolve().parent

def bitmap_header(out):
    """Shared USER fixture bitmap vectors for every harness including user32_test.c."""
    # Exact XF-1 file bytes and sampled pixels; their independent Pillow
    # oracle is in test_rtfm_fixtures. Exercise LoadImage through real GDI too.
    from scripts.win32.rtfm_fixture import bitmaps
    samples=[]
    for i,(_,data,w,h,pixels) in enumerate(bitmaps()):
        samples.append('static const unsigned char st_bmp_%d[]={%s};' % (i,','.join(map(str,data))))
        samples.append('static const struct st_pixel st_pix_%d[]={%s};' % (i,','.join(
            '{%d,%d,0x%06xu}' % (x,y,(rgb[0]<<16)|(rgb[1]<<8)|rgb[2]) for x,y,rgb in pixels)))
    samples.append('static const struct st_bitmap st_bitmaps[]={'+','.join(
        '{st_bmp_%d,sizeof(st_bmp_%d),%d,%d,st_pix_%d,sizeof(st_pix_%d)/sizeof(*st_pix_%d)}' % (i,i,w,h,i,i,i)
        for i,(_,data,w,h,pixels) in enumerate(bitmaps()))+'};')
    (out/'stwin32-bitmaps.h').write_text('\n'.join(samples)+'\n')

# fx-hlreturn: entry points an earlier revision of a substituted unit does not
# have. A comparison build keeps that revision's behaviour: nothing happens.
LATER_ENTRIES=(
    ('sdk/win32/user32/input.c','void W32API w32_user_display_activate_app(uintptr_t h) {','(void)h;}'),
    ('sdk/win32/user32/input.c','void W32API w32_user_display_activate_end(uintptr_t h) {','(void)h;}'),
    ('sdk/win32/user32/input.c','BOOL W32API w32_user_display_activate_may(uintptr_t h, BOOL refused) {',
     '(void)h;(void)refused;return 1;}'),
    # fx-hlreturn round 3: paint.c's DC clipping of the windows that rose with
    # the foreground window. Without them an earlier display.c clips as it did.
    ('sdk/win32/user32/display.c',
     'BOOL u32_display_risen(const struct u32_window *w, const struct u32_window *peer, UINT above) {',
     '(void)w;(void)peer;(void)above;return 0;}'),
    ('sdk/win32/user32/display.c','uint64_t u32_display_key(const struct u32_window *w) {','(void)w;return 0;}'),
    # fx-hlreturn round 4: the scoped key pass (U32_KEY_PASS) and the desktop's
    # own foreground for DirectDraw. An earlier revision has no pass to open
    # and no claimed foreground: GetForegroundWindow's answer is the desktop's.
    ('sdk/win32/user32/display.c','struct u32_key_pass u32_display_keys_begin(BOOL open) {',
     'struct u32_key_pass p={0,0,0};(void)open;return p;}'),
    ('sdk/win32/user32/display.c','void u32_display_keys_end(struct u32_key_pass *pass) {','(void)pass;}'),
    ('sdk/win32/user32/input.c','uintptr_t W32API w32_user_display_foreground(void) {',
     'return (uintptr_t)u32_foreground;}'),
    # The claimed foreground itself (runtime.c), read by today's input.c and
    # input_bridge.c: an earlier runtime.c has none (never claimed).
    ('sdk/win32/user32/runtime.c','HWND u32_claimed',';'),
    # fx-hlperf3: the window-lookup counters of today's user32_test.c (the
    # O(1) lookup's test); an earlier runtime.c counts nothing.
    ('sdk/win32/user32/runtime.c','UINT u32_window_probes',';'),
    ('sdk/win32/user32/runtime.c','BOOL u32_window_hint_off',';'),
    # fx-hlreturn round 6: DirectDraw's show for a display mode. An earlier
    # display.c has none; its DirectDraw never asks for it.
    ('sdk/win32/user32/display.c','BOOL W32API w32_user_display_show_mode(uintptr_t h) {',
     'return ShowWindow((HWND)h,8);}'),
    # fx-hlreturn round 7: the end of that show's hold at SetDisplayMode's
    # return, and at an idle message wait (messages.c). An earlier display.c
    # holds nothing past its ShowWindow.
    ('sdk/win32/user32/display.c','void W32API w32_user_display_show_mode_end(uintptr_t h) {','(void)h;}'),
    ('sdk/win32/user32/display.c','BOOL u32_display_mode_idle(DWORD mask) {','(void)mask;return 0;}'),
    # fx-hostred2c round 2: the end of a pump's drain settles a deactivation
    # held for the activation that follows it (desktop.c pump). An earlier
    # input.c holds none.
    ('sdk/win32/user32/input.c','void u32_activate_drained(struct u32_thread *t) {','(void)t;}'),
)

def later_entries(out, substitute):
    # A function is found by its name and parenthesis, a variable (no
    # parenthesis) by its whole definition.
    missing=[head+body for unit,head,body in LATER_ENTRIES if ROOT/unit in substitute
             and (head.split('(')[0].split()[-1]+'(' if '(' in head else head+body)
             not in Path(substitute[ROOT/unit]).read_text()]
    if not missing:
        return []
    target=out/'later-entries.c'
    target.write_text('#include "%s"\n' % (ROOT/'sdk/win32/user32/internal.h')+'\n'.join(missing)+'\n')
    return [target]

def build_fixture(out, gl=False, extra_sources=(), extra_includes=(), extra_libraries=(), extra_flags=(), substitute=None):
    """Production USER, gdi32 and DirectDraw (native adapter included) with the
    fixture transports. Returns the ASan/UBSan binary."""
    from scripts.win32 import ddraw, gdi32
    out.mkdir(parents=True,exist_ok=True)
    session=json.loads((HERE/'session.json').read_text())
    vectors=[]
    for layout in ('us','it'):
        rows=[','.join(map(str,row[:-1]))+','+str(int(row[-1],16)) for row in session[layout]]
        vectors.append('static const unsigned '+layout+'[][6]={'+','.join('{'+r+'}' for r in rows)+'};')
    for key in ('scans','us','it'):
        vectors.append('static const unsigned vk_'+key+'[]={'+','.join(map(str,session['virtual_keys'][key]))+'};')
    (out/'session.h').write_text('\n'.join(vectors)+'\n')
    user32.icon_header(out)
    bitmap_header(out)
    flags=['clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror','-fno-pie',
        '-ffunction-sections','-fdata-sections','-fsanitize=address,undefined','-fno-sanitize-recover=all',
        # GetProcAddress binding calls exports through the importer's own
        # prototype (DWORD gdi32 handles), exactly as the PE32 build does.
        '-fno-sanitize=function','-I'+str(ROOT/'src/kernel/include'),
        # fx-safedisc round 7: the production USER and GDI locks with their
        # inline fast path (user32/internal.h U32_GUARD, gdi32/internal.h GDI_GUARD).
        '-DW32_LOCK_INLINE']
    flags += list(extra_flags)
    flags += ['-I'+str(path) for path in extra_includes]
    if gl:
        flags += ['-DU32_TEST_GL','-Wno-unused-function','-I'+str(ROOT/'sdk/libgl/vendor/include')]
    bridge=out/'kernel.o'
    subprocess.run([*flags,'-c',str(ROOT/'tests/host/win32/user32/kernel_bridge.c'),'-o',str(bridge)],check=True)
    objects=[bridge]
    sources=sorted((ROOT/'sdk/win32/user32').glob('*.c'))+user32.RICH_SOURCES+[
        ROOT/'apps/libdeskui/metafile.c',ROOT/'apps/libdeskui/clipboard.c',ROOT/'apps/libdeskui/clipfile.c',
        ROOT/'apps/wordpad/rich.c',ROOT/'apps/wordpad/rtf.c',ROOT/'apps/libdeskui/v3.c',ROOT/'apps/libdeskui/iconx.c',ROOT/'apps/libdeskui/clipstore.c',ROOT/'apps/desktop/protocol.c',ROOT/'apps/desktop/keymap.c',
        ROOT/'sdk/win32/services/bytes.c',HERE/'user32_test.c',ROOT/'tests/host/fullscreen_model_client.c',
        *[ROOT/'apps/w32srv'/n for n in ('registry.c','storage.c','directory.c','defaults.c','protocol.c','posix_io.c','progman.c','restart.c','shell_fs.c')]]
    rich_compiled=set()
    sources += list(extra_sources)
    if '-DHLMENU9_REPLAY' in extra_flags:
        sources.append(HERE/'hlmenu9_gdi.c')
    if substitute:  # fx-modeseam round 2: an earlier revision of a USER unit (comparison builds)
        sources=[substitute.get(source,source) for source in sources]+later_entries(out,substitute)
    for i,source in enumerate(sources):
        obj=out/f'{i}.o';objects.append(obj)
        extra=['-DCIUKI_USER_RICH'] if source in user32.RICH_SOURCES and source not in rich_compiled else []
        rich_compiled.add(source)
        subprocess.run([*flags,*extra,'-DW32_HOST_MODEL','-I'+str(ROOT/'sdk/win32/include'),'-I'+str(out),
            '-c',str(source),'-o',str(obj)],check=True)
    # gdi32/ddraw use DWORD handles: separate translation units, and any global
    # name USER also defines (FillRect, FrameRect...) stays private to them.
    engine=[ROOT/'sdk/win32/gdi32'/n for n in gdi32.SOURCES if not n.startswith('compiler')]
    engine+=[ROOT/'sdk/win32/ddraw'/n for n in ddraw.SOURCES]
    engine+=[ROOT/'tests/host/win32/ddraw/shim.c',HERE/'gdi_host.c',HERE.parent/'gdi_support.c',HERE.parent/'no_environment.c',HERE/'ddraw_seam.c']
    if substitute:
        engine=[substitute.get(source,source) for source in engine]
    if gl:
        import importlib.util
        spec=importlib.util.spec_from_file_location('q3gl',ROOT/'sdk/libgl/build.py')
        module=importlib.util.module_from_spec(spec);spec.loader.exec_module(module)
        gl_library=module.host_tinygl(sanitize=True)
        engine += sorted((ROOT/'sdk/win32/opengl32').glob('*.c'))
        engine += [ROOT/'sdk/libgl/software/renderer.c',HERE/'gl_host.c']
    defined=set()
    for obj in objects:
        nm=subprocess.run(['llvm-nm','--defined-only','--extern-only','-j',str(obj)],capture_output=True,text=True,check=True)
        defined|=set(nm.stdout.split())
    for i,source in enumerate(engine):
        obj=out/f'engine-{i}.o';objects.append(obj)
        subprocess.run([*flags,'-D_GNU_SOURCE','-DW32_HOST_MODEL','-fno-builtin','-I'+str(ROOT/'sdk/win32/include'),
            '-idirafter',str(ROOT/'sdk/sysroot-overlay/include'),'-c',str(source),'-o',str(obj)],check=True)
        nm=subprocess.run(['llvm-nm','--defined-only','--extern-only','-j',str(obj)],capture_output=True,text=True,check=True)
        clash=sorted(set(nm.stdout.split())&defined)
        if clash:
            subprocess.run(['llvm-objcopy',*[f'--localize-symbol={n}' for n in clash],str(obj)],check=True)
    binary=out/'user32'
    subprocess.run([*flags,'-no-pie','-Wl,--gc-sections',*map(str,objects),
        str(ROOT/'src/kernel/fs/path.c'),str(ROOT/'tests/host/proc/signal_legacy.c'),
        str(ROOT/'tests/host/proc/desktop_legacy.c'),*([str(gl_library),'-lm'] if gl else []),
        *map(str,extra_libraries),'-pthread','-ldl','-o',str(binary)],check=True)
    return binary

def run_fixture(out,binary):
    # The fixture's server state lives under build/host/win32/user32 (mkdtemp in
    # user32_test.c run()); create it so callers outside this module do not
    # depend on test discovery order.
    (ROOT/'build/host/win32/user32').mkdir(parents=True,exist_ok=True)
    trace=out/'trace.log'
    with trace.open('w') as log:
        result=subprocess.run([binary],stdout=log,stderr=subprocess.STDOUT,text=True,timeout=60,
            env=dict(os.environ,ASAN_OPTIONS='detect_leaks=0:detect_stack_use_after_return=0'))
    return result.returncode,trace.read_text()

class User32Tests(unittest.TestCase):
    def test_desktop_thread_layout(self):
        from tests.host.desktop.test_window_model import build_fixture as build_desktop
        from unittest.mock import patch
        import tempfile
        parent=ROOT/'build/host'; parent.mkdir(parents=True,exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='layout-wire-',dir=parent) as temp:
            out=Path(temp)
            producer=build_desktop(out)
            packets=out/'layout-packets.bin'
            produced=subprocess.run([str(producer),'--layout-wire',str(packets)],capture_output=True,text=True)
            print(produced.stdout+produced.stderr,end='')
            self.assertIn('PASS fx-revfix layout producer:',produced.stdout,produced.stderr)
            binary=build_fixture(out/'user')
            with patch.dict(os.environ,CIUKI_LAYOUT_WIRE_PATH=str(packets)):
                code,output=run_fixture(out,binary)
            self.assertEqual(code,0,output)
            self.assertIn('PASS fx-revfix desktop-to-USER:',output)
            print(output,end='')
            self.assertEqual(produced.returncode,0,produced.stdout+produced.stderr)

    def test_rectangular_icon_parser(self):
        out=ROOT/'build/host/win32/classaudit-icon'; out.mkdir(parents=True,exist_ok=True)
        user32.icon_header(out)
        binary=out/'icon'
        subprocess.run(['clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror',
                        '-DW32_HOST_MODEL','-ffunction-sections','-fdata-sections','-Wl,--gc-sections',
                        '-fsanitize=address,undefined','-fno-sanitize-recover=all',
                        '-I'+str(ROOT/'src/kernel/include'),'-I'+str(ROOT/'sdk/win32/include'),'-I'+str(out),
                        str(HERE/'classaudit_icon.c'),str(ROOT/'sdk/win32/services/bytes.c'),
                        str(ROOT/'apps/libdeskui/iconx.c'),str(ROOT/'sdk/win32/user32/iconpng.c'),
                        '-o',str(binary)],check=True)
        result=subprocess.run([str(binary)],capture_output=True,text=True)
        self.assertEqual(result.returncode,0,result.stdout+result.stderr)
        self.assertIn('PASS rectangular ICO',result.stdout)

    def test_gl_lease_failure(self):
        out=ROOT/'build/host/win32/user32-gl'
        code,output=run_fixture(out,build_fixture(out,gl=True))
        self.assertEqual(code,0,output)
        self.assertIn('PASS fx-fslife GL startup:',output)
        self.assertIn('PASS fx-glerror USER:',output)
        self.assertIn('TRACE fx-q3hang production GL',output)
        self.assertIn('TRACE fx-q3lease GL:',output)
        self.assertIn('PASS fx-alttab GL (Quake III)',output)
        self.assertIn('PASS fx-alttab round 2 Worms + Quake III:',output)
        self.assertIn('TRACE fx-alttab round 2 Worms window: after SetDisplayMode 0,0-640,480, minimised 0,0-640,480, restored 0,0-640,480',output)
        for mode in ('640x480x16','800x600x16','800x600x32'):
            self.assertIn('TRACE fx-hlfix OpenGL renderer '+mode+':',output)
        self.assertIn('[user32] display phase=cds-ready',output)
        self.assertIn('[user32] display phase=cds-lease',output)
        self.assertIn('[gl] wgl phase=create reason=ready',output)
        self.assertIn('[gl] wgl phase=make-current reason=ready',output)
        self.assertIn('TRACE fx-exitproc process detach: USER, GDI, DirectDraw and OpenGL locks of terminated threads never waited for, no state freed, no dead stack read',output)
        print(output,end='')
    def test_production_user32(self):
        out=ROOT/'build/host/win32/user32'
        code,output=run_fixture(out,build_fixture(out))
        self.assertEqual(code,0,output)
        # fx-w32user: DDE lParam pairs under the USER lock, freed pairs fail without ABA, four threads.
        self.assertIn('PASS fx-w32user DDE pairs:',output)
        self.assertRegex(output,r'TRACE fx-w32user DDE pairs threads=4 rounds=20000 handed=[1-9]\d* live_wrong=0 freed_ack_unpacked=0 freed_pair_unpacked=0 outputs_left=0')
        self.assertIn('PASS fx-fslife GL startup:',output)
        self.assertIn('PASS fx-glerror USER:',output)
        self.assertIn('PASS fx-hlblack USER resident present:',output)
        self.assertIn('PASS fx-hlblack2 USER resident coherence:',output)
        self.assertIn('PASS fx-hlblack3 USER:',output)
        self.assertIn('PASS fx-hlblack3 USER resident dialog:',output)
        self.assertIn('PASS fx-hlquit USER composition on a shown resident primary:',output)
        self.assertIn('PASS fx-hltrain USER:',output)
        self.assertIn('PASS fx-hltrain USER sections:',output)
        self.assertIn('PASS fx-hlshell round 2 USER:',output)   # primary_qualifies kept per window-tree generation
        # fx-hlmenu3: owned windows of a topmost window take its band; Load Game page and quit box on the lease.
        self.assertIn('PASS fx-hlmenu3 stacking:',output)
        self.assertIn('PASS fx-hlmenu3 USER:',output)
        self.assertIn('[user32] topmost-owned hwnd=',output)
        # fx-hlmenu3 round 2: the creation cost model, the bounded SetWindowLong and refused-allocation records.
        self.assertIn('PASS fx-hlmenu3 round 2 creation:',output)
        self.assertIn('PASS fx-hlmenu3 round 2 refused:',output)
        # fx-hlmenu4: a page and a hovered button reach the leased screen whole (bounded paint hold).
        self.assertIn('PASS fx-hlmenu4 USER:',output)
        # fx-hlmenu4 round 4 (review F1): the hold's deadline bounds the blocked thread's message wait.
        self.assertIn('PASS fx-hlmenu4 round 4 hold deadline:',output)
        self.assertIn('[user32] exstyle-topmost-kept hwnd=',output)
        self.assertLessEqual(output.count('[user32] exstyle-topmost-kept '),8)
        self.assertLessEqual(output.count('[user32] resident-refused '),8)
        self.assertIn('[user32] resident-refused kind=window reason=create ',output)
        self.assertIn('TRACE fx-os-metaview Win32 WMF/EMF publish, native expected pixels, WordPad adapter/RTF and CLP byte retention',output)
        self.assertIn('PASS fx-bc Win32 clipboard CP932, delayed CF_LOCALE, exact OEM bytes, cached handle and owner release',output)
        self.assertIn('PASS fx-cxstackrec clipboard: terminated RPC',output)
        self.assertIn('PASS fx-cxstackrec frame clip: terminated painter',output)
        self.assertIn('PASS USER production kernel queues and teardown',output)
        self.assertIn('PASS fx-u13demoshield USER GetDC(NULL):',output)
        self.assertIn('COST fx-scperf empty PeekMessage: window slots scanned per loop',output)   # round 2: empty PeekMessage
        # fx-turncost: the empty peek's scans cut, and its per-process record (2 s windows).
        self.assertIn('COST fx-turncost empty PeekMessage: windows=29 ',output)
        self.assertIn('TRACE fx-turncost empty-peek record written above',output)
        self.assertRegex(output,r'\[user32\] empty-peek pid=\d+ window_ms=2000 peeks=301 empty=301 polls=0 yields=0 calls=\d+ work_us=\d+ yield_us=\d+ max_us=\d+')
        self.assertIn('PASS fx-scperf round 3 USER: COVER route read without a capture',output)   # round 3: lease route without capture
        # fx-q3fps30: a thread alone in its input group makes no desktop request for key messages and input-state reads.
        self.assertIn('COST fx-q3fps30 thread input: 64 frames (2 key messages, 7 state reads each) sent 0 desktop requests',output)
        self.assertIn('PASS fx-q3fps30 USER thread input:',output)
        self.assertIn('PASS fx-hlperf USER: a repeated ClipCursor is not sent until the desktop changes the pointer state',output)   # trial upd12t Half-Life
        self.assertIn('COST fx-hlperf3 window lookups',output)   # fx-hlperf3 item 3: O(1) lookups, bounded passes
        self.assertIn('PASS fx-hlperf3 USER resize paper:',output)
        self.assertIn('PASS fx-hlperf3 review r1 USER window hints:',output)   # stale hint after destroy and slot reuse
        self.assertIn('PASS fx-hlfpsmerge USER highest slot destroyed:',output)   # the end stays, the tuple is cleared
        self.assertIn('PASS fx-deskfocus USER: a pointer state the desktop reduces or releases resets the cursor clip',output)   # fx-deskfocus
        self.assertIn('PASS fx-deskfocus round 2 USER: activation of another window keeps capture and clip inside the thread input',output)   # fx-deskfocus round 2
        self.assertIn('PASS fx-deskfocus round 3 USER: SetCapture from a background thread input is accepted and dormant',output)   # fx-deskfocus round 3
        # fx-scperf round 2: PeekMessage's yield (the fixture installs its own
        # backend) stays within the process: the production record's value.
        runtime=(ROOT/'sdk/win32/user32/runtime.c').read_text()
        body=runtime[runtime.index('static void yield_processor(void) {'):]
        body=body[:body.index('\n}\n')]
        self.assertIn('.action = W32_S_YIELD, .value = W32_S_YIELD_PROCESS',body)
        self.assertIn('PASS fx-ddraw8 LoadImage(LR_LOADFROMFILE|LR_CREATEDIBSECTION)',output)
        self.assertIn('PASS fx-ddraw8b CopyImage(LR_CREATEDIBSECTION) DIB section copies',output)
        self.assertIn('PASS fx-followups1 LoadImage(LR_LOADTRANSPARENT|LR_LOADMAP3DCOLORS)',output)
        self.assertIn('PASS fx-rtfm round 3 LoadImage(LR_LOADFROMFILE) icons:',output)
        self.assertIn('PASS fx-followups1 tooltips_class32 carries DESK_V3_TIP',output)
        self.assertIn('limits, fallbacks) and delivered as DESK_LAUNCH',output)   # g18_test.inc test_shell_about
        self.assertIn('TRACE fx-q3lease USER:',output)
        self.assertIn('PASS fx-alttab DirectDraw (StarCraft, Worms)',output)
        self.assertIn('PASS fx-wormsplay Worms Armageddon front end:',output)
        # fx-ddrawtop: the exclusive full-screen window is topmost as on Windows; the bounded band record.
        self.assertIn('PASS fx-ddrawtop DirectDraw exclusive window band:',output)
        self.assertIn('PASS fx-ddrawtop round 2 unowned MessageBox over the exclusive window:',output)
        self.assertIn('PASS fx-ddrawtop round 3 GL front before the first frame:',output)
        self.assertIn('PASS fx-ddrawtop round 4 unowned MessageBox over the game\'s owned topmost page:',output)
        self.assertIn('PASS fx-ddrawtop round 4 DirectDraw:',output)
        self.assertIn('PASS fx-ddrawtop round 5 game popups over its foreground topmost page:',output)
        for change in (1,2,3,4,5):
            self.assertRegex(output,r'\[ddraw\] exclusive-band hwnd=\d+ change=%d exstyle=\d+'%change)
            self.assertLessEqual(len(re.findall(r'\[ddraw\] exclusive-band hwnd=\d+ change=%d '%change,output)),4)
        self.assertIn('[user32] dialog-hidden hwnd=',output)
        # fx-wormsmatch (trial upd12r): Worms2 under its frame gets no WM_PAINT, the drain loop ends;
        # pointer events cost no window-server exchange; WM_MOUSEMOVE merged; trial records.
        self.assertIn('PASS fx-wormsmatch Worms Armageddon match:',output)
        self.assertIn('[user32] paint-unvalidated hwnd=',output)
        self.assertIn('[user32] click-delay hwnd=',output)
        self.assertIn('[ddraw] lease-frames window_ms=',output)
        self.assertIn(' front_locks=1 ',output)
        # fx-wormsmatch round 2: a palette step on an indexed scanout sends no frame.
        self.assertIn('TRACE fx-wormsmatch DirectX2D presentation, indexed scanout: ',output)
        self.assertIn('TRACE fx-wormsmatch DirectX2D presentation, converting scanout: ',output)
        self.assertIn('PASS fx-wormsmatch GetUpdateRect/GetUpdateRgn of a covered window: empty',output)
        # fx-wormsmouse (trial upd12t): SetCursorPos/GetCursorPos on the kernel's mouse route, desktop-path supersede.
        self.assertIn('PASS fx-wormsmouse USER routed SetCursorPos:',output)
        self.assertIn('PASS fx-wormsmouse USER: raced moves superseded, GetCursorPos reads the routed position',output)
        self.assertIn('PASS fx-cursorshm USER: clip, warp, legacy, 20000 concurrent reads and revoke',output)
        self.assertIn('PASS fx-wormsmouse USER desktop path:',output)
        # fx-wormsmouse round 3: refused route warps fail; the warp's receiver first; a merged warp's time.
        self.assertIn('PASS fx-wormsmouse round 3 USER: a warp the route refuses',output)
        self.assertIn('PASS fx-wormsmouse round 3 USER desktop path:',output)
        self.assertIn('PASS fx-wormsmouse round 3 USER: a warp over another process',output)
        # fx-wormsmouse round 4: WINDOW_AT answers by token, the desktop decides the receiver, no stale window
        # pointer across the wait, message positions apart from the cursor, input after the warp kept after it.
        self.assertIn('PASS fx-wormsmouse round 4 USER: DESK_V3_WINDOW_AT answers matched by request token',output)
        self.assertIn('PASS fx-wormsmouse round 4 USER: the desktop decides the warp',output)
        self.assertIn('PASS fx-wormsmouse round 4 USER: the window found before the desktop',output)
        self.assertIn('PASS fx-wormsmouse round 4 USER: a move from before the warp keeps its message position',output)
        self.assertIn('PASS fx-wormsmouse round 4 USER: a move the desktop sent after the warp',output)
        # fx-wormsmouse round 5: the warp in the desktop's order, the desktop names every receiver,
        # WindowFromPoint uses its answer, no record on a terminated thread's stack.
        self.assertIn('PASS fx-wormsmouse round 5 USER: a SetCursorPos takes effect where its RESULT is read',output)
        self.assertIn("PASS fx-wormsmouse round 5 USER: the desktop names every warp's receiver",output)
        self.assertIn("PASS fx-wormsmouse round 5 USER: WindowFromPoint takes the desktop's answer",output)
        self.assertIn('PASS fx-wormsmouse round 5 USER: a thread terminated in its DESK_V3_WINDOW_AT or DESK_V3_WARP wait',output)
        # fx-wormsmouse round 6: the receiver in the warp's own turn, no WindowFromPoint reuse, the local checks on
        # a named local window, a warp applied after its thread ended, no record leaked in a lease retry sleep.
        self.assertIn('PASS fx-wormsmouse round 6 USER: the desktop names the warp\'s receiver in the turn that applies it',output)
        self.assertIn('PASS fx-wormsmouse round 6 USER: WindowFromPoint keeps no answer',output)
        self.assertIn('PASS fx-wormsmouse round 6 USER: a window of this process the desktop names is checked',output)
        self.assertIn('PASS fx-wormsmouse round 6 USER: a warp whose thread ended before its RESULT still takes effect',output)
        self.assertIn('PASS fx-wormsmouse round 6 USER: a thread terminated in a lease\'s retry sleep leaves no request record',output)
        for mode in ('640x480x16','800x600x16','800x600x32'):
            self.assertIn('TRACE fx-hlfix GDI presenter '+mode+':',output)
            self.assertIn('TRACE fx-hlfix DirectDraw software renderer '+mode+':',output)
        self.assertIn('TRACE fx-hlplay round 3: a full-screen window on a 16- or 32-bit lease draws into a back buffer',output)
        self.assertIn('TRACE fx-hlplay round 4: a 16-bit lease of a 5:5:5 mode',output)
        self.assertIn('TRACE fx-hlplay round 2 DirectDraw RGB555 primary: 10 flips converted to RGB565 with no allocation per frame',output)
        self.assertIn('TRACE fx-hlplay round 4 DirectDraw on a 5:5:5 lease: primary and GetDisplayMode report 7C00/3E0/1F',output)
        self.assertIn('PASS IMM production USER:',output)
        self.assertIn('PASS w32r4 deactivation bounded:',output)  # fx-gap61 w32r4 richole stall
        self.assertIn('PASS fx-hlnew CDS with held input: lease granted, carrier foreground',output)  # trial upd12o Half-Life New Game
        self.assertIn('PASS fx-instfocus MessageBox focus and keys:',output)  # acc-installers inno2/inno3
        self.assertIn('PASS fx-hlfinish Enter presses Fine on a hidden-then-shown modeless page',output)  # acc-hl 79aafa7d
        self.assertIn('PASS fx-hostred2c an activation the thread requests while another of its windows is active is one transfer',output)  # host-sweep test_help_deployment
        self.assertIn('PASS fx-hostred2c round 2 an activation the window manager starts inside the thread is one transfer',output)  # review rv-hostred2c
        self.assertIn('PASS fx-bksp Backspace/Tab/Enter/Esc/Ctrl/keypad WM_CHAR:',output)  # owner 2026-11-23 installers
        self.assertIn('PASS fx-t23logs EndDialog: an ended modeless prompt',output)  # trial boot 58 Half-Life
        self.assertIn('PASS fx-t23logs X1 USER:',output)  # trial boot 58: no WinEvent publication without a subscriber
        self.assertNotIn('imm32.dll!',output)
        self.assertIn('[win32] exit pid=',output)
        for line in ('TRACE window order','TRACE display seam','TRACE lifecycle','TRACE SystemParametersInfo',
                     'TRACE CF_BITMAP','TRACE DrawIconEx','TRACE palette callbacks','TRACE ddraw on USER seam'):
            self.assertIn(line,output)
        self.assertIn('PASS USER windows messages input paint clipboard',output)
        # hlmenu2: RedrawWindow invalidates the tree, then paints parents first (Wine 10.0 redraw_window)
        self.assertIn('PASS hlmenu2 RedrawWindow: the tree is invalidated first, then painted parent first',output)
        # fx-gamemenus: hidden, moved and destroyed windows of a leased program are recomposed on the screen
        for bpp in (16,32):
            self.assertIn('TRACE fx-gamemenus exposure %d bpp: hide=1 hidden-child=1 box=1 move=1 destroy=1'%bpp,output)
        self.assertIn('TRACE fx-gamemenus message box 16 bpp: body=1 buttons=1 closed=1',output)
        self.assertIn('[user32] lease-expose hwnd=',output)
        # fx-inst-engines: more than 64 registered classes (the Unreal setup asserted on the 65th).
        self.assertIn('TRACE fx-inst-engines class table: 300 classes registered, windowed and unregistered',output)
        # fx-inst-engines round 3: Setup Factory 6's 0 x 0 captioned frame; Gentee's disabled focused button.
        self.assertIn('TRACE fx-inst-engines empty client area: shown, invalidated, no WM_PAINT; the PeekMessage loop ends',output)
        self.assertIn('TRACE fx-inst-engines EnableWindow(FALSE): WM_CANCELMODE, the disabled window loses the focus',output)
        # fx-t31-ddraw: hidden windows are never painted synchronously (hl.exe video options).
        self.assertIn('TRACE fx-t31-ddraw hidden windows:',output)
        # fx-deskaccel round 2: ScrollWindowEx/ScrollDC hints (DESK_SCROLL).
        self.assertIn('TRACE fx-deskaccel scroll hint:',output)
        self.assertIn('TRACE fx-t31-ddraw review: shown window repaints its children',output)
        self.assertIn('TRACE fx-exitproc process detach: USER, GDI, DirectDraw locks of terminated threads never waited for, no state freed, no dead stack read',output)
        self.assertIn('TRACE fx-exitq3b victim cleanup: send frame of a thread terminated in its window procedure released',output)
        # fx-mdi (WM-15, KB-5, KB-9): mdi_test.inc
        for part in ('creation','activation','keyboard','maximize','arrangement','window menu',
                     'mouse','Alt+Hyphen','misc','conformance','review'):
            self.assertIn('TRACE fx-mdi '+part+':',output)
        self.assertIn('PASS fx-mdi MDICLIENT, DefFrameProc, DefMDIChildProc, CreateMDIWindow, TranslateMDISysAccel',output)
        self.assertIn('TRACE fx-os-mdi boundaries:',output)
        self.assertIn('TRACE fx-os-mdi drag:',output)
        for part in ('cancellation', 'repaint', 'bordered client'):
            self.assertIn('TRACE fx-os-mdi review '+part+':',output)
        # fx-winpos: winpos_test.inc
        for part in ('child','track sizes','states','SWP_NOREDRAW','enumeration','top-level','menu bar'):
            self.assertIn('TRACE fx-winpos '+part+':',output)
        self.assertIn('PASS fx-winpos WM_WINDOWPOSCHANGING/CHANGED, WM_GETMINMAXINFO, EnumThreadWindows',output)
        # fx-w32resize: the desktop's move/size loop over USER (w32resize_test.inc).
        self.assertIn('RESULT fx-w32resize USER failures=0',output)
        self.assertIn('TRACE fx-w32resize full drag: 10 steps, 10 WM_SIZING, 10 WM_SIZE,',output)
        self.assertIn('TRACE fx-w32resize exposure:',output)
        self.assertIn('TRACE fx-w32resize client drag:',output)
        self.assertIn('PASS fx-w32resize USER:',output)
        self.assertRegex(output,r'\[user32\] sizemove hwnd=\d+ kind=size edge=8 full=1 outcome=accepted ms=\d+ steps=10 adjusted=1 ')
        # fx-xprocwin: xprocwin_test.inc
        for part in ('queries','requests','receiver','publication','round 2','round 2 receiver','round 3','round 4','round 5','round 6'):
            self.assertIn('TRACE fx-xprocwin '+part+':',output)
        self.assertIn('PASS fx-xprocwin another process\'s windows',output)
        # fx-gap61 w32r4: Windows 98 USER32 functions ported from Wine 10.0 (w32r4_test.inc).
        for part in ('GetCursorInfo','GetGUIThreadInfo','GetTitleBarInfo','FlashWindowEx','GetScrollBarInfo',
                     'SendMessageCallback','InSendMessageEx','BroadcastSystemMessage','EnumProps(Ex)A/W',
                     'GetWindowModuleFileNameA/W','RealChildWindowFromPoint, Get/SetClassWord',
                     'Get/SetInternalWindowPos','TileChildWindows','SetWindowsHookW, EditWndProc',
                     'ChangeMenuA/W, MenuItemFromPoint','DrawCaption','SwapMouseButton','Get/SetMessageExtraInfo',
                     'EnumDisplaySettingsExA, ChangeDisplaySettingsExA, EnumDisplayDevicesA','DDEML: KeepStringHandle','RegisterHotKey/UnregisterHotKey'):
            self.assertIn('TRACE fx-gap61 w32r4 '+part,output)
        self.assertIn('TRACE fx-sshchk round 5 SETTING_CHANGED -> WM_SETTINGCHANGE "ShellState" to top-level windows only',output)
        self.assertIn('TRACE fx-sshchk round 6 HWND_BROADCAST: top-level windows of every process (directory), strings copied',output)
        self.assertIn('TRACE fx-sshchk round 7 async pointer messages: ERROR_MESSAGE_SYNC_ONLY',output)
        self.assertIn('TRACE fx-sshchk round 8 SetSysColors: one DESK_SYSCOLORS request',output)
        self.assertIn('TRACE fx-sshchk round 7 SETTING_CHANGED topics',output)
        self.assertIn('PASS fx-gap61 w32r4 Windows 98 USER32 ports from Wine 10.0',output)
        # fx-d3d89 round 3: DeviceString from the table gl_adapter_query uses (user32_test.c).
        self.assertIn('TRACE fx-d3d89 round 3 EnumDisplayDevices DeviceString uses the adapter_names.inc table',output)
        # fx-d3d89 round 4 (decision 5): the whole product string, '?' for each byte outside printable ASCII.
        self.assertIn('TRACE fx-d3d89 round 4 DeviceString gives the whole product string, ASCII-safe',output)
        self.assertIn('TRACE fx-wormsw16 AnyPopup: visible owned top-level window only',output)
        self.assertIn('TRACE fx-wormsauto foreign windows: GetWindow desktop walk across processes in EnumWindows order',output)
        self.assertIn('TRACE fx-wormsauto held DC resize: surface resized at once',output)
        self.assertIn('owner and first child across processes',output)
        self.assertIn('TRACE Fonts machine notification: two processes, three owning UI threads, top-level only, zero parameters, coalesced',output)
        for line in ('idle requests=0 elapsed_ms=1000 wait_enrollments=1',
                     'timer=10 latency_ms=0', 'timer=55 latency_ms=0',
                     'timer=1000 latency_ms=0', 'PostMessage latency_ms=0',
                     'SendMessage latency_ms=1', 'paint latency_ms=0'):
            self.assertIn('TRACE fx-w32idle '+line,output)
        self.assertIn('TRACE fx-w32idle disconnected session wake drained, application timeout preserved',output)
        self.assertIn('GUI process with latch 0 calls; post (thread, process), filter, session, quit, due timer, 3 s guard, no page',output)   # fx-q3msg
        self.assertIn('TRACE fx-acc-q3hung idle PING: owner replies, foreign thread defers, application timeout=6000 ms',output)
        self.assertIn('TRACE fx-q3ping PING in a message wait: GetMessage, MsgWait timeout=500, PeekMessage+Sleep, DialogBox, second thread answered',output)
        for line in ('timer publication race: 10/55/1000 ms, no sleep',
                     'nested session duplicate consumed, callback once, timeout=30 ms',
                     'repeated internal wakes: queue checked, finite timeout=7 ms',
                     'observed due timer: waits for new input, no spin'):
            self.assertIn('TRACE fx-w32idle-r2 '+line,output)
        print(output,end='')

    def test_public_pe32_layout(self):
        out=ROOT/'build/host/win32/user32';out.mkdir(parents=True,exist_ok=True)
        source=out/'layout.c'
        source.write_text('#include <w32/user_surface.h>\n'
            '_Static_assert(sizeof(MSG)==28,"MSG");\n'
            '_Static_assert(sizeof(WNDCLASSA)==40,"WNDCLASSA");\n'
            '_Static_assert(sizeof(WNDCLASSEXA)==48,"WNDCLASSEXA");\n'
            '_Static_assert(sizeof(CREATESTRUCTA)==48,"CREATESTRUCTA");\n'
            '_Static_assert(sizeof(PAINTSTRUCT)==64,"PAINTSTRUCT");\n'
            '_Static_assert(sizeof(ICONINFO)==20,"ICONINFO");\n'
            '_Static_assert(sizeof(struct u32_surface)==24,"surface");\n'
            '_Static_assert(__builtin_offsetof(struct u32_gdi,window_pixel_format)==36,"GDI v1 prefix");\n'
            '_Static_assert(__builtin_offsetof(struct u32_gdi,visible)==40,"GDI v2 prefix");\n'
            '_Static_assert(__builtin_offsetof(struct u32_gdi,retarget)==44,"GDI v3 prefix");\n'
            '_Static_assert(__builtin_offsetof(struct u32_gdi,touched)==48,"GDI v4 prefix (fx-wormsauto retarget)");\n'
            '_Static_assert(__builtin_offsetof(struct u32_gdi,move)==52,"GDI v5 prefix (fx-hlplay touched)");\n'
            '_Static_assert(__builtin_offsetof(struct u32_gdi,copy)==56,"GDI v6 prefix (fx-hlplay round 2 move)");\n'
            '_Static_assert(sizeof(struct u32_gdi)==60,"GDI v7 interface (fx-hlplay round 3 copy)");\n'
            # fx-hlmenu: the lease record every consumer (DirectDraw, opengl32)
            # must share; opengl32's private 7-word copy overflowed by 4 bytes.
            '_Static_assert(sizeof(struct dd_lease)==32,"lease record (fx-hlplay round 4 format)");\n')
        subprocess.run(['clang','--target=i686-pc-windows-msvc','-ffreestanding','-Wall','-Wextra','-Werror',
            '-I'+str(ROOT/'sdk/win32/include'),'-I'+str(ROOT/'src/kernel/include'),
            '-c',str(source),'-o',str(out/'layout.obj')],check=True)

    @unittest.skipIf(os.environ.get('CIUKI_SKIP_I386')=='1',
                     'PE store includes the i386 OpenWatcom tool; lead reruns outside sandbox')
    def test_real_pe_census_and_unicode_exports(self):
        from scripts.win32 import builtins,census,stubs
        out=ROOT/'build/host/win32/user32/store'
        manifest=builtins.build(out)
        self.assertGreater(stubs.verify_store(manifest),0)
        record=json.loads((out/'user32-coverage.json').read_text())
        exports={n for e in census.inspect((out/'user32.dll').read_bytes())['exports'] for n in e['names']}
        self.assertTrue({row['name'] for row in record['exports']}<=exports)
        self.assertTrue(set(record['unicode_stubs'])<=exports)
        self.assertTrue({'GetMessageA','SendMessageA','BeginPaint','CiukiUserSetGdi','w32_user_display_lease',
            'w32_user_display_release','w32_user_display_poll','w32_user_display_clip','w32_user_thread_cleanup','w32_user_thread_exit',
            'ChangeDisplaySettingsW','ChangeDisplaySettingsExW','EnumDisplayDevicesW',
            'EnumDisplaySettingsW','EnumDisplaySettingsExW','EnumDisplayMonitors'}<=exports)
        # Amendment 1 item 3: USER and kernel32 (advapi32: test_registry) share
        # one service endpoint through ntdll's w32_server_exchange, which holds
        # FastPebLock across the whole BEGIN/WRITE/READ transaction.
        for dll in ('user32','kernel32'):
            imports=census.inspect((out/(dll+'.dll')).read_bytes())['imports']
            self.assertTrue(any(i['dll'].lower()=='ntdll.dll' and 'w32_server_exchange' in i['symbols'] for i in imports),dll)
        self.assertTrue(all(row['status'] in ('implemented','W21 stub') for row in record['exports']))
        # W21 failures must return through their declared ABI; no placeholder trap.
        source=(out/'user32-objects/remainder.c').read_text()
        self.assertNotIn('__builtin_trap',source)
        self.assertIn('SetLastError(120)',source)
        # Display settings are real implementations now. The opt-in
        # Unicode-refusal shim must still use their minus-one failure ABI.
        wide=(out/'user32-objects/user32-wide.c').read_text()
        for name in ('ChangeDisplaySettingsW','ChangeDisplaySettingsExW'):
            self.assertEqual(user32.failure_return(name),'(uintptr_t)-1')
            self.assertIn('"'+name+'",4)',wide)
        spec=user32.inventory()
        self.assertEqual(spec['GetMessageW'],('stdcall',16))
        self.assertEqual(spec['wsprintfA'],('varargs',8))

        # Execute the generated production stub bodies through their actual
        # native model prototypes. PE32 layout/stack arities are checked above.
        import re
        # Menu APIs are implemented by f5-10C; WaitForInputIdle, GetMessageW
        # and the DDEML by f5-20B. The remaining typed refusals.
        # (fx-hlrun implements ExcludeUpdateRgn.)
        # (fx-gap61 w32r4 implements RegisterHotKey; BlockInput stays a typed stub.)
        targets={'BlockInput':0}
        definition=(out/'user32.def').read_text()
        declarations=[];calls=[]
        for i,(name,value) in enumerate(targets.items()):
            match=re.search(r'^ '+name+r'=_?(u32_stub_\d+)@(\d+)(?: @\d+)?$',definition,re.M)
            self.assertIsNotNone(match,name)
            count=int(match[2])//4
            declarations.append('extern uintptr_t '+match[1]+'('+','.join(['uintptr_t']*count)+');')
            call=match[1]+'('+','.join(['0']*count)+')'
            expected='(uintptr_t)-1' if value<0 else str(value)
            calls.append('for(int repeat=0;repeat<2;repeat++){last=0;if('+call+'!='+expected+'||last!=120)return '+str(i+1)+';}')
        driver=out/'typed-w21.c'
        driver.write_text('#include <w32/kernel32.h>\n#include <stdio.h>\n'
            'static unsigned last,diagnostics; void SetLastError(DWORD n){last=n;}\n'
            'void w32_diag(const char *event,const char *dll,const char *name){(void)event;(void)dll;(void)name;diagnostics++;}\n'
            +'\n'.join(declarations)+'\nint main(void){'+''.join(calls)+
            'if(diagnostics!='+str(len(targets))+')return 99;puts("PASS typed USER W21 failure returns");return 0;}\n')
        binary=out/'typed-w21'
        subprocess.run(['clang','-std=c17','-O1','-Wall','-Wextra','-Werror','-DW32_HOST_MODEL',
            '-fsanitize=address,undefined','-fno-sanitize-recover=all',
            '-I'+str(ROOT/'sdk/win32/include'),'-I'+str(ROOT/'src/kernel/include'),
            str(out/'user32-objects/remainder.c'),str(driver),'-o',str(binary)],check=True)
        result=subprocess.run([binary],capture_output=True,text=True,
            env=dict(os.environ,ASAN_OPTIONS='detect_leaks=0'))
        self.assertEqual(result.returncode,0,result.stdout+result.stderr)
        self.assertIn('PASS typed USER W21 failure returns',result.stdout)
