"""Production kernel mechanisms and differential PE validation; no guest execution."""
import json
import os
from pathlib import Path
import struct
import subprocess
import sys
import unittest

ROOT = Path(__file__).resolve().parents[3]
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))
from scripts.win32 import fixtures, core_fixtures


def last_enumerator(header, enum):
    """fx-areafix2: the last member of `enum <name> {...}` in a kernel header, so the
    copied-record test covers every action the header declares (records.c bounds)."""
    import re
    text = re.sub(r'/\*.*?\*/', '', (ROOT/header).read_text(), flags=re.S)
    body = re.search(r'enum\s+' + enum + r'\s*\{(.*?)\}', text, re.S).group(1)
    return re.findall(r'\b(W32_[A-Z0-9_]+)\b(?:\s*=[^,]*)?\s*,?', body)[-1]


COMMITWAIT_LINES = (
    'PASS fx-commitwait image cache: 840-page relocated clone with 64 pages of headroom loads',
    'PASS fx-commitwait VirtualProtect: a copy-on-write credit beyond RAM grows the pagefile',
    'PASS fx-commitwait image cache: a store that cannot grow refuses the clone, logged check=commit',
    'PASS fx-commitwait CreateFileMapping/MapViewOfFile(COPY)/VirtualAlloc 32 MB',
    'PASS fx-commitwait: a pagefile that cannot grow refuses the section and the view',
    'PASS fx-commitwait paged section read: the page-in commitment waits with the section lock released',
    'PASS fx-commitwait paged view fault: the page-in commitment waits with the section lock released',
    'PASS fx-commitwait paged view fault: a store that cannot grow refuses the page-in',
    # Round 2 (review F2, F3, F5, F7).
    'PASS fx-commitwait KUSER_SHARED_DATA: two first mappings during the pagefile wait share one section',
    'PASS fx-commitwait image cache: an exact load at a taken base is a collision (error 193) before any commit wait',
    'PASS fx-commitwait paged section read: after the wait the page another reader read is used, a removed medium',
    'PASS fx-commitwait paged view fault: the wait holds neither the section lock nor the view',
    'PASS fx-commitwait paged view fault: VirtualProtect and the view\'s unmap run during the wait',
    # fx-pagergrow round 2 (review r1 finding 6): the retry path refuses as before.
    'PASS fx-pagergrow: VirtualAlloc refused through the retry path is NO_MEMORY, nothing committed',
)


