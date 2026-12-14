"""fx-w32console: real console engine/client, PE CUI fixture, ASan/UBSan."""
from pathlib import Path
import os
import subprocess
import tempfile
import unittest
ROOT=Path(__file__).resolve().parents[3]
class ConsoleTests(unittest.TestCase):
    def replay(self,sanitizers):
        out=ROOT/'build/host/win32/console';out.mkdir(parents=True,exist_ok=True)
        sources=['tests/host/win32/console_test.c','tests/host/win32/native_std_gate.c','tests/host/win32/fixtures/interactive_console.c',
                 'sdk/win32/kernel32/console.c','sdk/win32/kernel32/process.c','sdk/win32/kernel32/files.c','sdk/win32/kernel32/text.c',
                 'sdk/win32/services/bytes.c']
        sources += ['apps/w32srv/'+n+'.c' for n in ('registry','storage','directory','defaults','posix_io')]
        program=out/('console-'+sanitizers.replace(',','-'))
        subprocess.run(['clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror','-DW32_HOST_MODEL',
                        '-ffunction-sections','-fdata-sections','-Wl,--gc-sections',
                        '-fsanitize='+sanitizers,'-fno-sanitize-recover=all',
                        '-I'+str(ROOT/'sdk/win32/include'),'-I'+str(ROOT/'src/kernel/include'),
                        *[str(ROOT/s) for s in sources],'-o',str(program)],check=True)
        with tempfile.TemporaryDirectory(dir=out) as directory:
            result=subprocess.run([program,directory],capture_output=True,text=True,timeout=30)
        self.assertEqual(result.returncode,0,result.stdout+result.stderr)
        self.assertIn('PASS fx-followups8 CREATE_NO_WINDOW console',result.stdout)
        print(result.stdout,end='')
    def test_console_contracts(self):self.replay('address,undefined')
    def test_console_contracts_ubsan(self):self.replay('undefined')
    def test_cui_pe_fixture(self):
        out=ROOT/'build/host/win32/console';out.mkdir(parents=True,exist_ok=True)
        imports={'AllocConsole':0,'FreeConsole':0,'GetStdHandle':4,'SetConsoleTextAttribute':8,'WriteFile':20,'SetConsoleCursorPosition':8,
                 'WriteConsoleA':20,'WriteConsoleOutputW':20,'ReadConsoleA':20,'SetConsoleMode':8,
                 'ReadConsoleInputW':16,'SetConsoleCtrlHandler':8,'Sleep':4}
        definition=out/'kernel32.def';definition.write_text('LIBRARY kernel32.dll\nEXPORTS\n'+''.join(f' {n}@{a}\n' for n,a in imports.items()))
        library=out/'kernel32.lib'
        subprocess.run(['llvm-dlltool','-m','i386','-k','-d',str(definition),'-l',str(library)],check=True)
        obj=out/'console.obj'
        subprocess.run(['clang','--target=i686-pc-windows-msvc','-march=pentiumpro','-mno-sse','-mno-sse2','-mno-mmx',
                        '-ffreestanding','-fno-builtin','-fno-stack-protector','-O1','-Wall','-Wextra','-Werror',
                        '-I'+str(ROOT/'sdk/win32/include'),'-I'+str(ROOT/'src/kernel/include'),
                        '-c',str(ROOT/'tests/host/win32/fixtures/interactive_console.c'),'-o',str(obj)],check=True)
        subprocess.run(['lld-link','/machine:x86','/entry:console_probe@0','/subsystem:console,4.0','/osversion:4.0',
                        '/nodefaultlib','/safeseh:no','/timestamp:0','/incremental:no',
                        '/out:'+str(out/'console.exe'),str(obj),str(library)],check=True)
        subprocess.run(['lld-link','/machine:x86','/entry:gui_console_probe@0','/subsystem:windows,4.0','/osversion:4.0',
                        '/nodefaultlib','/safeseh:no','/timestamp:0','/incremental:no',
                        '/out:'+str(out/'gui-console.exe'),str(obj),str(library)],check=True)
        gui=(out/'gui-console.exe').read_bytes();gui_pe=int.from_bytes(gui[60:64],'little')
        self.assertEqual(int.from_bytes(gui[gui_pe+24+68:gui_pe+24+70],'little'),2)
        raw=(out/'console.exe').read_bytes();pe=int.from_bytes(raw[60:64],'little')
        self.assertEqual(int.from_bytes(raw[pe+24+68:pe+24+70],'little'),3)
        print('PASS i686 PE32 CUI fixture built with production Win32 toolchain')
if __name__=='__main__':unittest.main()
