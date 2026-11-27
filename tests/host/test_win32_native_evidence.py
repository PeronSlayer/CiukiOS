"""fx-harnessw32: identical logical installer evidence on both layouts.

Authored fixture trees expose the FatVolume walk/content interface. Byte
reads require the original physical record, so logical lookup mistakes fail.
No image build, guest process, payload or runner lock is needed.
"""
import copy
import json
from pathlib import Path
import struct
import sys
import unittest
import zlib

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'scripts/test'))
import acceptance
import native_paths
import win32_inventory as inventory

MARKER = (b'CIUKI-NATIVE-LAYOUT 1\n'
          b'view\t/Documents/Music\t/CiukiOS/Shared/Music\nend\n')
KEY = r'HKLM\Software\Microsoft\Windows\CurrentVersion\Uninstall\Fixture'
PROFILE = r'C:\WINDOWS\Profiles\U000003E8'
GAME = r'C:\Program Files\Fixture'
EXE = GAME + r'\game.exe'
COMMON = r'C:\WINDOWS\Start Menu\Programs\Fixture.lnk'
PERSONAL = PROFILE + r'\Start Menu\Programs\Fixture.lnk'
TEMP = r'C:\WINDOWS\TEMP\setup.tmp'
INI = r'C:\WINDOWS\WIN.INI'
OLD = r'C:\WINDOWS\OLD.TXT'
SYSTEM = r'C:\SYSTEM\Win32\provider.dll'
LOG = r'C:\SYSTEM\LOGS\BOOT.LOG'
REGISTRY = r'C:\SYSTEM\SECURITY\REGISTRY\MACHINE\PROGRAMS.REG'
ABSENT = [r'^C:\\Program Files\\Fixture(?:\\|$)',
          r'^C:\\WINDOWS\\(?:Profiles\\U000003E8\\)?Start Menu\\Programs\\Fixture\.lnk$',
          r'^C:\\Documents\\Music\\fixture\.mid$']


def hive(sequence, installed=False):
    body = '[HKLM]\n' + ('[' + KEY.replace('\\', '\\x5c') + ']\n' if installed else '')
    data = body.encode('ascii')
    header = bytearray(40)
    header[:4] = b'CRG1'
    struct.pack_into('<6I', header, 4, 1, 0, sequence, 0, len(data), zlib.crc32(data))
    struct.pack_into('<2I', header, 28, zlib.crc32(header[:28]), inventory.CRG_COMMITTED)
    return bytes(header) + data


def link(target=EXE):
    fields = [b'Fixture', target.encode('ascii'), b'', b'', b'']
    return b'CIUKLNK3' + struct.pack('<8I', 1, 0, *map(len, fields), 0) + b''.join(fields)


class TreeVolume:
    def __init__(self, layout, tree):
        self.files, self.bytes = {}, {}
        mapping = native_paths.Layout(layout, native_paths.parse_marker(MARKER))
        for logical, data in tree.items():
            physical = native_paths.dos_physical(mapping, logical)
            self.files[physical.upper()] = {
                'path': physical, 'directory': data is None,
                'size': len(data) if data is not None else 0,
                'stamp': zlib.crc32(data) if data is not None else 0, 'first': 3,
            }
            self.bytes[physical] = data
        if layout:
            path = r'C:\System\Update\NATIVE.LAY'
            self.files[path.upper()] = {'path': path, 'directory': False, 'size': len(MARKER),
                                        'stamp': 0, 'first': 2}
            self.bytes[path] = MARKER

    def walk(self):
        return self.files

    def content(self, record):
        return self.bytes[record['path']]


def trees():
    base = {INI: b'[windows]\n', OLD: b'old', SYSTEM: b'old provider',
            LOG: b'old log', r'C:\WINDOWS\CIUKIRST.LOG': b'old restart',
            r'C:\WINDOWS\SYSTEM.CRG.0': hive(1),
            REGISTRY: b'; ciuki-registry generation=1\n[Programs]\n'}
    after = dict(base)
    after.pop(OLD)
    after.pop(r'C:\WINDOWS\CIUKIRST.LOG')
    after.update({GAME: None, EXE: b'MZ synthetic installer output', COMMON: link(), PERSONAL: link(),
                  r'C:\WINDOWS\Desktop\Foreign.lnk': b'foreign link',
                  TEMP: b'temporary installer output', SYSTEM: b'new provider',
                  INI: b'[windows]\nload=game\n', LOG: b'new log',
                  r'C:\WINDOWS\SYSTEM.CRG.1': hive(2, True),
                  r'C:\WINDOWS\USER.CRG.0': b'invalid hive',
                  r'C:\SYSTEM\BOOTLOG.TXT': b'boot', r'C:\PAGEFILE.SYS': b'page',
                  r'C:\Documents\Music\fixture.mid': b'music',
                  GAME + r'\Data': None})
    return base, after


