"""Kernel32 file endpoint over the production filesystem, without QEMU."""
import os
import signal
from pathlib import Path
import subprocess
import unittest
ROOT=Path(__file__).resolve().parents[3]
class Kernel32Files(unittest.TestCase):
    def test_regional_settings_reader(self):
        out=ROOT/'build/host/win32/regional';out.mkdir(parents=True,exist_ok=True)
        program=out/'reader'
        subprocess.run(['clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror',
            '-fsanitize=address,undefined','-fno-sanitize-recover=all',
            '-I'+str(ROOT/'sdk/win32/include'),'-I'+str(ROOT/'src/kernel/include'),
            str(ROOT/'tests/host/win32/regional_io_test.c'),'-o',str(program)],check=True)
        result=subprocess.run([program],capture_output=True,text=True,timeout=30)
        self.assertEqual(result.returncode,0,result.stdout+result.stderr)
        print(result.stdout,end='')

    def test_i386_fiber_and_apc_runtime(self):
        from tests.host.win32.adapter import build
        program=build.build_kernel32_runtime(ROOT/'build/host/win32/kernel32-i386')
        result=subprocess.run([program],capture_output=True,text=True,timeout=20)
        if result.returncode==-signal.SIGSYS:
            self.skipTest('Linux i386 adapter blocked by sandbox seccomp (SIGSYS); runtime unqualified')
        self.assertEqual(result.returncode,0,result.stdout+result.stderr)
        self.assertIn('PASS i386 kernel32 fibers',result.stdout)

    def test_memory_and_unicode_edges(self):
        out=ROOT/'build/host/win32/memory-edges';out.mkdir(parents=True,exist_ok=True)
        program=out/'edges'
        subprocess.run(['clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror','-DW32_HOST_MODEL',
            '-ffunction-sections','-fdata-sections','-Wl,--gc-sections',
            '-fsanitize=address,undefined','-fno-sanitize-recover=all',
            '-I'+str(ROOT/'sdk/win32/include'),'-I'+str(ROOT/'src/kernel/include'),
            str(ROOT/'tests/host/win32/memory_edges.c'),
            *[str(ROOT/'sdk/win32/kernel32'/n) for n in ('time.c','text.c')],'-o',str(program)],check=True)
        result=subprocess.run([program],capture_output=True,text=True,env=dict(os.environ,ASAN_OPTIONS='detect_leaks=0'))
        self.assertEqual(result.returncode,0,result.stdout+result.stderr)
        self.assertIn('PASS memory status edge matrix',result.stdout)

    def test_windows98_version_identity(self):
        """fx-installers: GetVersion/GetVersionExA as Windows 98 SE (version_identity_test.c)."""
        out=ROOT/'build/host/win32/version-identity';out.mkdir(parents=True,exist_ok=True)
        program=out/'identity'
        subprocess.run(['clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror','-DW32_HOST_MODEL',
            '-ffunction-sections','-fdata-sections','-Wl,--gc-sections',
            '-fsanitize=address,undefined','-fno-sanitize-recover=all',
            '-I'+str(ROOT/'sdk/win32/include'),'-I'+str(ROOT/'src/kernel/include'),
            str(ROOT/'tests/host/win32/version_identity_test.c'),
            *[str(ROOT/'sdk/win32/kernel32'/n) for n in ('time.c','text.c')],'-o',str(program)],check=True)
        result=subprocess.run([program],capture_output=True,text=True,env=dict(os.environ,ASAN_OPTIONS='detect_leaks=0'))
        self.assertEqual(result.returncode,0,result.stdout+result.stderr)
        self.assertIn('PASS fx-installers version identity',result.stdout)

    def test_system_power_status(self):
        """G11: GetSystemPowerStatus over the Win32 system action (power_status_test.c)."""
        out=ROOT/'build/host/win32/power-status';out.mkdir(parents=True,exist_ok=True)
        program=out/'status'
        subprocess.run(['clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror','-DW32_HOST_MODEL',
            '-ffunction-sections','-fdata-sections','-Wl,--gc-sections',
            '-fsanitize=address,undefined','-fno-sanitize-recover=all',
            '-I'+str(ROOT/'sdk/win32/include'),'-I'+str(ROOT/'src/kernel/include'),
            str(ROOT/'tests/host/win32/power_status_test.c'),
            *[str(ROOT/'sdk/win32/kernel32'/n) for n in ('time.c','text.c')],'-o',str(program)],check=True)
        result=subprocess.run([program],capture_output=True,text=True,env=dict(os.environ,ASAN_OPTIONS='detect_leaks=0'))
        self.assertEqual(result.returncode,0,result.stdout+result.stderr)
        self.assertIn('PASS GetSystemPowerStatus',result.stdout)

    def test_tick_count_shared_page(self):
        """fx-q3mesa: GetTickCount from the IRQ0 shared page (tick_shared_test.c)."""
        out=ROOT/'build/host/win32/tick-shared';out.mkdir(parents=True,exist_ok=True)
        program=out/'tick'
        for sanitizer in ('undefined','address,undefined'):
            subprocess.run(['clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror','-DW32_HOST_MODEL',
                '-ffunction-sections','-fdata-sections','-Wl,--gc-sections',
                '-fsanitize='+sanitizer,'-fno-sanitize-recover=all',
                '-I'+str(ROOT/'sdk/win32/include'),'-I'+str(ROOT/'src/kernel/include'),
                str(ROOT/'tests/host/win32/tick_shared_test.c'),
                str(ROOT/'sdk/win32/kernel32/time.c'),'-o',str(program)],check=True)
            result=subprocess.run([program],capture_output=True,text=True,env=dict(os.environ,ASAN_OPTIONS='detect_leaks=0'))
            self.assertEqual(result.returncode,0,result.stdout+result.stderr)
            self.assertIn('PASS GetTickCount shared tick',result.stdout)
            self.assertIn('PASS fx-safedisc round 6 GetTickCount from KUSER_SHARED_DATA',result.stdout)

    # fx-q3cpu round 2: the heap is Wine 10.0's heap.c; the host models the NT
    # virtual-memory services (heap_host_vm.c) and runs the production
    # critical sections (critical.c over futexes).
    # fx-q3cpu round 3: the i386 SList pop's page-fault frame (ntdll/seh_try.c).
    HEAP_SOURCES=('sdk/win32/ntdll/heap.c','sdk/win32/ntdll/critical.c','sdk/win32/services/bytes.c',
                  'tests/host/win32/heap_host_vm.c','sdk/win32/ntdll/seh_try.c')
    HEAP_FLAGS=('-std=c17','-Wall','-Wextra','-Werror','-DW32_HOST_MODEL','-D_GNU_SOURCE','-pthread',
                '-I'+str(ROOT/'sdk/win32/include'),'-I'+str(ROOT/'src/kernel/include'),
                '-I'+str(ROOT/'sdk/win32/ntdll/wine_heap'),'-I'+str(ROOT/'third_party/wine/ntdll/include'))

    def build_heap(self,name,sources,extra):
        out=ROOT/'build/host/win32/heap-wine';out.mkdir(parents=True,exist_ok=True)
        program=out/name
        subprocess.run(['clang',*self.HEAP_FLAGS,*extra,*[str(ROOT/s) for s in (*sources,*self.HEAP_SOURCES)],
                        '-o',str(program)],check=True,timeout=300)
        return program

    def test_wine_heap(self):
        """fx-q3cpu: Wine 10.0 heap: process heap, msvcrt steady state, large blocks, LFH, threads, shims (heap_wine_test.c)."""
        for name,extra in (('heap',['-O1','-g','-fsanitize=address,undefined','-fno-sanitize-recover=all']),
                           ('heap32',['-m32','-march=pentiumpro','-mno-sse','-O2','-g','-fsanitize=undefined',
                                      '-fno-sanitize-recover=all'])):
            program=self.build_heap(name,('tests/host/win32/heap_wine_test.c',),extra)
            result=subprocess.run([program],capture_output=True,text=True,timeout=300,env=dict(os.environ,ASAN_OPTIONS='detect_leaks=0'))
            self.assertEqual(result.returncode,0,result.stdout+result.stderr)
            self.assertIn('PASS fx-q3cpu Wine 10.0 heap',result.stdout)
            print(result.stdout,end='')

    def test_heap_publication_rollback(self):
        program=self.build_heap('publication',('tests/host/win32/heap_publication_test.c',),
            ['-O1','-g','-fsanitize=address,undefined','-fno-sanitize-recover=all',
             '-Wl,--wrap=RtlLeaveCriticalSection'])
        result=subprocess.run([program],capture_output=True,text=True,timeout=60)
        self.assertEqual(result.returncode,0,result.stdout+result.stderr)
        self.assertIn('PASS 64 concurrent heap destroys',result.stdout)

    def test_wine_heap_against_previous_heap(self):
        """fx-q3cpu: the previous heap (heap_oracle.c) as an oracle of behaviour; timing of both (heap_scale_test.c)."""
        sources=('tests/host/win32/heap_scale_test.c','tests/host/win32/heap_oracle_unit.c')
        program=self.build_heap('scale',sources,['-O1','-g','-fsanitize=address,undefined','-fno-sanitize-recover=all'])
        result=subprocess.run([program],capture_output=True,text=True,timeout=600,env=dict(os.environ,ASAN_OPTIONS='detect_leaks=0'))
        self.assertEqual(result.returncode,0,result.stdout+result.stderr)
        self.assertIn('PASS fx-q3cpu Wine heap behaves as the previous heap',result.stdout)
        print(result.stdout,end='')
        timing=self.build_heap('scale-timing',sources,['-m32','-march=pentiumpro','-mno-sse','-O2'])
        result=subprocess.run([timing,'timing'],capture_output=True,text=True,timeout=600)
        self.assertEqual(result.returncode,0,result.stdout+result.stderr)
        print(result.stdout,end='')

    def test_seh_try_page_fault(self):
        """fx-q3cpu round 3: __TRY/__EXCEPT_PAGE_FAULT over the core SEH and the LFH SList race (seh_try_test.c, i386)."""
        out=ROOT/'build/host/win32/seh-try';out.mkdir(parents=True,exist_ok=True)
        for opt in ('-O0','-O2'):
            program=out/('seh'+opt)
            subprocess.run(['clang','-m32','-march=pentiumpro','-mno-sse',opt,'-g','-std=c17','-Wall','-Wextra','-Werror',
                            '-DW32_HOST_MODEL','-D_GNU_SOURCE','-fsanitize=undefined','-fno-sanitize-recover=all',
                            '-I'+str(ROOT/'sdk/win32/include'),'-I'+str(ROOT/'src/kernel/include'),
                            '-I'+str(ROOT/'sdk/win32/ntdll/wine_heap'),'-I'+str(ROOT/'third_party/wine/ntdll/include'),
                            str(ROOT/'tests/host/win32/seh_try_test.c'),str(ROOT/'sdk/win32/ntdll/seh_try.c'),
                            str(ROOT/'sdk/win32/ntdll/exception.c'),str(ROOT/'sdk/win32/services/bytes.c'),
                            '-o',str(program)],check=True,timeout=300)
            result=subprocess.run([program],capture_output=True,text=True,timeout=120)
            self.assertEqual(result.returncode,0,result.stdout+result.stderr)
            self.assertIn('PASS fx-q3cpu __TRY/__EXCEPT_PAGE_FAULT',result.stdout)
            print(opt,result.stdout,end='')

    def test_bytes_word_copy(self):
        """fx-q3cpu: word-wise w32_copy/w32_fill equal the byte loops (bytes_equivalence_test.c)."""
        out=ROOT/'build/host/win32/heap-scale';out.mkdir(parents=True,exist_ok=True)
        for arch in ([],['-m32']):
            program=out/('bytes'+''.join(arch))
            subprocess.run(['clang','-std=c17','-O2','-g','-Wall','-Wextra','-Werror','-DW32_HOST_MODEL',*arch,
                '-fsanitize=undefined' if arch else '-fsanitize=address,undefined','-fno-sanitize-recover=all',
                '-I'+str(ROOT/'sdk/win32/include'),'-I'+str(ROOT/'src/kernel/include'),
                str(ROOT/'tests/host/win32/bytes_equivalence_test.c'),str(ROOT/'sdk/win32/services/bytes.c'),
                '-o',str(program)],check=True)
            result=subprocess.run([program],capture_output=True,text=True,env=dict(os.environ,ASAN_OPTIONS='detect_leaks=0'))
            self.assertEqual(result.returncode,0,result.stdout+result.stderr)
            self.assertIn('PASS fx-q3cpu w32_copy/w32_fill',result.stdout)

    def test_lock_wake_without_waiters(self):
        """fx-q3mesa: production lock bodies issue no W32_WORD wake without a waiter."""
        out=ROOT/'build/host/win32/lock-wake';out.mkdir(parents=True,exist_ok=True)
        def extract(path,begin,end,name,skip=None):
            text=(ROOT/path).read_text();a=text.index(begin);b=text.index(end,a);body=text[a:b]
            if skip:   # an unrelated function between the lock bodies, left out whole
                i=body.index(skip[0]);j=body.index(skip[1],i);body=body[:i]+body[j:]
            (out/name).write_text(body)
        # fx-glfast (fast.h) added the per-thread fast-call records and their arming to the same span. The lock
        # bodies keep them (gl_fast_revoke runs in every lock); fast_hold, fast_release and gl_fast_arm (the
        # arming that needs a Mesa context) sit before the lock and are left out whole.
        # fx-glcost (d594bd0ec) put opengl32's private heap (HeapCreate/HeapFree declarations, gl_heap) before
        # gl_alloc, after gl_unlock: it is an allocator, not a lock body, so the extract ends at its comment.
        extract('sdk/win32/opengl32/context.c','static unsigned tid(void) {',"/* fx-glcost: opengl32's own memory",'gl_lock.inc',
                skip=('/* The calling thread\'s record, taking a free one','/* fx-q3mesa: the lock word'))
        # fx-syscolor's w32_gdi_system_brush sits between gdi_lock and gdi_unlock (it uses GDI objects).
        # fx-hlpaint's release_gdi and release_gdi_output follow it and are part of the unlock body.
        extract('sdk/win32/gdi32/objects.c','static volatile uint32_t lock_waiters;','static void init(void) {','gdi_lock.inc',
                skip=('BOOL W32API w32_gdi_system_brush(','static void release_gdi(void) {'))
        extract('sdk/win32/ddraw/objects.c','static volatile uint32_t lock_waiters;','void dd_resume(DWORD depth) {','dd_lock.inc')
        program=out/'lock'
        for sanitizer in ('thread','address,undefined'):
            subprocess.run(['clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror','-DW32_HOST_MODEL',
                '-fsanitize='+sanitizer,'-fno-sanitize-recover=all','-I'+str(out),
                '-I'+str(ROOT/'sdk/win32/include'),'-I'+str(ROOT/'src/kernel/include'),
                '-I'+str(ROOT/'sdk/win32/opengl32'),str(ROOT/'tests/host/win32/lock_wake_test.c'),str(ROOT/'sdk/win32/ntdll/critical.c'),
                str(ROOT/'sdk/win32/services/bytes.c'),'-pthread','-o',str(program)],check=True)
            result=subprocess.run([program],capture_output=True,text=True,timeout=120,
                env=dict(os.environ,ASAN_OPTIONS='detect_leaks=0'))
            self.assertEqual(result.returncode,0,result.stdout+result.stderr)
            self.assertIn('PASS lock wakes',result.stdout)
            print(sanitizer+':\n'+result.stdout,end='')

    def test_local_time_views(self):
        """G1: Win32 and DOS views of the system zone agree (localtime_views_test.c)."""
        out=ROOT/'build/host/win32/local-time';out.mkdir(parents=True,exist_ok=True)
        program=out/'views'
        subprocess.run(['clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror','-DW32_HOST_MODEL',
            '-fsanitize=address,undefined','-fno-sanitize-recover=all',
            '-I'+str(ROOT/'sdk/win32/include'),'-I'+str(ROOT/'src/kernel/include'),
            str(ROOT/'tests/host/win32/localtime_views_test.c'),str(ROOT/'sdk/win32/kernel32/time.c'),
            '-o',str(program)],check=True)
        result=subprocess.run([program],capture_output=True,text=True,env=dict(os.environ,ASAN_OPTIONS='detect_leaks=0'))
        self.assertEqual(result.returncode,0,result.stdout+result.stderr)
        self.assertIn('PASS local time views',result.stdout)

    def test_timezone_conversions(self):
        """fx-t20-w32api: date-specific conversion, validation and DST edges."""
        out=ROOT/'build/host/win32/timezone';out.mkdir(parents=True,exist_ok=True)
        program=out/'conversions'
        flags=['clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror','-DW32_HOST_MODEL',
            '-ffunction-sections','-fdata-sections','-Wl,--gc-sections',
            '-fno-sanitize-recover=all',
            '-I'+str(ROOT/'sdk/win32/include'),'-I'+str(ROOT/'src/kernel/include'),
            str(ROOT/'tests/host/win32/timezone_conversion_test.c'),
            str(ROOT/'sdk/win32/kernel32/time.c'),'-o',str(program)]
        for sanitizer in ('undefined','address,undefined'):
            subprocess.run([*flags,'-fsanitize='+sanitizer],check=True)
            result=subprocess.run([program],capture_output=True,text=True,timeout=60)
            self.assertIn('PASS timezone conversions:',result.stdout,result.stdout+result.stderr)
            print(sanitizer+': '+result.stdout,end='')
            if (sanitizer=='address,undefined' and 'LeakSanitizer has encountered a fatal error' in result.stderr
                    and not any(marker in result.stderr for marker in ('ERROR: AddressSanitizer','runtime error:','FAIL '))):
                self.skipTest('UBSan passed; LeakSanitizer unavailable under sandbox ptrace; leak detection remains enabled')
            self.assertEqual(result.returncode,0,result.stdout+result.stderr)

    def test_timezone_i686_exports(self):
        """The facade builder discovers stdcall symbols in all core objects."""
        import re
        out=ROOT/'build/host/win32/timezone';out.mkdir(parents=True,exist_ok=True)
        definitions=[]
        for name in ('time','upper'):
            obj=out/(name+'.obj')
            subprocess.run(['clang','--target=i686-pc-windows-msvc','-march=pentiumpro',
                '-ffreestanding','-fno-builtin','-fno-stack-protector','-fno-omit-frame-pointer',
                '-mno-sse','-mno-sse2','-mno-mmx','-O1','-Wall','-Wextra','-Werror',
                '-I'+str(ROOT/'sdk/win32/include'),'-I'+str(ROOT/'src/kernel/include'),
                '-c',str(ROOT/'sdk/win32/kernel32'/(name+'.c')),'-o',str(obj)],check=True)
            nm=subprocess.run(['llvm-nm','--defined-only',str(obj)],
                              capture_output=True,text=True,check=True).stdout
            definitions.extend(re.findall(r'\bT (_\S+)\s*$',nm,re.M))
        self.assertEqual(len(definitions),len(set(definitions)),'duplicate external definition')
        for name in ('SystemTimeToTzSpecificLocalTime','TzSpecificLocalTimeToSystemTime'):
            self.assertEqual(definitions.count('_'+name+'@12'),1)

    def test_file_wrapper_transport(self):
        out=ROOT/'build/host/win32/file-wrappers';out.mkdir(parents=True,exist_ok=True)
        program=out/'file-wrappers'
        subprocess.run(['clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror',
            '-DW32_HOST_MODEL','-ffunction-sections','-fdata-sections','-Wl,--gc-sections',
            '-fsanitize=address,undefined','-fno-sanitize-recover=all',
            '-I'+str(ROOT/'sdk/win32/include'),'-I'+str(ROOT/'src/kernel/include'),
            str(ROOT/'tests/host/win32/kernel32_file_wrappers.c'),str(ROOT/'sdk/win32/kernel32/files.c'),
            str(ROOT/'sdk/win32/kernel32/unicode.c'),str(ROOT/'sdk/win32/kernel32/wide.c'),
            str(ROOT/'sdk/win32/kernel32/process.c'),str(ROOT/'sdk/win32/kernel32/text.c'),
            '-pthread','-o',str(program)],check=True)
        # ASan's optional fake stack would relocate facade wire pointers above 4 GiB.
        result=subprocess.run([program],capture_output=True,text=True,
            env=dict(os.environ,ASAN_OPTIONS='detect_leaks=0:detect_stack_use_after_return=0'))
        self.assertEqual(result.returncode,0,result.stdout+result.stderr)
        self.assertIn('PASS file wrappers',result.stdout)
        self.assertIn('PASS file wrappers fx-w32files items 1, 3 and 4',result.stdout)   # docs/directives/fx-w32files.md

    def test_offline_facade(self):
        # G26 replaces the former offline facade with a native socket bridge.
        out=ROOT/'build/host/win32/winsock';out.mkdir(parents=True,exist_ok=True)
        program=out/'winsock'
        # Preserve the guest's fixed-width records while transporting actual
        # host pointers through tokens; low-bit reconstruction fails under ASLR.
        source=(ROOT/'sdk/win32/offline/wsock.c').read_text()
        packing='#define WP(p) ((uint32_t)(uintptr_t)(p))'
        self.assertEqual(source.count(packing),1)
        source=source.replace(packing,'#define WP(p) wire_pointer((uintptr_t)(p))')
        (out/'wsock_host.inc').write_text(source)
        subprocess.run(['clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror','-DW32_HOST_MODEL',
            '-fno-pie','-no-pie','-fsanitize=address,undefined','-fno-sanitize-recover=all',
            '-I'+str(out),'-I'+str(ROOT/'sdk/win32/offline'),
            '-I'+str(ROOT/'sdk/win32/include'),'-I'+str(ROOT/'src/kernel/include'),
            str(ROOT/'tests/host/win32/offline_test.c'),'-o',str(program)],check=True)
        result=subprocess.run([program],capture_output=True,text=True,
            env=dict(os.environ,ASAN_OPTIONS='detect_stack_use_after_return=0'))
        self.assertEqual(result.returncode,0,result.stdout+result.stderr)
        self.assertIn('PASS G26 Winsock',result.stdout)

    def test_profile_two_process_serialization(self):
        out=ROOT/'build/host/win32/profile-processes';out.mkdir(parents=True,exist_ok=True)
        program=out/'processes'
        subprocess.run(['clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror','-DW32_HOST_MODEL',
            '-fsanitize=address,undefined','-fno-sanitize-recover=all',
            '-I'+str(ROOT/'sdk/win32/include'),'-I'+str(ROOT/'src/kernel/include'),
            str(ROOT/'tests/host/win32/profile_process.c'),
            *[str(ROOT/'sdk/win32/kernel32'/n) for n in ('profile.c','profile_rpc.c')],
            *[str(ROOT/'apps/w32srv'/n) for n in ('registry.c','storage.c','defaults.c','directory.c')],
            '-o',str(program)],check=True)
        result=subprocess.run([program,out/'test.ini'],capture_output=True,text=True,timeout=45,
            env=dict(os.environ,ASAN_OPTIONS='detect_leaks=0'))
        self.assertEqual(result.returncode,0,result.stdout+result.stderr)
        self.assertIn('PASS profile processes writers=2 updates=200',result.stdout)

    def test_win_ini_default(self):
        """fx-safedisc round 6: C:\\WINDOWS\\WIN.INI exists as Windows 98 Setup leaves it (the sections of the
        Windows 98 Resource Kit, chapter 31), with nothing that contradicts what CiukiOS reports live: its MCI
        table is mci.c's, [Mail] does not claim MAPI (no MAPI32), [intl]/[Desktop]/[FontSubstitutes] and
        [Compatibility] carry no values. The image seeds it (mutable, outside the SFC baseline) and keeps the
        same default read-only in /System/Win32, which updates refresh and profile.c reads while it is absent."""
        import json, re
        data=(ROOT/'assets/win32/WIN.INI').read_bytes()
        text=data.decode('ascii')
        self.assertTrue(text.endswith('\r\n') and '\n' not in text.replace('\r\n',''))
        sections,current={},None
        for line in text.split('\r\n'):
            if not line or line.startswith(';'):continue
            if line.startswith('['):current=line[1:-1];sections[current]=[];continue
            self.assertIsNotNone(current,line);sections[current].append(line)
        self.assertEqual(list(sections),['windows','Desktop','intl','fonts','extensions','mci extensions','files','Mail',
                                         'embedding','FontSubstitutes','Compatibility'])
        self.assertNotIn('c-dilla', {name.lower() for name in sections})
        self.assertEqual(sections['windows'],['load=','run=','NullPort=None'])
        for empty in ('Desktop','intl','fonts','extensions','files','Mail','embedding','FontSubstitutes','Compatibility'):
            self.assertEqual(sections[empty],[],empty)
        mci=(ROOT/'sdk/win32/audio/mci.c').read_text()
        table=mci[mci.index('} extensions[] = {'):]
        table=table[:table.index('};')]
        pairs=re.findall(r'\{"(\w+)", "(\w+)"\}',table)
        self.assertGreaterEqual(len(pairs),4)
        self.assertEqual(sections['mci extensions'],[f'{a}={b}' for a,b in pairs])
        image=(ROOT/'scripts/build_image.py').read_text()
        self.assertIn('"/WINDOWS/WIN.INI": ROOT / "assets/win32/WIN.INI"',image)
        self.assertIn('"/System/Win32/WIN.INI": ROOT / "assets/win32/WIN.INI"',image)
        sfc=re.search(r'SFC_INCLUDE = \((.*?)\) \+ tuple',image,re.S).group(1)
        prefixes=re.findall(r'"([^"]+)"',sfc)
        self.assertFalse(any('/windows/win.ini'.startswith(p) for p in prefixes))     # mutable, as on Windows
        self.assertTrue(any('/system/win32/win.ini'.startswith(p) for p in prefixes))  # the default: updated
        import importlib.util
        spec=importlib.util.spec_from_file_location('k32_build_cd',ROOT/'scripts/build_cd.py')
        build_cd=importlib.util.module_from_spec(spec);spec.loader.exec_module(build_cd)
        config=json.loads((ROOT/'config/cd-components.json').read_text())
        for path in ('/WINDOWS/WIN.INI','/System/Win32/WIN.INI'):
            self.assertEqual(build_cd.assign(path,config['components'])['id'],'windows',path)
            self.assertEqual(build_cd.assign(path,config['optional_components'])['id'],'windows',path)
        self.assertIn('"C:\\\\System\\\\Win32\\\\WIN.INI"',(ROOT/'sdk/win32/kernel32/profile.c').read_text())

    def test_profile_parity_cases(self):
        out=ROOT/'build/host/win32/profile';out.mkdir(parents=True,exist_ok=True)
        program=out/'profile'
        subprocess.run(['clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror',
            '-DW32_HOST_MODEL','-fsanitize=address,undefined','-fno-sanitize-recover=all',
            '-I'+str(ROOT/'sdk/win32/include'),'-I'+str(ROOT/'src/kernel/include'),
            str(ROOT/'tests/host/win32/profile_test.c'),str(ROOT/'sdk/win32/kernel32/profile.c'),'-o',str(program)],check=True)
        result=subprocess.run([program],capture_output=True,text=True,env=dict(os.environ,ASAN_OPTIONS='detect_leaks=0'))
        self.assertEqual(result.returncode,0,result.stdout+result.stderr)
        self.assertIn('PASS profile first-match',result.stdout)
        # fx-hlperf3 item 2: profile buffers from the process heap, no page per call.
        self.assertIn('PASS fx-hlperf3 profile buffers: process heap, no page mapping per call',result.stdout)
        self.assertIn('PASS fx-safedisc round 6 profile records',result.stdout)
        self.assertIn('PASS fx-safedisc round 6 WIN.INI default',result.stdout)
        self.assertIn('PASS fx-safedisc round 10 C-DILLA profile defaults',result.stdout)

    def test_shell_save_final_close_publication_error(self):
        out=ROOT/'build/host/win32/close-save';out.mkdir(parents=True,exist_ok=True)
        subprocess.run(['python3',str(ROOT/'tests/host/fs/fixtures.py'),'--out',str(out/'fat')],check=True,capture_output=True)   # fx-redssys: a private set; fake.c writes the images in place
        sources=['tests/host/win32/close_save_backend.c','tests/host/win32/close_save_shell.c',
                 'tests/host/proc/signal_legacy.c','tests/host/proc/desktop_legacy.c',
                 *['src/kernel/fs/'+n+'.c' for n in ('fs_port','blkreq','cache','path','fat','vfs','fs_ro','iso9660')],
                 'tests/host/fs/fake.c','src/kernel/probes/f2_probes_files.c',
                 'sdk/win32/shell/link.c','sdk/win32/shell/folders.c','sdk/win32/shell/strings.c',
                 'sdk/win32/kernel32/core.c','sdk/win32/kernel32/text.c','sdk/win32/services/bytes.c']
        binary=out/'close-save'
        flags=['clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror',
               '-DFS_HOST','-DW32_HOST_MODEL','-D_POSIX_C_SOURCE=200809L','-pthread',
               '-ffunction-sections','-fdata-sections','-Wl,--gc-sections','-fno-sanitize-recover=all',
               '-I'+str(ROOT/'src/kernel/include'),'-I'+str(ROOT/'src/kernel/fs'),
               '-I'+str(ROOT/'sdk/win32/include'),*[str(ROOT/s) for s in sources]]
        for sanitizer in ('undefined','address,undefined'):
            subprocess.run([*flags,'-fsanitize='+sanitizer,'-o',str(binary)],check=True)
            result=subprocess.run([binary,out/'fat'/'fat32.img'],capture_output=True,text=True,timeout=60)
            if (sanitizer=='address,undefined' and 'LeakSanitizer has encountered a fatal error' in result.stderr
                    and not any(marker in result.stderr for marker in ('ERROR: AddressSanitizer','runtime error:','Assertion','FAIL '))):
                self.skipTest('UBSan passed; LeakSanitizer unavailable under sandbox ptrace; leak detection remains enabled')
            self.assertEqual(result.returncode,0,result.stdout+result.stderr)
            self.assertIn('PASS final-close publication:',result.stdout)
            self.assertIn('PASS VCACHE native/Win32 delayed close errors:',result.stdout)
            self.assertIn('PASS fx-vcachefix process end:',result.stdout)   # B6 acc-installer-cab-sfx/iexpress
            self.assertIn('PASS fx-dosclose Win32/native:',result.stdout)   # one failed lazy write, owner-only report
            self.assertIn('PASS fx-dosclose round 2 Win32/native:',result.stdout)   # volume survives: DeleteFile/MoveFile succeed
            print(result.stdout,end='')

    def test_drive_service_on_real_vfs(self):
        import tempfile
        from scripts.test import iso_fixtures
        out=ROOT/'build/host/win32/files';out.mkdir(parents=True,exist_ok=True)
        env=dict(os.environ,ASAN_OPTIONS='detect_leaks=0')
        subprocess.run(['python3',str(ROOT/'tests/host/fs/fixtures.py'),'--out',str(out/'fat')],check=True,env=env,capture_output=True)   # fx-redssys: a private set; fake.c writes the images in place
        subprocess.run(['python3',str(ROOT/'scripts/test/iso_fixtures.py'),'--out',str(ROOT/'build/host/optical'),'--joliet'],
                       check=True,env=env,capture_output=True)
        sources=['tests/host/win32/kernel32_files.c','tests/host/proc/signal_legacy.c','tests/host/proc/desktop_legacy.c',
            'src/kernel/fs/fs_port.c','src/kernel/fs/blkreq.c','src/kernel/fs/cache.c','src/kernel/fs/path.c','src/kernel/fs/fat.c','src/kernel/fs/vfs.c',
            'src/kernel/fs/fs_ro.c','src/kernel/fs/iso9660.c','tests/host/fs/fake.c','src/kernel/probes/f2_probes_files.c']
        program=out/'files'
        subprocess.run(['clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',
            '-ffunction-sections','-fdata-sections','-Wl,--gc-sections','-Wl,--wrap=cache_reserve','-Wl,--wrap=cache_reserve_ordered','-DFS_HOST','-D_POSIX_C_SOURCE=200809L','-pthread',
            '-I'+str(ROOT/'src/kernel/include'),'-I'+str(ROOT/'src/kernel/fs'),*[str(ROOT/s) for s in sources],'-o',str(program)],check=True,env=env)
        with tempfile.TemporaryDirectory(dir=out) as scratch:
            images=[iso_fixtures.generate({'joliet':joliet},scratch,i)['path'] for i,joliet in enumerate((False,True))]
            result=subprocess.run([program,out/'fat'/'fat32.img',out/'fat'/'fat16.img',*images],env=env,capture_output=True,text=True,timeout=60)
        self.assertEqual(result.returncode,0,result.stdout+result.stderr)
        self.assertIn('PASS kernel32 production VFS',result.stdout)
        self.assertIn('PASS fx-tdfxfin Part 14 WriteFile/ReadFile through a trapped window',result.stdout)
        self.assertIn('PASS fx-emptydrive administrator and Standard user',result.stdout)
        self.assertIn('PASS fx-safedisc round 5 secdrv.sys',result.stdout)
        self.assertIn('PASS fx-gap61 change notification',result.stdout)
        self.assertIn('PASS fx-scinst file-fail records',result.stdout)
        self.assertIn('PASS fx-scrun file-fail records',result.stdout)
        self.assertEqual(result.stdout.count('PASS fx-cxcderr ISO/Joliet:'),2)
        self.assertIn('PASS fx-cxcderr FAT write protection:',result.stdout)
        self.assertIn('PASS fx-cxrevcd CD identity:',result.stdout)
        self.assertIn('PASS fx-q3resp sequential Win32',result.stdout)
        self.assertIn('PASS fx-q3shortcut warm Win32 read',result.stdout)
        for item in ('item 1 access mask','item 2 SetFilePointer before the start','item 4 \\\\?\\ names'):
            self.assertIn('PASS fx-w32files '+item,result.stdout)   # docs/directives/fx-w32files.md
        for line in result.stdout.splitlines():
            if line.startswith(('PASS fx-q3resp ', 'PASS fx-q3shortcut ')): print(line)
    def test_f7_hardware_64bit_division_helpers(self):
        """f7: __aulldiv/__aullrem/__alldiv/__allrem use DIVL (the bit loop
        took 81% of Quake III's menu CPU time); i386 stdcall when the host
        has a 32-bit runtime, else the same C source natively."""
        out=ROOT/'build/host/win32/f5-20a';out.mkdir(parents=True,exist_ok=True)
        sources=[str(ROOT/'tests/host/win32/kernel32_divide_test.c'),str(ROOT/'sdk/win32/kernel32/compiler.c'),
                 str(ROOT/'sdk/win32/gdi32/compiler.c')]
        program=out/'divide'
        flags=['clang','-std=c17','-O2','-Wall','-Wextra','-Werror','-I'+str(ROOT/'sdk/win32/include')]
        built=subprocess.run([*flags,'-m32',*sources,'-o',str(program)],capture_output=True)
        if built.returncode:
            subprocess.run([*flags,'-DW32_HOST_MODEL',*sources,'-o',str(program)],check=True)
        result=subprocess.run([program],capture_output=True,text=True,timeout=120)
        self.assertEqual(result.returncode,0,result.stdout+result.stderr)
        self.assertIn('PASS i386 64-bit division helpers',result.stdout)

    def _host(self,name,sources,marker,extra=(),env=None):
        out=ROOT/'build/host/win32/f5-20a';out.mkdir(parents=True,exist_ok=True)
        program=out/name
        subprocess.run(['clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror','-DW32_HOST_MODEL',
            '-ffunction-sections','-fdata-sections','-Wl,--gc-sections',
            '-fsanitize=address,undefined','-fno-sanitize-recover=all',
            '-I'+str(ROOT/'sdk/win32/include'),'-I'+str(ROOT/'src/kernel/include'),
            *[str(ROOT/s) for s in sources],*extra,'-o',str(program)],check=True)
        result=subprocess.run([program],capture_output=True,text=True,timeout=60,
            env=dict(os.environ,ASAN_OPTIONS='detect_leaks=0:detect_stack_use_after_return=0',**(env or {})))
        self.assertEqual(result.returncode,0,result.stdout+result.stderr)
        self.assertIn(marker,result.stdout)
        return result.stdout

    def test_f5_20a_kernel32_upper_entry_points(self):
        k32='sdk/win32/kernel32/'
        out=self._host('kernel32-upper',['tests/host/win32/kernel32_upper_test.c',
            *[k32+n+'.c' for n in ('wide','paths','locale','message','upper','unsupported','console','text','time')],
            'sdk/win32/ntdll/critical.c'],
            'PASS kernel32 upper checks=')
        # fx-hlperf3 item 2: W string arguments and short results in the frame.
        self.assertIn('PASS fx-hlperf3 W strings in the frame: profile, SearchPath and debug text map no page',out)
        for part in ('Unicode files paths profiles strings objects','SearchPath GetBinaryType ExpandEnvironmentStrings Win16 file API',
                     'NLS LCID names locale info code pages types dates times numbers','FormatMessage strings tables system inserts va_list allocation',
                     'fx-gap61 NLS enumerations dates times calendars locales code pages',
                     'Beep pipes completion ticks work items timers once delay-load atoms time zones',
                     'W21 activation context WOW64 description'):
            self.assertIn('PASS kernel32 upper '+part,out)
        core=self._host('kernel32-core-upper',['tests/host/win32/kernel32_core_upper.c',k32+'core.c',k32+'wide.c',k32+'text.c'],
            'PASS kernel32 core f5-20A named semaphore event mapping records',extra=('-pthread',))
        self.assertIn('PASS fx-inst-engines CreateFileMapping: SEC_COMMIT/RESERVE/NOCACHE/WRITECOMBINE split off', core)
        # fx-safedisc round 6: an ordinary process sends one protection record
        # (answered UNTRACED) and none after it; the traced build names them.
        self.assertIn('PASS fx-safedisc round 6 KERNEL32 protection records (untraced): one record, then none', core)
        traced=self._host('kernel32-core-upper-traced',['tests/host/win32/kernel32_core_upper.c',k32+'core.c',k32+'wide.c',k32+'text.c'],
            'PASS fx-safedisc round 6 KERNEL32 protection records (traced): mapping names, debug output, process, memory, context, invalid handle',
            extra=('-pthread','-DK32_PROTECT_TRACED'))
        self.assertIn('PASS kernel32 core f5-20A named semaphore event mapping records', traced)
        # fx-safedisc round 7: NT-version processes get NT's OutputDebugString
        # last error and WriteProcessMemory on their own execute pages.
        for result in (core,traced):
            self.assertIn('PASS fx-safedisc round 7 KERNEL32 NT version: OutputDebugString last error 2, WriteProcessMemory '
                          'on own execute pages; Windows 98 answers kept', result)
            # fx-safedisc round 8 (M1): the kernel writes those pages.
            self.assertIn('PASS fx-safedisc round 8 KERNEL32 WriteProcessMemory: one kernel write, no protection query or change', result)

    def test_fx_safedisc_r8_teb_thread_id(self):
        """fx-safedisc round 8 (L4): the USER and GDI inline locks read the
        thread id at FS:0x24 (w32/teb_thread.h); an i386 program compiles
        w32/ntdll.h's offset asserts in target mode and runs those reads on
        an FS-based TEB (an LDT descriptor, as i740_vendor/pe32.c)."""
        out=ROOT/'build/host/win32/f5-20a';out.mkdir(parents=True,exist_ok=True)
        program=out/'teb-thread'
        subprocess.run(['clang','-m32','-std=c17','-O1','-g','-Wall','-Wextra','-Werror',
            '-I'+str(ROOT/'sdk/win32/include'),'-I'+str(ROOT/'src/kernel/include'),
            '-I'+str(ROOT/'apps/desktop'),'-I'+str(ROOT/'apps/libdeskui'),
            str(ROOT/'tests/host/win32/teb_thread_test.c'),str(ROOT/'tests/host/win32/teb_thread_user32.c'),
            '-o',str(program)],check=True)
        result=subprocess.run([program],capture_output=True,text=True,timeout=60)
        if result.returncode==77:
            self.skipTest('no LDT on this host: '+result.stderr.strip())
        self.assertEqual(result.returncode,0,result.stdout+result.stderr)
        self.assertIn('PASS fx-safedisc round 8 TEB thread id: offset 0x24 asserted, u32_self and gdi_self read '
                      'TEB.ClientId.UniqueThread through FS',result.stdout)

    def test_fx_bc_w16c_thunk_connect32(self):
        """fx-bc-w16c round 2: ThunkConnect32 reaches the process's Win16
        runtime through the registered provider (contract D02 amendment)."""
        out=self._host('kernel32-thunk',['tests/host/win32/kernel32_thunk_test.c','sdk/win32/kernel32/thunk.c'],
            'PASS kernel32 ThunkConnect32 provider, magic and no-runtime refusal')
        self.assertIn('PASS kernel32 LS01 relay stubs MapLS MapSL UTRegister',out)

    def test_fx_bc_w16c_i386_flat_thunk_entries(self):
        """fx-bc-w16c round 3: the 32->16 register entry points (QT_Thunk,
        FT_Prolog/FT_Thunk/FT_Exit, SMapLS/SUnMapLS and the _IP_EBP_n forms,
        UnMapSLFixArray) run as i386 code (Linux -m32, Wine 10.0 semantics),
        and the LS01 relay stubs point at them."""
        out=ROOT/'build/host/win32/f5-20a';out.mkdir(parents=True,exist_ok=True)
        program=out/'kernel32-thunk-i386'
        subprocess.run(['nice','-n','19','clang','-m32','-no-pie','-std=c17','-O1','-g','-Wall','-Wextra','-Werror',
            '-fsanitize=address,undefined','-fno-sanitize-recover=all',
            '-I'+str(ROOT/'sdk/win32/include'),'-I'+str(ROOT/'src/kernel/include'),
            str(ROOT/'tests/host/win32/kernel32_thunk_test.c'),str(ROOT/'sdk/win32/kernel32/thunk.c'),'-o',str(program)],check=True)
        result=subprocess.run([program],capture_output=True,text=True,timeout=60,
            env=dict(os.environ,ASAN_OPTIONS='detect_stack_use_after_return=0'))
        self.assertEqual(result.returncode,0,result.stdout+result.stderr)
        self.assertIn('PASS kernel32 i386 QT_Thunk FT_Prolog FT_Thunk FT_Exit SMapLS SUnMapLS IP_EBP UnMapSLFixArray',result.stdout)
        self.assertIn('PASS kernel32 LS01 relay stubs MapLS MapSL UTRegister',result.stdout)

    def test_fx_gap61_w32r4_windows9x_internals(self):
        """fx-gap61 w32r4: the Windows 9x KERNEL32 internals that were nonreturning
        W21 stubs, ported from Wine 10.0 krnl386.exe16 (w9xint.c), run as i386
        code (Linux -m32): register entry points, WINAPIV SSCall, WOW callbacks
        through the Win16 provider, 16-bit handle failures, USER helpers."""
        out=ROOT/'build/host/win32/f5-20a';out.mkdir(parents=True,exist_ok=True)
        program=out/'kernel32-w9xint-i386'
        subprocess.run(['nice','-n','19','clang','-m32','-no-pie','-std=c17','-O1','-g','-Wall','-Wextra','-Werror',
            '-fsanitize=address,undefined','-fno-sanitize-recover=all',
            '-I'+str(ROOT/'sdk/win32/include'),'-I'+str(ROOT/'src/kernel/include'),
            str(ROOT/'tests/host/win32/kernel32_w9xint_test.c'),str(ROOT/'sdk/win32/kernel32/w9xint.c'),
            str(ROOT/'sdk/win32/kernel32/thunk.c'),'-o',str(program)],check=True)
        result=subprocess.run([program],capture_output=True,text=True,timeout=60,
            env=dict(os.environ,ASAN_OPTIONS='detect_leaks=0:detect_stack_use_after_return=0'))
        self.assertEqual(result.returncode,0,result.stdout+result.stderr)
        self.assertIn('PASS kernel32 fx-followups1 Common32ThkLS OT_32ThkLSF:',result.stdout)
        self.assertIn('PASS kernel32 w32r4 Windows 9x internals:',result.stdout)

    def test_fx_cdclose_thread_exit_outside_loader_lock(self):
        """fx-cdclose: USER/OpenGL thread state is released by ExitThread before
        DLL_THREAD_DETACH, never under the loader lock (CD Player Close deadlock)."""
        k32='sdk/win32/kernel32/'
        output=self._host('kernel32-thread-exit',['tests/host/win32/kernel32_thread_exit_test.c',k32+'core.c',k32+'wide.c',k32+'text.c'],
            'PASS kernel32 ExitThread: USER and OpenGL thread state released before DLL_THREAD_DETACH, outside the loader lock')
        self.assertIn('PASS fx-cxstackrec cleanup dispatch:',output)

    def test_fx_exitproc_peers_terminated_before_process_detach(self):
        """fx-exitproc: ExitProcess takes the loader lock, has the kernel terminate
        every other thread, then runs DLL_PROCESS_DETACH; orphaned locks are
        entered (Windows XP), a modal holder is not waited for."""
        k32='sdk/win32/kernel32/'
        out=self._host('kernel32-process-exit',['tests/host/win32/kernel32_thread_exit_test.c',k32+'core.c',k32+'wide.c',k32+'text.c'],
            'PASS kernel32 ExitProcess: ntdll terminates the peers before DLL_PROCESS_DETACH')
        self._host('ntdll-process-exit',['tests/host/win32/process_exit_test.c','sdk/win32/ntdll/critical.c',
            'sdk/win32/ntdll/ldr_exports.c','sdk/win32/ntdll/server.c','sdk/win32/services/bytes.c'],
            'PASS ntdll ExitProcess: peers terminated before DLL_PROCESS_DETACH')

    def test_f5_20b_unicode_layer_and_collation(self):
        """Directive f5-20 amendment 1 item 1: the former Windows 9x Unicode
        refusals over the ANSI paths, and CompareString/LCMapString A/W."""
        k32='sdk/win32/kernel32/'
        out=self._host('kernel32-unicode',['tests/host/win32/kernel32_unicode_test.c',
            *[k32+n+'.c' for n in ('unicode','collate','locale','wide','text')]],'PASS kernel32 unicode checks=')
        for part in ('files modules objects version environment command line process',
                     'locale info string types','CompareString levels word sort flags A/W',
                     'LCMapString case byte reversal sort keys','CRT case tables and WC_COMPOSITECHECK'):
            self.assertIn('PASS kernel32 unicode '+part,out)

    def test_f5_20a_ntdll_native_registry_strings(self):
        nt='sdk/win32/ntdll/'
        dump=ROOT/'build/host/win32/f5-20a/ntdll-upcase.bin'
        dump.unlink(missing_ok=True)
        out=self._host('ntdll-upper',['tests/host/win32/ntdll_upper_test.c',
            *[nt+n+'.c' for n in ('native','sysinfo','timezone','registry','strings','path','divide','seh_try','exception','ldr_exports')]],'PASS ntdll upper checks=',extra=('-pthread',),
            env={'CIUKI_UPCASE_DUMP':str(dump)})
        # fx-w32user: RtlUpcaseUnicodeChar over all 65,536 units is XP's
        # $UpCase table, MD5 as ntfs-3g libntfs-3g/unistr.c records it.
        import hashlib
        self.assertIn('PASS fx-w32user ntdll upcase:',out)
        self.assertEqual(hashlib.md5(dump.read_bytes()).hexdigest(),'6fa3db2468275286210751e869d36373')
        dump.unlink()
        self.assertIn('PASS ntdll upper NT registry paths access rights dispositions close routing',out)
        self.assertIn('PASS XP native parameter probes before transport',out)
        self.assertIn('PASS fx-w32user NtQueryInformationProcess classes 2 18 24 26',out)

    def test_fx_safedisc_r11_process_identity(self):
        k32='sdk/win32/kernel32/'
        out=self._host('kernel32-identity',['tests/host/win32/kernel32_identity_test.c',
            k32+'toolhelp.c',k32+'environment.c',k32+'text.c'],
            'PASS fx-safedisc round 11 Toolhelp facade and process parameters:')
        # fx-hlperf3 item 2: no page mapping per GetEnvironmentVariableA.
        self.assertIn('PASS fx-hlperf3 GetEnvironmentVariableA: values in the stack, a long one in a buffer of its size',out)
        print(out,end='')

    def test_d3d_condition_variables(self):
        out=self._host('d3d-condition',['tests/host/win32/d3d/condition.c',
            'sdk/win32/kernel32/condition.c','sdk/win32/ntdll/critical.c'],
            'PASS D3D condition variables:',extra=('-pthread',))
        self.assertIn('PASS fx-cxstackrec condition: terminated wait and post-wake',out)
        self.assertIn('no leaked events',out)

    def test_fx_hlperf2_wait_kernel_calls(self):
        """fx-hlperf2: kernel calls per wait through the production core.c
        (hlperf2_wait_test.c): one per non-alertable wait, as on Windows; no
        W32_VM_ALLOC/W32_VM_FREE pair and no demand-zero fault around it (the
        DirectSound mixer worker's pass made three calls and a fault)."""
        out=self._host('hlperf2-wait',['tests/host/win32/hlperf2_wait_test.c','sdk/win32/kernel32/core.c',
            'sdk/win32/kernel32/wide.c','sdk/win32/kernel32/text.c'],
            'PASS fx-hlperf2 waits: one kernel call per non-alertable wait',extra=('-pthread',))
        for op in ('mixer-pass(WaitForSingleObject)','WaitForSingleObjectEx(signalled)','WaitForMultipleObjects(3)',
                   'WaitForMultipleObjectsEx(64)','SignalObjectAndWait','Sleep(2)'):
            self.assertIn('HLPERF2 op='+op+' calls=1 waits=1 vm_alloc=0 vm_free=0 faults=0 other=0 windows_calls=1',out)
        self.assertIn('HLPERF2 op=Sleep(0) calls=1 waits=0 vm_alloc=0 vm_free=0 faults=0 other=1 windows_calls=1',out)
        print(out,end='')

    def test_f5_15c_ntdll_vsnprintf_wine_semantics(self):
        """f5-15C lead decision: ntdll!_vsnprintf/_vsnwprintf implemented with
        Wine 10.0 dlls/ntdll/printf.h semantics instead of a W21 stub."""
        nt='sdk/win32/ntdll/'
        out=self._host('ntdll-printf',['tests/host/win32/ntdll_printf_test.c',nt+'printf.c',nt+'strings.c'],
                       'PASS ntdll printf checks=')
        self.assertIn('PASS ntdll printf Wine overflow exact-fit counting flags sizes strings pointers',out)

    def test_f5_20a_ntdll_compiler_helpers_i386(self):
        """_alldiv/_allrem/_aulldiv/_chkstk exactly as exported, in a static
        ELF32 that makes no system call (UD2 success, INT3 failure)."""
        out=ROOT/'build/host/win32/f5-20a';out.mkdir(parents=True,exist_ok=True)
        cases=[(-7,2),(7,-2),(-7,-2),(1<<62,3),(-(1<<63),-1),(123456789012345,-1000),(0,5),(-1,(1<<40)+1)]
        def trunc(a,b):
            q=abs(a)//abs(b);q=-q if (a<0)!=(b<0) else q
            return q,a-q*b
        def wrap(v):return v&((1<<64)-1)
        lines=['#include <stdint.h>',
               'extern int64_t __attribute__((stdcall)) _alldiv(int64_t,int64_t);',
               'extern int64_t __attribute__((stdcall)) _allrem(int64_t,int64_t);',
               'extern uint64_t __attribute__((stdcall)) _aulldiv(uint64_t,uint64_t);',
               'extern uint64_t __attribute__((stdcall)) _aullrem(uint64_t,uint64_t);',
               'int check(void){volatile int64_t a,b;volatile uint64_t u,v;']
        for a,b in cases:
            q,r=trunc(a,b)
            if a==-(1<<63) and b==-1:q,r=a,0
            lines.append(f'a=(int64_t)0x{wrap(a):x}ull;b=(int64_t)0x{wrap(b):x}ull;'
                         f'if((uint64_t)_alldiv(a,b)!=0x{wrap(q):x}ull)return 1;'
                         f'if((uint64_t)_allrem(a,b)!=0x{wrap(r):x}ull)return 2;'
                         f'u=0x{wrap(a):x}ull;v=0x{wrap(b):x}ull;'
                         f'if(_aulldiv(u,v)!=0x{wrap(a)//wrap(b):x}ull)return 3;'
                         f'if(_aullrem(u,v)!=0x{wrap(a)%wrap(b):x}ull)return 4;')
        lines.append('return 0;}')
        driver=out/'helpers.c';driver.write_text('\n'.join(lines)+'\n')
        start=out/'helpers-start.S'
        start.write_text('.text\n.globl _start\n_start:\n movl %esp,%esi\n call check\n cmpl %esp,%esi\n jne 1f\n'
                         ' testl %eax,%eax\n jnz 1f\n movl $8199,%eax\n call __chkstk\n ud2\n1:\n int3\n'
                         '.section .note.GNU-stack,"",@progbits\n')
        objects=[]
        for i,source in enumerate((start,driver,ROOT/'sdk/win32/ntdll/runtime.S',ROOT/'sdk/win32/ntdll/divide.c')):
            obj=out/f'helpers-{i}.o'
            subprocess.run(['clang','--target=i386-unknown-linux-gnu','-march=pentiumpro','-ffreestanding','-fno-builtin',
                '-fno-pic','-O1','-c',str(source),'-o',str(obj)],check=True)
            objects.append(str(obj))
        binary=out/'helpers'
        subprocess.run(['ld.lld','-m','elf_i386','-static','--entry=_start','-o',str(binary),*objects],check=True)
        import resource
        try:
            result=subprocess.run([str(binary)],capture_output=True,timeout=5,
                preexec_fn=lambda:resource.setrlimit(resource.RLIMIT_CORE,(0,0)))
        except OSError as error:
            self.skipTest('host cannot execute ELF32: '+str(error))
        self.assertEqual(result.returncode,-signal.SIGILL,result.stderr)
if __name__=='__main__':unittest.main()
