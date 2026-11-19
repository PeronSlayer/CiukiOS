"""fx-aboutui: shell32 ShellAboutA/W (sdk/win32/shell/about.c) and the platform-owned export list."""
from pathlib import Path
import re
import subprocess
import unittest

ROOT = Path(__file__).resolve().parents[4]

class AboutTests(unittest.TestCase):
    def test_forwarding_ubsan(self):
        out = ROOT / 'build/host/fx-aboutui'
        out.mkdir(parents=True, exist_ok=True)
        binary = out / 'about-test'
        sources = ['sdk/win32/shell/about.c', 'tests/host/win32/shell/about_test.c']
        subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                        '-DW32_HOST_MODEL', '-fsanitize=undefined', '-fno-sanitize-recover=all',
                        '-I'+str(ROOT/'sdk/win32/include'), '-I'+str(ROOT/'src/kernel/include'),
                        *(str(ROOT / s) for s in sources), '-o', str(binary)], check=True)
        result = subprocess.run([str(binary)], capture_output=True, text=True)
        print(result.stdout, end='')
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn('PASS fx-aboutui shell32', result.stdout)

    def test_platform_owned_wiring(self):
        """Every place that names a platform-owned shell export or user32 helper agrees."""
        exports = re.findall(r'X\((\w+)\)', (ROOT/'sdk/win32/include/w32/shell_exports.h').read_text())
        for name in ('ShellAboutA', 'ShellAboutW'):
            self.assertIn(name, exports)
            self.assertIn(name, (ROOT/'tests/host/win32/wine_specs/dlls/shell32/shell32.spec').read_text())
        source = (ROOT/'sdk/win32/shell/about.c').read_text()
        self.assertRegex(source, r'int W32API ShellAboutA\(HWND \w+,const char \*\w+,const char \*\w+,HICON \w+\)')
        self.assertRegex(source, r'int W32API ShellAboutW\(HWND \w+,const WCHAR \*\w+,const WCHAR \*\w+,HICON \w+\)')
        build = (ROOT/'scripts/win32/shell.py').read_text()
        # stdcall byte counts of the private user32 entry points: HWND + two pointers + HICON.
        self.assertIn("'CiukiShellAboutA':16,'CiukiShellAboutW':16", build)
        user32 = (ROOT/'sdk/win32/user32/shell_integration.c').read_text()
        self.assertIn('BOOL W32API CiukiShellAboutA(HWND h,const char *app,const char *other,HICON icon)', user32)
        self.assertIn('BOOL W32API CiukiShellAboutW(HWND h,const WCHAR *app,const WCHAR *other,HICON icon)', user32)
        # Phone Dialer: the import is routed to shell32.dll and the message box stays the fallback.
        self.assertIn("SHELL32 = {'ShellAboutA'}", (ROOT/'scripts/win32/tapi32.py').read_text())
        dialer = (ROOT/'apps/accessories/dialer.c').read_text()
        self.assertRegex(dialer, r'if \(!ShellAboutA\(window, dtr\(N_\("Phone Dialer"\)\)[^\n]*\n\s+MessageBoxA\(window')

if __name__ == '__main__':
    unittest.main()
