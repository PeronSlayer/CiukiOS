"""The 137-image corpus through the real CIUKI_SYS_W32 backend and kernel VM.
H0 structural/callback model only; PE instructions are never executed here.
"""
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
ROOT=Path(__file__).resolve().parents[3]
sys.path.insert(0,str(ROOT))
from scripts.win32 import fixtures,builtins
from tests.host.win32 import test_loader

class KernelLoaderTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        # The dialogs integration test uses this same kernel-backed loader
        # before handing its returned bytes to the separate USER/GDI model.
        if getattr(cls, '_prepared', False):
            return
        cls.out=ROOT/'build/host/win32/kernel-loader';cls.out.mkdir(parents=True,exist_ok=True)
        cls.env=dict(os.environ,ASAN_OPTIONS='detect_leaks=0')
        cls.images=cls.out/'images';cls.hashes=fixtures.build(cls.images)
        flags=['clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror',
            '-ffunction-sections','-fdata-sections','-fsanitize=address,undefined','-fno-sanitize-recover=all',
            '-I'+str(ROOT/'src/kernel/include')]
        cls.bridge=cls.out/'bridge.o'
        subprocess.run([*flags,'-c',str(ROOT/'tests/host/win32/kernel_loader_bridge.c'),'-o',str(cls.bridge)],check=True)
        # fx-hostred: the kernel32 fixture's stack below 4 GiB (low_stack.c).
        low=cls.out/'low_stack.o'
        subprocess.run([*flags,'-c',str(ROOT/'tests/host/win32/low_stack.c'),'-o',str(low)],check=True)
        sdk=ROOT/'sdk/win32';objects=[cls.bridge,low]
        common=[*flags,'-DW32_HOST_MODEL','-DW32_KERNEL_MODEL','-ffreestanding','-fno-builtin',
            '-I'+str(sdk/'include'),'-I'+str(ROOT/'tests/host/win32/adapter'),
            # fx-q3cpu: Wine 10.0 heap.c through its glue.
            '-I'+str(sdk/'ntdll/wine_heap'),'-I'+str(ROOT/'third_party/wine/ntdll/include')]
        sources=sorted((sdk/'ldr').glob('*.c'))+sorted((sdk/'ntdll').glob('*.c'))+sorted((sdk/'kernel32').glob('*.c'))+[
            sdk/'services/ciuki.c',sdk/'services/start.c',ROOT/'tests/host/win32/adapter/model.c',
            ROOT/'tests/host/win32/adapter/main.c',ROOT/'tests/host/win32/kernel_loader_main.c',ROOT/'tests/host/win32/kernel32_runtime.c']
        for i,source in enumerate(sources):
            obj=cls.out/f'core-{i}.o';objects.append(obj)
            extra=['-Dmain=adapter_model_main'] if source.name=='model.c' else []
            subprocess.run([*common,*extra,'-c',str(source),'-o',str(obj)],check=True)
        cls.program=cls.out/'kernel-loader'
        subprocess.run([*flags,'-Wl,--gc-sections',*map(str,objects),str(ROOT/'src/kernel/fs/path.c'),
            str(ROOT/'tests/host/proc/signal_legacy.c'),str(ROOT/'tests/host/proc/desktop_legacy.c'),
            '-pthread','-o',str(cls.program)],check=True)
        cls._prepared = True

    def command(self,mode,image,expected=0,root=None,env=None):
        result=subprocess.run([self.program,self.images if root is None else root,mode,'/'+image.name,'/','observe'],
            capture_output=True,text=True,env=self.env if env is None else env,timeout=30)
        self.assertEqual(result.returncode,expected,result.stdout+result.stderr)
        self.assertIn('KERNEL_MODEL teardown PASS',result.stdout)
        return result.stdout

    def test_entire_corpus_on_kernel_personality_model(self):
        peaks=[];results=[]
        for spec in fixtures.manifests():
            image=next(self.images/n for n in self.hashes if Path(n).stem==spec['id'])
            error=spec['census'].get('error')
            refusal=(error,193) if error else test_loader.LoaderTests.RUNTIME_REFUSALS.get(spec['id'])
            with self.subTest(image=image.name):
                out=self.command('validate',image,1 if error else 0)
                self.assertIn('REFUSE '+error+' 193' if error else 'PASS validate',out)
                out=self.command('load',image,1 if refusal else 0)
                self.assertIn(f'REFUSE {refusal[0]} {refusal[1]}' if refusal else 'PASS load',out)
                if refusal:self.assertIn('[win32] load',out)
                import re
                peak=int(re.search(r'peak_bytes=(\d+)',out)[1]);peaks.append(peak)
                results.append({'fixture':spec['id'],'refusal':refusal,'peak_bytes':peak})
        self.assertEqual(len(results),137)
        (self.out/'corpus-results.json').write_text(json.dumps(results,indent=2)+'\n')
        print(f'kernel personality corpus: {len(results)}/137; peak bytes {min(peaks)}..{max(peaks)}')

    def test_corpus_through_image_cache(self):
        """fx-dllcache: the same 137 outcomes when every DLL goes through
        W32_LDR_HEADERS (header-only snapshot parsed by the real ntdll
        loader) and W32_LDR_IMAGE|W32_LDR_CACHED, kernel-relocated images
        included; the cache is empty again at teardown."""
        import re
        env=dict(self.env,W32_MODEL_IMAGE_CACHE='1')
        totals={'hits':0,'misses':0,'relocations':0};results=0
        for spec in fixtures.manifests():
            image=next(self.images/n for n in self.hashes if Path(n).stem==spec['id'])
            error=spec['census'].get('error')
            refusal=(error,193) if error else test_loader.LoaderTests.RUNTIME_REFUSALS.get(spec['id'])
            with self.subTest(image=image.name):
                result=subprocess.run([self.program,self.images,'load','/'+image.name,'/','observe'],
                    capture_output=True,text=True,env=env,timeout=30)
                out=result.stdout+result.stderr
                self.assertEqual(result.returncode,1 if refusal else 0,out)
                self.assertIn(f'REFUSE {refusal[0]} {refusal[1]}' if refusal else 'PASS load',out)
                self.assertIn('KERNEL_MODEL teardown PASS',out)
                stats=re.search(r'IMAGE_CACHE hits=(\d+) misses=(\d+) relocations=(\d+)',out)
                self.assertIsNotNone(stats,out)
                for key,value in zip(('hits','misses','relocations'),stats.groups()):totals[key]+=int(value)
                results+=1
        self.assertEqual(results,137)
        self.assertGreater(totals['misses'],0)
        print(f"image cache corpus: 137/137 same outcomes; misses={totals['misses']} hits={totals['hits']} "
              f"kernel relocations={totals['relocations']}")

    def test_module_headers_through_kernel_mapping(self):
        import struct
        raw=bytearray(fixtures.synthetic({'id':'provider','features':['dll','exports','reloc','tls']}))
        preferred=0x10000000
        struct.pack_into('<I',raw,fixtures.O+28,preferred)
        struct.pack_into('<I',raw,0x201,preferred+0x2000)
        # Absolute TLS addresses must validate before and after the SDK's
        # relocation pass, including when the cache already applied fixups.
        data=0x400
        offsets=(0x600,0x604,0x608,0x60c,0x640)
        for offset in offsets:
            address,=struct.unpack_from('<I',raw,data+offset)
            struct.pack_into('<I',raw,data+offset,preferred+address-0x400000)
        struct.pack_into('<II6H',raw,data+0x700+12,0x2000,20,*(0x3000+o for o in offsets),0)
        struct.pack_into('<I',raw,fixtures.O+96+5*8+4,12+20)
        with tempfile.TemporaryDirectory(dir=self.out) as temp:
            Path(temp,'provider.dll').write_bytes(raw)
            for cached in ('0','1'):
                env=dict(self.env);env.pop('W32_MODEL_IMAGE_CACHE',None)
                if cached=='1':env['W32_MODEL_IMAGE_CACHE']='1'
                result=subprocess.run([self.program,temp,'module-headers','/provider.dll','/','observe'],
                    capture_output=True,text=True,env=env,timeout=30)
                (self.out/('module-headers-'+cached+'.log')).write_text(result.stdout+result.stderr)
                self.assertEqual(result.returncode,0,result.stdout+result.stderr)
                self.assertIn('PASS kernel mapped headers:',result.stdout)
                self.assertEqual(result.stdout.count('KERNEL_HEADER relocated=1 '),2)
                if cached=='1':
                    self.assertIn('relocations=1 variants=1 ',result.stdout)
                self.assertIn('KERNEL_MODEL teardown PASS',result.stdout)
                self.assertEqual('IMAGE_CACHE hits=' in result.stdout,cached=='1')

    def test_stub_records_have_process_budget_and_keep_fatal_load_diagnostics(self):
        out=self.command('diagnostics',self.images/'console.exe')
        self.assertEqual(out.count('[win32] stub fixture.dll!FixtureMissing'),1)
        self.assertIn('[win32] load check=missing-export',out)
        self.assertIn('pid=2 tid=1',out)
        import re
        self.assertEqual(re.findall(r'\[win32\] startup pid=2 tid=1 stage=(\w+) tick_ms=\d+',out),
                         ['begin','mapped','bound','ready'])

    def test_fully_raw_image_protection_bounds_pte_work(self):
        # All 2049 image pages have file backing: no sparse virtual tail can
        # bypass the shared-COW rebind work after a batched protection call.
        raw = fixtures.template()
        fixtures.put(raw, 0x86, 1, 2)  # one section
        # Keep the exact preferred address beyond the large source snapshot.
        for offset, value in ((4, 0x800000), (8, 0), (28, 0x10000000),
                              (56, 0x801000), (60, 0x1000)):
            fixtures.put(raw, fixtures.O + offset, value)
        for offset, value in ((8, 0x800000), (16, 0x800000), (20, 0x1000)):
            fixtures.put(raw, fixtures.TABLE + offset, value)
        raw = raw[:0x1000] + bytes(0x800000)
        image = self.images/'fully-raw.exe'
        image.write_bytes(raw)
        out = self.command('raw-protect', image)
        self.assertIn('PASS fully raw image permissions COW isolation and bounded PTE work', out)
        self.assertIn('protect_calls=5 ', out)  # two final runs + three COW transitions
        self.assertIn('RAW_PROTECT pages=2049 ', out)
        print(out, end='')

    def test_play_demand_actual_loader_named_ordinal_missing_and_deduplicated(self):
        out=self.command('play-demand',self.images/'console.exe')
        self.assertEqual(out.count('op=begin version=1'),1)
        self.assertEqual(out.count('op=lookup dll=provider.dll symbol=FixtureValue ok=1'),1)
        self.assertIn('op=lookup dll=provider.dll symbol=#7 ok=1',out)
        self.assertIn('op=lookup dll=provider.dll symbol=#65535 ok=0',out)
        self.assertIn('op=lookup dll=provider.dll symbol=Optional ok=0',out)
        self.assertIn('op=library dll=absent.dll symbol=- ok=0',out)
        self.assertIn('op=end count=6 dropped=0',out)

    def test_play_demand_overflow_is_explicit_and_storage_is_released(self):
        out=self.command('play-demand-overflow',self.images/'console.exe')
        self.assertEqual(out.count('op=lookup '),4096)
        self.assertEqual(out.count('op=overflow'),1)
        self.assertIn('op=end count=4096 dropped=1',out)

    def test_play_stub_overflow_and_unrepresentable_symbols_cannot_hide_demand(self):
        out=self.command('play-stub-overflow',self.images/'console.exe')
        self.assertEqual(out.count('stub fixture.dll!Symbol'),4096)
        self.assertEqual(out.count('op=overflow'),1)
        self.assertIn('op=end count=0 dropped=1',out)
        out=self.command('play-demand-encoding',self.images/'console.exe')
        self.assertEqual(out.count('op=overflow'),1)
        self.assertIn('op=library dll=~df394b.tmp symbol=- ok=1',out)
        self.assertIn('op=lookup dll=~df394b.tmp symbol=Setup ok=1',out)
        self.assertIn('op=end count=2 dropped=1',out)

    def test_kernel32_wrappers_on_kernel_model(self):
        # fx-hostred: the fixture runs on a stack below 4 GiB (low_stack.c),
        # since kernel32 waits pass the kernel a stack handle array
        # (fx-hlperf2). ASan's fake stack would move that array above 4 GiB
        # again, so it is off for this command, as in test_kernel32.py's
        # hlperf2 wait test.
        env=dict(self.env,ASAN_OPTIONS=self.env['ASAN_OPTIONS']+':detect_stack_use_after_return=0')
        out=self.command("kernel32",self.images/"console.exe",env=env)
        self.assertIn("PASS kernel32 VM heap objects waits TLS codepages time environment",out)
        self.assertIn("PASS kernel32 f5-20A process queries heap compaction",out)

    def dialogs_fixture_output(self):
        import shutil
        builtins.build(self.images/'System/Win32')
        target=self.images/'System/Win32/Fixtures';target.mkdir(exist_ok=True)
        shutil.copyfile(self.images/'System/Win32/fixtures/dialogs-exercise.exe',target/'dialogs-exercise.exe')
        return self.command('dialogs-startup',target/'dialogs-exercise.exe')

    def test_dialogs_fixture_startup_on_kernel_model(self):
        out=self.dialogs_fixture_output()
        self.assertIn('PASS dialogs startup old result collision=487 new result free commit RW zero GetModuleHandleA',out)
        self.assertIn('PASS dialogs compiled PE FindResource LoadResource LockResource SizeofResource',out)
        self.assertIn('PASS resource recovery current READONLY image only; NOACCESS GUARD modifiers and query failure keep filter',out)

    def test_restart_fixture_startup_and_result_page_on_kernel_model(self):
        import shutil
        builtins.build(self.images/'System/Win32')
        target=self.images/'System/Win32/Fixtures';target.mkdir(exist_ok=True)
        shutil.copyfile(self.images/'System/Win32/fixtures/restart-exercise.exe',target/'restart-exercise.exe')
        out=self.command('restart-startup',target/'restart-exercise.exe')
        self.assertIn('PASS restart compiled PE imports startup result=100d0000 free commit RW zero release',out)
    def test_upper_and_kernel32_result_pages_are_free_after_actual_imports(self):
        import shutil
        builtins.build(self.images/'System/Win32')
        target = self.images/'System/Win32/Fixtures'
        target.mkdir(exist_ok=True)
        for name in ('upper', 'kernel32'):
            image = name+'-exercise.exe'
            shutil.copyfile(self.images/'System/Win32/fixtures'/image, target/image)
            out = self.command(name+'-startup', target/image)
            self.assertIn('new result free commit RW zero GetModuleHandleA', out)

    def test_core_observer_result_pages_are_free_after_actual_imports(self):
        import shutil
        from scripts.win32 import core_observer_fixtures
        builtins.build(self.images/'System/Win32')
        target = self.images/'System/Win32/Fixtures'
        target.mkdir(exist_ok=True)
        for name in core_observer_fixtures.NAMES:
            with self.subTest(fixture=name):
                image = name+'-exercise.exe'
                shutil.copyfile(self.images/'System/Win32/fixtures'/image, target/image)
                out = self.command(name+'-exercise-startup', target/image)
                self.assertIn('new result free commit RW zero GetModuleHandleA', out)

    def test_gl_result_page_is_free_after_actual_imports(self):
        import shutil
        from scripts.win32 import upper_dlls
        # Mesa's merged OpenGL provider imports the qualified Wine CRT.
        # Use the image's verified stager, including its real dependency
        # closure, rather than bind against an incomplete core-only store.
        record=json.loads(upper_dlls.UPPER_RECORD.read_text())
        qualified={n for n,r in record['dlls'].items() if r['qualified'] is True}
        if not all((upper_dlls.UPPER_PE/n).is_file() for n in qualified):
            self.skipTest('qualified Wine upper providers required for Mesa OpenGL; tests do not rebuild them')
        # Core rebuilds reject unlisted PEs. Keep staged Wine providers out
        # of the shared core store used by subsequent loader/dialog tests.
        with tempfile.TemporaryDirectory(prefix='gl-imports-',dir=self.out) as name:
            root=Path(name)
            folder=root/'System/Win32'
            builtins.build(folder)
            store=json.loads((folder/'builtin-store.json').read_text())
            _,staged=upper_dlls.stage_reused(folder,store)
            self.assertIsNotNone(staged)
            for path in staged.iterdir():
                shutil.copyfile(path,folder/path.name)
            target=folder/'Fixtures';target.mkdir(exist_ok=True)
            image='gl-exercise.exe'
            shutil.copyfile(folder/'fixtures'/image,target/image)
            out=self.command('gl-startup',target/image,root=root)
            self.assertIn('new result free commit RW zero GetModuleHandleA',out)
            store=json.loads((folder/'builtin-store.json').read_text())
            self.assertEqual(sum(d['name']=='opengl32.dll' for d in store['dlls']),1)
            self.assertEqual(sum(d['name']=='glu32.dll' for d in store['dlls']),1)
            self.assertIn('PASS GLU builtin static import closure and kernel32 GetProcAddress; NURBS absent',out)

    def test_fixed_address_virtualalloc_on_kernel_model(self):
        self.assertIn('PASS kernel32 fixed VirtualAlloc exact rounding collision=487 invalid=87 zero RW release',
                      self.command('fixed-alloc',self.images/'console.exe'))

    def test_kernel32_non_ascii_module_paths(self):
        import shutil
        directory=self.images/'café';directory.mkdir(exist_ok=True)
        shutil.copyfile(self.images/'exports.dll',directory/'Euro€.dll')
        self.assertIn('PASS kernel32 ACP1252 UTF8 module path round trip',
                      self.command('unicode-paths',self.images/'console.exe'))

    def test_commit_refusal_is_not_enough_memory(self):
        """fx-commitwait round 2: LoadLibrary of a DLL whose image section the kernel cannot
        commit (the pagefile cannot grow) fails with ERROR_NOT_ENOUGH_MEMORY (8), as on
        Windows, not ERROR_BAD_EXE_FORMAT (193): the kernel status crosses the SDK loader
        services. Uncached, and through the image cache's relocated copy (the trial's
        Half-Life vgui2.dll case). The same load succeeds once the pagefile can grow."""
        for cached in (False,True):
            env=dict(self.env,**({'W32_MODEL_IMAGE_CACHE':'1'} if cached else {}))
            with self.subTest(cached=cached):
                result=subprocess.run([self.program,self.images,'commit-memory','/provider.dll','/','observe'],
                    capture_output=True,text=True,env=env,timeout=30)
                out=result.stdout+result.stderr
                self.assertEqual(result.returncode,0,out)
                mode='cached' if cached else 'uncached'
                self.assertIn(f'COMMIT_MEMORY {mode} refused module=(nil) error=8',out)
                self.assertIn('check=commit error=8',out)
                self.assertNotIn('error=193',out)
                self.assertIn(f'COMMIT_MEMORY {mode} grown',out)
                self.assertIn('PASS fx-commitwait LoadLibrary: a refused commitment is ERROR_NOT_ENOUGH_MEMORY (8)',out)
                self.assertIn('KERNEL_MODEL teardown PASS',out)
                print(out[out.index('COMMIT_MEMORY'):].split('KERNEL_MODEL')[0],end='')

    def test_kernel32_create_process_transaction(self):
        builtins.build(self.images/'System/Win32')
        self.assertIn("PASS kernel32 kernel CreateProcess",self.command("spawn",self.images/'console.exe'))

    def test_win16_host_starts_on_kernel_spawn_and_takes_is5_fallback(self):
        """fx-is5win16b: a Windows NE launched through the real CreateProcess
        transaction starts the Win16 host, and the real ntdll start binds
        the host PE from that process's retained snapshot (the old kernel
        kept the NE there: pe-signature, error 193, "SETUP.EXE is not a
        valid Win32 application", acc-installshield5). The host then reads
        its NE by path and takes the IS5 fallback: one record, is5boot as
        a child of the host, member of its group."""
        import shutil
        from scripts.win16 import host as win16host
        builtins.build(self.images/'System/Win32')
        root=self.out/'win16-root';shutil.rmtree(root,ignore_errors=True)
        shutil.copytree(self.images/'System/Win32',root/'System/Win32')
        win16host.build(self.out/'win16-host')
        (root/'System/Win16').mkdir(parents=True)
        shutil.copyfile(self.out/'win16-host/win16host.exe',root/'System/Win16/win16host.exe')
        shutil.copyfile(self.images/'console.exe',root/'System/Win32/is5boot.exe')
        # The acc-installshield5 medium itself: a header-only Windows NE
        # (no code) beside SETUP.INS and an _INST32I.EX_ engine archive.
        from scripts.test import iso_fixtures
        for name,data in iso_fixtures.is5_files().items():(root/name).write_bytes(data)
        out=self.command('win16-host',root/'SETUP.EXE',root=root)
        self.assertRegex(out,r'\[win32\] is5 path=win16 pid=\d+')
        self.assertRegex(out,r'\[win32\] win16 host pid=\d+ group=\d+ gen=\d+ arena=00010000\+90000')
        self.assertIn('PASS win16 host start main=00400000 image=/SETUP.EXE',out)
        self.assertIn('PASS win16 host reads its NE by path',out)
        self.assertRegex(out,r'\[win32\] is5 path=fallback reason=win16-load-error:11 module=SETUP.EXE pid=\d+')
        self.assertIn('WIN16_CHILD',out)
        self.assertIn('PASS win16 host IS5 fallback record and bootstrap child',out)
        self.assertNotIn('pe-signature',out)
        self.assertNotIn('error=193',out)
        shutil.rmtree(root,ignore_errors=True)

    def test_kernel32_search_and_spawn_exit_races(self):
        builtins.build(self.images/'System/Win32')
        source=self.out/'native-child.c';source.write_text('void _start(void) { for (;;) {} }\n')
        obj=self.out/'native-child.o'
        subprocess.run(['clang','--target=i686-unknown-elf','-ffreestanding','-fno-stack-protector',
                        '-c',str(source),'-o',str(obj)],check=True)
        subprocess.run(['ld.lld','-m','elf_i386','--entry=_start','-Ttext=0x400000',
                        '-o',str(self.images/'native-child.exe'),str(obj)],check=True)
        self.assertIn('PASS kernel32 search precedence=5',self.command('spawn-edges',self.images/'console.exe'))

    def test_runtime_services_on_kernel_model(self):
        self.assertIn('PASS kernel heap critical waits SEH filter',self.command('runtime',self.images/'console.exe'))
        out=self.command('startup',self.images/'compiled-tls.exe')
        self.assertIn('PASS kernel startup parameters TLS DATAFILE',out)
        for stage in ('begin','mapped','bound','ready'):
            self.assertEqual(out.count('stage='+stage+' '),1)
        self.assertIn('PASS kernel forced relocation COW',out)
        out=self.command('attach-fail',self.images/'consumer.exe')
        self.assertIn('PASS kernel attach failure start status rollback',out)
        self.assertIn('[win32] load check=dllmain-attach-failed',out)

    def test_shipped_programs_and_builtins_import_closure(self):
        """Every static import of every shipped builtin and authored program
        (the image copies fixtures.json to /System/Win32 and /WINDOWS) names
        an export of that builtin DLL. The loader corpus, which resolves
        against its own provider DLLs or is malformed on purpose, keeps its
        oracle in the corpus tests. img27: CDPLAYER.EXE, MPLAYER.EXE and
        CODECS.EXE bound RegisterClassA to advapi32.dll and refused to start."""
        from scripts.win32 import census,upper_dlls,wsh
        folder=self.images/'System/Win32'
        builtins.build(folder)
        store=json.loads((folder/'builtin-store.json').read_text())
        # The image's store: qualified reused Wine PEs and WSH staged exactly
        # as the image builder's win32_payloads does, when their caches exist.
        record=json.loads(upper_dlls.UPPER_RECORD.read_text())
        qualified={n for n,r in record['dlls'].items() if r['qualified'] is True}
        staged_dir=None
        if all((upper_dlls.UPPER_PE/n).is_file() for n in qualified) and (wsh.CACHE/'build.json').is_file():
            store,staged_dir=upper_dlls.stage_reused(folder,store)
            if staged_dir:
                store=wsh.stage(staged_dir,store)
        def path(dll):
            if staged_dir and (dll.get('wine_reused') is True or dll.get('wine_wsh') is True):
                return staged_dir/dll['path']
            return folder/dll['path']
        exports={}
        for dll in store['dlls']:
            table={}
            for e in census.inspect(path(dll).read_bytes())['exports']:
                for name in [*e['names'],'#'+str(e['ordinal'])]:
                    table[name]=e
            exports[dll['name'].lower()]=table
        def unresolved(dll,symbol,depth=0):
            dll=dll.lower()
            if dll in qualified and not staged_dir:
                return None  # census placeholder until the Wine PE is staged
            entry=exports.get(dll,{}).get(symbol)
            if entry is None or depth>=16:
                return 'absent'
            target,_,name=(entry.get('forwarder') or '').partition('.')
            return unresolved(target+'.dll',name,depth+1) if target else None
        corpus={spec['id'] for spec in fixtures.manifests()}
        shipped=json.loads((folder/'fixtures.json').read_text())['files']
        images=[path(d) for d in store['dlls']]
        images+=[folder/'fixtures'/n for n in sorted(shipped)
                 if Path(n).stem not in corpus and Path(n).suffix.lower() in ('.exe','.dll')]
        if staged_dir:
            images+=[staged_dir/n for n in ('wscript.exe','cscript.exe','reconcile.exe','oleobject.exe',
                                            'twainscan.exe','twain_32.dll')]
        self.assertIn(folder/'fixtures/cdplayer.exe',images)
        # fx-tapi: Phone Dialer, the Telephony/Modems helper and the TAPI
        # client fixture bind tapi32.dll, a builtin with no census placeholder.
        for name in ('dialer.exe','telephon.exe','tapiclient.exe'):
            self.assertIn(folder/'fixtures'/name,images)
        self.assertIn('tapi32.dll',exports)
        self.assertIn('lineMakeCallA',exports['tapi32.dll'])
        # fx-cxw32zip (19ca803b9) ships the Open Watcom NE program area-hello16.exe as the W32-7
        # witness: its module references are resolved by the Win16 NE loader, not a PE import
        # table. Exactly that image is excluded; any other non-PE image still fails census.inspect.
        def ne_image(data):
            at=int.from_bytes(data[0x3c:0x40],'little') if len(data)>=0x40 else 0
            return data[:2]==b'MZ' and data[at:at+2]==b'NE'
        ne=[image.name for image in images if ne_image(image.read_bytes())]
        self.assertEqual(ne,['area-hello16.exe'])
        images=[image for image in images if image.name not in ne]
        missing=[]
        for image in images:
            for row in census.inspect(image.read_bytes())['imports']:
                if row['kind']!='static':
                    continue
                missing+=[f"{image.name}: {row['dll']}!{s}" for s in row['symbols'] if unresolved(row['dll'],s)]
        self.assertEqual(missing,[])

    def test_production_builtin_store_through_kernel_loader(self):
        builtins.build(self.images/'System/Win32')
        from scripts.win32 import census
        coverage=json.loads((self.images/'System/Win32/kernel32-coverage.json').read_text())
        exports={name for e in census.inspect((self.images/'System/Win32/kernel32.dll').read_bytes())['exports'] for name in e['names']}
        expected=set()
        from scripts.win32 import stubs
        for source in ('docs/design/research/win32-layer-2026-10-14.md','docs/design/win32-census/fixtures.txt'):
            expected.update(stubs.imports((ROOT/source).read_text()).get('kernel32.dll',set()))
        expected.update(stubs.acceptance_imports('kernel32.dll'))  # f5-15B acceptance installers
        from scripts.win32 import win98_exports  # fx-w32exports: Windows 98 SE KERNEL32 4.10
        expected.update(win98_exports.names('kernel32.dll')|set(win98_exports.KERNEL32_ALIASES))
        self.assertEqual({e['name'] for e in coverage['exports']},expected)
        self.assertTrue(expected-set(win98_exports.KERNEL32_ORDINALS)<=exports)
        self.assertTrue({'VerLanguageNameA','VerLanguageNameW','GetVersion','GetVersionExA','GetVersionExW'}<=exports)
        self.assertEqual(coverage['deferred_vfs'],[])
        self.assertEqual(set(coverage['required_vfs']),{'LockFile','LockFileEx','UnlockFile','UnlockFileEx'})
        self.assertTrue(set(coverage['required_vfs'])<=exports)
        self.assertIn('provisional',coverage['scope'])
        self.assertIn('PASS kernel builtin store imports helpers pinning',self.command('store',self.images/'builtin-import.exe'))
        # f5-20A: every core-implement/core-w21-stub decision of the reused Wine
        # DLLs owned by kernel32/ntdll/advapi32/version resolves through the
        # production loader and store (forwarders into LZ32 included).
        decisions=[d for d in json.loads((ROOT/'config/wine-upper.json').read_text())['decisions']
                   if d.get('audit','f5-14b')=='f5-14b']
        owners=('kernel32.dll','ntdll.dll','advapi32.dll','version.dll')
        pairs=sorted({(d['owner'],d['name']) for d in decisions
                      if d['owner'] in owners and d['action'] in ('core-implement','core-w21-stub')})
        self.assertEqual(len({n for o,n in pairs}),len(pairs))
        self.assertEqual(len(pairs),110+24+47+3)
        (self.images/'System/Win32/upper-symbols.txt').write_text(''.join(f'{o} {n}\n' for o,n in pairs))
        out=self.command('upper-core',self.images/'builtin-import.exe')
        self.assertIn(f'PASS kernel f5-20A upper core exports={len(pairs)} loader references resources NT services',out)
        upper={row['name']:row for row in coverage['upper']}
        self.assertEqual(set(upper),{n for o,n in pairs if o=='kernel32.dll'})
        self.assertTrue({n for n,r in upper.items() if r['action']=='core-w21-stub'}==
                        {n for n,r in upper.items() if r['status']=='W21 typed failure'})
        self.assertEqual({n for n,r in upper.items() if r['status'].startswith('forwarder')},
                         {'LZClose','LZCopy','LZOpenFileW','LZRead','LZSeek'})
        facades=json.loads((self.images/'System/Win32/facades-upper-coverage.json').read_text())
        self.assertEqual({k:len(v) for k,v in facades.items()},{'advapi32.dll':47,'version.dll':3})
        # f5-20B: every user32/gdi32 decision and the amendment's kernel32
        # Unicode functions (with their new ANSI cores) resolve too.
        names=sorted({(d['owner'],d['name']) for d in decisions
                      if d['owner'] in ('user32.dll','gdi32.dll') and d['action'] in ('core-implement','core-w21-stub')})
        self.assertEqual(len(names),108+55)
        names+=[('kernel32.dll',n) for n in ('CreateFileW','LoadLibraryW','LoadLibraryExW','GetModuleHandleW',
            'GetModuleFileNameW','CreateEventW','CreateMutexW','GetVersionExW','GetEnvironmentVariableW',
            'GetCommandLineW','CreateProcessW','CompareStringW','CompareStringA','GetLocaleInfoW',
            'GetStringTypeW','LCMapStringW','LCMapStringA')]
        (self.images/'System/Win32/upper-names.txt').write_text(''.join(f'{o} {n}\n' for o,n in names))
        out=self.command('upper-names',self.images/'builtin-import.exe')
        self.assertIn(f'PASS kernel f5-20B upper user32 gdi32 kernel32 exports={len(names)}',out)
        for name in ('user32','gdi32'):
            rows=json.loads((self.images/f'System/Win32/{name}-coverage.json').read_text())['upper']
            self.assertEqual({r['name'] for r in rows},{n for o,n in names if o==name+'.dll'})
            self.assertTrue(all(r['status']!='undecided' for r in rows))
        kernel={row['name']:row for row in coverage['exports']}
        self.assertFalse({'CompareStringW','GetLocaleInfoW','GetStringTypeW','LCMapStringW'}&
                         {n for n,r in kernel.items() if r['status']!='implemented'})

    def test_builtin_image_payload_rules_without_image_build(self):
        import importlib.util
        # The qualified reused Wine PEs come from the cached upper build
        # (make upper), which a fresh worktree lacks and which goes stale when
        # config/wine-upper.json is re-pinned. That is an environment state,
        # not a product defect: skip with the remedy instead of failing
        # obscurely inside the image builder.
        import hashlib
        from scripts.win32 import upper_dlls, wine_help, help_fixture
        record=json.loads((ROOT/'config/wine-upper.json').read_text())
        stale=sorted(n for n,r in record['dlls'].items() if r['qualified'] is True and
                     (not (upper_dlls.UPPER_PE/n).is_file() or
                      hashlib.sha256((upper_dlls.UPPER_PE/n).read_bytes()).hexdigest()!=r['sha256']))
        if stale:
            self.skipTest(f'cached reused Wine PEs in build/win32/upper/pe are missing or differ from '
                          f'config/wine-upper.json ({len(stale)}, first {stale[0]}); run "make upper" '
                          '(scripts/win32/wine_upper.py cached-build) to rebuild them')
        try:
            wine_help.verify_candidates(wine_help.OUTPUT)
            help_fixture.verify(wine_help.OUTPUT)
        except (OSError, ValueError):
            self.skipTest('complete Help/acceptance payload absent or stale; run the upper build')
        spec=importlib.util.spec_from_file_location('image_builder',ROOT/'scripts/build_image.py')
        image=importlib.util.module_from_spec(spec);spec.loader.exec_module(image)
        with tempfile.TemporaryDirectory(dir=self.out) as temporary:
            folder=Path(temporary);builtins.build(folder)
            # The image build stages the cached Voodoo and GL-module DLLs from
            # build/apps/win32/<name> (there folder is build/apps/win32); the
            # temporary folder links the same verified caches.
            from scripts.win32 import voodoo,glmodules
            for name,module in (('voodoo',voodoo),('glmodules',glmodules)):
                if not module.manifest_ok(module.OUT):
                    self.skipTest(f'cached {name} DLLs missing or stale in {module.OUT}; run "make apps"')
                (folder/name).symlink_to(module.OUT,target_is_directory=True)
            sources,directories,meta=image.win32_payloads(folder)
            self.assertIn('/System/Win32/ntdll.dll',sources)
            self.assertIn('/System/Win32',directories)
            self.assertIn('/System/Win32/BUILTIN.BIN',sources)
            self.assertEqual(sources['/System/Win32/is5boot.exe'],folder/'is5boot.exe')
            self.assertIn('/system/licenses/IS5-blast.txt',sources)
            self.assertEqual((folder/'is5boot.exe').read_bytes()[:2],b'MZ')
            # fx-dosfromwin: the DOS agent the kernel starts for MS-DOS programs.
            self.assertEqual(sources['/System/Win32/dosagent.exe'],folder/'dosagent.exe')
            self.assertEqual((folder/'dosagent.exe').read_bytes()[:2],b'MZ')
            # fx-bc-ax: Windows Script Host and TWAIN place their components in
            # C:\WINDOWS\SYSTEM as Windows 98 does. The complete Help DLLs
            # also have Windows aliases; their builtin paths stay in the store.
            system={p for p in sources if p.startswith('/WINDOWS/SYSTEM/')}
            wsh_twain={'/WINDOWS/SYSTEM/'+n for n in ('jscript.dll','vbscript.dll','scrrun.dll','wshom.ocx','twain_32.dll')}
            # fx-bc-oleoop: RPCSS.EXE, the COM service process, is a program
            # (scripts/win32/wine_upper.py PROGRAM_INSTALL), not a builtin.
            # Stock programs placed in C:\WINDOWS\SYSTEM (MSCONFIG.EXE) are programs too.
            from scripts.win32 import stockapps
            stock_system={row['path'] for row in stockapps.programs() if row['path'].startswith('/WINDOWS/SYSTEM/')}
            programs=system&({'/WINDOWS/SYSTEM/RPCSS.EXE'}|stock_system)
            system-=programs
            help_names={d['name'] for d in meta['builtins'] if d.get('wine_help') is True}
            help_system={'/WINDOWS/SYSTEM/'+n for n in help_names}
            # fx-voodoo12, fx-gpuhist: the 3dfx Glide DLLs and the family GL modules are
            # plain system DLLs; fx-d3d89: the DirectX 8.1 runtime installs its builtins
            # in C:\WINDOWS\SYSTEM as the redistributable does.
            voodoo_gl={p for module in (voodoo,glmodules) for p in module.stage(module.OUT)
                       if p.startswith('/WINDOWS/SYSTEM/')}
            dx81_system={'/WINDOWS/SYSTEM/'+d['name'] for d in meta['builtins'] if d.get('wine_dx81') is True}
            self.assertTrue(voodoo_gl and dx81_system)
            # fx-instaccept: Windows Installer 2.0 and its OLE type libraries live in
            # C:\WINDOWS\SYSTEM as on Windows 98 (config/cd-components.json Wine component).
            msi_system={'/WINDOWS/SYSTEM/'+n for n in ('MSI.DLL','MSIEXEC.EXE','MSIHND.DLL','MSIMSG.DLL','MSISIP.DLL',
                                                       'MSPATCHA.DLL','ODBCCP32.DLL','STDOLE2.TLB','STDOLE32.TLB')}
            self.assertEqual(system,wsh_twain|help_system|voodoo_gl|dx81_system|(msi_system&system))
            self.assertEqual(msi_system&system,msi_system)
            combined=directories|{'/System','/system/licenses'}
            self.assertEqual(len(combined),len({d.casefold() for d in combined}))
            # f5-20C: 32 + nine absent-DLL W21 stubs (+ mciavi32.dll, f5-12B);
            # f5-20D: plus the qualified reused Wine PEs of the cached upper
            # build, each replacing its census placeholder when one exists.
            upper=json.loads((ROOT/'config/wine-upper.json').read_text())
            staged={n for n,r in upper['dlls'].items() if r['qualified']}
            core=json.loads((folder/'builtin-store.json').read_text())['dlls']
            replaced={d['name'] for d in core if d['name'] in staged}
            # Includes ciukishell, OpenGL, G26 Winsock 2 and G15B HTML Help.
            self.assertEqual(len(core),61)  # 61 with WNASPI32.DLL (fx-safedisc round 1, no census placeholder); 60 after the 2026-11-19 lane merges (iccvid from fx-area3d among them); fx-beta-glu GLU; then imm32, mpr (fx-bc-nw1), netapi32 (fx-bc-nw3), tapi32 (fx-tapi), winspool.drv (printing), wab32 (fx-bc-net7 round 4); the test skips in a worktree without the upper cache, so the count went stale
            # fx-bc-d3d: the recorded Wine 9 graphics PEs (wined3d, wineddraw, d3d8, d3d9)
            # are staged after the upper build when its cache is current (wine9_d3d.stage).
            wine_d3d={d['name'] for d in meta['builtins'] if d.get('wine_d3d') is True}
            expected_names={d['name'] for d in core}|staged|help_names|{Path(p).name for p in wsh_twain}|wine_d3d|{Path(p).name for p in dx81_system}
            self.assertEqual({d['name'] for d in meta['builtins']},expected_names)
            self.assertEqual(len(meta['builtins']),len(expected_names))
            for name in ('/WINDOWS/WINHLP32.EXE','/WINDOWS/HH.EXE',
                         '/System/Win32/Fixtures/Help/whole-viewer.exe',
                         '/System/Win32/Fixtures/Help/authored.hlp',
                         '/System/Win32/Fixtures/Help/authored.chm'):
                self.assertIn(name,sources)
            self.assertIn('/System/Win32/ws2_32.dll',sources)
            self.assertIn('/System/Win32/hhctrl.ocx',sources)
            self.assertIn('/System/Win32/opengl32.dll',sources)
            self.assertIn('/System/Win32/Fixtures/gl-exercise.exe',sources)
            self.assertEqual({d['name'] for d in meta['builtins'] if d.get('wine_reused') is True},staged)
            for name in staged:
                self.assertIn('/System/Win32/'+name,sources)
                self.assertIn('/system/licenses/WINE-PATCHES.md',sources)
                self.assertIn('/system/licenses/WINE-musl-COPYRIGHT.txt',sources)
                self.assertIn('/system/licenses/WINE-zlib-NOTICE.txt',sources)
                self.assertEqual(sources['/System/Win32/'+name].parent.name,'staged')
            self.assertIn('/System/Win32/dsetup.dll',sources)
            self.assertIn('/System/Win32/dsetup32.dll',sources)
            self.assertIn('/System/Win32/upper-builtins-inventory.json',sources)
            self.assertIn('/System/Win32/imaadp32.acm',sources)
            self.assertIn('/system/licenses/WINE-SOURCE-OFFER.txt',sources)
            self.assertIn('/System/Win32/codecs-inventory.json',sources)
            manifest=folder/'builtin-store.json';original=manifest.read_text()
            data=json.loads(original);data['dlls'][1]['base']=data['dlls'][0]['base'];manifest.write_text(json.dumps(data))
            with self.assertRaisesRegex(ValueError,'overlap'):image.win32_payloads(folder)
            manifest.write_text(original)
            binary=folder/'BUILTIN.BIN';original_binary=binary.read_bytes()
            binary.write_bytes(original_binary[:-1]+bytes([original_binary[-1]^1]))
            with self.assertRaisesRegex(ValueError,'binary manifest'):image.win32_payloads(folder)
            binary.write_bytes(original_binary)
            raw=bytearray((folder/'ntdll.dll').read_bytes());raw[-1]^=1;(folder/'ntdll.dll').write_bytes(raw)
            with self.assertRaisesRegex(ValueError,'SHA256'):image.win32_payloads(folder)

    def test_upper_directsetup_store_measurements(self):
        import re
        builtins.build(self.images/'WINDOWS/SYSTEM')
        results={}
        for name,mode in (('baseline','upper-store-baseline'),('dsetup.dll','upper-store-dsetup'),
                          ('dsetup32.dll','upper-store-dsetup32')):
            out=self.command(mode,self.images/'console.exe')
            self.assertIn('PASS kernel DirectSetup store H0 '+name,out)
            self.assertIn('bind/callback observation only',out)
            results[name]={'peak_bytes':int(re.search(r'peak_bytes=(\d+)',out)[1]),
                           'peak_cow_commitments':int(re.search(r'cow_credits=(\d+)',out)[1])}
        for name in ('dsetup.dll','dsetup32.dll'):
            self.assertGreater(results[name]['peak_bytes'],results['baseline']['peak_bytes'])
            results[name]['increment_over_baseline_bytes']=results[name]['peak_bytes']-results['baseline']['peak_bytes']
        (self.out/'directsetup-store-results.json').write_text(json.dumps(results,indent=2)+'\n')

if __name__=='__main__':unittest.main()
