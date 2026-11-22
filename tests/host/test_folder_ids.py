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
    'src/kernel/include/ciuki/system_settings.h': 'SYSTEM_HW_PATH/SYSTEM_PERF_PATH are the Control Panel\'s '
                                                  '(user-mode) spellings of the shared header',
    'src/kernel/include/ciuki/update.h': 'update package and pinned-anchor spellings (see fs/update)',
    'src/kernel/include/ciuki/win32.h': 'the guest-visible dosagent image path (a Win32 command line)',
    'src/kernel/ndis/package.h': 'the input-path grammar of a driver image handed to the NDIS loader',
    'src/kernel/proc/security.c': 'role images are compared with the spawn path as given',
    'src/kernel/proc/supervisor.c': 'a Lua test-suite path of the supervisor self-test',
    'src/kernel/proc/syscalls_sysvc.c': 'a comment naming an SFC list path',
    'src/kernel/proc/win32/': 'Win32 compatibility: guest-visible spellings, builtin image keys and lexical guards',
    'src/kernel/probes/': 'kernel self-test probes: their expected paths are the QEMU runner contract',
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


if __name__ == '__main__':
    unittest.main()
