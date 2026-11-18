"""Host tests of the production Win32 mixer; no audio device or guest access."""
import os
from pathlib import Path
import subprocess
import unittest
ROOT=Path(__file__).resolve().parents[4]
class Audio(unittest.TestCase):
    def test_pcm_and_com(self):
        out=ROOT/'build/host/win32/audio';out.mkdir(parents=True,exist_ok=True)
        exe=out/'pcm'
        subprocess.run(['clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror','-DW32_HOST_MODEL','-fsanitize=address,undefined','-fno-sanitize-recover=all','-I'+str(ROOT/'sdk/win32/include'),'-I'+str(ROOT/'src/kernel/include'),str(ROOT/'tests/host/win32/audio/pcm_test.c'),str(ROOT/'sdk/win32/audio/mix.c'),str(ROOT/'sdk/win32/audio/dscapture.c'),str(ROOT/'sdk/win32/services/bytes.c'),'-lm','-o',str(exe)],check=True)
        p=subprocess.run([exe],capture_output=True,text=True,env=dict(os.environ,ASAN_OPTIONS='detect_leaks=0'))
        self.assertEqual(p.returncode,0,p.stdout+p.stderr)
        self.assertIn('PASS PCM exact',p.stdout)

    def test_capture(self):
        out=ROOT/'build/host/win32/audio';out.mkdir(parents=True,exist_ok=True)
        exe=out/'capture'
        subprocess.run(['clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror','-DW32_HOST_MODEL','-fsanitize=address,undefined','-fno-sanitize-recover=all','-I'+str(ROOT/'sdk/win32/include'),'-I'+str(ROOT/'src/kernel/include'),str(ROOT/'tests/host/win32/audio/capture_test.c'),str(ROOT/'sdk/win32/audio/mix.c'),str(ROOT/'sdk/win32/services/bytes.c'),'-o',str(exe)],check=True)
        p=subprocess.run([exe],capture_output=True,text=True)
        self.assertEqual(p.returncode,0,p.stdout+p.stderr)
        self.assertIn('PASS capture PCM oracle',p.stdout)

    def test_mix_equivalence(self):
        # fx-q3mesa: production renderer against its previous version.
        out=ROOT/'build/host/win32/audio';out.mkdir(parents=True,exist_ok=True)
        sources=[str(ROOT/'tests/host/win32/audio/mix_equivalence_test.c'),str(ROOT/'tests/host/win32/audio/mix_oracle.c'),str(ROOT/'sdk/win32/audio/mix.c'),str(ROOT/'sdk/win32/services/bytes.c')]
        for optimized in (False,True):
            exe=out/('mix-equivalence-cost' if optimized else 'mix-equivalence')
            flags=['-O2'] if optimized else ['-O1','-g','-fsanitize=address,undefined','-fno-sanitize-recover=all']
            subprocess.run(['clang','-std=c17',*flags,'-Wall','-Wextra','-Werror','-DW32_HOST_MODEL','-I'+str(ROOT/'sdk/win32/include'),'-I'+str(ROOT/'src/kernel/include'),*sources,'-o',str(exe)],check=True)
            p=subprocess.run([exe,'400' if not optimized else '50',*(['cost'] if optimized else [])],capture_output=True,text=True,env=dict(os.environ,ASAN_OPTIONS='detect_leaks=0'))
            self.assertEqual(p.returncode,0,p.stdout+p.stderr)
            self.assertIn('PASS mix equivalence',p.stdout)
            print(p.stdout,end='')

    def test_synth(self):
        from .fixture import soundfont
        out=ROOT/'build/host/win32/audio';out.mkdir(parents=True,exist_ok=True)
        fixture=out/'authored.sf2';fixture.write_bytes(soundfont())
        for optimized in (False,True):
            exe=out/('synth-cost' if optimized else 'synth')
            flags=['-O2'] if optimized else ['-O1','-g','-fsanitize=address,undefined','-fno-sanitize-recover=all']
            subprocess.run(['clang','-std=c17',*flags,'-Wall','-Wextra','-Werror','-DW32_HOST_MODEL','-I'+str(ROOT/'sdk/win32/include'),str(ROOT/'tests/host/win32/audio/synth_test.c'),str(ROOT/'sdk/win32/audio/mix.c'),str(ROOT/'sdk/win32/services/bytes.c'),'-lm','-o',str(exe)],check=True)
            p=subprocess.run([exe,fixture],capture_output=True,text=True,env=dict(os.environ,ASAN_OPTIONS='detect_leaks=0'))
            self.assertEqual(p.returncode,0,p.stdout+p.stderr)
            self.assertIn('PASS synth',p.stdout)
            if optimized:(ROOT/'build/codex/synth-cost.txt').write_text(p.stdout)

    def test_bank_derivative(self):
        import importlib.util
        from .fixture import soundfont
        spec=importlib.util.spec_from_file_location('banks',ROOT/'assets/audio/soundfonts/prepare.py')
        m=importlib.util.module_from_spec(spec);spec.loader.exec_module(m)
        full=soundfont();reduced=m.reduce(full)
        self.assertEqual(m.coverage(full)['gm_programs'],128)
        self.assertEqual(m.coverage(reduced)['gm_programs'],128)
        self.assertEqual(reduced,m.reduce(full))
        self.assertLess(len(reduced),len(full))
        self.assertLessEqual(len(reduced),32*1024*1024)
        with self.assertRaises(ValueError):m.coverage(full[:-1])

    def test_runtime_wave_and_timers(self):
        out=ROOT/'build/host/win32/audio';out.mkdir(parents=True,exist_ok=True)
        for optimized in (False,True):
            exe=out/('runtime-cost' if optimized else 'runtime')
            flags=['-O2'] if optimized else ['-O1','-g','-fsanitize=address,undefined','-fno-sanitize-recover=all']
            subprocess.run(['clang','-std=c17',*flags,'-Wall','-Wextra','-Werror','-DW32_HOST_MODEL','-I'+str(ROOT/'sdk/win32/include'),'-I'+str(ROOT/'src/kernel/include'),str(ROOT/'tests/host/win32/audio/runtime_test.c'),*[str(ROOT/'sdk/win32/audio'/s) for s in ['mix.c','wave.c','dscapture.c','timers.c','playsound.c']],str(ROOT/'sdk/win32/services/bytes.c'),'-o',str(exe)],check=True)
            p=subprocess.run([exe],capture_output=True,text=True,env=dict(os.environ,ASAN_OPTIONS='detect_leaks=0'))
            self.assertEqual(p.returncode,0,p.stdout+p.stderr)
            self.assertIn('PASS native audio',p.stdout)
            self.assertIn('PASS fx-exitproc winmm process detach',p.stdout)
            print('Runtime optimized='+str(optimized))
            print(p.stdout, end='')

    def test_pe_exports_imports_and_i686(self):
        import json,re
        from scripts.win32 import builtins,census,stubs
        out=ROOT/'build/host/win32/audio/pe'
        manifest=builtins.build(out)
        self.__class__.pe_store=out
        store=json.loads(manifest.read_text())
        export_sets={d['name']:{name for e in census.inspect((out/d['path']).read_bytes())['exports'] for name in e['names']} for d in store['dlls']}
        self.assertTrue({'CiukiAudioNotify','CiukiCaptureCreate','CiukiCaptureEnumerate','CiukiAudioCallbackDrained'}
                        <= export_sets['winmm.dll'])
        for dll in ('dsound.dll','winmm.dll'):
            if dll=='dsound.dll':
                exports=census.inspect((out/dll).read_bytes())['exports']
                self.assertTrue({'DllGetClassObject','DllCanUnloadNow'} <= export_sets[dll])
                self.assertEqual(next(e['ordinal'] for e in exports if 'DirectSoundCreate' in e['names']),1)
                self.assertEqual(next(e['ordinal'] for e in exports if 'DirectSoundCreate8' in e['names']),11)
                for name,ordinal in {'GetDeviceID':9,'DirectSoundFullDuplexCreate':10,'DirectSoundCaptureCreate':6,'DirectSoundCaptureEnumerateA':7,
                                     'DirectSoundCaptureEnumerateW':8,'DirectSoundCaptureCreate8':12}.items():
                    self.assertEqual(next(e['ordinal'] for e in exports if name in e['names']),ordinal)
            coverage=json.loads((out/(dll+'-coverage.json')).read_text())
            required=stubs.imports((ROOT/'docs/design/research/win32-layer-2026-10-14.md').read_text())[dll]
            from scripts.win32 import win98_exports  # fx-w32exports: Windows 98 obligations
            required|=win98_exports.names(dll)
            self.assertEqual(set(coverage),required)
            self.assertTrue(set(coverage.values())<={'implemented','W21 stub'})
            for imported in census.inspect((out/dll).read_bytes())['imports']:
                for symbol in imported.get('symbols',[]):
                    if not symbol.startswith('#'):self.assertIn(symbol,export_sets[imported['dll'].lower()])
        obj=out/'integer-mix.obj'
        subprocess.run(['clang','--target=i686-pc-windows-msvc','-march=pentiumpro','-O2','-ffreestanding','-fno-builtin','-mno-sse','-mno-sse2','-mno-mmx','-I'+str(ROOT/'sdk/win32/include'),'-c',str(ROOT/'sdk/win32/audio/mix.c'),'-o',str(obj)],check=True)
        symbols=subprocess.run(['llvm-nm','--undefined-only',obj],check=True,capture_output=True,text=True).stdout
        self.assertNotRegex(symbols,r'__(?:aull|all|u?divdi|u?moddi|muldi)')
        for unit in ('integer-mix.obj','audio-synth.obj','audio-dsound.obj','audio-dscapture.obj'):
            text=subprocess.run(['llvm-objdump','-d',out/unit],check=True,capture_output=True,text=True).stdout
            self.assertNotRegex(text,r'\b(?:xmm\d|mm[0-7])\b')

    def test_midi_stream(self):
        out=ROOT/'build/host/win32/audio';out.mkdir(parents=True,exist_ok=True)
        exe=out/'midi-stream'
        subprocess.run(['clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror','-DW32_HOST_MODEL','-fsanitize=address,undefined','-fno-sanitize-recover=all','-I'+str(ROOT/'sdk/win32/include'),'-I'+str(ROOT/'src/kernel/include'),str(ROOT/'tests/host/win32/audio/midi_stream_test.c'),str(ROOT/'sdk/win32/audio/mix.c'),str(ROOT/'sdk/win32/services/bytes.c'),'-o',str(exe)],check=True)
        p=subprocess.run([exe],capture_output=True,text=True,env=dict(os.environ,ASAN_OPTIONS='detect_leaks=0'))
        self.assertEqual(p.returncode,0,p.stdout+p.stderr)
        self.assertIn('PASS MIDI tempo',p.stdout)
        self.assertIn('PASS MIDI error texts',p.stdout)

    def test_mmio(self):
        out=ROOT/'build/host/win32/audio';out.mkdir(parents=True,exist_ok=True)
        exe=out/'mmio'
        subprocess.run(['clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror','-DW32_HOST_MODEL','-fsanitize=address,undefined','-fno-sanitize-recover=all','-I'+str(ROOT/'sdk/win32/include'),'-I'+str(ROOT/'src/kernel/include'),str(ROOT/'tests/host/win32/audio/mmio_test.c'),str(ROOT/'sdk/win32/services/bytes.c'),'-o',str(exe)],check=True)
        p=subprocess.run([exe],capture_output=True,text=True,env=dict(os.environ,ASAN_OPTIONS='detect_leaks=0'))
        self.assertEqual(p.returncode,0,p.stdout+p.stderr)
        self.assertIn('PASS MMIO',p.stdout)

    def test_real_pe_com_activation(self):
        """Production OLE32/registry/DSOUND/WINMM with failed and working devices.

        Game mode supplies real worker threads and a simulated native device.
        Skip only unavailable pinned PEs or a demonstrated pre-PE sandbox block.
        """
        import shutil,signal,tempfile
        from scripts.win32 import builtins,census,gdi32
        from tests.host.win32.adapter import build as adapter
        from tests.host.win32.wine import test_wine_upper as upper
        from tests.host.win32.installers import host_services
        out=ROOT/'build/host/win32/audio/com-pe';out.mkdir(parents=True,exist_ok=True)
        source=out/'com.c'
        source.write_text('#include "'+str(ROOT/'src/probes/win32_audio/dsound_com.h')+'"\n'
                          'extern void W32API ExitProcess(uint32_t);\n'
                          'extern char *W32API GetCommandLineA(void);\n'
                          'void W32API entry(void) { const char *p=GetCommandLineA(); '
                          'while (*p && *p!=\'!\') p++; ExitProcess(probe_dsound_com(*p==\'!\')); }\n')
        obj=out/'com.obj'
        subprocess.run(['clang',*gdi32.FLAGS,'-I'+str(ROOT/'sdk/win32/include'),
                        '-c',str(source),'-o',str(obj)],check=True)
        libraries=[]
        for dll,names in {'ole32':{'CoInitialize':4,'CoUninitialize':0,'CoCreateInstance':20},
                          'kernel32':{'LoadLibraryA':4,'GetProcAddress':8,'FreeLibrary':4,'Sleep':4,'ExitProcess':4,'GetCommandLineA':0}}.items():
            definition=out/(dll+'.def')
            definition.write_text('LIBRARY '+dll+'.dll\nEXPORTS\n'+''.join(f' {n}@{a}\n' for n,a in names.items()))
            library=out/(dll+'.lib');libraries.append(str(library))
            subprocess.run(['llvm-dlltool','-m','i386','-k','-d',str(definition),'-l',str(library)],check=True)
        image=out/'dsound-com.exe'
        subprocess.run(['lld-link','/machine:x86','/entry:entry@0','/nodefaultlib','/safeseh:no',
                        '/timestamp:0','/base:0x400000','/subsystem:console,4.0','/out:'+str(image),str(obj),*libraries],check=True)
        imports={i['dll'].lower():set(i['symbols']) for i in census.inspect(image.read_bytes())['imports']}
        self.assertEqual(imports['ole32.dll'],{'CoInitialize','CoUninitialize','CoCreateInstance'})
        print('PASS real PE COM fixture compilation and OLE32 imports')
        old_core,old_build=upper.CORE,upper.BUILD
        # Optional read-only cache of the qualified reused PEs (same variable as test_is5boot); never written.
        upper.BUILD=Path(os.environ.get('CIUKI_IS5_UPPER',upper.BUILD))
        try:
            upper.CORE=getattr(self.__class__,'pe_store',None)
            if upper.CORE is None:
                upper.CORE=out/'store';builtins.build(upper.CORE)
            # Existing installer H1 supplies the production w32srv registry.
            h1=out/'h1';h1.mkdir(exist_ok=True)
            here=ROOT/'tests/host/win32/installers'
            reused=[n for n,row in upper.RECORD['dlls'].items() if row['qualified']]
            program,_=upper.build_h1(h1,reused,
                extra_sources=[here/'h1_services.c',here/'h1_game.c',
                               ROOT/'tests/host/win32/audio/h1_audio.c'],
                extra_flags=['-DH1_INSTALLERS','-DH1_AUDIO','-I'+str(here)])
            host=adapter.build(out/'preflight',windows=False)
            probe=subprocess.run([host,'validate',image],capture_output=True,text=True,timeout=10)
            (out/'preflight.log').write_text(probe.stdout+probe.stderr)
            if probe.returncode==-signal.SIGSYS:
                self.skipTest('i386 baseline adapter killed by SIGSYS before PE execution')
            if not upper.local_build_matches():
                self.skipTest('pinned qualified upper PE cache unavailable/stale; lead must run make upper')
            upper.require_h1_sandbox(self,program)
            library,_,_=host_services.build_bridge(out/'services')
            with tempfile.TemporaryDirectory(dir=out) as root:
                service=host_services.Services(root,library,program)
                try:
                    target=Path(root)/'C/dsound-com.exe';shutil.copyfile(image,target)
                    code,output=service.run('C:\\dsound-com.exe')
                    (out/'trace.log').write_text(output)
                    self.assertEqual(code,0,output[-12000:])
                    service.assert_quiescent()
                    child=service.start_adapter(['game-exec','C:\\dsound-com.exe',
                                                  'C:\\dsound-com.exe !'], 'dsound-com-success')
                    code,output=child.finish(30)
                    (out/'success-trace.log').write_text(output)
                    self.assertEqual(code,0,output[-12000:])
                    self.assertIn('AUDIO nonzero playback',output)
                    self.assertEqual(output.count('AUDIO capture start'),2,output)
                    self.assertEqual(output.count('AUDIO capture stop'),2,output)
                    for kind in ('playback','capture'):
                        opens=output.count('AUDIO '+kind+' open')
                        self.assertGreater(opens,0,output)
                        self.assertEqual(opens,output.count('AUDIO '+kind+' close'),output)
                    self.assertIn('GAME thread start',output)
                    service.assert_quiescent()
                finally:service.close()
        finally:upper.CORE,upper.BUILD=old_core,old_build
