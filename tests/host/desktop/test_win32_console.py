"""fx-w32console: desktop-owned console window and toolbar, no VM."""
from pathlib import Path
import os
import subprocess
import tempfile
import unittest
ROOT=Path(__file__).resolve().parents[3]
class ConsoleWindowTests(unittest.TestCase):
    def replay(self,sanitizers):
        out=ROOT/'build/host/desktop-console';out.mkdir(parents=True,exist_ok=True)
        sources=['tests/host/desktop/win32_console_test.c','apps/desktop/compositor.c','apps/desktop/theme.c',
                 'apps/desktop/keymap.c','apps/libdeskui/draw.c']
        sources += ['apps/w32srv/'+n+'.c' for n in ('registry','storage','directory','defaults')]
        # Compile the actual process-exit callback alongside the real presenter
        # and service; unrelated desktop facilities are guarded boundary stubs.
        client = (ROOT/'apps/desktop/client.c').read_text()
        begin = client.index('void desk_child_exited(')
        end = client.index('\nvoid desk_about(', begin)
        (out/'child_exit_impl.h').write_text(client[begin:end])
        program=out/('console-'+sanitizers.replace(',','-'))
        io=out/('posix-'+sanitizers.replace(',','-')+'.o')
        subprocess.run(['clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror',
                        '-fsanitize='+sanitizers,'-fno-sanitize-recover=all',
                        '-I'+str(ROOT/'sdk/win32/include'),'-c',str(ROOT/'apps/w32srv/posix_io.c'),'-o',str(io)],check=True)
        subprocess.run(['clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror','-D_POSIX_C_SOURCE=200809L',
                        '-include',str(ROOT/'tests/host/desktop/replay_base.h'),
                        '-ffunction-sections','-fdata-sections','-Wl,--gc-sections','-Wl,--wrap=malloc','-Wl,--wrap=calloc',
                        '-fsanitize='+sanitizers,'-fno-sanitize-recover=all',
                        '-I'+str(out),'-I'+str(ROOT/'src/kernel/include'),'-I'+str(ROOT/'sdk/win32/include'),
                        *[str(ROOT/s) for s in sources],str(io),'-o',str(program)],check=True)
        with tempfile.TemporaryDirectory(dir=out) as directory:
            result=subprocess.run([program,directory],capture_output=True,text=True,timeout=30)
        self.assertEqual(result.returncode,0,result.stdout+result.stderr)
        print(result.stdout,end='')
    def test_window_asan_ubsan(self):self.replay('address,undefined')
    def test_window_ubsan(self):self.replay('undefined')
    def native_channel(self,sanitizers):
        out=ROOT/'build/host/desktop-console';out.mkdir(parents=True,exist_ok=True)
        program=out/('native-channel-'+sanitizers.replace(',','-'))
        subprocess.run(['clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror',
                        '-D_POSIX_C_SOURCE=200809L','-ffunction-sections','-fdata-sections',
                        '-include',str(ROOT/'tests/host/desktop/replay_base.h'),
                        '-Wl,--gc-sections','-Wl,--wrap=close','-Wl,--wrap=clock_gettime','-fsanitize='+sanitizers,
                        '-fno-sanitize-recover=all',
                        '-I'+str(ROOT/'src/kernel/include'),'-I'+str(ROOT/'sdk/win32/include'),
                        '-idirafter',str(ROOT/'sdk/sysroot-overlay/include'),
                        str(ROOT/'tests/host/desktop/win32_console_channel_test.c'),
                        str(ROOT/'apps/desktop/win32_native.c'),str(ROOT/'apps/desktop/win32_restart.c'),
                        '-pthread','-o',str(program)],check=True)
        for scenario in ('ready','denied','transient','busy'):
            with self.subTest(scenario=scenario):
                result=subprocess.run([program,scenario],capture_output=True,text=True,timeout=15)
                self.assertEqual(result.returncode,0,result.stdout+result.stderr)
                print(result.stdout,end='')
    def test_native_notification_channel(self):self.native_channel('address,undefined')
    def test_native_notification_channel_ubsan(self):self.native_channel('undefined')
if __name__=='__main__':unittest.main()
