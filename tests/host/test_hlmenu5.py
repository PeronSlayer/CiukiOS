"""Boot 164 regressions on production desktop/USER, without a VM or image.

The immutable directive base is used to prove the regressions, with the same
fixtures and headers. ASAN_OPTIONS is inherited; sandbox callers explicitly
set detect_leaks=0, the lead can rerun with LeakSanitizer enabled.
"""
import os
from pathlib import Path
import resource
import subprocess
import unittest

ROOT=Path(__file__).resolve().parents[2]
OUT=ROOT/'build/host/hlmenu5'
BASE='0855ce06a'


def no_core():
    resource.setrlimit(resource.RLIMIT_CORE,(0,0))


def user_env():
    # The production fixture uses makecontext/swapcontext. Match its existing
    # UAR setting without changing the caller's LeakSanitizer policy.
    env=dict(os.environ)
    options=env.get('ASAN_OPTIONS','')
    env['ASAN_OPTIONS']=(options+':' if options else '')+'detect_stack_use_after_return=0'
    return env


def run(binary,case,user=False):
    env=user_env() if user else dict(os.environ)
    if user:
        env['CIUKI_HLMENU5_ONLY']=case
    return subprocess.run([str(binary)]+([] if user else ['--hlmenu5-only']),
                          env=env,capture_output=True,text=True,timeout=180,preexec_fn=no_core)


