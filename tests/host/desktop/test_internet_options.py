"""fx-bc-nw5: the remaining IE 5 Internet Options in the Control Panel applet
(control_test.c --internet-nw5) with review frames. Run with nice -n 19."""
# SPDX-License-Identifier: MIT
from pathlib import Path
import os
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]

import runpy
CONTROL_INCLUDES = runpy.run_path(str(ROOT / "tests/host/control_host.py"))["INCLUDES"]
sys.path.insert(0, str(ROOT))


class InternetOptions(unittest.TestCase):
    def test_internet_options(self):
        from tests.host.desktop.test_desktop import load
        from tests.host.desktop.frame_review import capture
        out = ROOT / 'build/host/internet-nw5'; out.mkdir(parents=True, exist_ok=True)
        icons = load('nw5_icons', ROOT / 'tests/host/desktop/icon_assets.py')
        ft = load('nw5_freetype', ROOT / 'sdk/freetype/build.py'); library = ft.host()
        sources = ['tests/host/desktop/control_test.c', 'apps/control/app.c', 'apps/libprint/netware_config.c', 'apps/libprint/pointprint_nds_name.c', 'apps/desktop/power_policy.c',
                   'apps/systools/devctl.c', 'apps/systools/profiles.c', 'apps/control/driver_pack_ui.c',
                   'apps/control/display.c', 'apps/control/fonts.c', 'sdk/libfont/font.c', 'apps/libdeskui/text_ttf.c',
                   'apps/desktop/protocol.c', 'src/kernel/lib/sha256.c']
        sources += ['apps/desktop/' + n + '.c' for n in ('settings', 'sounds', 'wallpaper', 'image', 'compositor', 'theme')]
        sources += ['apps/libdeskui/' + n + '.c' for n in ('draw', 'widgets', 'list', 'menu', 'dialog', 'controls', 'commdlg', 'textarea', 'icons', 'icon_map', 'iconx', 'fileicon')]
        subprocess.run(['clang', '-std=c17', '-D_POSIX_C_SOURCE=200809L', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                        '-fsanitize=address,undefined', '-fno-sanitize-recover=all', *icons.defines(),
                        '-I' + str(ROOT / 'apps/control'), '-I' + str(ROOT / 'src/kernel/include'),
                        '-idirafter', str(ROOT / 'sdk/sysroot-overlay/include'), *CONTROL_INCLUDES, *ft.includes(),
                        *[str(ROOT / p) for p in sources], str(library), '-pthread', '-lm', '-o', str(out / 'internet')], check=True)
        with tempfile.TemporaryDirectory(dir=out) as frames:
            result = subprocess.run([out / 'internet', '--internet-nw5', frames], capture_output=True, text=True)
            print(result.stdout, end='')
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn('PASS fx-bc-nw5 Internet Options', result.stdout)
            names = sorted(p.stem for p in Path(frames).glob('*.xrgb'))
            self.assertEqual(names, ['internet-accessibility', 'internet-advanced', 'internet-colors', 'internet-general',
                                     'internet-lan', 'internet-languages', 'internet-security-level'])
            for name in names:
                width, height = map(int, (Path(frames) / (name + '.size')).read_text().split())
                capture(name, (Path(frames) / (name + '.xrgb')).read_bytes(), width, height)


    def test_storage(self):
        out = ROOT / 'build/host/internet-nw5'; out.mkdir(parents=True, exist_ok=True)
        subprocess.run(['clang', '-std=c17', '-D_DEFAULT_SOURCE', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                        '-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-I' + str(ROOT / 'apps/control'),
                        '-I' + str(ROOT / 'src/kernel/include'), '-idirafter', str(ROOT / 'sdk/sysroot-overlay/include'),
                        str(ROOT / 'tests/host/desktop/internet_storage_nw5_test.c'), '-o', str(out / 'storage')], check=True)
        result = subprocess.run([out / 'storage'], capture_output=True, text=True)
        print(result.stdout, end='')
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)


if __name__ == '__main__':
    unittest.main()
