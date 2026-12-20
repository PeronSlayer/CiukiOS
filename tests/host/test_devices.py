"""F2-41 retained registry marshalling and Control Panel host fixtures."""
# SPDX-License-Identifier: MIT
import importlib.util
import os
import shutil
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]

import runpy
CONTROL_INCLUDES = runpy.run_path(str(ROOT / "tests/host/control_host.py"))["INCLUDES"]

def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module

class DeviceTests(unittest.TestCase):
    def scratch(self):
        parent = ROOT / 'build/host'
        parent.mkdir(parents=True, exist_ok=True)
        return tempfile.TemporaryDirectory(prefix='devices-', dir=parent)

    def test_registry_query(self):
        with self.scratch() as temp:
            folder = Path(temp)
            env = dict(os.environ, TMPDIR=temp, ASAN_OPTIONS='detect_leaks=0')
            binary = folder / 'devices'
            subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                            '-ffunction-sections', '-fdata-sections', '-fsanitize=address,undefined',
                            '-fno-sanitize-recover=undefined', '-I', str(ROOT / 'src/kernel/include'),
                            str(ROOT / 'tests/host/devices_test.c'),
                            str(ROOT / 'src/kernel/drivers/ac97_codec.c'),
                            '-Wl,--gc-sections', '-o', str(binary)], check=True, env=env)
            r = subprocess.run([binary], check=False, env=env, capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
            self.assertIn('PASS devices:', r.stdout)
            print(r.stdout.strip())

    def test_native_readonly_log_io(self):
        with self.scratch() as temp:
            folder=Path(temp)
            fixture=folder / 'boot.log'
            data=(b'Ciuki boot log: device ready\n' * 13000)[:320*1024]
            fixture.write_bytes(data)
            fixture.chmod(0o444)
            binary=folder / 'log-reader'
            shutil.copytree(ROOT / 'sdk/sysroot-overlay/include/ciuki',folder / 'include/ciuki')
            # ciuki/runtime.h (included by apps/control/main.c) needs newlib's <reent.h>,
            # which the host lacks: the same capture stub as test_native_development.py.
            (folder / 'include/reent.h').write_text('#ifndef HOST_CAPTURE_REENT\n#define HOST_CAPTURE_REENT\nstruct _reent { int _errno; };\n#endif\n')
            subprocess.run(['clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror',
                            '-D_POSIX_C_SOURCE=200809L','-ffunction-sections','-fdata-sections',
                            '-fsanitize=address,undefined','-fno-sanitize-recover=undefined',
                            '-I',str(folder / 'include'),'-I',str(ROOT / 'src/kernel/include'),
                            *CONTROL_INCLUDES,
                            '-idirafter',str(ROOT / 'sdk/sysroot-overlay/include'),
                            str(ROOT / 'tests/host/desktop/control_log_io_test.c'),
                            '-Wl,--gc-sections','-o',str(binary)],check=True)
            result=subprocess.run([binary,fixture],capture_output=True,text=True,
                                  env={**os.environ,'ASAN_OPTIONS':'detect_leaks=0'})
            self.assertEqual(result.returncode,0,result.stdout+result.stderr)
            self.assertEqual(fixture.read_bytes(),data)
            print(result.stdout.strip())

    def test_applets_and_renders(self):
        with self.scratch() as temp:
            folder = Path(temp)
            env = dict(os.environ, TMPDIR=temp, ASAN_OPTIONS='detect_leaks=0')
            binary = folder / 'control'
            icons = load('devices_icons', ROOT / 'tests/host/desktop/icon_assets.py')
            sources = ['tests/host/desktop/device_manager_test.c', 'apps/control/app.c', 'apps/libprint/netware_config.c', 'apps/libprint/pointprint_nds_name.c', 'src/kernel/lib/sha256.c', 'apps/desktop/power_policy.c', 'apps/systools/devctl.c', 'apps/systools/profiles.c', 'apps/control/driver_pack_ui.c', 'apps/control/display.c', 'apps/control/fonts.c', 'sdk/libfont/font.c', 'apps/libdeskui/text_ttf.c', 'apps/desktop/protocol.c',
                       *(f'apps/desktop/{n}.c' for n in ('settings', 'sounds', 'wallpaper', 'image', 'compositor', 'theme')),
                       *(f'apps/libdeskui/{n}.c' for n in ('draw', 'widgets', 'list', 'menu', 'dialog', 'controls', 'commdlg', 'textarea', 'icons', 'icon_map', 'iconx', 'fileicon'))]
            ft = load('devices_freetype', ROOT / 'sdk/freetype/build.py'); library = ft.host()  # f2-63: libfont needs FreeType
            subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                            '-D_POSIX_C_SOURCE=200809L', '-fsanitize=address,undefined', '-fno-sanitize-recover=undefined',
                            *icons.defines(), '-I', str(ROOT / 'src/kernel/include'), '-I', str(ROOT / 'apps/control'),
                            '-idirafter', str(ROOT / 'sdk/sysroot-overlay/include'), *CONTROL_INCLUDES, *ft.includes(), '-pthread', *(str(ROOT / s) for s in sources), str(library), '-lm', '-o', str(binary)], check=True, env=env)
            portrait = icons.portrait()
            frames = folder / 'frames'; frames.mkdir()
            r = subprocess.run([binary, portrait, frames, ROOT / 'assets/fonts/liberation'], env=env, capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
            self.assertIn('PASS device manager:', r.stdout)
            image = load('devices_png', ROOT / 'tests/host/desktop/test_desktop.py')
            target = ROOT / 'build/host/f2-75'; target.mkdir(parents=True, exist_ok=True)
            captures = sorted(frames.glob('*.xrgb'))
            self.assertEqual(len(captures), 63)  # fx-ndis round 33: four network component list boxes; integrated applets (CiukiOS Update since fx-updatedist, Modems and Telephony since fx-tapi, Notifications since fx-notify, PC Card and its Stop since fx-cardbus), firmware dialog, game controllers and driver-pack frames; the Passwords page is an alias of User Accounts since sec-user-04 and no longer an applet row
            # Preserve the complete review set even when the first pin changed.
            for path in captures:
                width, height = map(int, path.with_suffix('.size').read_text().split())
                image.capture(path.stem,path.read_bytes(),width,height)
            for path in captures:
                width, height = map(int, path.with_suffix('.size').read_text().split())
                image.control_frame(self,path.stem,path.read_bytes(),width,height)
                image.write_png(target / (path.stem + '.png'), width, height, image.xrgb_to_rgb(path.read_bytes()))
            print(r.stdout.strip())

    def test_datetime_properties(self):
        """G1: Date/Time Properties (datetime_control_test.c) and its pinned renders."""
        with self.scratch() as temp:
            folder = Path(temp)
            env = dict(os.environ, TMPDIR=temp, ASAN_OPTIONS='detect_leaks=0')
            binary = folder / 'datetime'
            icons = load('datetime_icons', ROOT / 'tests/host/desktop/icon_assets.py')
            sources = ['tests/host/desktop/datetime_control_test.c', 'src/kernel/lib/tzrule.c', 'apps/control/app.c', 'apps/libprint/netware_config.c', 'apps/libprint/pointprint_nds_name.c', 'src/kernel/lib/sha256.c', 'apps/desktop/power_policy.c', 'apps/systools/devctl.c', 'apps/systools/profiles.c', 'apps/control/driver_pack_ui.c', 'apps/control/display.c', 'apps/control/fonts.c', 'sdk/libfont/font.c', 'apps/libdeskui/text_ttf.c', 'apps/desktop/protocol.c',
                       *(f'apps/desktop/{n}.c' for n in ('settings', 'sounds', 'wallpaper', 'image', 'compositor', 'theme')),
                       *(f'apps/libdeskui/{n}.c' for n in ('draw', 'widgets', 'list', 'menu', 'dialog', 'controls', 'commdlg', 'textarea', 'icons', 'icon_map', 'iconx', 'fileicon'))]
            ft = load('datetime_freetype', ROOT / 'sdk/freetype/build.py'); library = ft.host()
            subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                            '-D_POSIX_C_SOURCE=200809L', '-fsanitize=address,undefined', '-fno-sanitize-recover=undefined',
                            *icons.defines(), '-I', str(ROOT / 'src/kernel/include'), '-I', str(ROOT / 'apps/control'),
                            '-I', str(ROOT / 'tests/host/desktop'),
                            '-idirafter', str(ROOT / 'sdk/sysroot-overlay/include'), *CONTROL_INCLUDES, *ft.includes(), '-pthread', *(str(ROOT / s) for s in sources), str(library), '-lm', '-o', str(binary)], check=True, env=env)
            frames = folder / 'frames'; frames.mkdir()
            r = subprocess.run([binary, icons.portrait(), frames], env=env, capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
            self.assertIn('PASS date/time properties', r.stdout)
            image = load('datetime_png', ROOT / 'tests/host/desktop/test_desktop.py')
            target = ROOT / 'build/host/g1'; target.mkdir(parents=True, exist_ok=True)
            captures = sorted(frames.glob('*.xrgb'))
            self.assertEqual([p.stem for p in captures], ['control-datetime-date', 'control-datetime-edited', 'control-datetime-internet', 'control-datetime-map-tokyo', 'control-datetime-zone'])
            for path in captures:
                width, height = map(int, path.with_suffix('.size').read_text().split())
                image.control_frame(self, path.stem, path.read_bytes(), width, height)
                image.write_png(target / (path.stem + '.png'), width, height, image.xrgb_to_rgb(path.read_bytes()))
            print(r.stdout.strip())

    def test_network_worker(self):
        with self.scratch() as temp:
            binary=Path(temp)/'network-worker'
            env=dict(os.environ,TMPDIR=temp,ASAN_OPTIONS='detect_leaks=0')
            subprocess.run(['clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror',
                '-fsanitize=address,undefined','-fno-sanitize-recover=undefined',
                '-I',str(ROOT/'src/kernel/include'),'-I',str(ROOT/'apps/control'),
                '-idirafter',str(ROOT/'sdk/sysroot-overlay/include'),
                str(ROOT/'tests/host/desktop/network_worker_test.c'),'-pthread','-o',str(binary)],check=True,env=env)
            subprocess.run([binary],check=True,env=env)

    def test_network_settings(self):
        import hashlib
        import json
        with self.scratch() as temp:
            folder=Path(temp)
            env=dict(os.environ, TMPDIR=temp, ASAN_OPTIONS='detect_leaks=0')
            binary=folder / 'network-settings'
            icons=load('network_settings_icons', ROOT / 'tests/host/desktop/icon_assets.py')
            sources=['tests/host/desktop/network_settings_test.c', 'apps/control/app.c', 'apps/libprint/netware_config.c', 'apps/libprint/pointprint_nds_name.c', 'src/kernel/lib/sha256.c', 'apps/desktop/power_policy.c', 'apps/systools/devctl.c', 'apps/systools/profiles.c', 'apps/control/driver_pack_ui.c', 'apps/control/display.c', 'apps/control/fonts.c', 'sdk/libfont/font.c', 'apps/libdeskui/text_ttf.c', 'apps/desktop/protocol.c',
                *(f'apps/desktop/{n}.c' for n in ('settings','sounds','wallpaper','image','compositor','theme')),
                *(f'apps/libdeskui/{n}.c' for n in ('draw','widgets','list','menu','dialog', 'controls', 'commdlg','textarea','icons','icon_map','iconx','fileicon'))]
            ft=load('network_settings_freetype', ROOT / 'sdk/freetype/build.py'); library=ft.host()
            subprocess.run(['clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror','-D_POSIX_C_SOURCE=200809L',
                '-fsanitize=address,undefined','-fno-sanitize-recover=undefined',*icons.defines(),
                '-I',str(ROOT / 'src/kernel/include'),'-I',str(ROOT / 'apps/control'),
                '-idirafter',str(ROOT / 'sdk/sysroot-overlay/include'),*CONTROL_INCLUDES, *ft.includes(),'-pthread',
                *(str(ROOT / p) for p in sources),str(library),'-lm','-o',str(binary)],check=True,env=env)
            frames=folder / 'frames';frames.mkdir()
            subprocess.run([binary,frames],check=True,env=env)
            actual={p.stem:hashlib.sha256(p.read_bytes()).hexdigest() for p in sorted(frames.glob('*.xrgb'))}
            self.assertEqual(len(actual),9)
            pins=ROOT / 'tests/host/desktop/network-settings-goldens.json'
            capture=load('network_settings_png',ROOT / 'tests/host/desktop/test_desktop.py')
            review=ROOT / 'build/host/f2-100';review.mkdir(exist_ok=True,parents=True)
            for p in frames.glob('*.xrgb'):
                capture.write_png(review/(p.stem+'.png'),560,436,capture.xrgb_to_rgb(p.read_bytes()))
            print('NETWORK_SETTINGS_GOLDENS',actual)
            self.assertEqual(actual,json.loads(pins.read_text()))

if __name__ == '__main__':
    unittest.main()
