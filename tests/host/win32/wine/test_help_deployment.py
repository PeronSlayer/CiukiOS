"""Production Help staging, registry migration and whole-viewer PE acceptance.

Build the core, upper and help PEs once before running; tests never rebuild
those providers. The H1 adapter executes the same PEs with confinement on.
"""
# SPDX-License-Identifier: LGPL-2.1-or-later
import json
import os
from pathlib import Path
import shutil
import signal
import struct
import subprocess
import tempfile
import unittest

from scripts.win32 import census, help_fixture, upper_dlls, wine_help as wh, wine_upper as wu

ROOT = wh.ROOT
CORE = Path(os.environ.get('CIUKI_HELP_CORE', ROOT / 'build/apps/win32')).resolve()
UPPER = Path(os.environ.get('CIUKI_HELP_UPPER', wu.CACHE)).resolve()
WSH = Path(os.environ.get('CIUKI_HELP_WSH', ROOT / 'build/win32/wsh')).resolve()
OUT = ROOT / 'build/host/win32/help-production'


def provider_store(directory):
    """Use real production stagers and all current providers, no fake PE."""
    store = json.loads((CORE / 'builtin-store.json').read_text())
    for path in CORE.iterdir():
        if path.is_file() or path.name == 'generated':
            (directory / path.name).symlink_to(path, target_is_directory=path.is_dir())
    # stage_reused deletes only DIRECTORY/staged, never the core or upper.
    store, staged = upper_dlls.stage_reused(directory, store, UPPER / 'pe')
    if staged is None:
        raise ValueError('qualified upper store required for Help')
    if (WSH / 'build.json').is_file():
        from scripts.win32 import wsh
        store = wsh.stage(staged, store, WSH)
    return store, staged


class HelpDeploymentTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        OUT.mkdir(parents=True, exist_ok=True)

    def test_registration_matches_upstream_and_file_verbs(self):
        self.assertEqual(wh.registration(), wh.REGISTRATION.read_text())
        table = wh.registration()
        for text in ('WINHLP32.EXE', 'HH.EXE', 'InprocServer32', 'ms-its', '.hlp', '.chm'):
            self.assertIn(text, table)

    def test_registry_help_defaults_preserve_user_edits_and_deletions(self):
        from tests.host.win32.installers import host_services as hs
        from tests.host.win32.installers.registry_wire import request, OPEN, SET, CLOSE, DELETE_VALUE, HKLM
        library,_,_=hs.build_bridge(OUT/'registry')
        with tempfile.TemporaryDirectory(dir=OUT) as name:
            service=hs.Services(name,library)
            def exchange(op,key,**kwargs):
                status,raw=service.registry.exchange(71,request(op,key,**kwargs),4096)
                self.assertEqual(status,0)
                self.assertEqual(struct.unpack_from('<I',raw,4)[0],0)
                return struct.unpack_from('<I',raw,8)[0]
            try:
                values=service.registry.snapshot()
                def string(path):
                    return bytes.fromhex(values['hklm\\software\\classes\\'+path.lower()+'@'][1]).decode('utf-16le').rstrip('\0')
                self.assertEqual(string('.hlp'),'hlpfile')
                self.assertEqual(string('.chm'),'chm.file')
                self.assertEqual(string('hlpfile\\shell\\open\\command'),'"C:\\WINDOWS\\WINHLP32.EXE" "%1"')
                self.assertEqual(string('chm.file\\shell\\open\\command'),'"C:\\WINDOWS\\HH.EXE" "%1"')
                key=exchange(OPEN,HKLM,path='Software\\Classes\\.chm')
                exchange(SET,key,data='User.Help\0'.encode('utf-16le'),type_=1);exchange(CLOSE,key)
                key=exchange(OPEN,HKLM,path='Software\\Classes\\.hlp')
                exchange(DELETE_VALUE,key);exchange(CLOSE,key)
            finally:service.close()
            service=hs.Services(name,library)
            try:
                values=service.registry.snapshot()
                self.assertEqual(string('.chm'),'User.Help')
                self.assertNotIn('hklm\\software\\classes\\.hlp@',values)
            finally:service.close()
            print('PASS real registry Help verbs and ITSS/HHCTRL defaults; user association and deletion survive hive reload')

    def test_stage_actual_viewers_and_all_dependencies(self):
        with tempfile.TemporaryDirectory(dir=OUT) as name:
            directory=Path(name)
            store, staged=provider_store(directory)
            merged, payloads=wh.stage(staged, store, CORE)
            rows={d['name']:d for d in merged['dlls']}
            record=wh.verify_candidates(wh.OUTPUT)
            self.assertEqual(set(merged['help']['replaced']), {'hhctrl.ocx','urlmon.dll'})
            self.assertFalse(merged['help']['runtime_qualified'])
            for dll in record['dlls']:
                self.assertTrue(rows[dll]['wine_help'])
                self.assertEqual(wu.sha(payloads['/System/Win32/'+dll]), record['dlls'][dll]['sha256'])
                self.assertEqual(payloads['/System/Win32/'+dll], payloads['/WINDOWS/SYSTEM/'+dll])
            for exe,row in record['programs'].items():
                self.assertEqual(wu.sha(payloads[row['install']]),row['sha256'])
            raw=(staged/'BUILTIN.BIN').read_bytes()
            self.assertEqual(struct.unpack_from('<II',raw),(1,len(rows)))
            self.assertEqual(len(raw),8+148*len(rows))
            inventory=json.loads((staged/upper_dlls.STUB_INVENTORY).read_text())
            self.assertNotIn('urlmon.dll',inventory['exports'])
            self.assertNotIn('urlmon.dll',{d['name'] for d in inventory['dlls']})
            spans=sorted((d['base'],d['base']+d['size']) for d in rows.values())
            self.assertTrue(all(a[1]<=b[0] for a,b in zip(spans,spans[1:])))
            print('PASS Help production store, manifest, binary manifest, exact hashes, all import/forwarder closures, Windows paths, filtered stub inventory and disjoint bases')

    def test_stage_refuses_changed_pe_and_shadow(self):
        with tempfile.TemporaryDirectory(dir=OUT) as name:
            store,staged=provider_store(Path(name))
            original=(staged/'builtin-store.json').read_bytes()
            changed=json.loads(json.dumps(store))
            row=next(d for d in changed['dlls'] if d['name']=='urlmon.dll')
            row['origin']='arbitrary authored implementation'
            with self.assertRaisesRegex(ValueError,'shadows a builtin'):
                wh.stage(staged,changed,CORE)
            self.assertEqual((staged/'builtin-store.json').read_bytes(),original)
            row=next(d for d in changed['dlls'] if d['name']=='kernel32.dll')
            row['sha256']='0'*64
            with self.assertRaisesRegex(ValueError,'changed deployment provider'):
                wh.stage(staged,changed,CORE)
            self.assertEqual((staged/'builtin-store.json').read_bytes(),original)

    def test_production_loader_binds_the_deployed_viewers(self):
        from tests.host.win32.adapter import build as adapter
        from tests.host.win32.wine import test_wine_upper as upper
        with tempfile.TemporaryDirectory(dir=OUT) as name:
            directory=Path(name);store,staged=provider_store(directory)
            store,_=wh.stage(staged,store,CORE)
            rows=[]
            for d in store['dlls']:
                path=staged/d['path']
                if not path.is_file():path=CORE/d['path']
                rows.append((d['name'],str(path),d['sha256'],d['base'],d['size'],d['version']))
            record=wh.verify_candidates(wh.OUTPUT)
            names=[*record['dlls'],*(str(wh.OUTPUT/'pe'/n) for n in record['programs']),
                   str(wh.OUTPUT/'fixtures/whole-viewer.exe')]
            (directory/'upper_store.h').write_text(upper.store_header('upper_store',rows)+
                'static const char *const upper_names[] = {'+', '.join(json.dumps(n) for n in names)+'};\n')
            main=directory/'main.c';main.write_bytes(Path(upper.__file__).with_name('upper_adapter.c').read_bytes())
            program=adapter.build_model(directory/'model',main)
            result=subprocess.run([program],capture_output=True,text=True,timeout=120)
            (OUT/'h0-load.log').write_text(result.stdout+result.stderr)
            self.assertEqual(result.returncode,0,result.stdout+result.stderr)
            lines=[line.split() for line in result.stdout.splitlines() if line.startswith('RESULT ')]
            self.assertEqual([line[1] for line in lines],names)
            self.assertTrue(all(line[2]=='OK' for line in lines),result.stdout)
            self.assertIn('resources released',result.stdout)
            print('PASS real production loader H0: every Help DLL, both viewer EXEs and acceptance PE bind; all mappings released (no PE instructions executed)')

    def test_native_start_help_handoff(self):
        source=OUT/'launch.c';binary=OUT/'launch'
        source.write_text(r'''
#include "apps/accessories/help_launch.h"
#include <assert.h>
int main(void) {
    char cmd[600];const char *exe=0;
    assert(!help_viewer_command("topic:desktop",&exe,cmd,sizeof(cmd)));
    assert(help_viewer_command("/Help/My File.HLP",&exe,cmd,sizeof(cmd))==1);
    assert(!strcmp(exe,"/WINDOWS/WINHLP32.EXE"));
    assert(!strcmp(cmd,"\"C:\\WINDOWS\\WINHLP32.EXE\" \"C:\\Help\\My File.HLP\""));
    assert(help_viewer_command("/mnt/d/docs/Guide.chm",&exe,cmd,sizeof(cmd))==1);
    assert(!strcmp(exe,"/WINDOWS/HH.EXE"));assert(strstr(cmd,"D:\\docs\\Guide.chm"));
    for(char drive='A';drive<='Z';drive++) {
        char source[64],expected[64];
        snprintf(expected,sizeof(expected),"%c:\\docs\\Guide.chm",drive);
        snprintf(source,sizeof(source),"/mnt/%c/docs/Guide.chm",drive);
        assert(help_viewer_command(source,&exe,cmd,sizeof(cmd))==1 && strstr(cmd,expected));
        source[5]=(char)(drive-'A'+'a');
        assert(help_viewer_command(source,&exe,cmd,sizeof(cmd))==1 && strstr(cmd,expected));
    }
    assert(help_viewer_command("/bad\"name.hlp",&exe,cmd,sizeof(cmd))==-EINVAL);
    assert(help_viewer_command("/guide.chm",&exe,cmd,8)==-ENAMETOOLONG);
    puts("PASS Start Help native topics and quoted Windows-viewer handoff, removable paths, rejected quote/truncation");
    fflush(stdout);
}
''')
        subprocess.run(['clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror',
                        '-fsanitize=address,undefined','-fno-sanitize-recover=all','-I'+str(ROOT),
                        str(source),'-o',str(binary)],check=True)
        result=subprocess.run([binary],capture_output=True,text=True,timeout=30)
        self.assertEqual(result.returncode,0,result.stdout+result.stderr)
        print(result.stdout,end='')

    def test_complete_viewer_acceptance_payload(self):
        help_fixture.verify(wh.OUTPUT)
        exe=wh.OUTPUT/'fixtures/whole-viewer.exe'
        pe=census.PE(exe.read_bytes())
        imports={row['dll']:row['symbols'] for row in pe.imports()}
        self.assertIn('WinHelpA',imports['user32.dll'])
        self.assertIn('LoadLibraryA',imports['kernel32.dll'])
        self.assertIn('GetPixel',imports['gdi32.dll'])
        print('PASS whole-viewer acceptance PE: real WinHelp/HHCTRL API and HWND/paint/contents/index/search assertions')

    def test_whole_viewers_on_confined_runtime(self):
        from tests.host.win32.adapter import build as adapter
        from tests.host.win32.wine import native_browser, test_wine_upper as upper
        from tests.host.win32.installers import host_services as hs
        with tempfile.TemporaryDirectory(dir=OUT) as name:
            directory=Path(name);store,staged=provider_store(directory)
            store,payloads=wh.stage(staged,store,CORE)
            ntdll=upper.build_h1_ntdll(directory/'ntdll')
            rows=[]
            for d in store['dlls']:
                path=staged/d['path']
                if not path.is_file():path=CORE/d['path']
                if d['name']=='ntdll.dll':
                    path=ntdll;pe=census.PE(path.read_bytes())
                    rows.append((d['name'],str(path),wu.sha(path),pe.base,pe.size,[0,0,0,0]))
                else:rows.append((d['name'],str(path),d['sha256'],d['base'],d['size'],d['version']))
            (directory/'upper_h1_store.h').write_text(upper.store_header('h1_store',rows))
            (directory/'h1_shared.h').write_bytes(Path(upper.__file__).with_name('h1_shared.h').read_bytes())
            (directory/'upper_fixture_src.h').write_text('#include "'+str(ROOT/'src/probes/win32_upper/exercise.c')+'"\n')
            (directory/'upper_table.h').write_text(upper.upper_fixture.table_header(upper.upper_fixture.staged_table()))
            main=directory/'upper_h1.c';main.write_bytes(Path(upper.__file__).with_name('upper_h1.c').read_bytes())
            here=ROOT/'tests/host/win32/installers'
            program=adapter.build(directory/'adapter',main,windows=False,
                                  extra_sources=[here/'h1_services.c',here/'h1_game.c',
                                                 Path(upper.__file__).with_name('h1_native.c')],
                                  extra_flags=['-DH1_INSTALLERS','-DH1_NATIVE','-I'+str(here)])
            # This skip is allowed only before mapping or running any PE.
            upper.require_h1_sandbox(self,program)
            library,_,_=hs.build_bridge(directory/'services',fonts=True)
            # fx-triwin32: the CHM topic pane is a NetSurf process; HHCTRL starts a real one (native_browser.py).
            browser=native_browser.build(directory/'browser')
            service=hs.Services(directory/'runtime',library,program=program,fonts=True)
            service.native=native=native_browser.NativeBrowsers(browser,directory/'browser-run')
            try:
                root=service.root/'C'
                for dest,source in payloads.items():
                    if dest.startswith(help_fixture.INSTALL+'/') or dest in wh.PROGRAMS.values():
                        target=root/dest.lstrip('/');target.parent.mkdir(parents=True,exist_ok=True)
                        shutil.copyfile(source,target)
                image='C:\\System\\Win32\\Fixtures\\Help\\whole-viewer.exe'
                child=service.start(image,'"'+image+'"',desktop=True)
                code,output=child.finish(90)
                (OUT/'whole-viewer-runtime.log').write_text(output)
                log=native.log.read_text(errors='replace') if native.log.exists() else ''
                (OUT/'whole-viewer-netsurf.log').write_text(log)
                self.assertEqual(code,0,output[-12000:]+log[-4000:])
                self.assertIn('PASS whole-viewer acceptance complete',output)
                self.assertEqual(service.failures,[])
                # One browser, HHCTRL's own arguments; HHCTRL ended and reaped it and released what it shared.
                self.assertEqual(len(native.launches),1,native.launches)
                self.assertRegex(' '.join(native.launches[0]),
                                 r'^netsurf --help-view=\d+,\d+ --channel-fd=3 --help-store-fd=4 -f ciuki about:blank$')
                self.assertEqual((native.statuses,native.running),([signal.SIGTERM],set()))
                self.assertIn('NATIVE left open=0 mapped=0',output)
                print(output,end='')
            finally:
                native.close()
                service.close()


if __name__=='__main__':
    unittest.main()
