"""Boot 176 order replay against the immutable directive base and fixed USER."""
import re
import subprocess
import unittest
from pathlib import Path
from tests.host.test_hlmenu5 import no_core, old_sources, user_env
from tests.host.win32.user32.test_user32 import build_fixture

ROOT=Path(__file__).resolve().parents[2]
OUT=ROOT/'build/codex/hlmenu9'
BASE='4e11aaef3'
HEAP_ARITY={'RtlAllocateHeap':12,'RtlFreeHeap':12}


def decorate_heap_exports(definition):
    """Give the heap exports their stdcall arity in a dlltool .def text.

    The real NTDLL link infers the decoration from its objects, but dlltool's
    definition-only adapter needs it spelled out. ntdll.def lists both
    ``name`` and ``name @ordinal`` lines (a1d309735), so the decoration is
    inserted right after the name, before any ordinal or attribute. A line
    already decorated, or a missing one, is an error: every export must be found exactly once.
    """
    for name,arity in HEAP_ARITY.items():
        definition,count=re.subn(r'(?m)^([ \t]*'+name+r')(?![@\w])',
                                 r'\g<1>@'+str(arity),definition)
        if count!=1:
            raise AssertionError('%s: expected one undecorated export line, found %d'%(name,count))
    return definition


class Hlmenu9Tests(unittest.TestCase):
    def test_heap_export_decoration_forms(self):
        for line,want in (('    RtlAllocateHeap\n','    RtlAllocateHeap@12\n'),
                          ('    RtlAllocateHeap @405\n','    RtlAllocateHeap@12 @405\n'),
                          ('    RtlAllocateHeap @405 PRIVATE\n','    RtlAllocateHeap@12 @405 PRIVATE\n'),
                          ('    RtlAllocateHeap\t@405\r\n','    RtlAllocateHeap@12\t@405\r\n')):
            with self.subTest(line=line):
                text='EXPORTS\n'+line+'    RtlFreeHeap @581\n    RtlFreeHeapExtra @582\n'
                got=decorate_heap_exports(text)
                self.assertIn(want,got)
                self.assertIn('    RtlFreeHeap@12 @581\n',got)
                self.assertIn('    RtlFreeHeapExtra @582\n',got)  # a longer name is not rewritten
        with self.assertRaises(AssertionError):
            decorate_heap_exports('EXPORTS\n    RtlAllocateHeap @405\n')
        with self.assertRaises(AssertionError):  # already decorated: no second '@12'
            decorate_heap_exports('EXPORTS\n    RtlAllocateHeap@12 @405\n    RtlFreeHeap @581\n')

    def test_current_ntdll_def_decorates_both_heap_exports(self):
        text=decorate_heap_exports((ROOT/'sdk/win32/ntdll/ntdll.def').read_text())
        self.assertRegex(text,r'(?m)^\s*RtlAllocateHeap@12 @405\b')
        self.assertRegex(text,r'(?m)^\s*RtlFreeHeap@12 @581\b')

    def test_round6_native_accounting(self):
        # Replay the presenter's native trap through the production accounting,
        # proc_syscall and word queue. There is no host futex wait in this test.
        cases = {'wait-classification': 'slow_records==0',
                 'background-wait': '!proc_thread_for(g_current)->background',
                 'background-latency': '!proc_thread_for(g_current)->background',
                 'background-summary': '!proc_thread_for(g_current)->background'}
        for revision in ('03d1ecea9', 'round6'):
            directory = OUT / revision / 'native-accounting'
            directory.mkdir(parents=True, exist_ok=True)
            name = 'src/kernel/proc/win32/syscall.c'
            source = (subprocess.check_output(['git', 'show', revision+':'+name], text=True)
                      if revision != 'round6' else (ROOT/name).read_text())
            begin = source.index('static void w32_latency_begin(')
            end = source.index('int32_t w32_syscall(', begin)
            (directory/'syscall_latency_policy.inc').write_text(
                '#include "'+str(ROOT/'src/kernel/core/lease_perf.h')+'"\n'+source[begin:end])
            (directory/'native_latency_hooks.inc').write_text(
                source[source.index('/* Native calls issued by the Win32 personality'):])
            native = (ROOT/'src/kernel/core/syscall.c').read_text()
            (directory/'native_latency_dispatch.inc').write_text(
                native[native.index("/* USER's desktop transport"):])
            binary = directory/'native-accounting'
            subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                '-I'+str(ROOT/'src/kernel/include'), '-I'+str(directory),
                str(ROOT/'tests/host/proc/hlmenu9_native_test.c'),
                str(ROOT/'tests/host/proc/signal_legacy.c'),
                str(ROOT/'tests/host/proc/desktop_legacy.c'), '-o', str(binary)], check=True)
            for case in (*cases, 'foreground'):
                with self.subTest(revision=revision, case=case):
                    result = subprocess.run([binary, case], capture_output=True, text=True,
                                            timeout=30, preexec_fn=no_core)
                    output = result.stdout+result.stderr
                    (directory/(case+'.log')).write_text(output)
                    print(output, end='', flush=True)
                    if revision != 'round6' and case in cases:
                        self.assertNotEqual(result.returncode, 0, output)
                        self.assertIn(cases[case], output)
                    else:
                        self.assertEqual(result.returncode, 0, output)
                        self.assertIn('PASS fx-hlmenu9 round6 '+case, output)

    def test_round5_review(self):
        (ROOT/'build/host/win32/user32').mkdir(parents=True,exist_ok=True)
        cases={'r5-diagnostics':'__atomic_load_n(&hm9_r5_published,__ATOMIC_ACQUIRE)',
               'r5-paced':'__atomic_load_n(&hm9_r5_published,__ATOMIC_ACQUIRE)',
               'r5-held':'__atomic_load_n(&hm9_r5_published,__ATOMIC_ACQUIRE)',
               'r5-contention':'__atomic_load_n(&hm9_r5_published,__ATOMIC_ACQUIRE)',
               'r5-binding':'yielded',
               'r5-lifetime':'p->state==PROC_STOPPING'}
        for revision in ('3504e4497','round5'):
            old={};flags=['-DHLMENU9_REPLAY']
            if revision!='round5':
                names=tuple('sdk/win32/user32/'+s+'.c' for s in ('paint','runtime','presentation','gdi_bridge'))
                old=old_sources(names+('src/kernel/proc/process.c',),revision)
                flags.append('-DPROC_PROCESS_SOURCE="'+str(old[ROOT/'src/kernel/proc/process.c'])+'"')
            binary=build_fixture(OUT/revision,gl=True,substitute=old,extra_flags=flags)
            run_cases=list(cases) if old else list(cases)+['r5-menus','r5-dialogs','r5-resize','r5-ddraw','r5-opengl']
            for case in run_cases:
                with self.subTest(revision=revision,case=case):
                    result=subprocess.run([binary],env=dict(user_env(),CIUKI_HLMENU9_ONLY=case),
                        capture_output=True,text=True,timeout=60,preexec_fn=no_core)
                    output=result.stdout+result.stderr
                    (OUT/(revision+'-'+case+'.log')).write_text(output)
                    print('\n'.join(l for l in output.splitlines() if l.startswith(
                        ('TRACE fx-hlmenu9','PASS fx-hlmenu9','USER CHECK','CHECK'))),flush=True)
                    if old:
                        self.assertNotEqual(result.returncode,0,output)
                        self.assertIn(cases[case],output)
                    else:
                        self.assertEqual(result.returncode,0,output)
                        self.assertIn('PASS fx-hlmenu9 '+case,output)

    def test_round4_review(self):
        (ROOT/'build/host/win32/user32').mkdir(parents=True,exist_ok=True)
        cases=('r4-sleep','r4-compute','r4-wait','r4-open','r4-nested','r4-batch-complete','r4-rearm','r4-paced','r4-startup',
               'r4-gdi-conversion','r4-gdi-slow','r4-gdi-mixed','r4-gdi-unbound','r4-gdi-lookup','r4-gdi-start')
        for revision in ('255ce40ca','round4'):
            old={}
            if revision!='round4':
                names=tuple('sdk/win32/user32/'+s+'.c' for s in ('paint','windows','runtime','gdi_bridge'))
                names+=tuple('sdk/win32/gdi32/'+s+'.c' for s in ('objects','utilities'))
                old=old_sources(names,revision)
            binary=build_fixture(OUT/revision,substitute=old,extra_flags=('-DHLMENU9_REPLAY',))
            for case in cases:
                with self.subTest(revision=revision,case=case):
                    result=subprocess.run([binary],env=dict(user_env(),CIUKI_HLMENU9_ONLY=case),
                        capture_output=True,text=True,timeout=60,preexec_fn=no_core)
                    output=result.stdout+result.stderr
                    (OUT/(revision+'-'+case+'.log')).write_text(output)
                    print('\n'.join(l for l in output.splitlines() if l.startswith(
                        ('TRACE fx-hlmenu9','PASS fx-hlmenu9','USER CHECK'))),flush=True)
                    if revision!='round4':
                        self.assertNotEqual(result.returncode,0,output)
                        self.assertIn('USER CHECK',output)
                        if case=='r4-startup':
                            self.assertTrue('__atomic_load_n(&hm9_r4_published,__ATOMIC_ACQUIRE)' in output or
                                            'hm6_r11_pixel(hm9_root,' in output,output)
                        elif case=='r4-gdi-start':
                            self.assertIn('pacing_starts==starts+1',output)
                        else:
                            expected='!hm9_gdi_owned()' if 'gdi' in case else '__atomic_load_n(&hm9_r4_published,__ATOMIC_ACQUIRE)'
                            self.assertIn(expected,output)
                    else:
                        self.assertEqual(result.returncode,0,output)
                        self.assertIn('PASS fx-hlmenu9 '+case,output)

    def test_native_user_pe_link(self):
        # Compile and link USER itself without the store's i386 toolchain
        # or H1 adapter. This verifies the worker's real PE32 imports.
        from scripts.win32 import user32,builtins,stubs,census
        out=OUT/'pe';out.mkdir(parents=True,exist_ok=True)
        stubs.generate([ROOT/'docs/design/research/win32-layer-2026-10-14.md'],out/'generated')
        # The real NTDLL link infers stdcall decoration from its objects.
        # dlltool's definition-only adapter needs those two heap arities.
        definition=decorate_heap_exports((ROOT/'sdk/win32/ntdll/ntdll.def').read_text())
        exports=out/'ntdll-exports.def';exports.write_text(definition)
        subprocess.run(['llvm-dlltool','-m','i386','-k','-d',str(exports),
                        '-l',str(out/'ntdll.lib')],check=True)
        user32.build(out,0x70400000,builtins.compile_flags())
        info=census.inspect((out/'user32.dll').read_bytes())
        imports={symbol for dll in info['imports'] for symbol in dll['symbols']}
        self.assertTrue({'CreateThread','CloseHandle','LoadLibraryA','FreeLibrary'}<=imports)
        print('PASS fx-hlmenu9 production USER PE32 link and worker imports',flush=True)

    def test_round3_review(self):
        (ROOT/'build/host/win32/user32').mkdir(parents=True,exist_ok=True)
        expected={'r3-update':'sent_count(DESK_DAMAGE)>hm9_r3_before',
                  'r3-redraw':'sent_count(DESK_DAMAGE)>hm9_r3_before',
                  'r3-wide':'sent_count(DESK_DAMAGE)>hm9_r3_before',
                  'r3-paced':'sent_count(DESK_DAMAGE)>hm9_r3_before',
                  'r3-direct':'sent_count(DESK_DAMAGE)>hm9_r3_before',
                  'r3-validated':'sent_count(DESK_DAMAGE)>hm9_r3_before',
                  'r3-hold':'!=u32_tid()',
                  'r3-batch-peer':'sent_count(DESK_DAMAGE)>hm9_r3_before',
                  'r3-batch-stall':'u32_paint_hold_due()==1',
                  'r3-nested-modal':'sent_count(DESK_DAMAGE)>hm9_r3_before',
                  'r3-nested-stall':'u32_paint_hold_due()==1',
                  'startup-reentrant-expired':'sent_count(DESK_DAMAGE)>before && hm9_draws==0',
                  'r3-conversion':'!=u32_tid()', 'r3-word':'!=u32_tid()',
                  'r3-page':'!=u32_tid()', 'r3-ui':'!=u32_tid()', 'r3-text':'!=u32_tid()'}
        for revision in ('4a7c29565','round3'):
            flags=['-DHLMENU9_REPLAY']
            old={}
            if revision!='round3':
                kernel='src/kernel/proc/win32/diagnostics.c'
                old=old_sources((kernel,)+tuple('sdk/win32/user32/'+s+'.c' for s in
                    ('paint','windows','unicode','runtime','display','paint_metrics','upper')),revision)
                # Today's syscall dispatcher also knows the newer one-way
                # marker. This historical producer must never invoke it.
                with old[ROOT/kernel].open('a') as f:
                    f.write("""
void w32_paint_observe(struct proc_thread *t,const struct ciuki_w32_paint_call *q) {
    (void)t;(void)q;abort();
}
""")
                flags.append('-DW32_DIAGNOSTICS_SOURCE="'+str(old[ROOT/kernel])+'"')
            binary=build_fixture(OUT/revision,substitute=old,extra_flags=flags)
            for case,assertion in expected.items():
                with self.subTest(revision=revision,case=case):
                    result=subprocess.run([binary],env=dict(user_env(),CIUKI_HLMENU9_ONLY=case),
                        capture_output=True,text=True,timeout=60,preexec_fn=no_core)
                    output=result.stdout+result.stderr
                    (OUT/(revision+'-'+case+'.log')).write_text(output)
                    print('\n'.join(l for l in output.splitlines() if l.startswith(
                        ('TRACE fx-hlmenu9','PASS fx-hlmenu9','USER CHECK'))),flush=True)
                    if revision!='round3':
                        self.assertNotEqual(result.returncode,0,output)
                        self.assertIn('USER CHECK',output)
                        self.assertIn(assertion,output)
                    else:
                        self.assertEqual(result.returncode,0,output)
                        self.assertIn('PASS fx-hlmenu9 '+case,output)

    def test_round2_review(self):
        (ROOT/'build/host/win32/user32').mkdir(parents=True,exist_ok=True)
        for revision in ('round1','round2'):
            old=old_sources(tuple('sdk/win32/user32/'+s for s in
                ('paint.c','windows.c','unicode.c','runtime.c')),'4591673dc') if revision=='round1' else {}
            binary=build_fixture(OUT/revision,substitute=old,extra_flags=('-DHLMENU9_REPLAY',))
            for case in ('r2-activate-modal','r2-pos-modal','r2-event-modal','r2-paint-stall',
                         'r2-lock-log','r2-first-show-log','r2-release-budget'):
                with self.subTest(revision=revision,case=case):
                    result=subprocess.run([binary],env=dict(user_env(),CIUKI_HLMENU9_ONLY=case),
                        capture_output=True,text=True,timeout=60,preexec_fn=no_core)
                    output=result.stdout+result.stderr
                    (OUT/(revision+'-'+case+'.log')).write_text(output)
                    print('\n'.join(l for l in output.splitlines() if l.startswith(
                        ('TRACE fx-hlmenu9','PASS fx-hlmenu9','USER CHECK'))),flush=True)
                    if revision=='round1':
                        self.assertNotEqual(result.returncode,0,output)
                        self.assertIn('USER CHECK',output)
                        expected={'r2-activate-modal':'sent_count(DESK_DAMAGE)>hm9_r2_before',
                                  'r2-pos-modal':'sent_count(DESK_DAMAGE)>hm9_r2_before',
                                  'r2-event-modal':'sent_count(DESK_DAMAGE)>hm9_r2_before',
                                  'r2-paint-stall':'u32_paint_hold_due()==1',
                                  'r2-lock-log':'!=u32_tid()',
                                  'r2-first-show-log':'!=u32_tid()',
                                  'r2-release-budget':'hm9_show_records==1'}
                        self.assertIn(expected[case],output)
                    else:
                        self.assertEqual(result.returncode,0,output)
                        self.assertIn('PASS fx-hlmenu9 '+case,output)

    def test_boot176(self):
        (ROOT/'build/host/win32/user32').mkdir(parents=True,exist_ok=True)
        for revision in ('base','fixed'):
            old=old_sources(tuple('sdk/win32/user32/'+s for s in
                ('paint.c','windows.c','unicode.c','runtime.c')),BASE) if revision=='base' else {}
            binary=build_fixture(OUT/revision,substitute=old,extra_flags=('-DHLMENU9_REPLAY',))
            for case in ('startup','startup-reentrant','startup-attribution','startup-log-delay',
                         'ram','native','ram-late','native-late','lock'):
                with self.subTest(revision=revision,case=case):
                    result=subprocess.run([binary],env=dict(user_env(),CIUKI_HLMENU9_ONLY=case),
                        capture_output=True,text=True,timeout=180,preexec_fn=no_core)
                    output=result.stdout+result.stderr
                    (OUT/(revision+'-'+case+'.log')).write_text(output)
                    print('\n'.join(l for l in output.splitlines() if l.startswith(
                        ('TRACE fx-hlmenu9','PASS fx-hlmenu9','USER CHECK'))),flush=True)
                    if revision=='base':
                        self.assertNotEqual(result.returncode,0,output)
                        self.assertIn('USER CHECK',output)
                        expected={'startup':'damage_before_owner_draws=1',
                                  'startup-reentrant':'sent_count(DESK_DAMAGE)==before && hm9_draws==0',
                                  'startup-attribution':'hm9_show_records==1',
                                  'startup-log-delay':'hm9_draws==4 && sent_count(DESK_DAMAGE)>before',
                                  'lock':'hm9_lock_records==2'}
                        if case.startswith(('ram','native')):
                            self.assertRegex(output,r'first_fragment damage=\d+ frames=[1-9]\d*')
                        else:self.assertIn(expected[case],output)
                    else:
                        self.assertEqual(result.returncode,0,output)
                        self.assertIn('PASS fx-hlmenu9 '+case,output)

    def test_page_attribution(self):
        from tests.host.test_hlmenu6_r13 import page_source
        OUT.mkdir(parents=True,exist_ok=True)
        for revision in ('base','fixed'):
            name='src/kernel/proc/win32/diagnostics.c'
            source=subprocess.check_output(['git','show',BASE+':'+name],text=True) if revision=='base' else (ROOT/name).read_text()
            directory=OUT/('timing-'+revision);directory.mkdir(exist_ok=True)
            (directory/'paint_page_production.inc').write_text(page_source(source))
            binary=directory/'timing'
            subprocess.run(['clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror',
                '-DROUND13_TEST','-DHLMENU9_TEST','-fsanitize=address,undefined','-fno-sanitize-recover=all',
                '-I'+str(directory),'-I'+str(ROOT/'src/kernel/include'),
                str(ROOT/'tests/host/paint_page_r12_test.c'),str(ROOT/'src/kernel/proc/win32/records.c'),
                str(ROOT/'src/kernel/proc/win32/memory.c'),'-ffunction-sections','-fdata-sections',
                '-Wl,--gc-sections','-o',str(binary)],check=True)
            result=subprocess.run([binary],capture_output=True,text=True,preexec_fn=no_core,timeout=30)
            (OUT/('timing-'+revision+'.log')).write_text(result.stdout+result.stderr)
            if revision=='base':
                self.assertNotEqual(result.returncode,0)
                self.assertIn('timing_records==1',result.stderr)
            else:self.assertEqual(result.returncode,0,result.stdout+result.stderr)
            print(result.stdout,flush=True)

    def test_fault_service(self):
        # Production address-space fault path and its real metadata/page
        # oracle; no i386 execution adapter or image is involved.
        OUT.mkdir(parents=True,exist_ok=True)
        old=old_sources(('src/kernel/proc/uaddr.c',),BASE)
        fixture_path=ROOT/'tests/host/proc/proc_test.c'
        fixture=fixture_path.read_text()
        for line in fixture.splitlines():
            if line.startswith('#include "'):
                leaf=line.split('"')[1];actual=(fixture_path.parent/leaf).resolve()
                fixture=fixture.replace('"'+leaf+'"','"'+str(old.get(actual,actual))+'"')
        base_fixture=OUT/'fault-proc-base.c';base_fixture.write_text(fixture)
        test_path=ROOT/'tests/host/proc/hlmenu9_fault_test.c'
        base_test=OUT/'fault-test-base.c'
        base_test.write_text(test_path.read_text().replace('"proc_test.c"','"'+str(base_fixture)+'"'))
        for revision,source in (('base',base_test),('fixed',test_path)):
            binary=OUT/('fault-service-'+revision)
            subprocess.run(['clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror',
                '-fsanitize=address,undefined','-fno-sanitize-recover=all',
                '-I'+str(ROOT/'src/kernel/include'),str(source),
                str(ROOT/'tests/host/proc/signal_legacy.c'),str(ROOT/'tests/host/proc/desktop_legacy.c'),
                '-o',str(binary)],check=True)
            result=subprocess.run([binary],capture_output=True,text=True,timeout=60)
            (OUT/('fault-'+revision+'.log')).write_text(result.stdout+result.stderr)
            if revision=='base':
                self.assertNotEqual(result.returncode,0)
                self.assertIn('page_fault_depth==1',result.stderr)
            else:self.assertEqual(result.returncode,0,result.stdout+result.stderr)
            print(result.stdout,flush=True)

    def test_freestanding_compilation(self):
        from scripts import build_kernel
        from scripts.win32 import gdi32
        OUT.mkdir(parents=True,exist_ok=True)
        for name in ('proc/uaddr','proc/process','proc/thread','proc/win32/system',
                     'proc/win32/diagnostics','proc/win32/records','proc/win32/syscall','core/task'):
            subprocess.run(['clang',*build_kernel.CFLAGS,'-I'+str(ROOT/'src/kernel/include'),
                '-c',str(ROOT/('src/kernel/'+name+'.c')),'-o',str(OUT/(Path(name).name+'.o'))],check=True)
        for name in ('paint','windows','unicode','runtime','presentation','paint_metrics','display','upper',
                     'desktop','input','clipboard','dialog','progman','session','gdi_bridge'):
            subprocess.run(['clang',*gdi32.FLAGS,'-I'+str(ROOT/'sdk/win32/include'),
                '-I'+str(ROOT/'src/kernel/include'),'-c',str(ROOT/('sdk/win32/user32/'+name+'.c')),
                '-o',str(OUT/(name+'.obj'))],check=True)
        print('PASS fx-hlmenu9 i686 production objects and kernel stack-frame bound',flush=True)


if __name__=='__main__':
    unittest.main()
