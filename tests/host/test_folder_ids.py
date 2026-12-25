"""fx-folderids: the kernel names its machine folders by folder ID.

* FOLDER_ID_* in src/kernel/include/ciuki/folder_path.h are the IDs of
  config/native-layout-folders.json, and the folder table the helper reads
  (src/shared/native_machine_locations.inc) spells each of them as the JSON
  says (native) and as the compatibility folder (layout 0).
* The helper itself, on a native and a layout-0 volume (folderids_test.c runs
  once for each layout through folder_fixture.h).
* No kernel source names a machine folder by a literal path, except the files
  RETAINED below, each with the reason (loader pins, layout machinery, OWNER,
  persisted identities, guest-visible spellings, test probes). A new literal in
  another file, or a retained file that no longer has one, fails here.
* Round 2, user mode: the twin helper sdk/private/machine_folders.h (constants
  against the JSON, machine_folders_test.c on layout-0, profile-less and native
  sessions), and every user program or SDK file that spells the SETTINGS or LOGS
  folder in a string literal is listed in USER, either with the files that apply
  the helper at its I/O sites or with the reason the literal stays.
SPDX-License-Identifier: GPL-2.0-only
"""
from pathlib import Path
import json
import re
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
KERNEL = ROOT / 'src/kernel'

# Prefix (or exact path) -> why a literal machine path stays there.
RETAINED = {
    'src/kernel/fs/native_': 'the layout machinery: the view table, the plan, the policy and the executor ARE the '
                             'spelling pairs (generated from config/native-layout-folders.json)',
    'src/kernel/fs/owner_': 'OWNER: the sealed identity store is read and relocated before and across the layout '
                            'bind; its roots name both physical spellings by explicit layout (owner_layout_roots, '
                            'owner_relocate) or are the live store spelling its tests read from the source text',
    'src/kernel/fs/security_policy.c': 'the legacy policy table keyed by the compatibility spellings (the native '
                                       'table is generated, native_policy.inc)',
    'src/kernel/fs/update': 'update packages: manifest paths are image-relative identities (SFC.LST style) and the '
                            'Update/Rollback folders are the pinned bootstrap anchors the loader reads',
    'src/kernel/fs/resize_records.c': 'FAT-level (fatview) physical lookups of the pinned anchors and the DOS base',
    'src/kernel/fs/component_journal.h': 'the Windows Setup journal location is shared with the read-only Control '
                                         'Panel reader (apps/control/component_state_io.h)',
    'src/kernel/fs/sysvc.h': 'BOOT.CFG and HWPROF.CFG are the loader\'s pinned inputs; the user log folder is '
                             'profile-relative',
    'src/kernel/fs/sysvc_jobs.c': 'DOSBOOT.CFG is a pinned anchor file',
    'src/kernel/core/system_settings.c': 'HWPROF.CFG is a pinned loader input',
    'src/kernel/core/kmod_request.c': 'fx-kmod KM10.2: the driver control request persists Disable and driver '
                                      'overrides in HWPROF.CFG, the pinned loader input call 99 writes (the '
                                      'spelling of fs/sysvc.h SYSVC_HWPROFILES)',
    'src/kernel/include/ciuki/system_settings.h': 'SYSTEM_HW_PATH (a pinned loader input) and SYSTEM_PERF_PATH are '
                                                  'the Control Panel\'s layout-0 literals; it spells the latter '
                                                  'with sdk/private/machine_folders.h at its I/O sites (round 2)',
    'src/kernel/include/ciuki/update.h': 'update package and pinned-anchor spellings (see fs/update)',
    'src/kernel/include/ciuki/update_feed.h': 'fx-updatedist: the download cache and the accepted feeds live in the '
                                              'Update folder, a pinned bootstrap anchor (see fs/update)',
    'src/kernel/include/ciuki/win32.h': 'the guest-visible dosagent image path (a Win32 command line)',
    'src/kernel/ndis/package.h': 'the input-path grammar of a driver image handed to the NDIS loader',
    # fx-ndis (final-round merge): NT object-manager registry key names, not folders. A miniport's
    # NdisOpenProtocolConfiguration/IoOpenDeviceRegistryKey/ZwOpenKey path is
    # \Registry\Machine\System\CurrentControlSet\Services\<name> (Microsoft "Registry Key Object
    # Routines"; the HKLM\SYSTEM hive root), which the folder regex matches by its "\System\" segment.
    'src/kernel/ndis/binding.c': 'NT registry key names: a protocol\'s ...\\Services\\<protocol>\\Parameters\\Adapters\\<key>',
    'src/kernel/ndis/bus.c': 'NT registry key names: the \\Registry\\Machine\\System\\CurrentControlSet\\Services\\ '
                             'prefix of a bus driver\'s service key',
    'src/kernel/ndis/installed.c': 'NT registry key names: an installed driver\'s and its service\'s '
                                   '\\Registry\\Machine\\System\\CurrentControlSet\\Services\\<name> key',
    'src/kernel/ndis/nt_services.c': 'NT registry key names: the upper-case services root a driver\'s ZwOpenKey is '
                                     'compared with (object names are case-insensitive)',
    'src/kernel/proc/security.c': 'role images are compared with the spawn path as given',
    'src/kernel/proc/resize_program.c': 'the sealed resize helper is located through raw FAT before the layout '
                                      'namespace binds, probing both physical spellings; its mounted lookup '
                                      'uses the existing compatibility view (also classified retain)',
    'src/kernel/proc/supervisor.c': 'a Lua test-suite path of the supervisor self-test',
    'src/kernel/proc/syscalls_sysvc.c': 'a comment naming an SFC list path',
    'src/kernel/proc/win32/': 'Win32 compatibility: guest-visible spellings, builtin image keys and lexical guards',
    'src/kernel/probes/': 'kernel self-test probes: their expected paths are the QEMU runner contract',
    'src/kernel/drivers/video/s3savage/capture.h': 'fx-u13savage explicitly pins the opt-in CQ3F diagnostic '
                                                 'capture to C:/CiukiOS/Logs for the host replay contract; '
                                                 'this is not a general machine-folder consumer',
    'src/kernel/vm/dos': 'DOS VM: /System/DOS is the pinned physical anchor (UNIFIED.IMG, SAVES, BASES) and the '
                         'base path is a persisted identity string',
}
LITERAL = re.compile(r'"[^"\n]*(?:[A-Za-z]:)?[/\\]{1,2}(?:system|ciukios)(?:[/\\]|")', re.I)