def fold_paths(value):
    """Only path casing differs between native view sources and FAT names."""
    if isinstance(value, str):
        return value.casefold() if value.upper().startswith('C:\\') else value
    if isinstance(value, dict):
        return {k: fold_paths(v) for k, v in value.items()}
    if isinstance(value, list):
        return [fold_paths(v) for v in value]
    return value


class NativeEvidence(unittest.TestCase):
    def observed(self, layout, before=None, after=None, spec=None):
        b, a = trees()
        return inventory.delta(TreeVolume(layout, b if before is None else before),
                               TreeVolume(layout, a if after is None else after), spec)

    def test_progman_reads_the_installing_users_private_log(self):
        suite = json.loads((ROOT / 'tests/suites/acc-installers.json').read_text())
        spec = next(c['disk'] for c in suite['cases'] if c['id'] == 'acc-installer-progman')
        log = r'C:\CiukiOS\Users\CiukiUser\AppData\Local\Temp\SHELLAUD.LOG'
        shortcut = r'C:\WINDOWS\Start Menu\Programs\Ciuki Audit\Audit Item.lnk'
        uninstall = r'HKLM\Software\Microsoft\Windows\CurrentVersion\Uninstall\CiukiShellAudit'
        facts = b''.join(('progman_' + name + '=1\r\n').encode() for name in
                         ('init', 'connect', 'create', 'additem', 'groups_listed'))
        tree = {log: facts, shortcut: link(r'C:\WINDOWS\TEMP\ONCE.EXE'),
                r'C:\System\Security\Registry\Machine\SYSTEM.CRG.0': crg(0, 1, uninstall)}
        def check(after, wanted=spec):
            delta = inventory.delta(TreeVolume(1, {}), TreeVolume(1, after), acceptance.disk_probe(wanted))
            return acceptance.disk_check(wanted, delta)
        result = check(tree)
        self.assertEqual(result['status'], 'pass', result)
        self.assertTrue(result['absence']['text_absent'][0]['exists'])
        # Reproduce 4390f549: the same bytes exist but the offline machine
        # WINDOWS/TEMP spelling has no session and cannot locate them.
        old = copy.deepcopy(spec)
        old['files'][0]['path'] = old['text_absent'][0]['path'] = r'C:\WINDOWS\TEMP\SHELLAUD.LOG'
        self.assertEqual(check(tree, old)['status'], 'fail')
        for missing in tree:
            absent = dict(tree); del absent[missing]
            self.assertEqual(check(absent)['status'], 'fail', missing)
        wrong_user = dict(tree)
        wrong_user[log.replace('CiukiUser', 'Guest')] = wrong_user.pop(log)
        self.assertEqual(check(wrong_user)['status'], 'fail')
        for name in ('init', 'connect', 'create', 'additem', 'groups_listed'):
            broken = dict(tree)
            broken[log] = facts.replace(('progman_' + name + '=1').encode(),
                                        ('progman_' + name + '=0').encode())
            self.assertEqual(check(broken)['status'], 'fail', name)

    def test_restart_probes_follow_the_initiating_users_session_views(self):
        """fx-instexit, acc-installer-restart b934bd87 (image 97a4e40b): `copied` failed with every file row
        matching. The `text_absent` rows name C:\\WINDOWS\\TEMP\\SHELLAUD.LOG, the spelling shellaudit.exe wrote;
        the probe read it at the machine's compatibility Windows directory (`exists: false`), while the file was
        in CiukiUser's own Temp, where the session's WINDOWS\\TEMP view put it. The `absent` rows over
        C:\\WINDOWS\\TEMP could likewise match no file of that Temp. With the spec's `profile_uid` the probes
        resolve that account's session views, as the `files` rows do."""
        import hashlib
        suite = json.loads((ROOT / 'tests/suites/acc-installers.json').read_text())
        spec = next(c['disk'] for c in suite['cases'] if c['id'] == 'acc-installer-restart')
        self.assertEqual(spec['profile_uid'], 1000)
        self.assertEqual(acceptance.disk_probe(spec)['profile_uid'], 1000)
        temp = r'C:\CiukiOS\Users\CiukiUser\AppData\Local\Temp' + '\\'
        base = r'HKLM\Software\Microsoft\Windows\CurrentVersion' + '\\'
        # The log of run b934bd87, with Windows 98 SE's GetTempPath answer in place of the run's own
        # (temp_length=46, temp=C:\CiukiOS\Users\CiukiUser\AppData\Local\Temp\: the divergence case below).
        facts = (b'version=3221228036\r\ntemp_length=16\r\ntemp=C:\\WINDOWS\\TEMP\\\r\ntemp_exists=1\r\ndrive_c=3\r\n'
                 b'drive_d=5\r\ndrive_q=1\r\nfree_space_ok=1\r\nspc=16\r\nbps=512\r\nfree_clusters=24973\r\n'
                 b'total_clusters=65270\r\nfree_space_no_slash=0\r\nfree_space_no_slash_error=3\r\nfree_space_ex_ok=1\r\n'
                 b'ex_available=204574720\r\nex_total=534695936\r\nex_free=204574720\r\nvolume_ok=1\r\n'
                 b'volume_label=CIUKIOS\r\nvolume_fs=FAT32\r\nvolume_component=255\r\ndelay_move=0\r\n'
                 b'delay_move_error=120\r\nwininit_absent=1\r\ncopy_once=1\r\ncopy_ex=1\r\n')
        tree = {temp + 'SHELLAUD.LOG': facts, temp + 'FINAL.DAT': b'new', temp + 'child.done': b'child completed\r\n',
                temp + 'ONCE.EXE': b'MZ', temp + 'EX.EXE': b'MZ',
                r'C:\WINDOWS\WININIT.BAK': b'[rename]\r\n',
                r'C:\CiukiOS\System\Security\allocations': allocations(1000, 'CiukiUser'),
                r'C:\System\Security\Registry\Machine\SYSTEM.CRG.0':
                    crg(0, 1, base + r'Uninstall\CiukiShellAudit', base + 'SharedDLLs')}
        def check(after, wanted=spec):
            delta = inventory.delta(TreeVolume(1, {}), TreeVolume(1, after), acceptance.disk_probe(wanted))
            return acceptance.disk_check(wanted, delta)
        result = check(tree)
        self.assertEqual(result['status'], 'pass', result)
        self.assertTrue(all(r['exists'] and not r['count'] for r in result['absence']['text_absent']))
        self.assertEqual([r['count'] for r in result['absence']['absent']], [0, 0])
        # Before: the same disk without the account in the probes is the run's verdict (exists false).
        old = {k: v for k, v in acceptance.disk_probe(spec).items() if k != 'profile_uid'}
        before = inventory.probe(TreeVolume(1, tree), TreeVolume(1, tree).walk(), {}, old)
        self.assertEqual({r['exists'] for r in before['text_absent']}, {False})
        # The run's own answer (build 785bdf3ce; since round 2 a session's GetTempPath is the Windows 98
        # value, tests/host/win32/native_session_test.c) is a divergence the case reports with its
        # lines, never a missing file.
        run = dict(tree)
        run[temp + 'SHELLAUD.LOG'] = facts.replace(b'temp_length=16', b'temp_length=46').replace(
            b'temp=C:\\WINDOWS\\TEMP\\', b'temp=C:\\CiukiOS\\Users\\CiukiUser\\AppData\\Local\\Temp\\')
        diverged = check(run)
        self.assertEqual(diverged['status'], 'fail')
        row = diverged['absence']['text_absent'][1]
        self.assertTrue(row['exists'])
        self.assertEqual(sorted(row['present']), ['temp=', 'temp_length='])
        # What the restart had to remove from the user's Temp is seen there now.
        for name in ('OLD.TMP', 'NEW.TMP'):
            leftover = dict(tree); leftover[temp + name] = b'old'
            left = check(leftover)
            self.assertEqual(left['status'], 'fail', name)
            self.assertEqual(left['absence']['absent'][1]['present'],
                             [r'C:\Windows\Profiles\CiukiUser\AppData\Local\Temp' + '\\' + name])
        # Another account's Temp is not this session's WINDOWS\TEMP.
        other = dict(tree)
        other[temp.replace('CiukiUser', 'Guest') + 'SHELLAUD.LOG'] = other.pop(temp + 'SHELLAUD.LOG')
        self.assertEqual(check(other)['status'], 'fail')
        guest = dict(tree); guest[temp.replace('CiukiUser', 'Guest') + 'OLD.TMP'] = b'old'
        self.assertEqual(check(guest)['status'], 'pass')
        # An account without a committed profile is an error of the probe, not a machine-view answer.
        unknown = dict(tree); del unknown[r'C:\CiukiOS\System\Security\allocations']
        missing = check(unknown)
        self.assertEqual(missing['status'], 'fail')
        self.assertEqual(missing.get('error') or missing['absence'].get('error'), 'no committed profile for uid 1000')
        # A spec without profile_uid (acc-installer-progman names the canonical profile spelling) is unchanged.
        progman = next(c['disk'] for c in suite['cases'] if c['id'] == 'acc-installer-progman')
        self.assertNotIn('profile_uid', acceptance.disk_probe(progman))

    def test_install_delta_manifest_registry_and_guest_inventory(self):
        legacy = self.observed(0)
        manifest = inventory.manifest_from_delta(legacy, {'fixture': 'host'})
        guest = [{'kind': 'file', 'path': row['name'], 'size': row['size'], 'sha256': row['sha256']}
                 for row in manifest['entries'] + manifest['changed']]
        guest += [dict(row, kind='link') for row in manifest['links']]
        self.assertTrue(inventory.compare_guest(manifest, guest)['match'])
        for layout in (0, 1):
            with self.subTest(layout=layout):
                observed = self.observed(layout)
                metadata = ('layout', 'path_views', 'profiles')
                self.assertEqual(observed['layout'], layout)
                self.assertEqual(fold_paths({k: v for k, v in observed.items() if k not in metadata}),
                                 fold_paths({k: v for k, v in legacy.items() if k not in metadata}))
                self.assertEqual(observed['excluded'], 6)
                self.assertEqual(observed['system_writes'], 1)
                self.assertEqual([row['path'].casefold() for row in observed['temp']], [TEMP.casefold()])
                self.assertEqual(observed['registry']['added_keys'], [{'key': KEY, 'values': {}}])
                self.assertEqual(len(observed['menu_links']), 2)
                self.assertEqual(len(observed['links']), 3)
                spec = {'files': [{'path': EXE}], 'menu_link_target': 'game.exe'}
                self.assertEqual(acceptance.disk_check(spec, observed)['status'], 'pass')
                self.assertTrue(inventory.compare_install(manifest, observed)['match'])
                calibrated = inventory.manifest_from_delta(observed, {'fixture': 'host'})
                self.assertTrue(inventory.compare_guest(calibrated, guest)['match'])
                self.assertTrue(inventory.compare_residue(inventory.residue_from_delta(legacy), observed)['match'])
                # A missing installer file cannot pass either comparison.
                broken = copy.deepcopy(observed)
                broken['added'] = [r for r in broken['added'] if r['path'].casefold() != EXE.casefold()]
                self.assertFalse(inventory.compare_install(manifest, broken)['match'])
                self.assertEqual(acceptance.disk_check(spec, broken)['status'], 'fail')

    def test_uninstall_absence_and_residue_verdicts(self):
        before, installed = trees()
        spec = {'menu_links': False, 'absent': ABSENT,
                'registry_absent': [r'^HKLM\\Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\Fixture$'],
                'text_absent': [{'path': REGISTRY, 'pattern': r'^\[Programs\\Fixture\]'}]}
        clean = dict(before)
        residue = inventory.residue_from_delta(self.observed(0, before, clean))
        for layout in (0, 1):
            observed = self.observed(layout, before, clean, spec)
            self.assertEqual(acceptance.disk_check(spec, observed)['status'], 'pass')
            self.assertTrue(inventory.compare_residue(residue, observed)['match'])
            # Each class of uninstall residue independently blocks acceptance.
            leftovers = [
                {EXE: installed[EXE]}, {COMMON: installed[COMMON]}, {PERSONAL: installed[PERSONAL]},
                {r'C:\Documents\Music\fixture.mid': b'music'},
                {r'C:\WINDOWS\SYSTEM.CRG.1': hive(2, True)},
                {REGISTRY: before[REGISTRY] + b'[Programs\\Fixture]\n'},
            ]
            for leftover in leftovers:
                with self.subTest(layout=layout, leftover=list(leftover)):
                    observed = self.observed(layout, before, {**clean, **leftover}, spec)
                    self.assertEqual(acceptance.disk_check(spec, observed)['status'], 'fail')
                    if REGISTRY not in leftover:
                        self.assertFalse(inventory.compare_residue(residue, observed)['match'])

    def test_changed_removed_classification_and_unchanged_protection(self):
        before, _ = trees()
        after = dict(before)
        after.pop(SYSTEM)
        after.pop(LOG)
        spec = {'menu_links': False, 'unchanged': [SYSTEM]}
        for layout in (0, 1):
            with self.subTest(layout=layout):
                observed = self.observed(layout, before, after)
                self.assertEqual(observed['excluded'], 1)
                self.assertEqual(observed['system_writes'], 1)
                self.assertEqual(observed['removed'][0]['path'].casefold(), SYSTEM.casefold())
                self.assertEqual(acceptance.disk_check(spec, observed)['status'], 'fail')

    def test_logical_collisions_and_bad_markers_fail_closed(self):
        volume = TreeVolume(1, {EXE: b'installed'})
        # A forbidden legacy physical tree must never hide another record.
        volume.files[EXE.upper()] = {**volume.files[r'C:\PROGRAMS\FIXTURE\GAME.EXE'], 'path': EXE}
        with self.assertRaisesRegex(ValueError, 'colliding logical inventory'):
            inventory.delta(TreeVolume(1, {}), volume)
        volume = TreeVolume(1, {r'C:\WINDOWS': None})
        volume.files[r'C:\WINDOWS'] = {
            **volume.files[r'C:\CIUKIOS\SYSTEM\COMPAT\WINDOWS'], 'path': r'C:\WINDOWS'}
        with self.assertRaisesRegex(ValueError, 'colliding logical inventory'):
            inventory.delta(TreeVolume(1, {}), volume)
        volume = TreeVolume(1, {})
        volume.bytes[r'C:\System\Update\NATIVE.LAY'] = b'bad marker'
        with self.assertRaisesRegex(ValueError, 'unsupported native layout marker'):
            inventory.delta(TreeVolume(1, {}), volume)

    def test_absence_checks_all_valid_aliases_and_reports_canonical_paths(self):
        physical = r'C:\CiukiOS\Shared\Desktop\Fixture.lnk'
        canonical = r'C:\Windows\Desktop\Fixture.lnk'
        spec = {'absent': [r'^C:\\Documents\\Desktop\\Fixture\.lnk$',
                           r'^C:\\Windows\\Desktop\\Fixture\.lnk$',
                           r'^C:\\CiukiOS\\Shared\\Desktop\\Fixture\.lnk$']}
        volume = TreeVolume(1, {canonical: link()})
        result = inventory.delta(TreeVolume(1, {}), volume, spec)
        self.assertEqual(result['links'], [{'path': canonical, 'target': EXE}])
        for row in result['probe']['absent']:
            self.assertEqual(row['count'], 1)
            self.assertEqual(row['present'], [canonical])
        self.assertIn(physical, volume.bytes)  # byte reads retain the physical record

    def test_classification_checks_aliases_even_when_another_name_is_canonical(self):
        before = TreeVolume(1, {LOG: b'old log'})
        after = TreeVolume(1, {LOG: b'new log'})
        for volume in (before, after):
            volume.bytes[r'C:\System\Update\NATIVE.LAY'] = MARKER.replace(
                b'end\n', b'view\t/Evidence Logs\t/CiukiOS/System/LOGS\nend\n')
        mapping = native_paths.from_fat(after, after.walk())
        self.assertEqual(native_paths.dos_logical(mapping, r'C:\CiukiOS\System\LOGS\BOOT.LOG'),
                         r'C:\Evidence Logs\BOOT.LOG')
        result = inventory.delta(before, after)
        self.assertEqual(result['excluded'], 1)
        self.assertEqual(result['changed'], [])

    def test_hive_slot_longer_than_its_record(self):
        # fx-w32fix round 2: the registry rewrites a slot in place, so the file
        # may carry a stale tail past its CRC-checked declared length; that
        # tail is not part of the record (apps/w32srv/storage.c valid()).
        slot = hive(7, True)
        stale = slot + b'[HKLM\\x5cStale]\nName=00000001:7800\n'
        parsed = inventory.parse_hive(stale, 0)
        self.assertEqual(parsed, inventory.parse_hive(slot, 0))
        self.assertEqual(parsed[0], 7)
        self.assertNotIn(r'HKLM\STALE', parsed[1])
        self.assertIsNone(inventory.parse_hive(slot[:-1], 0))   # shorter than its record: invalid
        damaged = bytearray(stale)
        damaged[41] ^= 1   # a byte inside the record
        self.assertIsNone(inventory.parse_hive(bytes(damaged), 0))