def old_sources(names, revision=BASE):
    result={}
    for name in names:
        source=ROOT/name
        target=OUT/'base'/revision/name
        target.parent.mkdir(parents=True,exist_ok=True)
        content=subprocess.check_output(['git','show',revision+':'+name],cwd=ROOT,text=True)
        if name=='src/kernel/proc/process.c' and 'void proc_check_last_application_thread(' not in content:
            content+='\nvoid proc_check_last_application_thread(struct process *p) {(void)p;}\n'
        if name=='sdk/win32/user32/gdi_bridge.c' and 'void u32_host_bindings_hold(' not in content:
            content+='\n#ifdef W32_HOST_MODEL\nvoid u32_host_bindings_hold(void (*preempt)(void)) {bindings_enter();preempt();bindings_leave();}\n#endif\n'
        if name=='sdk/win32/user32/presentation.c' and 'volatile DWORD u32_drawing_pending;' not in content:
            content+='\nvolatile DWORD u32_drawing_pending;\n'
        # Round 5 split shared-surface publication from native retirement.
        # Historical implementations wrote the shared backing immediately;
        # keep exactly that behavior when linking them with current callers.
        if name=='sdk/win32/user32/display.c' and 'BOOL u32_display_publish(' not in content:
            content+='\nBOOL u32_display_publish(struct u32_window *w) {(void)w;return 1;}\n'
        # Older paint schedulers observed DCs only at presentation. These
        # compatibility no-ops let today's call sites link without adding
        # the new synchronous-callback accounting to an immutable baseline.
        if name=='sdk/win32/user32/paint.c' and 'void u32_paint_callback(' not in content:
            content+='\nvoid u32_paint_callback(HWND h,BOOL enter) {(void)h;(void)enter;}\n'
            content+='''
void u32_paint_show_done(HWND *h) {
    struct u32_window *w=*h ? u32_window(*h) : 0;
    if(w) {w->paint_show_pending=0;w->paint_first_show_at=u32_ticks();
           if(!w->paint_first_show_at)w->paint_first_show_at=1;}
}
'''
        # Preserve relative includes of substituted translation units.
        if name=='sdk/win32/user32/paint.c' and 'void u32_paint_show_ready(' not in content:
            content+='\nvoid u32_paint_show_ready(struct u32_window *w) {(void)w;}\n'
        # A historical painter has no independent deadline scheduler. Keep
        # it idle rather than backporting the fixed mechanism to a control.
        if name=='sdk/win32/user32/paint.c' and 'DWORD u32_presentation_due(' not in content:
            content+='\nDWORD u32_presentation_due(void) {return 0xffffffffu;}\n'
        if name=='sdk/win32/user32/gdi_bridge.c' and 'BOOL u32_gdi_defer_output(' not in content:
            content+='''
BOOL u32_gdi_defer_output(void(W32API *emit)(const void *),const void *data,DWORD size) {
    (void)emit;(void)data;(void)size;return 0;
}
'''
        if name=='sdk/win32/user32/runtime.c' and 'BOOL u32_output_pending;' not in content:
            content+='''
BOOL u32_output_pending;
BOOL u32_defer_line(const char *line) {(void)line;return 0;}
BOOL u32_gdi_diagnostic(const char *line,const char *phase) {(void)line;(void)phase;return 0;}
void u32_notice(const char *event,const char *detail) {w32_diag(event,"user32.dll",detail);}
void u32_paint_report_pending(void) {}
void u32_ui_record(const struct ciuki_w32_ui_diagnostic *ui) {
    struct ciuki_w32_diagnostic a={.header={1,sizeof(a),W32_DIAGNOSTIC,0},.kind=CIUKI_W32_DIAG_UI};
    w32_copy(a.payload,ui,sizeof(*ui));u32_backend.call(&a,sizeof(a));
}
'''
        # Value-only diagnostics are new private runtime helpers. Historical
        # runtimes retain their original synchronous output/release behavior.
        if name=='sdk/win32/user32/runtime.c' and 'UINT u32_deferred_count;' not in content:
            content+='''
UINT u32_deferred_count;
void u32_defer_first_show(HWND h,DWORD tid,DWORD start,DWORD end,BOOL visible) {
    (void)h;(void)tid;(void)start;(void)end;(void)visible;
}
'''
        # fx-hlreturn round 6: today's v3 fixture and desktop loop read the
        # next end of a DESK_V3_PLACE_MODE hold; a historical client.c holds
        # no window (UINT64_MAX: none), as before that protocol bit existed.
        if name=='apps/desktop/client.c' and 'uint64_t desk_mode_show_deadline(' not in content:
            content+='\nuint64_t desk_mode_show_deadline(const struct desktop *d) {(void)d;return UINT64_MAX;}\n'
        # fx-hlfps: today's units find windows through runtime.c's handle
        # index and visit the slots in use through its live bits. A
        # historical runtime searches every slot and never lowers the end:
        # every slot below that end counts as in use, as its own loops did.
        # A historical windows.c linked with today's runtime enters and
        # removes its windows in the index where it sets and clears them.
        if name=='sdk/win32/user32/runtime.c' and 'u32_window_live[' not in content:
            content+='''
uint32_t u32_window_live[U32_WINDOWS / 32] = {[0 ... U32_WINDOWS / 32 - 1] = 0xffffffffu};
UINT u32_window_serial = 1;
void u32_window_index_add(struct u32_window *w) {
    UINT slot = (UINT)(w - u32_windows);
    if (slot < U32_WINDOWS && slot + 1 > u32_window_end) u32_window_end = slot + 1;
}
void u32_window_index_drop(struct u32_window *w) {(void)w;}
void u32_window_end_trim(void) {}
'''
        if name=='sdk/win32/user32/windows.c' and 'u32_window_index_add(' not in content:
            create='w->handle = (HWND)(uintptr_t)r.key;'
            destroy='u32_free(w->extra);\n  w32_fill(w, 0, sizeof(*w));'
            assert content.count(create)==1 and content.count(destroy)==1, revision+': windows.c index hooks'
            content=content.replace(create,create+' u32_window_index_add(w);')
            content=content.replace(destroy,'u32_free(w->extra);\n  u32_window_index_drop(w);\n  w32_fill(w, 0, sizeof(*w));')
        # fx-hlfps: today's paint.c asks whether a paint scan is open before
        # it opens its own (display.c); a historical display.c answers from
        # its scan state, or has none.
        if name=='sdk/win32/user32/display.c' and 'BOOL u32_paint_scanning(' not in content:
            if 'scan.active = begin' in content:
                content+='\nBOOL u32_paint_scanning(void) {return scan.active;}\n'
            else:
                content+='\nBOOL u32_paint_scanning(void) {return 0;}\nvoid u32_paint_scan(BOOL begin) {(void)begin;}\n'
        for line in content.splitlines():
            if line.startswith('#include "'):
                leaf=line.split('"')[1]
                actual=source.parent/leaf
                if actual.exists():
                    content=content.replace('"'+leaf+'"','"'+str(actual.resolve())+'"')
        target.write_text(content)
        result[source]=target
    return result


def old_gdi_sources(revision):
    """An immutable GDI engine with matching private layouts, never a mix
    of old object/driver internals and today's raster helpers."""
    from scripts.win32 import gdi32
    names=['sdk/win32/gdi32/'+n for n in gdi32.SOURCES if not n.startswith('compiler')]
    names += ['sdk/win32/gdi32/internal.h','sdk/win32/gdi32/wine_dib.h','sdk/win32/gdi32/native_font.c']
    old=old_sources(names,revision)
    for original,target in old.items():
        content=target.read_text()
        for header in ('internal.h','wine_dib.h'):
            current=ROOT/'sdk/win32/gdi32'/header
            content=content.replace('"'+str(current)+'"','"'+str(old[current])+'"')
        target.write_text(content)
    return old