def literal_files():
    found = {}
    for f in sorted(KERNEL.rglob('*')):
        if f.suffix not in ('.c', '.h', '.inc'):
            continue
        count = 0
        for line in f.read_text(errors='replace').splitlines():
            code = line.split('//')[0]
            if LITERAL.search(code) and not code.strip().startswith(('*', '/*')):
                count += 1
        if count:
            found[f.relative_to(ROOT).as_posix()] = count
    return found


# fx-folderids round 2: user-mode files with a /System/Settings or /System/Logs
# literal. ('helper', [files]): the named files (the literal's I/O sites) call
# the helper; ('retain', reason): why the literal stays.
PROFILE_LESS = ('retain', 'profile-less branch: no committed profile root, so never a native session '
                '(fx-layout R3-5); the compatibility spelling is what the helper returns there, and the layout '
                'view resolves it')
HELPER_CALL = re.compile(r'\b(?:ciuki_settings_path|ciuki_logs_path|ciuki_machine_path|ciuki_settings_respell|'
                         r'ciuki_machine_respell|ciuki_machine_folder|dosbox_settings_spell|dosbox_settings_dir)\s*\(')
USER = {
    'apps/accessories/logview_model.c': ('retain', 'host fixture: <root>/system/logs below a test root; the target '
                                                   'build reads the logs through call 99 by leaf'),
    'apps/accounts/firstboot_posix.c': ('retain', 'the ACCOUNT image (SYSTEM, no profile) reads the G32 migration '
                                                  'evidence by its legacy name'),
    'apps/areatest/model.h': ('helper', ['apps/desktop/areatest_desk.c', 'apps/sshd/shell/areatest.c',
                                         'apps/areatest/areatest_main.c']),
    'apps/control/accel_retry.h': ('helper', ['apps/control/accel_retry.h']),
    'apps/control/control.h': ('helper', ['apps/control/main.c']),
    'apps/control/internet_options.h': ('helper', ['apps/control/internet_storage.h']),
    'apps/control/main.c': ('helper', ['apps/netshare/config.c', 'apps/control/main.c']),
    'apps/control/programs.c': ('helper', ['apps/control/programs.c']),
    'apps/control/rating_service.h': ('retain', 'PICS service files: persisted identity strings in internet.cfg, '
                                                'validated by prefix (pics_service_path_valid)'),
    'apps/control/rating_storage.h': ('retain', 'PICS service files: persisted identity strings (see rating_service.h)'),
    'apps/desktop/areatest_desk.c': ('helper', ['apps/desktop/areatest_desk.c']),
    'apps/desktop/desktop.c': ('helper', ['apps/desktop/desktop.c']),
    'apps/desktop/customize_io.h': ('helper', ['apps/desktop/customize_io.h', 'apps/desktop/customize_runtime.inc']),
    'apps/desktop/display_default.h': ('helper', ['apps/desktop/settings_io.c', 'apps/desktop/desktop.c']),
    'apps/desktop/firstboot_native.c': ('retain', 'paths below an explicit volume root (FB_ROOT), whose layout is that '
                                                  'volume\'s, not the session\'s'),
    'apps/desktop/folder.c': ('retain', 'a placeholder string of the clipboard job, never opened'),
    'apps/desktop/logon_session.c': PROFILE_LESS,
    'apps/desktop/personal_dir.h': ('helper', ['apps/desktop/personal_dir.h']),
    'apps/desktop/power_policy.h': ('helper', ['apps/desktop/settings_io.c', 'apps/terminal/admin_system_native.c']),
    'apps/desktop/profile.h': PROFILE_LESS,
    'apps/desktop/protocol.h': PROFILE_LESS,
    'apps/desktop/settings.h': ('helper', ['apps/desktop/settings_io.c', 'apps/control/main.c']),
    'apps/desktop/soundfont.c': PROFILE_LESS,
    'apps/desktop/sounds.h': ('helper', ['apps/desktop/sound_storage.c']),
    'apps/desktop/theme.h': ('helper', ['apps/desktop/theme.c']),
    'apps/desktop/users.c': PROFILE_LESS,
    'apps/desktop/users_io.c': ('retain', 'paths below an explicit volume root (the accounts store of a mounted '
                                          'volume), whose layout is that volume\'s'),
    'apps/desktop/win32_native.c': PROFILE_LESS,
    'apps/dosbox/settings.h': ('helper', ['apps/dosbox/settings.h', 'apps/dosbox/program.h',
                                          'apps/dosbox/clipboard_settings.h', 'apps/dosbox/dosmode_settings.h']),
    'apps/files/maintenance_settings.inc': PROFILE_LESS,
    'apps/files/navigation.inc': PROFILE_LESS,
    'apps/files/network_objects.inc': ('helper', ['apps/files/network_objects.inc']),
    # fx-testerlogs: Collect logs reads the machine LOGS folder through ciuki_logs_path (file_path, list_files).
    'apps/hwreport/collect.c': ('helper', ['apps/hwreport/collect.c']),
    'apps/hwreport/native.c': ('helper', ['apps/hwreport/native.c']),
    'apps/libdeskui/widgets.c': ('retain', 'the default clipboard of a profile-less process; a session sets its '
                                           'own path (du_clipboard_path)'),
    'apps/logon/ui_main.c': ('retain', 'the logon screen runs before any session (profile-less)'),
    'apps/netshare/share.h': ('helper', ['apps/netshare/config.c', 'apps/accessories/dcc_main.c']),
    'apps/setup/setup.c': ('retain', 'Setup runs without a profile'),
    'apps/sshd/port/ciuki_auth.c': ('helper', ['apps/sshd/port/ciuki_auth.c']),
    'apps/sshd/port/ciuki_compat.c': ('helper', ['apps/sshd/port/ciuki_compat.c']),
    'apps/sshd/port/ciuki_log.c': ('helper', ['apps/sshd/port/ciuki_log.c']),
    'apps/sshd/port/localoptions.h': ('retain', 'Dropbear\'s compile-time pidfile of the SYSTEM daemon (profile-less)'),
    'apps/sshd/shell/paths.c': ('retain', 'the protected-path list is matched in the compatibility namespace; a '
                                          'native spelling is folded to it first (native_views)'),
    'apps/sysrecovery/recovery.h': ('retain', 'offline recovery below a mounted volume root, which has no session layout'),
    'apps/sysrecovery/regcheck.c': ('retain', 'offline registry check below a mounted volume root'),
    'apps/systools/systools.h': ('helper', ['apps/desktop/personal_adopt.h']),
    # fx-uismall: DISPLAY3D/WATCHDOG usage text shows the settings file through ciuki_machine_folder.
    'apps/terminal/admin.c': ('helper', ['apps/terminal/admin.c']),
    'apps/terminal/admin_system_native.c': ('helper', ['apps/terminal/admin_system_native.c']),
    # fx-updatedist: update.cfg through ciuki_settings_path at its read site.
    'apps/update/ota_native.c': ('helper', ['apps/update/ota_native.c']),
    'apps/update/update_main.c': ('helper', ['apps/update/update_main.c']),
    'apps/wordpad/app.h': PROFILE_LESS,
    'sdk/libciuki/names.c': ('helper', ['sdk/libciuki/names.c']),
    'sdk/libciuki/netdb.c': ('helper', ['sdk/libciuki/netdb.c']),
    'sdk/libciuki/regional_model.h': ('helper', ['sdk/libciuki/regional_file.h']),
    # fx-updatedist round 3: the machine trust store through ciuki_settings_path (ciuki_trust_machine_path).
    'sdk/netsurf/port/trust_store.h': ('helper', ['sdk/netsurf/port/trust_store.h']),
    'sdk/netsurf/port/chrome.c': ('retain', 'an older kernel\'s fallback of a profile-less browser; the user log goes '
                                            'through call 99 or the profile'),
    'sdk/sysroot-overlay/include/ciuki/intl.h': ('helper', ['sdk/libciuki/intl_runtime.h']),
    'sdk/tests/libc_host.c': ('retain', 'host test of the libc'),
    'sdk/win32/': ('retain', 'Win32 subsystem modules: their environment is the Win32 process block, not the '
                             'POSIX USERPROFILE; the layout view resolves the spelling (open item)'),
}
USER_LITERAL = re.compile(r'^(?:[A-Za-z]:)?/system/(?:settings|logs)(?:/|$)', re.I)


