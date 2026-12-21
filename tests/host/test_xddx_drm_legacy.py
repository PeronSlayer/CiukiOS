"""Original legacy libdrm client wire/lifetime checks; no device or image."""
from pathlib import Path
import runpy
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
SERVER = ROOT / 'src/kernel/drivers/video/xddx'
RECIPE = runpy.run_path(str(SERVER / 'build.py'))


def run(command, **kw):
    return subprocess.run(list(map(str, command)), check=True, **kw)


class LegacyDrm(unittest.TestCase):
    def test_production_dri_dix_ownership(self):
        folder = ROOT / 'build/host'
        folder.mkdir(exist_ok=True, parents=True)
        with tempfile.TemporaryDirectory(prefix='xddx-dri-dix-', dir=folder) as temp:
            binary = Path(temp) / 'dri-dix'
            run(['clang', '-std=gnu11', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                 '-Wno-unused-parameter', '-Wno-unused-function', '-Wno-sign-compare',
                 '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                 '-ffunction-sections', '-fdata-sections', *RECIPE['SERVER_DEFINES'],
                 *RECIPE['server_includes'](False), ROOT / 'tests/host/xddx_dri_composition_test.c',
                 *[SERVER / n for n in ('xserver.c', 'objects.c', 'dix_resources.c', 'dix_legacy.c', 'events.c',
                                        'glx_dri.c', 'glx_remote.c', 'glx.c', 'dri2.c')],
                 *[ROOT / 'third_party/xorg-server-headers/ciuki' / n for n in
                   ('native_privates.c', 'native_callbacks.c')], '-Wl,--gc-sections', '-o', binary])
            run([binary])

    def test_dri_context_allocation(self):
        folder = ROOT / 'build/host'
        folder.mkdir(exist_ok=True, parents=True)
        with tempfile.TemporaryDirectory(prefix='xddx-dri-oom-', dir=folder) as temp:
            binary = Path(temp) / 'dri-oom'
            run(['clang', '-std=gnu11', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                 '-Wno-unused-parameter', '-Wno-unused-function', '-Wno-sign-compare',
                 '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                 '-ffunction-sections', '-fdata-sections', *RECIPE['SERVER_DEFINES'],
                 *RECIPE['server_includes'](False), ROOT / 'tests/host/xddx_dri_allocation_test.c',
                 '-Wl,--gc-sections', '-o', binary])
            run([binary])

    def test_glx_client_records(self):
        folder = ROOT / 'build/host'
        folder.mkdir(exist_ok=True, parents=True)
        with tempfile.TemporaryDirectory(prefix='xddx-glx-', dir=folder) as temp:
            binary = Path(temp) / 'glx'
            run(['clang', '-std=gnu11', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                 '-Wno-unused-parameter', '-Wno-unused-function', '-Wno-sign-compare',
                 '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                 *RECIPE['SERVER_DEFINES'], *RECIPE['server_includes'](False),
                 ROOT / 'tests/host/xddx_glx_dri_test.c', SERVER / 'glx_dri.c', '-o', binary])
            run([binary])

    def test_sigio_allocation_and_replacement(self):
        folder = ROOT / 'build/host'
        folder.mkdir(exist_ok=True, parents=True)
        with tempfile.TemporaryDirectory(prefix='xddx-sigio-', dir=folder) as temp:
            binary = Path(temp) / 'sigio'
            run(['clang', '-std=gnu11', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                 '-Wno-unused-parameter', '-Wno-unused-function', '-Wno-sign-compare',
                 '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                 '-ffunction-sections', '-fdata-sections', *RECIPE['SERVER_DEFINES'],
                 *RECIPE['server_includes'](False), ROOT / 'tests/host/xddx_sigio_test.c',
                 SERVER / 'dri.c', SERVER / 'events.c', '-Wl,--gc-sections', '-o', binary])
            run([binary])

    def test_view_and_transport(self):
        run(['python3', '-B', SERVER / 'drm_legacy_generate.py', '--check'])
        folder = ROOT / 'build/host'
        folder.mkdir(exist_ok=True, parents=True)
        with tempfile.TemporaryDirectory(prefix='xddx-legacy-', dir=folder) as temp:
            binary = Path(temp) / 'legacy'
            run(['clang', '-std=gnu11', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                 '-Wno-unused-parameter', '-Wno-sign-compare', '-fsanitize=address,undefined',
                 '-fno-sanitize-recover=all', '-ffunction-sections', '-fdata-sections',
                 *RECIPE['server_includes'](False), ROOT / 'tests/host/xddx_drm_legacy_test.c',
                 SERVER / 'drm_legacy.c', '-Wl,--gc-sections', '-o', binary])
            run([binary])


if __name__ == '__main__':
    unittest.main()
