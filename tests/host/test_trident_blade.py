"""f2-113 sequential native-port evidence; no image or guest execution.

Like the part A display suite, UBSan is the default. CIUKI_DISPLAY_ASAN=1
adds ASan with its default leak checking; no sanitizer option is suppressed.
"""
from pathlib import Path
import importlib.util
import json
import os
import runpy
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
# fx-appwiz: Control Panel harnesses take the panel's include paths from one place
# (the 3Dfx page reaches the registry through w32/server.h, fx-voodoo12 round 3).
CONTROL_INCLUDES = runpy.run_path(str(ROOT / 'tests/host/control_host.py'))['INCLUDES']
DRIVER = 'src/kernel/drivers/video/trident/'
# fx-tridentxp round 4: the Control Panel sources (display.c -> voodoo_settings.inc -> <w32/server.h>) use the
# shared panel include paths, as every other harness compiling them does.
CONTROL_INCLUDES = runpy.run_path(str(ROOT / 'tests/host/control_host.py'))['INCLUDES']

class TridentTests(unittest.TestCase):
    def run_host(self, test, sources=()):
        folder = ROOT / 'build/host'
        folder.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='trident-', dir=folder) as tmp:
            binary = Path(tmp) / 'test'
            sanitizer = 'address,undefined' if os.environ.get('CIUKI_DISPLAY_ASAN') else 'undefined'
            # The applet sources are CiukiOS programs: newlib declares the POSIX
            # clocks they use (apps/control/app.c clock_gettime, fx-animfluid round 3).
            subprocess.run(['clang', '-std=c17', '-D_POSIX_C_SOURCE=200809L', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                '-fsanitize='+sanitizer, '-fno-sanitize-recover=all',
                '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections',
                '-I', str(ROOT/'src/kernel/include'), *CONTROL_INCLUDES,
                '-idirafter', str(ROOT/'sdk/sysroot-overlay/include'),
                str(ROOT/'tests/host'/test),
                str(ROOT/'src/kernel/drivers/video/swdib.c'),
                *(str(ROOT/s) for s in sources), str(ROOT/'tests/host/display_driver_stubs.c'), '-o', str(binary)], check=True)
            subprocess.run([str(binary)], check=True)

    def test_device_manager_name(self):
        # app.c references the settings and sound tables; libdeskui is stubbed
        # in the test so an unexpected widget/dialog call fails.
        self.run_host('trident_device_ui_test.c', ['apps/control/display.c', 'apps/libprint/netware_config.c', 'apps/libprint/pointprint_nds_name.c',
            'apps/desktop/settings.c', 'apps/desktop/theme.c', 'apps/desktop/power_policy.c', 'apps/desktop/sounds.c', 'apps/systools/devctl.c', 'apps/systools/profiles.c'])

    def test_packaged_notices(self):
        spec = importlib.util.spec_from_file_location('tb_image_payloads', ROOT/'scripts/build_image.py')
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)
        payloads=module.desktop_license_payloads()
        for name in ('trident-blade-NOTICES.txt', 'trident-blade-GPL-2.0.txt', 'trident-blade-import.json', 'trident-DDX-COPYING.txt', 'trident-math-COPYING.txt'):
            self.assertTrue(payloads['/system/licenses/'+name].is_file())
        manifest=json.loads(payloads['/system/licenses/trident-blade-import.json'].read_text())
        self.assertEqual(manifest['revision'], '1.4.0')
        self.assertEqual(len(manifest['sources']), 17)

if __name__ == '__main__': unittest.main()
