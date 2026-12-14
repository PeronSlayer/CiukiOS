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
