"""Win16 bridge production C regressions, i686 objects and export metadata.
SPDX-License-Identifier: MIT
"""
import json
import os
import re
from pathlib import Path
import subprocess
import unittest

from scripts.win16 import ui
from tests.host.win16.test_native_build import I686

ROOT = Path(__file__).resolve().parents[3]
HERE = Path(__file__).resolve().parent
OUT = ROOT/'build/host/win16/ui'
INCLUDES = ['-I'+str(ROOT/'sdk/win32/include'), '-I'+str(ROOT/'src/kernel/include')]
PE32 = ['--target=i686-pc-windows-msvc','-march=pentiumpro','-std=c17','-O2',
        '-mno-sse','-mno-sse2','-mno-mmx','-mno-80387','-ffreestanding','-fno-builtin',
        '-fno-stack-protector','-fno-vectorize','-fno-slp-vectorize','-Wall','-Wextra','-Werror']


class UiTests(unittest.TestCase):
    def test_services(self):
        OUT.mkdir(parents=True,exist_ok=True)
        binary=OUT/'services'
        sources=[HERE/'ui_services_test.c',*[ui.DIRECTORY/n for n in
            ('dde.c','core.c','records.c','messages.c','buffers.c','kernel.c','shell.c')]]
        subprocess.run(['nice','-n','19','clang','-std=c17','-O1','-g','-DW32_HOST_MODEL',
            '-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-fno-sanitize-recover=all',
            *INCLUDES,*map(str,sources),'-o',str(binary)],check=True)
        subprocess.run(['nice','-n','19',str(binary)],check=True)

    def test_win98api(self):
        """fx-win16beta: the Windows 98 SE exports of win98api.c and the KERNEL.216-227 registry rows, through
        w16ui_special over a model DOS session, mocked natives and a recording 16-bit callback entry."""
        OUT.mkdir(parents=True,exist_ok=True)
        binary=OUT/'win98api'
        sources=[HERE/'ui_win98api_test.c',*[ui.DIRECTORY/name for name in ui.SOURCES]]
        subprocess.run(['nice','-n','19','clang','-std=c17','-O1','-g','-DW32_HOST_MODEL',
            '-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-fno-sanitize-recover=all',
            *INCLUDES,*map(str,sources),'-o',str(binary)],check=True)
        result=subprocess.run(['nice','-n','19',str(binary)],capture_output=True,text=True,timeout=300)
        self.assertEqual(result.returncode,0,result.stdout+result.stderr)
        for line in ('KERNEL files on the task\'s DOS session','KERNEL GetVersionEx/lstrcatn/FileCDR and KERNEL.216-227 registry','USER points, PostAppMessage',
                     'GDI coordinate maps','USER.483 SystemParametersInfo: Windows 95/98',
                     'USER.131/132 Get/SetClassLong','USER DlgDirList/DlgDirSelect on the task\'s directory',
                     'win31api.c: DeletePathName, FlushCachedFileHandle','USER.606 FormatMessage',
                     'round 3 SHELL.400 SHFormatDrive and SHELL.401 SHCheckDrive'):
            self.assertIn('PASS fx-win16beta '+line,result.stdout)

    def test_ole1(self):
        """fx-win16beta: the builtin OLECLI/OLESVR of ole1.c through w16ui_special: client documents and objects, the
        [MS-OLEDS] OLESTREAM layouts byte for byte, drawing, the clipboard, Static conversion and OLESVR revocation."""
        OUT.mkdir(parents=True,exist_ok=True)
        binary=OUT/'ole1'
        sources=[HERE/'ui_ole1_test.c',*[ui.DIRECTORY/name for name in ui.SOURCES]]
        subprocess.run(['nice','-n','19','clang','-std=c17','-O1','-g','-DW32_HOST_MODEL',
            '-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-fno-sanitize-recover=all',
            *INCLUDES,*map(str,sources),'-o',str(binary)],check=True)
        result=subprocess.run(['nice','-n','19',str(binary)],capture_output=True,text=True,timeout=300)
        self.assertEqual(result.returncode,0,result.stdout+result.stderr)
        for line in ('OLECLI client documents','OLECLI OLESTREAM save/load','OLECLI OleDraw','OLESVR server and document'):
            self.assertIn('PASS fx-win16beta '+line,result.stdout)

    def test_comm16(self):
        """fx-win16beta: USER.200-215/245 of comm16.c over a model COM driver: DCB16 both ways, queues, errors, the
        event block, WM_COMMNOTIFY from the notifier procedure, close and shutdown."""
        OUT.mkdir(parents=True,exist_ok=True)
        binary=OUT/'comm16'
        sources=[HERE/'ui_comm16_test.c',*[ui.DIRECTORY/name for name in ui.SOURCES]]
        subprocess.run(['nice','-n','19','clang','-std=c17','-O1','-g','-DW32_HOST_MODEL',
            '-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-fno-sanitize-recover=all',
            *INCLUDES,*map(str,sources),'-o',str(binary)],check=True)
        result=subprocess.run(['nice','-n','19',str(binary)],capture_output=True,text=True,timeout=300)
        self.assertEqual(result.returncode,0,result.stdout+result.stderr)
        for line in ('OpenComm/CloseComm, GetCommState/SetCommState','ReadComm/WriteComm/UngetCommChar','SetCommEventMask/GetCommEventMask event block'):
            self.assertIn('PASS fx-win16beta comm16.c '+line,result.stdout)

    def test_export_ordinals_match_wine(self):
        """fx-bc-w16c round 4: every (module, ordinal) of exports.json names
        the function Wine 10.0's 16-bit spec files give that ordinal (GDI.61
        was CreatePenIndirect's adapter under CreatePen's ordinal)."""
        for base in (ROOT,ROOT.parent/'CiukiOS'):
            wine=base/'build/external/wine-10.0/dlls'
            if wine.exists():break
        else:self.skipTest('Wine 10.0 source tree (build/external/wine-10.0) not present')
        specs={'KERNEL':'krnl386.exe16','USER':'user.exe16','GDI':'gdi.exe16','SHELL':'shell.dll16','COMMDLG':'commdlg.dll16',
               'MMSYSTEM':'mmsystem.dll16','VER':'ver.dll16','TOOLHELP':'toolhelp.dll16','DDEML':'ddeml.dll16',
               'OLECLI':'olecli.dll16','OLESVR':'olesvr.dll16'}
        names={}
        for module,directory in specs.items():
            for line in (wine/directory/(directory+'.spec')).read_text().splitlines():
                match=re.match(r'\s*(\d+)\s+\S+\s+(?:-\S+\s+)*(\w+)',line)
                if match:names[(module,int(match[1]))]=match[2].lower()
        aliases={('USER',420):'_wsprintf'}
        # fx-win16beta: the OLEOBJECTVTBL DoVerb slot of ole1.c; neither Wine's spec nor Windows 98 SE's OLECLI.DLL
        # exports an ordinal for it (217 is the gap between LEACTIVATE 216 and LEUPDATE 218).
        private={('OLECLI',217):'ledoverb'}
        # fx-win16beta round 3: Windows 98 SE SHELL.DLL's resident name for ordinal 400, which Wine 10.0's shell.dll16
        # spec does not list (it lists 401 as "stub SHCHECKDRIVE"); sdk/win16/ui/win98api.c format_drive.
        private[('SHELL',400)]='shformatdrive'
        for entry in json.loads((ui.DIRECTORY/'exports.json').read_text())['entries']:
            key=(entry['module'],entry['ordinal'])
            if key in private:
                self.assertNotIn(key,names,entry)
                self.assertEqual(private[key],entry['name'].lower(),entry)
                continue
            self.assertIn(key,names,entry)
            self.assertEqual(names[key],aliases.get(key,entry['name']).lower(),entry)

    def test_transfers(self):
        """fx-bc-w16c round 4: DDE/drop/clipboard/metafile ownership rules."""
        OUT.mkdir(parents=True,exist_ok=True)
        binary=OUT/'transfers'
        sources=[HERE/'ui_transfer_test.c',*[ui.DIRECTORY/n for n in
            ('dde.c','core.c','records.c','messages.c','buffers.c','transfer.c','native.c')]]
        subprocess.run(['nice','-n','19','clang','-std=c17','-O1','-g','-DW32_HOST_MODEL',
            '-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-fno-sanitize-recover=all',
            *INCLUDES,*map(str,sources),'-o',str(binary)],check=True)
        subprocess.run(['nice','-n','19',str(binary)],check=True,env=dict(os.environ,ASAN_OPTIONS='detect_leaks=1'))

    def test_multimedia(self):
        OUT.mkdir(parents=True,exist_ok=True)
        binary=OUT/'multimedia'
        sources=[HERE/'ui_multimedia_test.c',*[ui.DIRECTORY/n for n in
            ('dde.c','core.c','records.c','messages.c','buffers.c','multimedia.c','multimedia_extra.c')]]
        subprocess.run(['nice','-n','19','clang','-std=c17','-O1','-g','-DW32_HOST_MODEL',
            '-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-fno-sanitize-recover=all',
            *INCLUDES,*map(str,sources),'-o',str(binary)],check=True)
        subprocess.run(['nice','-n','19',str(binary)],check=True)

    def test_system_installs(self):
        """fx-w16r7: system-file version/type/resource/install regressions."""
        OUT.mkdir(parents=True,exist_ok=True)
        binary=OUT/'system-installs'
        sources=[HERE/'ui_version_install_test.c',*[ui.DIRECTORY/n for n in
            ('dde.c','core.c','records.c','messages.c','buffers.c','version.c')]]
        subprocess.run(['nice','-n','19','clang','-std=c17','-O1','-g','-DW32_HOST_MODEL',
            '-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-fno-sanitize-recover=all',
            *INCLUDES,*map(str,sources),'-o',str(binary)],check=True)
        subprocess.run(['nice','-n','19',str(binary)],check=True,env=dict(os.environ,ASAN_OPTIONS='detect_leaks=1'))

    def test_help_message(self):
        """fx-pointprint c35: WM_HELP reaches Win16 window and dialog procedures with the 18-byte Win16 HELPINFO, as
        Windows 95/98 give it to 16-bit code, and a Win16 SendMessage/DefWindowProc of it gives USER32 a native one."""
        OUT.mkdir(parents=True,exist_ok=True)
        binary=OUT/'help-message'
        sources=[HERE/'ui_help_test.c',*[ui.DIRECTORY/n for n in
            ('dde.c','core.c','records.c','messages.c','reverse.c','callback.c','buffers.c')]]
        subprocess.run(['nice','-n','19','clang','-std=c17','-O1','-g','-DW32_HOST_MODEL',
            '-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-fno-sanitize-recover=all',
            *INCLUDES,*map(str,sources),'-o',str(binary)],check=True)
        r=subprocess.run(['nice','-n','19',str(binary)],check=True,capture_output=True,text=True,
                         env=dict(os.environ,ASAN_OPTIONS='detect_leaks=1'))
        self.assertIn('PASS c35 WM_HELP to and from Win16 code',r.stdout)

    def test_extended_api(self):
        OUT.mkdir(parents=True,exist_ok=True)
        binary=OUT/'extended-api'
        sources=[HERE/'ui_api_test.c',*[ui.DIRECTORY/n for n in
            ('dde.c','core.c','records.c','messages.c','reverse.c','callback.c','buffers.c','gdi.c','gdi_extra.c','dialogs.c','print.c','find.c','resources.c','version.c')]]
        subprocess.run(['nice','-n','19','clang','-std=c17','-O1','-g','-DW32_HOST_MODEL',
            '-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-fno-sanitize-recover=all',
            *INCLUDES,*map(str,sources),'-o',str(binary)],check=True)
        subprocess.run(['nice','-n','19',str(binary)],check=True)

    def test_runtime_binding(self):
        runtime=Path(os.environ.get('CIUKI_WIN16_RUNTIME_CHECKOUT',ROOT))
        rt=runtime/'sdk/win16/rt'
        if not (rt/'rt16.h').exists():
            self.skipTest('set CIUKI_WIN16_RUNTIME_CHECKOUT until w16rt is integrated')
        OUT.mkdir(parents=True,exist_ok=True)
        includes=['-I'+str(rt),'-I'+str(runtime/'src/kernel/include'),*INCLUDES]
        for name in ('runtime_binding.c','runtime_kernel.c','toolhelp.c','procedures.c'):
            subprocess.run(['nice','-n','19','clang',*I686,*includes,'-c',str(ui.DIRECTORY/name),
                            '-o',str(OUT/(name+'.o'))],check=True)
            subprocess.run(['nice','-n','19','clang',*PE32,*includes,'-c',str(ui.DIRECTORY/name),
                            '-o',str(OUT/(name+'.obj'))],check=True)
        sources=[HERE/'ui_runtime_binding_test.c',*[ui.DIRECTORY/n for n in
            ('dde.c','core.c','buffers.c','runtime_binding.c','runtime_kernel.c','runtime_adapter.c','toolhelp.c','version.c','procedures.c',
             'records.c','messages.c','reverse.c','callback.c')],
            *sorted(rt.glob('*.c')),runtime/'sdk/win16/ne/ne.c']
        binary=OUT/'runtime-binding'
        subprocess.run(['nice','-n','19','clang','-std=c17','-O1','-g','-DW32_HOST_MODEL',
            '-Wall','-Wextra','-Werror','-ffunction-sections','-fdata-sections','-Wl,--gc-sections',
            '-fsanitize=address,undefined','-fno-sanitize-recover=all',*includes,*map(str,sources),'-o',str(binary)],check=True)
        subprocess.run(['nice','-n','19',str(binary)],check=True)

    def test_frozen_runtime_adapter(self):
        runtime=ROOT/'sdk/win16/rt'
        kernel=ROOT/'src/kernel/include'
        if not (runtime/'abi16.h').exists():
            dependency=os.environ.get('CIUKI_WIN16_RUNTIME_CHECKOUT')
            if not dependency:
                self.skipTest('w16rt is not merged; set CIUKI_WIN16_RUNTIME_CHECKOUT for frozen-header handoff check')
            runtime=Path(dependency)/'sdk/win16/rt'
            kernel=Path(dependency)/'src/kernel/include'
        OUT.mkdir(parents=True,exist_ok=True)
        flags=['-I'+str(runtime),'-I'+str(kernel),*INCLUDES]
        subprocess.run(['nice','-n','19','clang',*I686,*flags,'-c',str(ui.DIRECTORY/'runtime_adapter.c'),
                        '-o',str(OUT/'runtime-adapter-i686.o')],check=True)
        subprocess.run(['nice','-n','19','clang',*PE32,*flags,'-c',str(ui.DIRECTORY/'runtime_adapter.c'),
                        '-o',str(OUT/'runtime-adapter-i686.obj')],check=True)
        # Only metadata helpers are linked; this test makes no host execution
        # backend substitution. The production dispatcher is tested separately.
        binary=OUT/'runtime-adapter'
        subprocess.run(['nice','-n','19','clang','-std=c17','-O1','-g','-DW32_HOST_MODEL',
            '-Wall','-Wextra','-Werror','-ffunction-sections','-fdata-sections','-Wl,--gc-sections',
            '-fsanitize=undefined','-fno-sanitize-recover=all',*flags,
            str(HERE/'ui_runtime_adapter_test.c'),str(ui.DIRECTORY/'runtime_adapter.c'),
            str(ui.DIRECTORY/'exports.c'),str(HERE/'ui_runtime_unbound.c'),'-o',str(binary)],check=True)
        subprocess.run(['nice','-n','19',str(binary)],check=True)

    def test_production_user32(self):
        from tests.host.win32.user32.test_user32 import build_fixture, run_fixture
        sources=[*[ui.DIRECTORY/name for name in ui.SOURCES],HERE/'ui_production_test.c']
        includes=[]
        dependency=Path(os.environ.get('CIUKI_WIN16_RUNTIME_CHECKOUT',ROOT))
        rt=dependency/'sdk/win16/rt'
        if (rt/'rt16.h').exists():
            includes=[rt,dependency/'src/kernel/include']
            sources += [HERE/'ui_retained_test.c',*[ui.DIRECTORY/n for n in ('runtime_binding.c','runtime_kernel.c','procedures.c','runtime_adapter.c','toolhelp.c')],
                        *sorted(rt.glob('*.c')),dependency/'sdk/win16/ne/ne.c']
        out=OUT/'production'
        code,output=run_fixture(out,build_fixture(out,extra_sources=sources,extra_includes=includes))
        self.assertEqual(code,0,output)
        self.assertIn('PASS Win16 bridge on production USER',output)
        self.assertIn('SetSysColors/GetSysColorBrush',output)   # fx-syscolor round 2
        self.assertIn('PASS c33 USER.827 MessageBoxIndirect',output)   # fx-pointprint c33

    def test_generated_tables(self):
        subprocess.run(['nice','-n','19','python3','scripts/win16/ui.py','--check'],cwd=ROOT,check=True)
        rows = json.loads((ui.DIRECTORY/'exports.json').read_text())['entries']
        seen = set()
        for row in rows:
            key = row['module'],row['ordinal']
            self.assertNotIn(key,seen)
            seen.add(key)
            size = sum(4 if code in 'lzarqPMoOvp' else 2 for code in row['arguments'])
            self.assertEqual(size,row['stack_bytes'],row['name'])
        by_name = {(r['module'],r['name']):r for r in rows}
        # Independent ordinal/argument byte facts from the original imports.
        for module,name,ordinal,size in [('USER','MessageBox',1,12),('USER','RegisterClass',57,4),
            ('USER','SendMessage',111,10),('USER','CallWindowProc',122,14),
            ('USER','CreateWindow',41,30),('GDI','BitBlt',34,20),
            ('KERNEL','GetProfileInt',57,10),('SHELL','ShellExecute',20,20),
            ('COMMDLG','GetFileTitle',27,10),('MMSYSTEM','timeGetTime',607,0),('TOOLHELP','TimerCount',80,4)]:
            self.assertEqual((by_name[module,name]['ordinal'],by_name[module,name]['stack_bytes']),(ordinal,size))
        numbers={int(v,16) for v in re.findall(r'0x([a-fA-F0-9]+)u', (ui.DIRECTORY/'messages.inc').read_text())}
        facts=json.loads((HERE/'fixtures/ui-messages.json').read_text())['messages']
        for message in facts:
            self.assertIn(message['value'],numbers,message['name'])

    def test_i686_all_bridge_objects(self):
        OUT.mkdir(parents=True,exist_ok=True)
        for name in ui.SOURCES:
            obj = OUT/(name+'.o')
            subprocess.run(['nice','-n','19','clang',*I686,*INCLUDES,'-c',str(ui.DIRECTORY/name),'-o',str(obj)],check=True)
            result = subprocess.run(['llvm-readelf','-h',str(obj)],capture_output=True,text=True,check=True)
            self.assertIn('Intel 80386',result.stdout)
            obj=OUT/(name+'.obj')
            subprocess.run(['nice','-n','19','clang',*PE32,*INCLUDES,'-c',str(ui.DIRECTORY/name),'-o',str(obj)],check=True)
            result=subprocess.run(['llvm-readobj','--file-headers',str(obj)],capture_output=True,text=True,check=True)
            self.assertIn('IMAGE_FILE_MACHINE_I386',result.stdout)

    def test_sanitized_bridge(self):
        OUT.mkdir(parents=True,exist_ok=True)
        binary=OUT/'bridge'
        sources=[HERE/'ui_bridge_test.c',*[ui.DIRECTORY/name for name in ('dde.c','core.c','records.c','messages.c','reverse.c','callback.c','resources.c','buffers.c','version.c')]]
        subprocess.run(['nice','-n','19','clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror',
            '-DW32_HOST_MODEL','-fsanitize=address,undefined','-fno-sanitize-recover=all',
            '-fno-omit-frame-pointer',*INCLUDES,*map(str,sources),'-o',str(binary)],check=True)
        # Inherit sanitizer settings; never turn off leak detection here.
        result=subprocess.run(['nice','-n','19',str(binary)],capture_output=True,text=True,timeout=120)
        self.assertEqual(result.returncode,0,result.stdout+result.stderr)
        self.assertIn('16000 mutations',result.stdout)
        # win16fix: a nested WM_NCHITTEST burst runs to the 32-level bound, the rest is declined.
        self.assertIn('nesting burst: 32 levels entered, 1 declined',result.stdout)
        self.assertIn('PASS fx-syscolor Win16 top-level windows receive WM_SYSCOLORCHANGE and WM_SETTINGCHANGE, section strings thunked',result.stdout)

    def test_undefined_behavior_bridge(self):
        OUT.mkdir(parents=True,exist_ok=True)
        binary=OUT/'bridge-ubsan'
        sources=[HERE/'ui_bridge_test.c',*[ui.DIRECTORY/name for name in ('dde.c','core.c','records.c','messages.c','reverse.c','callback.c','resources.c','buffers.c','version.c')]]
        subprocess.run(['nice','-n','19','clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror',
            '-DW32_HOST_MODEL','-fsanitize=undefined','-fno-sanitize-recover=all',
            *INCLUDES,*map(str,sources),'-o',str(binary)],check=True)
        result=subprocess.run(['nice','-n','19',str(binary)],capture_output=True,text=True,timeout=120)
        self.assertEqual(result.returncode,0,result.stdout+result.stderr)


if __name__=='__main__':
    unittest.main()
