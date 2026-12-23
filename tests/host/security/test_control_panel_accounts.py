"""fx-uaccounts: Control Panel -> User Accounts as a real session process.

The production Control Panel (apps/control/main.c compiled whole: native loop,
cp_job worker, completion channel and the accounts glue; app.c's User
Accounts page) runs as /Programs/control, a session child of the desktop, on
the H10/H12 kernel host harness with the production LOGON coordinator and
ACCOUNT server (logon_service_test.c, -DCIUKI_H12_ACCOUNTS
-DCIUKI_CONTROL_PANEL, control_accounts_test.inc). Its ACCOUNTS link and
QUERY_SELF cross the kernel model's syscall boundary like every harness
process. Uses production startup/teardown, window queuing and flushing,
and desktop dispatch; host adapters are confined to channels, surfaces, native
service calls and the bounded poll wait (control_panel_test.c). Administrator, Standard user and Guest each READ and
change through the page; the page must adopt every worker result on the loop
turn after its completion token (the 2026-10-28 "Reading the accounts..."
hang: idle() adopted results only on one-second pages). ASan/UBSan with leak
detection throughout.
"""
# SPDX-License-Identifier: MIT
import copy
import importlib.util
import json
import os
import re
import runpy
from pathlib import Path
import subprocess
import sys
import unittest

ROOT = Path(__file__).resolve().parents[3]
if str(ROOT / 'scripts/test') not in sys.path:
    sys.path.insert(0, str(ROOT / 'scripts/test'))
import acceptance  # noqa: E402  (the runner's own chord/text_chords)
import dos_keys  # noqa: E402  (QMP qcode -> set-1 position, keycodemapdb)

CONTROL_INCLUDES = runpy.run_path(str(ROOT / "tests/host/control_host.py"))["INCLUDES"]
OUT = ROOT / 'build/host/security/control_panel_accounts'
WARN = ['-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-ffunction-sections', '-fdata-sections']
SANITIZE = ['-fsanitize=address,undefined', '-fno-sanitize-recover=all']
INCLUDE = ['-I', str(ROOT / 'apps/accounts'), '-I', str(ROOT / 'apps/logon'), '-I', str(ROOT / 'sdk/private'),
           '-I', str(ROOT / 'apps/desktop'), '-I', str(ROOT / 'apps/control'), '-I', str(ROOT / 'src/kernel/include')]
ACCOUNT = ('crypto', 'codec', 'owner', 'bootstrap', 'protocol', 'store', 'service', 'migration', 'persist', 'results',
           'auth', 'enrollment', 'manifest', 'checkpoint', 'logon', 'recovery', 'kernel_adapter', 'server', 'firstboot')
USER = ('sdk/private/accounts_link.c', 'tests/host/security/fake.c', 'apps/desktop/users.c',
        'apps/logon/logon_proto.c', 'apps/logon/links.c', 'apps/logon/coordinator.c', 'apps/control/accounts_client.c')
# The Control Panel process, as tests/host/desktop/test_control_jobs.py builds it.
PANEL = ['tests/host/security/control_panel_test.c', 'apps/control/app.c', 'apps/libprint/netware_config.c', 'apps/libprint/pointprint_nds_name.c', 'apps/desktop/power_policy.c',
         'apps/control/printing.c', 'apps/control/provider.c','apps/control/dialup.c', 'apps/libprint/print.c', 'tests/host/desktop/print_spawn_stub.c', 'apps/libprint/render.c', 'apps/libprint/dialog.c',
         'apps/systools/devctl.c', 'apps/systools/profiles.c', 'apps/control/driver_pack_ui.c', 'apps/control/display.c',
         'apps/control/fonts.c', 'apps/libdeskui/client.c', 'apps/libdeskui/clipboard.c', 'apps/libdeskui/clipstore.c',
         'apps/desktop/client.c', 'apps/desktop/shell.c', 'apps/desktop/input.c', 'apps/desktop/keymap.c',
         'apps/desktop/autoplay.c', 'apps/desktop/autoplay_content.c', 'apps/desktop/folder.c', 'apps/files/transfer.c', 'sdk/libfont/font.c', 'apps/libdeskui/text_ttf.c', 'apps/desktop/protocol.c',
         *(f'apps/desktop/{n}.c' for n in ('settings', 'settings_io', 'sounds', 'wallpaper', 'image', 'compositor', 'theme')),
         *(f'apps/libdeskui/{n}.c' for n in ('draw', 'widgets', 'list', 'menu', 'dialog', 'controls', 'commdlg', 'textarea',
                                             'icons', 'icon_map', 'iconx', 'fileicon'))]