class Hlmenu5Tests(unittest.TestCase):
    def test_round2_pointer_owner(self):
        from tests.host.desktop.test_v3 import build_fixture
        fixed=build_fixture(OUT/'round2-desktop',dict(os.environ))
        result=subprocess.run([fixed,'--hlmenu5-pointer-only'],env=dict(os.environ),
                              capture_output=True,text=True,timeout=60)
        self.assertEqual(result.returncode,0,result.stdout+result.stderr)
        print(result.stdout,end='',flush=True)
        base=build_fixture(OUT/'round2-desktop-base',dict(os.environ),substitute=old_sources(
            ('apps/desktop/input.c',),'5004af9d9'))
        rejected=subprocess.run([base,'--hlmenu5-pointer-only'],env=dict(os.environ),
                                capture_output=True,text=True,timeout=60,preexec_fn=no_core)
        self.assertNotEqual(rejected.returncode,0,rejected.stdout+rejected.stderr)
        self.assertIn('CIUKI_INPUT_LEASE_CLIP',rejected.stderr)
        print('PASS fx-hlmenu5 M2 rejected by 5004af9d9',flush=True)

    def test_round2_user(self):
        from tests.host.win32.user32.test_user32 import build_fixture
        fixed=build_fixture(OUT/'round2-user32')
        cases=('paint-bound','paint-independent','paint-independent-native','paint-independent-retry',
               'borrow','resident','resident-no-offscreen')
        for case in cases:
            with self.subTest(case=case):
                result=run(fixed,case,user=True)
                self.assertEqual(result.returncode,0,result.stdout+result.stderr)
                self.assertIn('PASS fx-hlmenu5 USER',result.stdout)
                print(result.stdout,end='',flush=True)
        names=('sdk/win32/user32/paint.c','sdk/win32/user32/display.c','sdk/win32/user32/windows.c')
        for revision,rejected_cases in (('03e060bd5',('paint-bound',)),
                                         ('5004af9d9',('paint-independent','paint-independent-native','borrow'))):
            base=build_fixture(OUT/('round2-user32-'+revision),substitute=old_sources(names,revision))
            for case in rejected_cases:
                rejected=run(base,case,user=True)
                self.assertNotEqual(rejected.returncode,0,revision+' unexpectedly passes '+case+'\n'+rejected.stdout+rejected.stderr)
                self.assertIn('USER CHECK',rejected.stdout+rejected.stderr)
                print('PASS fx-hlmenu5 Round 2 '+case+' rejected by '+revision,flush=True)
            if revision=='5004af9d9':
                # sync_window already refreshes the display cache before
                # the child erase, including its deferred-sync path. Do
                # not invent a base failure for a path already protected.
                result=run(base,'resident-no-offscreen',user=True)
                self.assertEqual(result.returncode,0,result.stdout+result.stderr)
                self.assertIn('M4 first-show no_offscreen=1 visible_bad=0',result.stdout)
                print('PASS fx-hlmenu5 M4 first show already protected by 5004af9d9 sync_window',flush=True)

    def test_kernel_geometry_input(self):
        from tests.host.test_lease_input import LeaseInputTests, OUT as LEASE_OUT
        LeaseInputTests('test_kernel_routing').test_kernel_routing()
        print('PASS fx-hlmenu5 kernel input geometry and complete routing suite',flush=True)
        old=old_sources(('src/kernel/proc/lease_input.c',))
        source=OUT/'lease-input-base.c'
        source.write_text((ROOT/'tests/host/lease_input_test.c').read_text().replace(
            '"src/kernel/proc/lease_input.c"','"'+str(next(iter(old.values())))+'"'))
        binary=OUT/'lease-input-base'
        subprocess.run(['clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror',
                        '-fsanitize=address,undefined','-I',str(ROOT/'src/kernel/include'),
                        '-I',str(LEASE_OUT),'-I',str(ROOT),'-I',str(ROOT/'tests/host'),
                        str(source),str(ROOT/'tests/host/entropy/unavailable_stub.c'),
                        '-o',str(binary)],check=True)
        rejected=subprocess.run([binary],env=dict(os.environ),capture_output=True,
                                text=True,timeout=60,preexec_fn=no_core)
        self.assertNotEqual(rejected.returncode,0,rejected.stdout+rejected.stderr)
        self.assertIn('input renewal position=1000,700 screen=640x480',rejected.stdout)
        self.assertIn('FAIL ',rejected.stderr+rejected.stdout)
        print('PASS fx-hlmenu5 kernel input geometry rejected by '+BASE,flush=True)

    def test_kernel_black_input(self):
        from tests.host.test_presenter_display import PresenterTests
        binary,env=PresenterTests().build('tests/host/hlmenu5_kernel_test.c',[
            '-fsanitize=address,undefined',str(ROOT/'src/kernel/core/display_present.c'),'-ldl'])
        env.update(os.environ)
        result=subprocess.run([binary],env=env,capture_output=True,text=True,timeout=60)
        self.assertEqual(result.returncode,0,result.stdout+result.stderr)
        print(result.stdout,end='',flush=True)
        old=old_sources(('src/kernel/core/display_present.c',))
        binary,env=PresenterTests().build('tests/host/hlmenu5_kernel_test.c',[
            '-fsanitize=address,undefined',str(next(iter(old.values()))),'-ldl'])
        env.update(os.environ)
        result=subprocess.run([binary],env=env,capture_output=True,text=True,timeout=60,preexec_fn=no_core)
        self.assertNotEqual(result.returncode,0,result.stdout+result.stderr)
        self.assertIn('input_disarms',result.stderr)
        print('PASS fx-hlmenu5 kernel black route rejected by '+BASE,flush=True)

    def test_desktop_boot164(self):
        from tests.host.desktop.test_v3 import build_fixture
        env=dict(os.environ)
        fixed=build_fixture(OUT/'desktop',env)
        result=run(fixed,'all')
        self.assertEqual(result.returncode,0,result.stdout+result.stderr)
        self.assertIn('PASS fx-hlmenu5 desktop boot164',result.stdout)
        print(result.stdout,end='',flush=True)
        base=build_fixture(OUT/'desktop-base',env,substitute=old_sources(
            ('apps/desktop/client.c','apps/desktop/input.c')))
        rejected=run(base,'all')
        self.assertNotEqual(rejected.returncode,0,rejected.stdout+rejected.stderr)
        self.assertIn('Assertion',rejected.stderr)
        print('PASS fx-hlmenu5 desktop boot164 rejected by '+BASE,flush=True)

    def test_raster_batch(self):
        from tests.host.win32.test_gdi32 import Gdi32Tests
        Gdi32Tests.setUpClass()
        checked=subprocess.run([Gdi32Tests.program,'resident'],env=dict(os.environ),capture_output=True,text=True,timeout=60)
        self.assertEqual(checked.returncode,0,checked.stdout+checked.stderr)
        result=checked.stdout
        self.assertIn('eight clipped pieces, one upload',result)
        print(result,end='',flush=True)
        old=old_gdi_sources(BASE)
        binary=OUT/'gdi-base'
        subprocess.run(['clang',*Gdi32Tests.flags,'-fsanitize=address,undefined',
                        '-fno-sanitize-recover=all',*[str(old.get(p,p)) for p in Gdi32Tests.sources],
                        str(Gdi32Tests.fontlib),'-pthread','-o',str(binary)],check=True)
        rejected=subprocess.run([binary,'resident'],env=dict(os.environ),capture_output=True,
                                text=True,timeout=60,preexec_fn=no_core)
        self.assertNotEqual(rejected.returncode,0,rejected.stdout+rejected.stderr)
        self.assertIn('batch_writes',rejected.stderr)
        print('PASS fx-hlmenu5 clipped raster upload bound rejected by '+BASE,flush=True)

    def test_user_boot164(self):
        from tests.host.win32.user32.test_user32 import build_fixture
        (ROOT/'build/host/win32/user32').mkdir(parents=True,exist_ok=True)
        fixed=build_fixture(OUT/'user32')
        for case in ('input','paint','repeat','video','latency','resident'):
            with self.subTest(case=case):
                result=run(fixed,case,user=True)
                self.assertEqual(result.returncode,0,result.stdout+result.stderr)
                self.assertIn('PASS fx-hlmenu5 USER',result.stdout)
                print(result.stdout,end='',flush=True)
        if os.environ.get('CIUKI_HLMENU5_FULL')=='1':
            result=subprocess.run([fixed],env=user_env(),capture_output=True,text=True,timeout=180)
            (OUT/'user32-full.log').write_text(result.stdout+result.stderr)
            self.assertEqual(result.returncode,0,(result.stdout+result.stderr)[-8000:])
            self.assertIn('PASS USER production kernel queues and teardown',result.stdout)
            print('PASS fx-hlmenu5 full production USER/GDI/DirectDraw fixture',flush=True)
        base=build_fixture(OUT/'user32-base',substitute=old_sources(
            # Keep the window/exposure callers paired with their historical
            # paint unit; today's inline helper needs u32_region_sub_exact.
            ('sdk/win32/user32/desktop.c','sdk/win32/user32/paint.c',
             'sdk/win32/user32/display.c','sdk/win32/user32/windows.c')))
        for case in ('paint','latency','resident'):
            rejected=run(base,case,user=True)
            self.assertNotEqual(rejected.returncode,0,rejected.stdout+rejected.stderr)
            self.assertIn('USER CHECK',rejected.stdout+rejected.stderr)
            print('PASS fx-hlmenu5 USER '+case+' rejected by '+BASE,flush=True)


if __name__=='__main__':
    unittest.main()
