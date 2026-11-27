"""fx-syscolor: every CiukiOS scheme reaches Win32 programs (COLOR_* table, metrics,
HKCU Control Panel\\Colors and Desktop\\WindowMetrics) from the desktop's own source."""
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]


class SysColorTests(unittest.TestCase):
    def test_schemes_reach_win32(self):
        scratch = ROOT / 'build/host'
        scratch.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='syscolor-', dir=scratch) as temp:
            binary = Path(temp) / 'syscolor'
            sources = ['tests/host/desktop/syscolor_test.c', 'apps/desktop/settings.c', 'apps/desktop/theme.c']
            sources += ['apps/w32srv/' + n + '.c' for n in ('registry', 'storage', 'defaults', 'directory', 'protocol', 'posix_io')]
            subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-D_POSIX_C_SOURCE=200809L',
                            '-Wno-macro-redefined', '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                            '-I', str(ROOT / 'apps/desktop'), '-I', str(ROOT / 'src/kernel/include'),
                            '-I', str(ROOT / 'sdk/win32/include'), *(str(ROOT / s) for s in sources),
                            '-pthread', '-o', str(binary)], check=True)
            result = subprocess.run([str(binary), temp], capture_output=True, text=True,
                                    env={'ASAN_OPTIONS': 'detect_leaks=0', 'PATH': '/usr/bin:/bin'})
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn('PASS fx-syscolor', result.stdout)
            # 2 skins + 2 x 12 High Contrast selections + 34 classic schemes + the skin with two Effects off
            # (fx-xprocwin round 5: DragFullWindows and FontSmoothing in the registry copy).
            self.assertIn('PASS fx-syscolor 62 schemes', result.stdout)

    def test_sources_stay_single(self):
        """No second copy of the scheme colours: USER takes them from the desktop's snapshot and
        appearance.h, the registry writer from the same appearance value."""
        system = (ROOT / 'sdk/win32/user32/system.c').read_text()
        self.assertIn('ap_font_face', system)
        self.assertNotIn('"Inconsolata"', system)
        client = (ROOT / 'apps/desktop/client.c').read_text()
        self.assertIn('cfg_win32_appearance(&d->sh.cfg,&win32,0)', client)
        desktop = (ROOT / 'apps/desktop/desktop.c').read_text()
        # fx-xprocwin round 5: the registry copy is the durable settings' (a program's session-only
        # SystemParametersInfo write is left out, desk_preferences_persistent), through the same function.
        self.assertIn('desk_preferences_persistent(d,&durable);\n        cfg_win32_appearance(&durable,&want,1)', desktop)


if __name__ == '__main__':
    unittest.main()
