"""fx-voodoo12 round 3: the 3D add-in board's Display Properties tab.

apps/control/voodoo_settings.inc (the values 3dfx's Voodoo2 control panel
stored, read in Glide's order) on an in-memory registry
(voodoo_settings_test.c), and the tab in the production Control Panel and
toolkit (desktop/voodoo_page_test.c, built as test_devices.py builds the
Control Panel). No guest, no image.
"""
# SPDX-License-Identifier: MIT
import importlib.util
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


class VoodooPageTests(unittest.TestCase):
    def scratch(self):
        parent = ROOT / 'build/host'
        parent.mkdir(parents=True, exist_ok=True)
        return tempfile.TemporaryDirectory(prefix='voodoo-page-', dir=parent)

    def test_settings(self):
        with self.scratch() as temp:
            binary = Path(temp) / 'settings'
            subprocess.run(['clang', '-std=c17', '-D_DEFAULT_SOURCE', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                            '-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-I', ROOT / 'sdk/win32/include',
                            ROOT / 'tests/host/voodoo_settings_test.c', '-o', binary], check=True)
            r = subprocess.run([binary], capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
            self.assertIn('voodoo settings: PASS', r.stderr)

    def test_tab(self):
        with self.scratch() as temp:
            folder = Path(temp)
            env = dict(os.environ, TMPDIR=temp, ASAN_OPTIONS='detect_leaks=0')
            binary = folder / 'control'
            icons = load('voodoo_icons', ROOT / 'tests/host/desktop/icon_assets.py')
            sources = ['tests/host/desktop/voodoo_page_test.c', 'apps/control/app.c', 'src/kernel/lib/sha256.c',
                       'apps/desktop/power_policy.c', 'apps/systools/devctl.c', 'apps/systools/profiles.c',
                       'apps/control/driver_pack_ui.c', 'apps/control/display.c', 'apps/control/fonts.c',
                       'sdk/libfont/font.c', 'apps/libdeskui/text_ttf.c', 'apps/desktop/protocol.c',
                       *(f'apps/desktop/{n}.c' for n in ('settings', 'sounds', 'wallpaper', 'image', 'compositor', 'theme')),
                       *(f'apps/libdeskui/{n}.c' for n in ('draw', 'widgets', 'list', 'menu', 'dialog', 'controls',
                                                           'commdlg', 'textarea', 'icons', 'icon_map', 'iconx', 'fileicon'))]
            ft = load('voodoo_freetype', ROOT / 'sdk/freetype/build.py')
            library = ft.host()
            subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-D_POSIX_C_SOURCE=200809L',
                            '-fsanitize=address,undefined', '-fno-sanitize-recover=undefined', *icons.defines(),
                            '-I', str(ROOT / 'src/kernel/include'), '-I', str(ROOT / 'apps/control'),
                            '-I', str(ROOT / 'sdk/win32/include'),
                            '-idirafter', str(ROOT / 'sdk/sysroot-overlay/include'), *ft.includes(), '-pthread',
                            *(str(ROOT / s) for s in sources), str(library), '-lm', '-o', str(binary)], check=True, env=env)
            frames = folder / 'frames'
            frames.mkdir()
            r = subprocess.run([binary, frames], env=env, capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
            self.assertIn('PASS voodoo page', r.stdout)
            self.assertEqual(len(list(frames.glob('*.xrgb'))), 2)
            print(r.stdout.strip())


if __name__ == '__main__':
    unittest.main()