PANEL += ['apps/control/fonts_service.c', 'apps/desktop/win32_launch.c',
          'apps/desktop/soundfont.c',  # integrated Control Panel SoundFont/MIDI worker
          'tests/host/security/control_desktop_test.c', 'apps/control/decoder.c', 'apps/control/programs.c', 'apps/control/default_programs.c', 'apps/control/components.c', 'apps/control/driver_pack.c',
          'apps/control/driver_pack_io.c', 'apps/control/driver_pack_coinst.c', 'apps/control/registry_bytes.c',
          'apps/ndhelper/command.c', 'apps/ndhelper/netcfg.c', 'apps/ndhelper/netcfg_list.c',
          'src/kernel/ndis/package.c', 'apps/desktop/users_io.c',
          'apps/desktop/sound_storage.c', 'apps/desktop/autoplay_registry.c', 'apps/desktop/win32_native.c','apps/desktop/win32_registry.c',
          'apps/files/model.c', 'apps/files/vfs.c', 'apps/files/smb_client.c', 'apps/files/clipboard.c', 'apps/files/registry_transport.c',
          'apps/desktop/win32_restart.c',
          'apps/desktop/win32_service.c', 'apps/desktop/win32_syscall.c', 'sdk/libreg/hardware.c',
          'sdk/libreg/registry.c', 'sdk/libreg/storage.c', 'sdk/libreg/transport.c']

PANEL += ['apps/control/certificates.c', *runpy.run_path(str(ROOT/'apps/control/certificate_sources.py'))['CRYPTO']]
# fx-bc-cp provider.c links the integrated nw2 share store (apps/netshare).
PANEL += [f'apps/netshare/{n}.c' for n in ('config', 'secrets', 'auth')]
PANEL += ['third_party/bearssl/src/symcipher/des_ct_cbcenc.c']  # des_ct/des_support come with CRYPTO
# fx-pointprint c26/c27: main.c's Change Other Passwords runs the NetWare client (apps/desktop/build_desktop.py adds the same units to the control image; BearSSL's integer core is in CRYPTO).
PANEL += [f'apps/libprint/{n}.c' for n in ('nwcred', 'netprint_netware', 'netprint_order', 'pointprint_ncp', 'pointprint_ncp_ipx', 'pointprint_ncp_login', 'pointprint_ncp_sign',
                                          'pointprint_ipx_sock', 'netprint_nds', 'pointprint_nds_conn', 'pointprint_nds_login', 'pointprint_nds_auth')]
PANEL += ['apps/libprint/pointprint_nds.c']
PANEL = list(dict.fromkeys(PANEL))
INCLUDE += ["-I"+str(ROOT/"third_party/bearssl/inc"),"-I"+str(ROOT/"third_party/bearssl/src")]


