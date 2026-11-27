"""DT-9 application routes; host only, sequential, ASan/UBSan with leaks enabled."""
# SPDX-License-Identifier: MIT
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]
FLAGS = ['clang', '-std=c17', '-D_POSIX_C_SOURCE=200809L', '-O1', '-g',
         '-Wall', '-Wextra', '-Werror', '-ffunction-sections', '-fdata-sections',
         '-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-Wl,--gc-sections',
         '-I'+str(ROOT), '-I'+str(ROOT/'src/kernel/include')]


class WallpaperRoutesTests(unittest.TestCase):
    def run_case(self, name, sources, extra=()):
        out = ROOT/'build/host/wallpaper-routes'
        out.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=out) as scratch:
            binary = Path(scratch)/name
            subprocess.run([*FLAGS, *extra, *(str(ROOT/p) for p in sources),
                            '-o', str(binary)], check=True)
            result = subprocess.run([str(binary), scratch], capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stdout+result.stderr)
            print(result.stdout, end='')

    def test_desktop_gate(self):
        self.run_case('gate', ['tests/host/desktop/wallpaper_gate_test.c'],
                      ['-include', str(ROOT/'tests/host/desktop/replay_base.h')])

    def test_shared_writer(self):
        self.run_case('writer', ['tests/host/desktop/wallpaper_routes_test.c',
                                'apps/accessories/wallpaper.c', 'apps/accessories/acc.c', 'apps/desktop/settings.c',
                                'apps/desktop/theme.c', 'apps/desktop/compositor.c', 'apps/desktop/protocol.c'])

    def test_browser_picture(self):
        base = Path(os.environ.get('CIUKI_NETSURF_BASE', ROOT/'build/external/netsurf-host'))
        if 'CIUKI_NETSURF_BASE' not in os.environ and (base/'manifest.json').is_file():
            # fx-redsc: hold the shared folder's lock (sdk/netsurf/build.py, fx-redsb)
            # so a parallel module's rebuild cannot delete it under this compile.
            import importlib.util
            spec = importlib.util.spec_from_file_location('wallpaper_netsurf', ROOT/'sdk/netsurf/build.py')
            recipe = importlib.util.module_from_spec(spec); spec.loader.exec_module(recipe)
            recipe.build(host=True)
        if not (base/'source/netsurf').is_dir() or not (base/'prefix/include/libnsfb.h').is_file():
            base = Path('/home/peronslayer/Desktop/CiukiOS/build/external/netsurf-host')
        source = base/'source/netsurf'
        self.assertTrue(source.is_dir(), 'prepared NetSurf sources are required')
        self.assertTrue((base/'prefix/include/libnsfb.h').is_file(), 'prepared NetSurf headers are required')
        extra = ['-DCIUKI_HOST', '-DCIUKI_NETSURF', '-Dnsframebuffer',
                 '-I'+str(base/'prefix/include'), '-I'+str(source),
                 '-I'+str(source/'include'), '-I'+str(source/'frontends'),
                 '-I'+str(source/'frontends/framebuffer/ciuki'),
                 '-include', str(ROOT/'tests/host/desktop/replay_base.h')]
        self.run_case('browser', ['tests/host/netsurf/wallpaper_test.c',
                                 'sdk/netsurf/port/context_menu.c',   # fx-nsresponsive: the picture menu's items
                                 'apps/desktop/protocol.c'], extra)


if __name__ == '__main__':
    unittest.main()
