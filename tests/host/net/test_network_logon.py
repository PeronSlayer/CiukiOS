"""fx-netgaps Round 2: production session logon + independent controller.

Sequential host tests; ASan/UBSan with leak detection by default. Restricted
sandboxes may explicitly supply ASAN_OPTIONS=detect_leaks=0. No H1 or guest.
"""
# SPDX-License-Identifier: MIT
from pathlib import Path
import importlib.util
import json
import os
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]
OUT = ROOT / 'build/host/fx-netgaps'


def run(command, **kwargs):
    print('COMMAND:', ' '.join(map(str, command)), flush=True)
    subprocess.run(command, check=True, cwd=ROOT, **kwargs)


class NetworkLogonTests(unittest.TestCase):
    def test_request_scopes_can_pause(self):
        """B3 acc-safe-restart-shutdown panic (2026-11-27, image f527c93b): the logon
        task's storage wait called the scope's pause callback, which the network
        logon request lacked (eip=0 in blk_request_wait). Every kernel vfs_request
        scope that sets now must also set pause, as blk_request_wait calls both."""
        import re
        root = Path(__file__).resolve().parents[3]
        missing = []
        for path in sorted((root / 'src/kernel').rglob('*')):
            if path.suffix not in ('.c', '.inc', '.h') or not path.is_file():
                continue
            text = path.read_text(errors='replace')
            for m in re.finditer(r'struct vfs_request\s+\w+\s*=\s*\{', text):
                depth, j = 1, m.end()
                while depth and j < len(text):
                    depth += {'{': 1, '}': -1}.get(text[j], 0); j += 1
                body = text[m.end():j]
                if '.now' in body and '.pause' not in body:
                    missing.append(f"{path.relative_to(root)}:{text[:m.start()].count(chr(10)) + 1}")
        self.assertEqual(missing, [])

    def test_controller(self):
        OUT.mkdir(parents=True, exist_ok=True)
        sources = ['tests/host/net/network_logon_test.c', 'src/kernel/fs/vfs_network.c',
                   'src/kernel/fs/network_smb.c', 'apps/files/smb_client.c']
        binary = OUT / 'network-logon-test'
        run(['clang', '-std=c17', '-DFS_HOST', '-D_POSIX_C_SOURCE=200809L', '-O1', '-g',
             '-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
             '-pthread', '-I'+str(ROOT/'src/kernel/include'), *sources, '-o', binary])
        env = dict(os.environ)
        env.setdefault('ASAN_OPTIONS', 'detect_leaks=1')
        run([binary], env=env, timeout=60)
        names = [line.split()[-1] for line in subprocess.check_output(
            ['nm', '-g', '--defined-only', binary], text=True).splitlines() if line.split()]
        self.assertEqual(len(names), len(set(names)), 'duplicate external symbol')

    def test_desktop_dispatch(self):
        OUT.mkdir(parents=True, exist_ok=True)
        binary = OUT/'network-logon-desktop'
        run(['clang', '-std=c17', '-D_POSIX_C_SOURCE=200809L', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
             '-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-pthread',
             '-I'+str(ROOT/'src/kernel/include'), '-idirafter'+str(ROOT/'sdk/sysroot-overlay/include'),
             '-I'+str(ROOT/'sdk/win32/include'), 'tests/host/net/network_logon_desktop_test.c', '-o', binary])
        env = dict(os.environ); env.setdefault('ASAN_OPTIONS', 'detect_leaks=1')
        with tempfile.TemporaryDirectory(prefix='logon-', dir=OUT) as tmp:
            run([binary, tmp], env=env, timeout=60)

    def test_provider_regressions(self):
        OUT.mkdir(parents=True, exist_ok=True)
        flags = ['-std=c17', '-DFS_HOST', '-D_POSIX_C_SOURCE=200809L', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                 '-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-pthread', '-I'+str(ROOT/'src/kernel/include')]
        env = dict(os.environ); env.setdefault('ASAN_OPTIONS', 'detect_leaks=1')
        for name, sources, libraries in (
            ('provider', ['tests/host/net/network_provider_test.c', 'src/kernel/fs/network_provider.c', 'src/kernel/fs/vfs_network.c'], []),
            ('smb', ['tests/host/net/network_smb_test.c', 'src/kernel/fs/network_provider.c', 'src/kernel/fs/vfs_network.c',
                     'src/kernel/fs/network_smb.c', 'apps/files/smb_client.c'], []),
            ('wire', ['tests/host/net/smb_client_test.c', 'apps/files/smb_client.c'], []),
            ('signing', ['tests/host/net/smb_signing_test.c', 'apps/files/smb_client.c'], ['-lcrypto']),
            ('files-shared', ['tests/host/net/files_shared_test.c'], [])):
            binary = OUT/name
            run(['clang', *flags, *sources, *libraries, '-o', binary])
            run([binary], env=env, timeout=60)

    def test_resource_password_dialog(self):
        OUT.mkdir(parents=True, exist_ok=True)
        spec = importlib.util.spec_from_file_location('netgaps_ui_icons', ROOT/'tests/host/desktop/icon_assets.py')
        icons = importlib.util.module_from_spec(spec); spec.loader.exec_module(icons)
        sources = ['tests/host/desktop/files_network_test.c', 'tests/host/desktop/fake_vfs.c',
                   'apps/files/model.c', 'apps/files/app.c', 'apps/files/transfer.c', 'apps/desktop/autoplay_content.c',
                   'apps/desktop/compositor.c', 'apps/desktop/theme.c']
        sources += ['apps/libdeskui/'+s+'.c' for s in
                    ('draw', 'widgets', 'list', 'menu', 'dialog', 'controls', 'commdlg', 'textarea', 'icons', 'icon_map', 'iconx', 'fileicon')]
        binary = OUT/'resource-password-dialog'
        run(['clang', '-std=c17', '-D_POSIX_C_SOURCE=200809L', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
             '-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-pthread',
             '-I'+str(ROOT/'src/kernel/include'), '-I'+str(ROOT/'sdk/win32/include'), *icons.defines(), *sources, '-o', binary])
        env = dict(os.environ); env.setdefault('ASAN_OPTIONS', 'detect_leaks=1')
        with tempfile.TemporaryDirectory(prefix='password-ui-', dir=OUT) as tmp:
            run([binary, tmp], env=env, timeout=60)

    def test_runtime_authorization(self):
        OUT.mkdir(parents=True, exist_ok=True)
        binary = OUT/'network-logon-runtime'
        run(['clang', '-std=c17', '-DFS_HOST', '-D_POSIX_C_SOURCE=200809L', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
             '-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-pthread', '-ffunction-sections',
             '-fdata-sections', '-Wl,--gc-sections', '-I'+str(ROOT/'src/kernel/include'),
             'tests/host/net/network_logon_runtime_test.c', 'src/kernel/fs/network_provider.c',
             'src/kernel/fs/vfs_network.c', '-o', binary])
        env = dict(os.environ); env.setdefault('ASAN_OPTIONS', 'detect_leaks=1')
        run([binary], env=env, timeout=60)

    def test_target_objects(self):
        """Compile changed native and kernel units with their real i686 flags."""
        OUT.mkdir(parents=True, exist_ok=True)
        sdk = Path(os.environ.get('CIUKI_SDK_SOURCE', ROOT/'build/tools/ciuki-sdk'))
        record = json.loads((sdk/'manifest.json').read_text())
        clang = record['tools']['clang']['path']
        resource = subprocess.check_output([clang, '-print-resource-dir'], text=True).strip()
        native = [clang, *record['flags'], '--sysroot='+str(sdk/'sysroot'), '-nostdinc',
                  '-isystem', str(sdk/'sysroot/include'), '-isystem', resource+'/include',
                  '-I'+str(ROOT/'sdk/sysroot-overlay/include'), '-I'+str(ROOT/'src/kernel/include'),
                  '-I'+str(ROOT/'sdk/win32/include'), '-I'+str(ROOT/'sdk/private'), '-O2', '-Wall', '-Wextra', '-Werror']
        # Desktop-generated assets/metrics use the same defines as its build.
        spec = importlib.util.spec_from_file_location('netgaps_icons', ROOT/'tests/host/desktop/icon_assets.py')
        icons = importlib.util.module_from_spec(spec); spec.loader.exec_module(icons)
        native += icons.defines()
        for source in ('apps/accounts/auth.c', 'apps/accounts/kernel_adapter.c', 'apps/accounts/kernel_sys_ciuki.c',
                       'apps/logon/coordinator.c', 'apps/logon/sys_ciuki.c', 'apps/logon/ui.c',
                       'apps/desktop/logon_session.c', 'apps/desktop/client.c', 'apps/desktop/desktop.c',
                       'apps/files/app.c', 'apps/files/files.c', 'apps/control/app.c'):
            run([*native, '-c', source, '-o', OUT/(source.replace('/', '_')+'.o')])
        spec = importlib.util.spec_from_file_location('netgaps_kernel', ROOT/'scripts/build_kernel.py')
        kernel = importlib.util.module_from_spec(spec); spec.loader.exec_module(kernel)
        objects = []
        for source in ('src/kernel/fs/network_provider.c', 'src/kernel/fs/network_smb.c',
                       'src/kernel/fs/network_runtime.c', 'src/kernel/fs/pwl_crypt.c', 'src/kernel/drivers/net_dev.c', 'src/kernel/proc/security.c',
                       'src/kernel/net/smb_protocol.c'):
            objects.append(OUT/(Path(source).stem+'-kernel.o'))
            run(['clang', *kernel.CFLAGS, '-I'+str(ROOT/'src/kernel/include'), '-c', source,
                 '-o', OUT/(Path(source).stem+'-kernel.o')])
        owners = {}
        for obj in objects:
            for line in subprocess.check_output(['nm', '-g', '--defined-only', obj], text=True).splitlines():
                fields = line.split()
                if len(fields) == 3 and fields[1] in 'ABCDGRST':
                    self.assertNotIn(fields[2], owners, 'duplicate external symbol '+fields[2])
                    owners[fields[2]] = str(obj)
        print('PASS i686 network/security objects:', len(owners), 'unique external definitions', flush=True)


if __name__ == '__main__':
    unittest.main()
