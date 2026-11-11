"""ActiveScript admission and real core facade regression tests."""
# SPDX-License-Identifier: LGPL-2.1-or-later
import os
import json
from pathlib import Path
import subprocess
import tempfile
import time
import unittest

ROOT = Path(__file__).resolve().parents[3]


class WSHTests(unittest.TestCase):
    def test_script_timeout_reachability(self):
        for ext in ('js', 'vbs'):
            with self.subTest(engine=ext):
                script = ROOT / 'tests/host/win32' / ('wsh_fixture.' + ext)
                text = script.read_text()
                self.assertLess(text.index('WScript.Timeout = 30'), text.index('WScript.Quit'))
                self.assertLess(text.index('host timeout property'), text.index('WScript.Quit'))
                self.assertLess(text.index('WScript.Timeout = 0'), text.index('WScript.Quit'))
                self.assertTrue(script.with_name('wsh_timeout.' + ext).is_file())

    def test_host_options_and_ole_operations(self):
        out=ROOT/'build/host/win32/wsh';out.mkdir(parents=True,exist_ok=True)
        for name in ('wsh_options','wsh_watchdog','ole_object','ole_object_edit'):
            binary=out/name
            subprocess.run(['clang','-std=c17','-fshort-wchar','-O1','-g','-Wall','-Wextra','-Werror',
                            '-fsanitize=address,undefined','-fno-sanitize-recover=all',
                            str(ROOT/('tests/host/win32/'+name+'_test.c')),'-o',str(binary)],check=True)
            result=subprocess.run([binary],capture_output=True,text=True,timeout=30,
                                  env=dict(os.environ,ASAN_OPTIONS='detect_leaks=1'))
            self.assertEqual(result.returncode,0,result.stdout+result.stderr);print(result.stdout,end='')

    def test_twain_worker(self):
        from PIL import Image
        out=ROOT/'build/host/win32/wsh';out.mkdir(parents=True,exist_ok=True)
        binary=out/'twain'
        subprocess.run(['clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror',
                        '-fsanitize=address,undefined','-fno-sanitize-recover=all',
                        str(ROOT/'tests/host/win32/twain_scan_test.c'),'-o',str(binary)],check=True)
        with tempfile.TemporaryDirectory(dir=out) as tmp:
            result=subprocess.run([binary,tmp],capture_output=True,text=True,timeout=30,
                                  env=dict(os.environ,ASAN_OPTIONS='detect_leaks=1'))
            self.assertEqual(result.returncode,0,result.stdout+result.stderr);print(result.stdout,end='')
            with Image.open(Path(tmp)/'pages.tif') as image:
                self.assertEqual(image.n_frames,2)
                for i in range(2):
                    image.seek(i);self.assertEqual(list(image.convert('RGB').getdata()),
                        [(0,0,255),(255,255,255),(255,0,0),(0,255,0)])

    def test_reconciler_worker(self):
        out=ROOT/'build/host/win32/wsh';out.mkdir(parents=True,exist_ok=True)
        binary=out/'reconciler'
        subprocess.run(['clang','-std=c17','-fshort-wchar','-O1','-g','-Wall','-Wextra','-Werror',
                        '-fsanitize=address,undefined','-fno-sanitize-recover=all',
                        str(ROOT/'tests/host/win32/reconcile_test.c'),'-o',str(binary)],check=True)
        result=subprocess.run([binary],capture_output=True,text=True,timeout=30,
                              env=dict(os.environ,ASAN_OPTIONS='detect_leaks=1'))
        self.assertEqual(result.returncode,0,result.stdout+result.stderr);print(result.stdout,end='')

    def test_collections(self):
        out=ROOT/'build/host/win32/wsh';out.mkdir(parents=True,exist_ok=True)
        binary=out/'collections'
        subprocess.run(['clang','-std=c17','-fshort-wchar','-O1','-g','-Wall','-Wextra','-Werror',
                        '-fsanitize=address,undefined','-fno-sanitize-recover=all',
                        str(ROOT/'tests/host/win32/wsh_collections_test.c'),'-o',str(binary)],check=True)
        result=subprocess.run([binary],capture_output=True,text=True,timeout=30,
                              env=dict(os.environ,ASAN_OPTIONS='detect_leaks=1'))
        self.assertEqual(result.returncode,0,result.stdout+result.stderr);print(result.stdout,end='')

    def test_registration_resources_and_parser(self):
        import sys
        sys.path.insert(0,str(ROOT))
        from scripts.win32 import wsh_registration as registration
        pe=Path(os.environ.get('CIUKI_WSH_PE_DIR',ROOT/'build/win32/wsh/pe'))
        if not (pe/'jscript.dll').is_file():self.skipTest('WSH candidates not built')
        self.assertEqual(registration.render(pe),(ROOT/'apps/w32srv/wsh_defaults.inc').read_text())
        with self.assertRaises(ValueError):registration.parse("HKLM { key = s 'bad' }",'x.dll')
        with self.assertRaises(ValueError):registration.parse("HKCR { key = d '12' }",'x.dll')
        with self.assertRaises(ValueError):registration.parse("HKCR { key = s '%UNKNOWN%' }",'x.dll')
        with self.assertRaises(ValueError):registration.parse("HKCR { key = s 'unterminated }",'x.dll')

    def test_deployment(self):
        import sys
        sys.path.insert(0,str(ROOT))
        from scripts.win32 import wsh
        candidate=Path(os.environ.get('CIUKI_WSH_PE_DIR',ROOT/'build/win32/wsh/pe')).resolve().parent
        if not (candidate/'pe/reconcile.exe').is_file():self.skipTest('WSH/COM candidates not built')
        parent=ROOT/'build/host/win32/wsh';parent.mkdir(parents=True,exist_ok=True)
        with tempfile.TemporaryDirectory(dir=parent) as tmp:
            out=Path(tmp)
            with self.assertRaisesRegex(ValueError,'below build'):
                wsh.cached_build(ROOT,ROOT/'absent-archive',[])
            victim=out/'unowned';victim.mkdir();(victim/'keep').write_text('retained')
            with self.assertRaisesRegex(ValueError,'unowned'):
                wsh.cached_build(victim,ROOT/'absent-archive',[])
            self.assertEqual((victim/'keep').read_text(),'retained')
            store=wsh.stage(out,{'dlls':[]},candidate)
            self.assertEqual(len(store['dlls']),5)
            self.assertFalse(store['wsh']['runtime_qualified'])
            from scripts.win32.census import PE
            for worker in ('reconcile.exe','oleobject.exe','twainscan.exe'):
                self.assertEqual(PE((out/worker).read_bytes()).subsystem,2)
            for name in ('wscript.exe','cscript.exe','reconcile.exe','oleobject.exe','wshom.ocx','scrrun.dll','jscript.dll','vbscript.dll','twainscan.exe','twain_32.dll'):
                self.assertEqual((out/name).read_bytes(),(candidate/'pe'/name).read_bytes())
            import struct
            version,count=struct.unpack_from('<II',(out/'BUILTIN.BIN').read_bytes())
            self.assertEqual((version,count),(1,5))
            with self.assertRaisesRegex(ValueError,'shadows'):
                wsh.stage(out,store,candidate)
            overlap={'dlls':[dict(store['dlls'][0],name='other.dll')]}
            with self.assertRaisesRegex(ValueError,'overlap'):
                wsh.stage(out,overlap,candidate)

    WINE_BUILTIN_SIGNATURE = b'Wine builtin DLL'
    REFERENCE_MODULES = ('jscript.dll', 'vbscript.dll', 'scrrun.dll', 'wshom.ocx', 'cscript.exe', 'wscript.exe')

    @classmethod
    def reference_copy(cls, raw):
        """Copy of a candidate PE that Wine loads as a native module.

        winebuild stamps every Wine module with "Wine builtin DLL" at DOS-header
        offset 0x40. Wine's loader (dlls/ntdll/unix/loader.c load_builtin)
        refuses such an image under a native-only load order and replaces it
        with its own module under a builtin order, so the candidate itself
        could never run. Only those 32 DOS-stub bytes are cleared; the PE
        headers (e_lfanew at 0x3C) and every section are unchanged.
        """
        data = bytearray(raw)
        if data[:2] != b'MZ' or data[0x40:0x40 + len(cls.WINE_BUILTIN_SIGNATURE)] != cls.WINE_BUILTIN_SIGNATURE:
            raise ValueError('candidate PE lacks the Wine builtin marker')
        if int.from_bytes(data[0x3c:0x40], 'little') < 0x60:
            raise ValueError('candidate PE header overlaps the marker')
        data[0x40:0x60] = bytes(32)
        return bytes(data)

    def test_reference_copy_changes_only_the_builtin_marker(self):
        pe=Path(os.environ.get('CIUKI_WSH_PE_DIR',ROOT/'build/win32/wsh/pe')).resolve()
        if not (pe/'cscript.exe').is_file():
            self.skipTest('build the pinned WSH candidates and set CIUKI_WSH_PE_DIR')
        for name in self.REFERENCE_MODULES:
            raw=(pe/name).read_bytes();copy=self.reference_copy(raw)
            self.assertEqual(len(copy),len(raw))
            self.assertEqual([i for i,(a,b) in enumerate(zip(raw,copy)) if a!=b and not 0x40<=i<0x60],[],name)
            self.assertNotIn(self.WINE_BUILTIN_SIGNATURE,copy[:0x100])
        with self.assertRaisesRegex(ValueError,'marker'):
            self.reference_copy(b'MZ'+bytes(0x100))

    def test_real_engine_scripts_on_reference_host(self):
        """Runs candidate Wine hosts/engines, never substitutes script patterns.

        Reference-host evidence only; CiukiOS execution remains a separate gate.
        The candidates are installed in the prefix's 32-bit system directory,
        as Windows 98 WSH setup installs them in C:\\WINDOWS\\SYSTEM, and
        registered there; imports between them then resolve to the candidates.
        """
        pe=Path(os.environ.get('CIUKI_WSH_PE_DIR',ROOT/'build/win32/wsh/pe')).resolve()
        if not (pe/'cscript.exe').is_file():
            self.skipTest('build the pinned WSH candidates and set CIUKI_WSH_PE_DIR')
        out=ROOT/'build/host/win32/wsh';out.mkdir(parents=True,exist_ok=True)
        ledger=[]
        with tempfile.TemporaryDirectory(prefix='reference-',dir=out) as temp:
            folder=Path(temp).resolve()
            env=dict(os.environ,WINEPREFIX=str(folder/'prefix'),WINEDEBUG='-all',
                     WINEDLLOVERRIDES='winemenubuilder.exe=d;'+','.join(self.REFERENCE_MODULES)+'=n')
            def run(command, expected_exit=0, timeout=45):
                started=time.monotonic()
                try:
                    result=subprocess.run(command,env=env,capture_output=True,text=True,timeout=timeout)
                except subprocess.TimeoutExpired:
                    ledger.append({'command':list(map(str,command)),'timeout':timeout})
                    (out/'reference-scripts.json').write_text(json.dumps(ledger,indent=2)+'\n')
                    self.fail('script host failed to terminate within '+str(timeout)+' seconds')
                ledger.append({'command':list(map(str,command)),'exit':result.returncode,
                               'stdout':result.stdout,'stderr':result.stderr,
                               'elapsed':time.monotonic()-started})
                (out/'reference-scripts.json').write_text(json.dumps(ledger,indent=2)+'\n')
                if 'wineserver: bind: Operation not permitted' in result.stderr:
                    self.skipTest('sandbox denies the Wine server socket; real engine execution unqualified')
                self.assertEqual(result.returncode,expected_exit,result.stdout+result.stderr)
                return result
            try:
                run(['wine','wineboot','--init'],timeout=180)
                windows=folder/'prefix/drive_c/windows'
                system=windows/'syswow64' if (windows/'syswow64').is_dir() else windows/'system32'
                win_system='C:\\windows\\'+system.name
                for name in self.REFERENCE_MODULES:
                    (system/name).write_bytes(self.reference_copy((pe/name).read_bytes()))
                for dll in ('jscript.dll','vbscript.dll','scrrun.dll','wshom.ocx'):
                    run(['wine','regsvr32','/s',win_system+'\\'+dll])
                cscript=win_system+'\\cscript.exe'
                for ext,marker,answer in (('js','JS',42),('vbs','VBS',126)):
                    script=ROOT/'tests/host/win32'/('wsh_fixture.'+ext)
                    result=run(['wine',cscript,'//nologo',
                                'Z:'+str(script).replace('/','\\'),
                                'Z:'+str(folder).replace('/','\\')])
                    self.assertIn(f'CIUKI WSH {marker} PASS {answer}',result.stdout)
                    self.assertEqual((folder/('wsh-'+ext+'-output.txt')).read_bytes(),
                                     f'Ciuki WSH {"JScript" if ext=="js" else "VBScript"}: {answer}\r\n'.encode())
                    script=script.with_name('wsh_timeout.'+ext)
                    for setting,args in (('//T:0',[]),('//T:1',['cli'])):
                        result=run(['wine',cscript,'//nologo',setting,
                                    'Z:'+str(script).replace('/','\\'),*args],
                                   expected_exit=1,timeout=12)
                        self.assertIn(f'CIUKI WSH {marker} TIMEOUT ARMED',result.stdout)
                        self.assertIn('script execution time exceeded',result.stderr)
                        self.assertGreaterEqual(ledger[-1]['elapsed'],0.8)
                # Errors name the script, line and character, the text and the
                # code, also when the engine supplies no description (Count is a
                # method, so a JScript property get is DISP_E_MEMBERNOTFOUND).
                for ext,expected in (('js',('wsh_error.js(3, ','0x80020003')),
                                     ('vbs',('wsh_error.vbs(2, ','woof failure'))):
                    script=ROOT/'tests/host/win32'/('wsh_error.'+ext)
                    result=run(['wine',cscript,'//nologo','Z:'+str(script).replace('/','\\')],expected_exit=1)
                    self.assertNotIn('ERROR',result.stdout)
                    for text in expected:self.assertIn(text,result.stderr)
            finally:
                subprocess.run(['wineserver','-k'],env=env,capture_output=True,timeout=10)

    def test_automation_adapters(self):
        out=ROOT/'build/host/win32/wsh';out.mkdir(parents=True,exist_ok=True)
        binary=out/'automation'
        subprocess.run(['clang','-std=c17','-fshort-wchar','-O1','-g','-Wall','-Wextra','-Werror',
                        '-fsanitize=address,undefined','-fno-sanitize-recover=all',
                        str(ROOT/'tests/host/win32/wsh_automation_test.c'),'-o',str(binary)],check=True)
        result=subprocess.run([binary],capture_output=True,text=True,timeout=30,
                              env=dict(os.environ,ASAN_OPTIONS='detect_leaks=1'))
        self.assertEqual(result.returncode,0,result.stdout+result.stderr)
        self.assertIn('PASS WSH Automation:',result.stdout);print(result.stdout,end='')

    def test_core_dependencies(self):
        out = ROOT / 'build/host/win32/wsh'
        out.mkdir(parents=True, exist_ok=True)
        binary = out / 'dependencies'
        sources = ['tests/host/win32/wsh_dependencies.c', 'sdk/win32/services/bytes.c',
                   'sdk/win32/ntdll/strings.c', 'sdk/win32/advapi32/unicode.c',
                   *['sdk/win32/kernel32/' + n + '.c' for n in ('locale', 'text', 'time', 'process')]]
        subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                        '-DW32_HOST_MODEL', '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections',
                        '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                        '-I'+str(ROOT/'sdk/win32/include'), '-I'+str(ROOT/'src/kernel/include'),
                        *[str(ROOT / s) for s in sources], '-o', str(binary)], check=True)
        result = subprocess.run([binary], capture_output=True, text=True, timeout=30,
                                env=dict(os.environ, ASAN_OPTIONS='detect_leaks=1'))
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn('PASS WSH facade dependencies', result.stdout)
        print(result.stdout, end='')


if __name__ == '__main__':
    unittest.main()