def allocations(uid, folder):
    """ACCOUNT's committed allocation table (CIABLOB1, one CAFR binding): the profile root of `uid`."""
    import hashlib
    def envelope(magic, span):
        row = bytearray(512)
        struct.pack_into('<4sHHII4QII', row, 0, magic, 1, 64, 512, 0, 2, 9, 7, 7, 0, span)
        return row
    def seal(row):
        struct.pack_into('<I', row, 48, zlib.crc32(row))
        return bytes(row)
    row = envelope(b'CAFR', 288)
    struct.pack_into('<IIQQQ', row, 64, uid, 1, 21, 5, 7)
    name, root = folder.encode(), ('/CiukiOS/Users/' + folder).encode()
    row[140:140 + len(name)] = name
    row[192:192 + len(root)] = root
    payload = seal(row)
    table = envelope(b'CTBL', 56)
    struct.pack_into('<4sIIIQ', table, 64, b'CAFR', 1, 512, 0, 512)
    table[88:120] = hashlib.sha256(payload).digest()
    blob = bytearray(64) + seal(table) + payload
    blob[:8] = b'CIABLOB1'
    struct.pack_into('<IIQQ', blob, 8, len(blob), 0, 2, 0)
    blob[32:64] = hashlib.sha256(blob).digest()
    return bytes(blob)