def c_strings(text):
    """String literals of a C source, comments skipped."""
    out, i, n = [], 0, len(text)
    while i < n:
        if text.startswith('//', i):
            j = text.find('\n', i)
            i = n if j < 0 else j
        elif text.startswith('/*', i):
            j = text.find('*/', i + 2)
            i = n if j < 0 else j + 2
        elif text[i] in '"\'':
            quote, j, buf = text[i], i + 1, []
            while j < n and text[j] != quote:
                buf.append(text[j:j + 2] if text[j] == '\\' else text[j])
                j += 2 if text[j] == '\\' else 1
            if quote == '"':
                out.append(''.join(buf))
            i = j + 1
        else:
            i += 1
    return out


def user_literal_files():
    found = set()
    for base in ('apps', 'sdk'):
        for f in sorted((ROOT / base).rglob('*')):
            if f.suffix in ('.c', '.h', '.inc') and f.is_file() and \
                    any(USER_LITERAL.match(s) for s in c_strings(f.read_text(errors='replace'))):
                found.add(f.relative_to(ROOT).as_posix())
    return found


class FolderIdTests(unittest.TestCase):
    def test_constants_match_the_folder_table(self):
        header = (KERNEL / 'include/ciuki/folder_path.h').read_text()
        folders = {f['key']: f for f in json.loads((ROOT / 'config/native-layout-folders.json').read_text())['folders']}
        locations = {int(m[1]): (m[2], m[3]) for m in re.finditer(
            r'\{(\d+),"([^"]+)","([^"]+)"\}', (ROOT / 'src/shared/native_machine_locations.inc').read_text())}
        defined = re.findall(r'#define FOLDER_ID_(\w+) (\d+)u', header)
        self.assertGreaterEqual(len(defined), 16)
        for key, value in defined:
            self.assertIn(key, folders, key)
            self.assertEqual(folders[key]['id'], int(value), key)
            native, legacy = locations[int(value)]
            # The table spells the physical path with the S (/CiukiOS/Shared) and Y (/CiukiOS/System) variables.
            physical = re.sub(r'^Y(?=/|$)', '/CiukiOS/System', re.sub(r'^S(?=/|$)', '/CiukiOS/Shared', folders[key]['path']))
            self.assertEqual(native, physical, key)
            self.assertTrue(legacy.startswith('/'), key)

    def test_helper_on_both_layouts(self):
        folder = ROOT / 'build/host'
        folder.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='folderids-', dir=folder) as temp:
            binary = Path(temp) / 'test'
            subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                            '-fsanitize=address,undefined', '-fno-sanitize-recover=undefined',
                            '-I', str(ROOT / 'src/kernel/include'), str(ROOT / 'tests/host/folderids_test.c'),
                            '-o', str(binary)], check=True)
            out = subprocess.run([str(binary)], check=True, capture_output=True, text=True).stdout
            self.assertIn('(native layout)', out)
            self.assertIn('(layout-0 volume)', out)

    def test_no_unlisted_machine_path_literals(self):
        found = literal_files()
        unlisted = sorted(p for p in found if not any(p.startswith(r) for r in RETAINED))
        self.assertEqual(unlisted, [], 'a machine path literal outside the retained files: use ciuki/folder_path.h '
                                       '(folder_path, system_settings_path) or add the file to RETAINED with its reason')
        for prefix in RETAINED:
            self.assertTrue(any(p.startswith(prefix) for p in found), 'stale retained entry: ' + prefix)

    def test_user_helper_constants(self):
        header = (ROOT / 'sdk/private/machine_folders.h').read_text()
        folders = {f['key']: f['id'] for f in json.loads((ROOT / 'config/native-layout-folders.json').read_text())['folders']}
        defined = re.findall(r'#define CIUKI_FOLDER_(\w+) (\d+)u', header)
        self.assertGreaterEqual(len(defined), 4)
        for key, value in defined:
            self.assertEqual(folders[key], int(value), key)

    def test_user_helper_on_both_layouts(self):
        folder = ROOT / 'build/host'
        folder.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='machinefolders-', dir=folder) as temp:
            binary = Path(temp) / 'test'
            subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                            '-fsanitize=address,undefined', '-fno-sanitize-recover=undefined',
                            str(ROOT / 'tests/host/machine_folders_test.c'), '-o', str(binary)], check=True)
            out = subprocess.run([str(binary)], check=True, capture_output=True, text=True).stdout
            self.assertIn('PASS machine folders (user mode)', out)

    def test_user_literals_listed(self):
        found = user_literal_files()
        def entry(path):
            return next((USER[k] for k in sorted(USER, key=len, reverse=True) if path == k or (k.endswith('/') and path.startswith(k))), None)
        unlisted = sorted(p for p in found if entry(p) is None)
        self.assertEqual(unlisted, [], 'a SETTINGS/LOGS literal in user mode: spell it with sdk/private/machine_folders.h '
                                       'at its I/O site, or add the file to USER with its reason')
        for key, (kind, value) in USER.items():
            self.assertTrue(any(p == key or (key.endswith('/') and p.startswith(key)) for p in found), 'stale USER entry: ' + key)
            if kind == 'helper':
                for name in value:
                    self.assertRegex((ROOT / name).read_text(), HELPER_CALL, name + ' (I/O site of ' + key + ')')
            else:
                self.assertEqual(kind, 'retain', key)


if __name__ == '__main__':
    unittest.main()