def _module(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    value = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(value)
    return value


class ControlPanelAccountsTests(unittest.TestCase):
    program = None

    @classmethod
    def setUpClass(cls):
        OUT.mkdir(parents=True, exist_ok=True)
        cls.env = dict(os.environ, TMPDIR=str(OUT))
        objects = []
        for source in [f'apps/accounts/{n}.c' for n in ACCOUNT] + list(USER):
            obj = OUT / (source.replace('/', '_') + '.o')
            subprocess.run(['clang', *WARN, '-D_POSIX_C_SOURCE=200809L', *SANITIZE, *INCLUDE, '-c', str(ROOT / source),
                            '-o', str(obj)], check=True, env=cls.env)
            objects.append(str(obj))
        icons = _module('control_panel_icons', ROOT / 'tests/host/desktop/icon_assets.py')
        ft = _module('control_panel_ft', ROOT / 'sdk/freetype/build.py')
        library = ft.host()
        font_includes = ft.includes()  # validate the pinned source once per build
        include = OUT / 'include'
        include.mkdir(exist_ok=True)
        ciuki = include / 'ciuki'
        if ciuki.is_symlink():
            ciuki.unlink()
        ciuki.mkdir(exist_ok=True)
        for header in (ROOT / 'sdk/sysroot-overlay/include/ciuki').iterdir():
            if header.name != 'runtime.h' and not (ciuki / header.name).exists():
                (ciuki / header.name).symlink_to(header, target_is_directory=header.is_dir())
        # Native glue needs the syscall declaration, not newlib's i386 TLS.
        (ciuki / 'runtime.h').write_text(
            '#include <stdint.h>\n'
            'uint32_t ciuki_syscall(uint32_t,uint32_t,uint32_t,uint32_t,uint32_t,uint32_t,uint32_t);\n')
        for source in PANEL:
            obj = OUT / (source.replace('/', '_') + '.o')
            # fx-uipolish: vfs.c's host branch calls realpath (fx-isofollow, 418b7d720), which glibc declares only
            # under _DEFAULT_SOURCE; the file defines it, but replay_base.h, force-included first, has already
            # read <stdlib.h> with POSIX only. The suite failed to build since 418b7d720.
            feature = ['-D_DEFAULT_SOURCE'] if source == 'apps/files/vfs.c' else []
            subprocess.run(['clang', *WARN, '-D_POSIX_C_SOURCE=200809L', *feature, *SANITIZE,
                            '-include', str(ROOT / 'tests/host/desktop/replay_base.h'),
                            f'-DDOSBOX_SETTINGS_DIR="{OUT / "settings"}"', *icons.defines(),
                            '-I', str(include), '-I', str(ROOT / 'src/kernel/include'), *CONTROL_INCLUDES,
                            '-idirafter', str(ROOT / 'sdk/sysroot-overlay/include'), *font_includes,
                            '-I'+str(ROOT/'third_party/bearssl/inc'),'-I'+str(ROOT/'third_party/bearssl/src'),
                            '-c', str(ROOT / source), '-o', str(obj)], check=True, env=cls.env)
            objects.append(str(obj))
        cls.program = OUT / 'control_panel_accounts'
        subprocess.run(['clang', *WARN, '-DCIUKI_H12_ACCOUNTS', '-DCIUKI_CONTROL_PANEL', '-Wl,--gc-sections', *SANITIZE,
                        *INCLUDE, str(ROOT / 'tests/host/security/logon_service_test.c'),
                        str(ROOT / 'tests/host/security/secure_input_queue.c'),
                        str(ROOT / 'tests/host/proc/signal_legacy.c'), str(ROOT / 'src/kernel/lib/sha256.c'),
                        str(ROOT / 'src/kernel/lib/tzrule.c'), str(ROOT / 'src/kernel/lib/fmt.c'),
                        str(ROOT / 'src/kernel/probes/selector.c'), *objects, str(library), '-pthread', '-lm',
                        '-o', str(cls.program)], check=True, env=cls.env)
        names = [line.split()[-1] for line in
                 subprocess.check_output(['nm', '-g', '--defined-only', str(cls.program)], text=True).splitlines()
                 if line.split()]
        assert len(names) == len(set(names)), 'duplicate exported symbol'

    def test_user_accounts_page_adopts_service_results(self):
        result = subprocess.run([str(self.program), 'control-panel'], capture_output=True, text=True, env=self.env,
                                timeout=900)
        print(result.stdout, end='')
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn('H10 logon service control-panel: PASS', result.stdout)
        for marker in ('H12 Control Panel administrator:', 'H12 Control Panel Standard user:', 'H12 Control Panel Guest:'):
            self.assertIn(marker, result.stdout)

    def test_simple_passwords_through_the_page(self):   # fx-accounts2
        result = subprocess.run([str(self.program), 'control-panel-accounts2'], capture_output=True, text=True,
                                env=self.env, timeout=900)
        print(result.stdout, end='')
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn('H10 logon service control-panel-accounts2: PASS', result.stdout)
        for marker in ('H12 Control Panel fx-accounts2 administrator:', 'H12 Control Panel fx-accounts2 Standard user:'):
            self.assertIn(marker, result.stdout)

    def test_remove_password_needs_a_password(self):   # fx-uipolish item 1
        result = subprocess.run([str(self.program), 'control-panel-nopassword'], capture_output=True, text=True,
                                env=self.env, timeout=900)
        print(result.stdout, end='')
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn('H12 Control Panel fx-uipolish no password:', result.stdout)
        self.assertIn('H10 logon service control-panel-nopassword: PASS', result.stdout)

    def test_safe_mode_administrator_turn_off_unavailable(self):   # fx-uipolish item 3
        result = subprocess.run([str(self.program), 'control-panel-safe'], capture_output=True, text=True,
                                env=self.env, timeout=900)
        print(result.stdout, end='')
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn('H12 Control Panel fx-uipolish Safe Mode:', result.stdout)
        self.assertIn('H10 logon service control-panel-safe: PASS', result.stdout)

    def test_first_password_completion_reaches_logon(self):
        for case in ('close', 'selection', 'other', 'modal', 'capture', 'queue', 'accept'):
            with self.subTest(case=case):
                result = subprocess.run([str(self.program), 'control-panel-' + case], capture_output=True,
                                        text=True, env=self.env, timeout=900)
                print(result.stdout, end='')
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                self.assertIn('real desktop notification and LOGON state PASS', result.stdout)

    # fx-secfix: the sec-users Control Panel steps replayed key by key on the
    # production page (scenario_control_keys). The image failed su-04/09/11/
    # 12/13/14 with "[control] accounts action=password result=-33": the
    # suite still typed Tab past the Current password box that fx-accounts2
    # (474aee39b) removed for an account without a password.
    SUITE = ROOT / 'tests/suites/sec-users.json'
    RECORD = re.compile(r'^\s*(\[(?:accounts|control)\] .*)$')

    def steps(self, case, first, last):
        steps = next(c for c in json.loads(self.SUITE.read_text())['cases'] if c['id'] == case)['steps']
        names = [s.get('name') for s in steps]
        return copy.deepcopy(steps[names.index(first):names.index(last) + 1])

    def replay(self, steps):
        """Runs the steps' chords; returns (waits, records, stdout)."""
        lines, waits = [], []
        for step in steps:
            lines.append('# ' + step['name'])
            for action in step.get('actions') or []:
                if 'keys' in action:
                    specs = action['keys'] if isinstance(action['keys'], list) else [action['keys']]
                    chords = [acceptance.chord(spec) for spec in specs]
                elif 'text' in action:
                    chords = acceptance.text_chords(action['text'])
                else:   # su-13's power cut after the request: the page has done its part
                    self.assertTrue(set(action) <= {'sleep', 'power_cut'}, action)
                    continue
                lines += [' '.join('%x' % dos_keys.SET1[key] for key in chord) for chord in chords]
            wait = step.get('wait')
            for pattern in ([wait] if isinstance(wait, str) else wait or []):
                prefix = '^\\[user \\d+\\] '
                self.assertTrue(pattern.startswith(prefix + '\\[accounts\\] ') or pattern.startswith(prefix + '\\[control\\] '),
                                'replayed steps wait only for page/service records: ' + pattern)
                waits.append(re.compile('^' + pattern[len(prefix):]))
        result = subprocess.run([str(self.program), 'control-panel-keys'], input='\n'.join(lines) + '\n',
                                stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, env=self.env, timeout=900)
        output = result.stdout
        self.assertEqual(result.returncode, 0, output[-8000:])
        self.assertIn('H12 Control Panel keys: ', output)
        records = [m[1] for m in map(self.RECORD.match, output.splitlines()) if m]
        return waits, records, output

    def in_order(self, waits, records):
        """The first wait not met in order (the runner reads the serial log forward), or None."""
        at = 0
        for wait in waits:
            hit = next((i for i in range(at, len(records)) if wait.match(records[i])), None)
            if hit is None:
                return wait.pattern
            at = hit + 1
        return None

    # Every sec-users case that drives User Accounts: its page steps, from the
    # first key after the window is focused to the last before Alt+F4 (su-13
    # cuts the power during newbob).
    PAGE_STEPS = {'su-04-roles': ('cp1-pw', 'guest-on-done'), 'su-09-lock': ('cp1-pw', 'cp1-pw-done'),
                  'su-11-logoff': ('cp1-pw', 'newbob-done'), 'su-12-recovery': ('cp1-pw', 'admin-pw-done'),
                  'su-13-crash': ('cp1-pw', 'newbob'), 'su-14-shutdown': ('cp1-pw', 'newbob-done'),
                  'su-r2-gate': ('cp1-pw', 'cp1-pw-done')}

    def test_sec_users_control_panel_keys(self):
        users = {c['id'] for c in json.loads(self.SUITE.read_text())['cases']
                 if any(a.get('text') == 'control --panel=users' for st in c['steps'] for a in st.get('actions') or [])}
        self.assertEqual(users, set(self.PAGE_STEPS), 'a sec-users case opens User Accounts without a replay')
        for case, (first, last) in sorted(self.PAGE_STEPS.items()):
            with self.subTest(case=case):
                waits, records, output = self.replay(self.steps(case, first, last))
                if case == 'su-13-crash':   # no wait before the cut: the create request itself
                    waits.append(re.compile(r'^\[accounts\] manage op=create caller=1000 target=1001 type=standard result=0$'))
                missing = self.in_order(waits, records)
                self.assertIsNone(missing, '\n'.join(records) + '\n' + output[-4000:])
                self.assertFalse([r for r in records if re.search(r' result=-\d+', r)], '\n'.join(records))

    def test_stale_sec_users_keys_reproduce_the_image_failure(self):
        """The keys before fx-secfix: Tab after New gives the image's EDOM (-33)."""
        steps = self.steps('su-04-roles', 'cp1-pw', 'cp1-pw-done')
        actions = steps[0]['actions']
        self.assertEqual([a.get('text') for a in actions[2:5]], ['Ciuki-pass-2026', None, 'Ciuki-pass-2026'])
        actions.insert(3, {'keys': 'tab', 'pause': 0.4})   # the removed Current-password Tab
        waits, records, output = self.replay(steps)
        self.assertIn('[control] accounts action=password result=-33', '\n'.join(records), output[-4000:])
        self.assertIsNotNone(self.in_order(waits, records))


if __name__ == '__main__':
    unittest.main()