def crg(number, sequence, *keys):
    """A committed CRG1 slot of hive kind `number` (0 SYSTEM, 1 USER) holding `keys`."""
    body = ''.join('[' + k.replace('\\', '\\x5c') + ']\n' for k in keys).encode('ascii')
    header = bytearray(40)
    header[:4] = b'CRG1'
    struct.pack_into('<6I', header, 4, 1, number, sequence, 0, len(body), zlib.crc32(body))
    struct.pack_into('<2I', header, 28, zlib.crc32(header[:28]), inventory.CRG_COMMITTED)
    return bytes(header) + body


# fx-instacc: the hive files of the secured store (apps/w32srv/storage.c filename(), sec-k06).
HIVE_MACHINE = r'C:\System\Security\Registry\Machine'
HIVE_PERSONAL = r'C:\WINDOWS\Profiles\CiukiUser\Settings\Registry'   # /CiukiOS/Users/CiukiUser on the native layout
NSIS3 = r'HKLM\Software\Microsoft\Windows\CurrentVersion\Uninstall\CiukiNsis3Fixture'
SID = r'HKU\S-1-5-21-640101219-455451213-1141831173-1000'


class SecuredHiveStore(unittest.TestCase):
    """fx-instacc (acc-installer-nsis3-authored 00f1da66): since sec-k06 the image keeps
    HKLM and HKU\\.DEFAULT in /System/Security/Registry/Machine and each user's hive in
    <profile>/Settings/Registry. The host evidence read only C:\\WINDOWS\\*.CRG.<slot>, so on
    the image it saw no key at all: registry_present failed although the installer had
    committed its Uninstall key, and registry_absent passed whatever the hives held."""

    def secured(self, extra=()):
        base = {HIVE_MACHINE + r'\SYSTEM.CRG.0': crg(0, 3, 'HKLM', r'HKLM\Software'),
                HIVE_MACHINE + r'\USER.CRG.0': crg(1, 1, 'HKU', r'HKU\.DEFAULT'),
                HIVE_PERSONAL + r'\USER.CRG.0': crg(1, 2, 'HKU', SID)}
        after = dict(base)
        after.update({HIVE_MACHINE + r'\SYSTEM.CRG.1': crg(0, 4, 'HKLM', r'HKLM\Software', NSIS3),
                      HIVE_PERSONAL + r'\USER.CRG.1': crg(1, 3, 'HKU', SID, SID + r'\Software\CiukiFixture')})
        after.update(dict(extra))
        return base, after

    def test_present_and_absent_probes_read_the_secured_hives(self):
        spec = {'menu_links': False, 'registry_present': ['^' + NSIS3.replace('\\', '\\\\') + '$',
                                                          r'^HKU\\\.DEFAULT$', '^' + SID.replace('\\', '\\\\') + r'\\Software\\CiukiFixture$']}
        absent = {'menu_links': False, 'registry_absent': ['^' + NSIS3.replace('\\', '\\\\') + '$']}
        base, after = self.secured()
        for layout in (0, 1):
            with self.subTest(layout=layout):
                observed = inventory.delta(TreeVolume(layout, base), TreeVolume(layout, after), spec)
                self.assertEqual([row['count'] for row in observed['probe']['registry_present']], [1, 1, 1])
                self.assertEqual(acceptance.disk_check(spec, observed)['status'], 'pass')
                # The key the installer left is residue for an uninstall case, not an absence.
                observed = inventory.delta(TreeVolume(layout, base), TreeVolume(layout, after), absent)
                self.assertEqual(observed['probe']['registry_absent'][0]['count'], 1)
                self.assertEqual(acceptance.disk_check(absent, observed)['status'], 'fail')
                # The registry delta is the newer slot of each pair against the base.
                self.assertEqual(sorted(row['key'] for row in observed['registry']['added_keys']),
                                 sorted([NSIS3, SID + r'\Software\CiukiFixture']))

    def test_the_older_slot_does_not_answer(self):
        base, after = self.secured({HIVE_MACHINE + r'\SYSTEM.CRG.0': crg(0, 5, 'HKLM', r'HKLM\Software')})
        spec = {'menu_links': False, 'registry_present': ['^' + NSIS3.replace('\\', '\\\\') + '$']}
        observed = inventory.delta(TreeVolume(1, base), TreeVolume(1, after), spec)
        self.assertEqual(observed['probe']['registry_present'][0]['count'], 0)   # slot 0 (5) is newer than slot 1 (4)

    def test_legacy_slots_on_a_secured_volume_are_not_the_registry(self):
        # The broker quarantines unowned C:\WINDOWS\*.CRG inputs (apps/registry/restart_posix.c);
        # their keys must neither satisfy registry_present nor fail registry_absent.
        stale = r'HKLM\Software\Microsoft\Windows\CurrentVersion\Uninstall\Stale'
        base, after = self.secured({r'C:\WINDOWS\SYSTEM.CRG.0': crg(0, 9, 'HKLM', stale)})
        spec = {'menu_links': False, 'registry_present': [r'^HKLM\\Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\Stale$']}
        observed = inventory.delta(TreeVolume(1, base), TreeVolume(1, after), spec)
        self.assertEqual(observed['probe']['registry_present'][0]['count'], 0)
        # Without a secured machine hive (an unsecured store) the legacy slots are the registry.
        legacy = {r'C:\WINDOWS\SYSTEM.CRG.0': crg(0, 9, 'HKLM', stale)}
        observed = inventory.delta(TreeVolume(1, {}), TreeVolume(1, legacy), spec)
        self.assertEqual(observed['probe']['registry_present'][0]['count'], 1)

    def test_hive_pairs_of_the_native_layout(self):
        _, after = self.secured()
        volume = TreeVolume(1, after)
        files = volume.walk()
        pairs = inventory.hive_pairs(files, native_paths.from_fat(volume, files))
        self.assertEqual([(hive, [p.casefold() for p in paths]) for hive, paths in pairs], [
            (0, [r'c:\ciukios\system\security\registry\machine\system.crg.0',
                 r'c:\ciukios\system\security\registry\machine\system.crg.1']),
            (1, [r'c:\ciukios\system\security\registry\machine\user.crg.0',
                 r'c:\ciukios\system\security\registry\machine\user.crg.1']),
            (1, [r'c:\ciukios\users\ciukiuser\settings\registry\user.crg.0',
                 r'c:\ciukios\users\ciukiuser\settings\registry\user.crg.1'])])



if __name__ == '__main__':
    unittest.main()