class KernelCoreTests(unittest.TestCase):
    def test_xp_context_debug_validity(self):
        result=subprocess.run([str(self.program),'--context-r17'],capture_output=True,
            text=True,env=self.env,timeout=30)
        self.assertEqual(result.returncode,0,result.stdout+result.stderr)

    def test_xp_context_resume_flag(self):
        result=subprocess.run([str(self.program),'--context-r17-rf'],capture_output=True,
            text=True,env=self.env,timeout=30)
        self.assertEqual(result.returncode,0,result.stdout+result.stderr)

    def test_native_desktop_connection(self):
        result = subprocess.run([str(self.program), '--stock-native-desktop'], capture_output=True,
                                text=True, env=self.env, timeout=30)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn('PASS fx-u13stockapps native desktop:', result.stdout)

    def test_context_extended_precedence(self):
        result = subprocess.run([str(self.program), '--context-extended'], capture_output=True,
                                text=True, env=self.env, timeout=30)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn('PASS fx-cxfpu P1:', result.stdout)

    def test_context_zero_fcw(self):
        result = subprocess.run([str(self.program), '--context-zero'], capture_output=True,
                                text=True, env=self.env, timeout=30)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn('PASS fx-cxfpu P2:', result.stdout)

    def test_unaligned_pe_header_is_readable(self):
        from scripts.win32.census import PE, PEError
        for path in sorted(self.corpus.glob('*.exe')):
            data=bytearray(path.read_bytes())
            try: original=PE(data)
            except PEError: continue
            offset=struct.unpack_from('<I',data,60)[0]
            end=original.opt+struct.unpack_from('<H',data,offset+20)[0]+40*len(original.sections)
            if offset%4 or end>=original.headers: continue
            data[offset+1:end+1]=data[offset:end]
            struct.pack_into('<I',data,60,offset+1)
            parsed=PE(data)
            self.assertIn('pe-offset-alignment',parsed.warnings)
            self.assertEqual(parsed.entry,original.entry)
            target=self.out/'unaligned.exe'; target.write_bytes(data)
            result=subprocess.run([str(self.program),'--pe',str(target)],
                                  capture_output=True,text=True,env=self.env,timeout=5)
            self.assertEqual(result.returncode,0,result.stderr)
            self.assertEqual(result.stdout.strip(),'valid')
            return
        self.fail('no valid PE fixture has one spare header byte')

    @classmethod
    def setUpClass(cls):
        cls.out = ROOT/'build/host/win32/kernel'
        cls.out.mkdir(parents=True, exist_ok=True)
        cls.env = dict(os.environ, TMPDIR=str(cls.out), ASAN_OPTIONS='detect_leaks=0')
        cls.program = cls.out/'core'
        subprocess.run(['clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror',
                        '-ffunction-sections','-fdata-sections','-Wl,--gc-sections',
                        '-fsanitize=address,undefined','-fno-sanitize-recover=all',
                        '-I',str(ROOT/'src/kernel/include'),
                        '-DW32_TEST_LAST_FILE='+last_enumerator('src/kernel/include/ciuki/w32_core.h','w32_file_action'),
                        '-DW32_TEST_LAST_SYSTEM='+last_enumerator('src/kernel/include/ciuki/w32_core.h','w32_system_action'),
                        str(ROOT/'tests/host/win32/kernel_core_test.c'),
                        str(ROOT/'src/kernel/fs/path.c'),
                        str(ROOT/'tests/host/proc/signal_legacy.c'),
                        str(ROOT/'tests/host/proc/desktop_legacy.c'),'-o',str(cls.program)],
                       check=True, env=cls.env)
        cls.corpus = ROOT/'build/host/win32/kernel/corpus'
        fixtures.build(cls.corpus)

    def test_production_mechanisms(self):
        result = subprocess.run([str(self.program)],capture_output=True,text=True,env=self.env,timeout=30)
        self.assertEqual(result.returncode,0,result.stdout+result.stderr)
        self.assertIn('w32 core: checks=',result.stdout)
        for marker in ('CreateProcess: caller is creator', 'OpenProcess: native SYSTEM denied',
                       'child mapping: parent opens PID name', 'creator exit: native basic information'):
            self.assertIn('PASS fx-safedisc round 11 '+marker, result.stdout)
        self.assertIn('PASS fx-hlnew FPU: new Win32 threads start with FCW 027F and MXCSR 1F80',result.stdout)   # trial upd12o c000008f
        self.assertIn('PASS fx-scperf W32_S_YIELD: value 0 yields to any ready thread',result.stdout)   # round 2: PeekMessage
        self.assertIn('PASS fx-areafix2 copied-record bounds',result.stdout)
        self.assertIn('PASS fx-w32files item 1 handle rights',result.stdout)   # docs/directives/fx-w32files.md
        self.assertIn('PASS fx-w32user W32_S_HANDLES: every published process',result.stdout)   # NtQuerySystemInformation 16/64
        self.assertIn('PASS fx-safedisc round 5 KUSER_SHARED_DATA.TickCount',result.stdout)
        self.assertIn('PASS fx-safedisc round 5 secdrv flag',result.stdout)
        self.assertIn('PASS fx-safedisc round 6 KUSER_SHARED_DATA XP layout',result.stdout)
        self.assertIn('PASS fx-safedisc round 6 protection records: kernel answer TRACED/UNTRACED/0',result.stdout)
        self.assertIn('budgets 256+128 api_lines=254 fault_lines=125',result.stdout)
        self.assertIn('PASS fx-safedisc round 6 protection trace',result.stdout)
        # fx-safedisc round 7: int 2Dh/2Eh in an NT-version process.
        self.assertIn('PASS fx-safedisc round 7 int 2Dh/2Eh gate',result.stdout)
        self.assertIn('PASS fx-safedisc round 7 w32_fault: int 2Dh breakpoint frame',result.stdout)
        self.assertIn('PASS fx-safedisc round 7 nt_version flag',result.stdout)
        self.assertIn('PASS fx-safedisc round 7 protect records',result.stdout)
        self.assertIn('PASS fx-safedisc round 7 process memory',result.stdout)
        # fx-safedisc round 8 (M1, L1, int3): the kernel's NT WriteProcessMemory, the tick multiplier, int3 parameters.
        self.assertIn('PASS fx-safedisc round 8 process memory',result.stdout)
        self.assertIn('PASS fx-safedisc round 8 int3 parameters',result.stdout)
        self.assertIn('PASS R17 INT01:',result.stdout)
        self.assertIn('PASS fx-safedisc round 8 KUSER tick multiplier',result.stdout)
        self.assertIn("PASS fx-safedisc round 8 MIDI record: the kernel logs mciseq's warning event",result.stdout)
        self.assertIn('PASS fx-safedisc round 8 start record',result.stdout)
        # fx-safedisc round 9 (review H1, L2, L3): the production unmap against the NT write's transaction,
        # the compat record's size, the supervisor write's area limits.
        self.assertIn('PASS fx-safedisc round 9 unmap races',result.stdout)
        self.assertIn('PASS fx-safedisc round 9 compat record size',result.stdout)
        self.assertIn('PASS fx-safedisc round 9 supervisor write limits',result.stdout)
        # fx-safedisc round 10: the version layer in the PEB; delivered page faults on their own budget.
        self.assertIn('PASS fx-safedisc round 10 PEB version',result.stdout)
        self.assertIn('PASS fx-safedisc round 10 page-fault records',result.stdout)
        # fx-bc-nw4: mapped views of a network file (dirty-only flush, reread).
        self.assertIn('w32 network section: dirty-only flush, reread after the last view PASS',result.stdout)
        # fx-xf5 round 3: call 101 CIUKI_SECURITY_SERVICE_FILE's Win32 source.
        self.assertIn('w32 handover source (fx-xf5 CIUKI_SECURITY_SERVICE_FILE)',result.stdout)
        self.assertIn('w32 queue status page: read-only mapping, post/select/quit/send/session/idle publication, thread record reuse, release PASS',result.stdout)   # fx-q3msg
        # fx-instacc round 6 (third review, item 9): explicit lpApplicationName and the virtual COMMAND.COM.
        self.assertIn('PASS fx-instacc round 6 CreateProcess lpApplicationName',result.stdout)
        # fx-instacc round 9: lpApplicationName through the syscall validator (acc-installer-restart 76379d87).
        self.assertIn('PASS fx-instacc round 9 RunOnce hand-off',result.stdout)
        # fx-oopcom: DETACHED_PROCESS (combase's RPCSS and LocalServer32 starts) reaches a child (trial boot 153).
        self.assertIn('PASS fx-oopcom W32_PROCESS: DETACHED_PROCESS and CREATE_NO_WINDOW',result.stdout)
        self.assertIn('PASS fx-stockapps WRITE child',result.stdout)
        self.assertIn('PASS fx-scperf queue status LEASE_COVER follows the lease route',result.stdout)   # round 3
        # fx-peimage: demand-paged image sections for PE views past the 32 MiB snapshot bound.
        for line in ('PASS fx-peimage paged EXE', 'PASS fx-peimage memory ceiling', 'PASS fx-peimage pressure',
                     'PASS fx-peimage medium loss', 'PASS fx-peimage relocated paged DLL', 'PASS fx-peimage signed SFX',
                     'PASS fx-peimage idle', 'PASS fx-peimage retention',
                     'PASS fx-peimage round 2 attributes', 'PASS fx-peimage round 2 insert the disk'):
            self.assertIn(line,result.stdout)
        # fx-vcachefix: the process object is signalled only after the EXE/DLL views, handles, current
        # directories and address space are released (B6 acc-installer-cab-sfx/iexpress DeleteFile 5,
        # RemoveDirectory 170); the paged EXE's check runs inside 'PASS fx-peimage idle'.
        for line in ('PASS fx-vcachefix EXE and DLL', 'PASS fx-vcachefix DOS program'):
            self.assertIn(line,result.stdout)
        for line in COMMITWAIT_LINES:
            self.assertIn(line,result.stdout)
        print(result.stdout,end='')

    def test_commitwait(self):
        # fx-commitwait: every Win32 commit admission waits for the pagefile to grow before it
        # refuses (Windows 98 dynamic swap file); a refusal is logged check=commit, not
        # relocation-base-collision (trial: an 840-page relocated DLL clone, Half-Life vgui2).
        result = subprocess.run([str(self.program), '--commitwait'], capture_output=True,
                                text=True, env=self.env, timeout=60)
        self.assertEqual(result.returncode, 0, result.stdout+result.stderr)
        for line in COMMITWAIT_LINES:
            self.assertIn(line, result.stdout)
        print(result.stdout, end='')

    def test_w32wake_targeted_wakes(self):
        # fx-w32wake: which sleeper each kernel event makes runnable (every waiter class
        # parked through its production call) and the wakes per channel send of a
        # desktop + Win32 message storm (docs/validation/fx-w32wake.md).
        expected = {
            '--w32wake': ('PASS fx-w32wake endpoints:', 'PASS fx-w32wake service wait:',
                          'PASS fx-w32wake USER wait:', 'PASS fx-w32wake object, session, SendMessage,',
                          'PASS fx-w32wake lease input:'),
            '--w32wake-storm': ('fx-w32wake storm after: per channel send: general_passes=0.000 '
                                'threads_made_runnable=0.429 spurious=0.000',
                                'service-wait (w32srv) made runnable per round: 1.000, needed 1.000',
                                'PASS fx-w32wake storm:'),
        }
        for mode, lines in expected.items():
            result = subprocess.run([str(self.program), mode], capture_output=True,
                                    text=True, env=self.env, timeout=60)
            self.assertEqual(result.returncode, 0, result.stdout+result.stderr)
            for line in lines:
                self.assertIn(line, result.stdout)
            print(result.stdout, end='')

    def test_pollherd_targeted_wakes(self):
        # fx-pollherd: which native poll()/select() caller each kernel event makes
        # runnable (every object class: channel, pipe, named pipe, mailslot,
        # listening descriptor; production channel_poll_head and keyed poll
        # entries) and the poller wakes per channel send of the desktop + Win32
        # message storm (docs/validation/fx-pollherd.md).
        expected = {
            '--pollherd': ('PASS fx-pollherd classes:',),
            '--pollherd-storm': ('fx-pollherd storm after: per channel send: pollers_made_runnable=0.429 '
                                 'with_nothing_ready=0.000',
                                 'PASS fx-pollherd storm:'),
        }
        for mode, lines in expected.items():
            result = subprocess.run([str(self.program), mode], capture_output=True,
                                    text=True, env=self.env, timeout=60)
            self.assertEqual(result.returncode, 0, result.stdout+result.stderr)
            for line in lines:
                self.assertIn(line, result.stdout)
            print(result.stdout, end='')

    def test_tray_session_services(self):
        for mode in ('--service-records', '--session-services'):
            result = subprocess.run([str(self.program), mode], capture_output=True,
                                    text=True, env=self.env, timeout=30)
            self.assertEqual(result.returncode, 0, result.stdout+result.stderr)
            print(result.stdout, end='')

    def test_f5_02_structural_rules_in_production(self):
        # Import/resource/TLS walker failures belong to f5-05; the core checks
        # structural headers/sections/directories only. Use the census parser's
        # constructor, not a complete import walk, as the reference boundary.
        from scripts.win32.census import PE, PEError
        for path in sorted(self.corpus.glob('*')):
            if path.suffix not in ('.exe','.dll'):
                continue
            with self.subTest(image=path.name):
                try:
                    PE(path.read_bytes()); expected='valid'
                except PEError as error:
                    expected=str(error)
                result=subprocess.run([str(self.program),'--pe',str(path)],
                                      capture_output=True,text=True,env=self.env,timeout=5)
                self.assertEqual(result.returncode,0,result.stderr)
                self.assertEqual(result.stdout.strip(),expected)

    def test_bootstrap_is_freestanding_and_uses_original_nested_seh(self):
        from scripts.win32.census import PE
        info=core_fixtures.build()
        loader=PE(Path(info['loader']).read_bytes())
        self.assertEqual(loader.base,0x70010000)
        self.assertEqual(loader.imports(),[])
        source=next(s for s in fixtures.manifests() if s['id']=='seh-nested')
        independent=fixtures.compiled(source,self.corpus)
        self.assertEqual(Path(info['exe']).read_bytes(),independent.read_bytes())
        for name in ('CoreResult','CoreRelease'):
            self.assertLess(info[name],loader.size)

    def test_i386_elf_and_both_coff_layouts(self):
        source=self.out/'wire.c'
        source.write_text('#include <ciuki/w32_objects.h>\n'
                          '_Static_assert(sizeof(void*)==4,"pointer");\n'
                          '_Static_assert(sizeof(long)==4,"long");\n'
                          '_Static_assert(sizeof(uint16_t)==2,"WCHAR");\n'
                          '_Static_assert(_Alignof(struct ciuki_w32_context)==4,"context alignment");\n'
                          '_Static_assert(__builtin_offsetof(struct ciuki_w32_context,eip)==184,"EIP");\n'
                          '_Static_assert(__builtin_offsetof(struct ciuki_w32_context,extended)==204,"FXSAVE");\n'
                          '_Static_assert(__builtin_offsetof(struct ciuki_w32_teb,tls_slots)==0xe10,"TLS");\n'
                          'unsigned __attribute__((stdcall)) WinGate(unsigned a,unsigned b){return a+b;}\n')
        for target in ('i686-unknown-elf','i686-pc-windows-msvc','i686-w64-mingw32'):
            obj=self.out/(target+'.o')
            subprocess.run(['clang','--target='+target,'-march=pentiumpro','-ffreestanding',
                            '-fno-builtin','-Wall','-Wextra','-Werror',
                            '-I',str(ROOT/'src/kernel/include'),'-c',str(source),'-o',str(obj)],
                           check=True,env=self.env)
            names=subprocess.run(['llvm-nm','--defined-only',str(obj)],check=True,
                                 capture_output=True,text=True).stdout
            self.assertIn('WinGate' if target.endswith('elf') else '_WinGate@8',names)

    def test_runner_and_kernel_selectors(self):
        sys.path.insert(0,str(ROOT/'scripts/test'))
        from loader_model import selector
        suite=json.loads((ROOT/'tests/suites/f5-core.json').read_text())
        self.assertEqual([c['id'] for c in suite['cases']],
                         ['w32-exceptions-qemu-t23','w32-memory-qemu-t23','w32-objects-qemu-t23',
                          'w32-fullscreen-qemu-t23','w32-fixtures-qemu-t23','w32-registry-qemu-t23',
                          'w32-kernel32-qemu-t23','w32-audio-qemu-t23','w32-gdi32-qemu-t23','w32-crash-qemu-t23','w32-user32-qemu-t23','w32-codecs-qemu-t23','w32-media-qemu-t23','w32-cdaudio-qemu-t23','w32-upper-dlls-qemu-t23','w32-ddraw-qemu-t23','w32-input-qemu-t23','w32-dialogs-qemu-t23','w32-installer-nsis-qemu-t23','w32-restart-qemu-t23','w32-gl-qemu-t23'])
        for case in suite['cases']:
            if case['probe']=='w32-gl':
                self.assertIn('authored, unrun',case['integration_pending'])
                self.assertIn('0x100e0000',case['integration_pending'])
                self.assertEqual(selector(case['selector'].format(run_id='12345678'),'fw_cfg',True)['probe'], 'w32-gl')
                self.assertIn('CIUKI_F5_PROBE("w32-gl",probe_w32_gl)',
                              (ROOT/'src/kernel/probes/f2_probes_desktop.c').read_text())
                continue
            if case['probe']=='w32-installer-nsis':
                self.assertNotIn('integration_pending',case)
                self.assertEqual(selector(case['selector'].format(run_id='12345678'),'fw_cfg',True)['probe'],case['probe'])
                self.assertEqual(case['selector'],'f5:w32-installer-nsis run={run_id}')
                self.assertEqual([p['where']['case'] for p in case['expected']['predicates']],
                                 ['installer_install','installer_cancel','installer_restart_request','installer_uninstall'])
                for predicate in case['expected']['predicates']:
                    self.assertEqual(predicate['fields'],{'errors':{'eq':0},'manifest':{'eq':1}})
                continue
            if case['probe']=='w32-restart':
                self.assertIn('authored, unrun',case['integration_pending'])
                self.assertEqual(case['selector'],'f5:w32-restart run={run_id}')
                self.assertEqual(selector(case['selector'].format(run_id='12345678'),'fw_cfg',True)['probe'],
                                 'w32-restart')
                self.assertIn('CIUKI_F5_PROBE("w32-restart",probe_w32_restart)',
                              (ROOT/'src/kernel/probes/f2_probes_desktop.c').read_text())
                self.assertTrue(all(p['fields']['errors']=={'eq':0} for p in case['expected']['predicates']))
                continue
            if case['probe']=='w32-upper-dlls':
                self.assertIn('authored, unrun',case['integration_pending'])
                self.assertEqual(case['selector'],'f5:w32-upper-dlls run={run_id}')
                # f5-20D: one record per staged DLL, then the totals and the teardown.
                self.assertEqual([p['where']['case'] for p in case['expected']['predicates']],
                                 ['write-gate','fixture','upper_dll','upper_dlls','upper_teardown'])
                upper=json.loads((ROOT/'config/wine-upper.json').read_text())
                staged=sum(1 for r in upper['dlls'].values() if r['qualified'])
                self.assertEqual(case['expected']['predicates'][2]['exact_count'],staged)
                self.assertEqual(case['expected']['predicates'][3]['fields']['dlls'],{'eq':staged})
                self.assertIn('CIUKI_F5_PROBE("w32-upper-dlls"',(ROOT/'src/kernel/probes/f2_probes_desktop.c').read_text())
                continue
            if case['probe']=='w32-dialogs':
                self.assertIn('authored, unrun',case['integration_pending'])
                self.assertEqual(case['selector'],'f5:w32-dialogs run={run_id}')
                self.assertEqual([p['where']['case'] for p in case['expected']['predicates']],
                                 ['write-gate','dialog_units','dialog_controls','dialog_keyboard','dialog_menu',
                                  'dialog_msgbox','font_bridge','font_budget','dialog_teardown'])
                self.assertIn('CIUKI_F5_PROBE("w32-dialogs"',(ROOT/'src/kernel/probes/f2_probes_desktop.c').read_text())
                continue
            if case['probe']=='w32-ddraw':
                self.assertIn('f5-21b',case['integration_pending'])
                self.assertEqual(case['selector'],'f5:w32-ddraw run={run_id}')
                continue
            if case['probe']=='w32-input':
                self.assertIn('f5-21b',case['integration_pending'])
                self.assertEqual(case['selector'],'f5:w32-input run={run_id}')
                self.assertEqual([p['where']['case'] for p in case['expected']['predicates']],
                                 ['input_layouts','input_formats','input_buffering','input_cooperative','input_relative_warp','input_teardown'])
                self.assertTrue(all(p['fields']['errors']=={'eq':0} for p in case['expected']['predicates']))
                continue
            if case['probe']=='w32-codecs':
                self.assertIn('f5-21b',case['integration_pending'])
                self.assertEqual(case['selector'],'f5:w32-codecs run={run_id}')
                self.assertEqual(case['expected']['predicates'][0]['fields']['dlls'],{'eq':8})
                continue
            if case['probe']=='w32-media':
                self.assertIn('authored, unrun',case['integration_pending'])
                self.assertEqual(case['selector'],'f5:w32-media run={run_id}')
                self.assertEqual(case['expected']['predicates'][0]['fields']['errors'],{'eq':0})
                continue
            if case['probe']=='w32-audio':
                self.assertIn('f5-21b',case['integration_pending'])
                self.assertEqual(case['expected']['predicates'][0]['fields']['lead'],{'le':512})
                continue
            if case['probe']=='w32-gdi32':
                self.assertIn('f5-21b',case['integration_pending'])
                self.assertEqual(case['selector'],'f5:w32-gdi32 run={run_id}')
                self.assertEqual([p['where']['case'] for p in case['expected']['predicates']],
                                 ['gdi_dib','gdi_regions_palettes_text','gdi_teardown'])
                continue
            if case['probe']=='w32-crash':
                self.assertIn('f5-21b',case['integration_pending'])
                self.assertEqual(case['selector'],'f5:w32-crash run={run_id}')
                continue
            if case['probe']=='w32-user32':
                self.assertIn('f5-21b',case['integration_pending'])
                self.assertEqual(case['selector'],'f5:w32-user32 run={run_id}')
                self.assertEqual([p['where']['case'] for p in case['expected']['predicates']],
                                 ['user32_sends','user32_input','user32_paint','user32_teardown'])
                continue
            if case['probe']=='w32-registry':
                self.assertIn('f5-21b',case['integration_pending'])
                self.assertEqual(case['selector'],'f5:w32-registry run={run_id}')
                self.assertEqual([p['where']['case'] for p in case['expected']['predicates']],
                                 ['registry_recovery','registry_restart','registry_writers'])
                continue
            if case['probe']=='w32-fullscreen':
                # f5-08 authored the unrun case; f5-21b registered its observer.
                self.assertIn('f5-21b',case['integration_pending'])
                self.assertEqual(case['selector'],'f5:w32-fullscreen run={run_id}')
                self.assertEqual([p['where']['case'] for p in case['expected']['predicates']],
                                 ['indexed_640480','indexed_320200','lease'])
                continue
            selected=selector(case['selector'].format(run_id='12345678'),'fw_cfg',True)
            self.assertEqual(selected['phase'],5)
            self.assertEqual(selected['probe'],case['probe'])
            if case['probe']!='w32-exceptions':
                continue  # only the exceptions case carries the native_sse predicate
            native=[x for x in case['expected']['predicates'] if x['where'].get('case')=='native_sse']
            self.assertEqual(native[0]['fields'],{'vector':{'eq':6},'status':{'eq':4},'ud':{'eq':1}})
        # QEMU TCG never raises #XM (vector 19): nine faults are the TCG floor and the fixture
        # records tcg_fallback=1 for the exact TCG signature; off TCG a missing #XM is an error.
        exceptions=[x for x in suite['cases'][0]['expected']['predicates'] if x['where'].get('case')=='exceptions']
        self.assertEqual(exceptions[0]['fields']['faults'],{'ge':9})
        self.assertEqual(exceptions[0]['fields']['errors'],{'eq':0})
        self.assertIn('tcg_fallback',(ROOT/'tests/host/win32/fixtures/core_loader.c').read_text())
        payload=(ROOT/'tests/host/proc/payload.asm').read_text()
        self.assertIn("je sse_fault",payload)
        self.assertIn('core_spawn(parent,&native_image,"x",&native)',
                      (ROOT/'src/kernel/probes/f5_probes_core.c').read_text())
        with self.assertRaises(ValueError):
            selector('f5:unknown run=12345678','fw_cfg',True)


if __name__=='__main__':
    unittest.main()
