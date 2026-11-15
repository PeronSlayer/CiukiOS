"""img53L: offline fixture staging on a layout-1 image never creates a
physical /Windows tree (src/kernel/fs/native_activation.c refuses it) and
lands every logical path where the kernel's views resolve it.

Host only: small throwaway FAT volumes, no QEMU, no runner lock.
"""
import ast
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'scripts/test'))
import dos_games
import native_paths

TOOLS = all(shutil.which(t) for t in ('mkfs.fat', 'mcopy', 'mtype', 'mmd', 'mdir', 'fsck.fat'))
MARKER = (b'CIUKI-NATIVE-LAYOUT 1\nview\t/Documents/Music\t/CiukiOS/Shared/Music\n'
          b'view\t/Programs/calc\t/CiukiOS/System/Applications/calc\nend\n')
STAGED = {'/SYSTEM/MEDIA/DOOM/DOOM.EXE': b'MZ synthetic',
          '/SYSTEM/MEDIA/DOOM/G20RUN.BAT': b'@ECHO OFF\r\n',
          '/Windows/Start Menu/Programs/Games/Trial.lnk': b'shortcut',
          '/System/NETID.BIN': bytes(range(1, 17)),
          '/Documents/beta-duplicate.txt': b'duplicate'}
EXPECTED = {'/SYSTEM/MEDIA/DOOM/DOOM.EXE': '/CiukiOS/System/MEDIA/DOOM/DOOM.EXE',
            '/SYSTEM/MEDIA/DOOM/G20RUN.BAT': '/CiukiOS/System/MEDIA/DOOM/G20RUN.BAT',
            '/Windows/Start Menu/Programs/Games/Trial.lnk': '/CiukiOS/Shared/Start Menu/Programs/Games/Trial.lnk',
            '/System/NETID.BIN': '/CiukiOS/System/NETID.BIN',
            '/Documents/beta-duplicate.txt': '/CiukiOS/Shared/Documents/beta-duplicate.txt'}


class Mapping(unittest.TestCase):
    def test_layout1_rules(self):
        layout = native_paths.Layout(1, native_paths.parse_marker(MARKER))
        for logical, physical in EXPECTED.items():
            self.assertEqual(layout.physical(logical), physical)
        self.assertEqual(layout.physical('/SYSTEM/DOS/UNIFIED.IMG'), '/System/DOS/UNIFIED.IMG')  # loader-pinned
        self.assertEqual(layout.physical('/Documents/Music/a.mid'), '/CiukiOS/Shared/Music/a.mid')  # marker view
        self.assertEqual(layout.physical('/WINDOWS/Profiles/U000003E8/Settings/DOS/J.COW'),
                         '/CiukiOS/Users/U000003E8/Settings/DOS/J.COW')
        self.assertEqual(layout.physical('/WINDOWS/Profiles/U000001F4'), '/CiukiOS/Users/U000001F4')
        self.assertEqual(layout.physical('/WINDOWS/Profiles/All Users/Desktop'), '/CiukiOS/Shared/Desktop')
        self.assertEqual(layout.physical('/Windows/TEMP/x', profile='/CiukiOS/Users/Guest'),
                         '/CiukiOS/Users/Guest/AppData/Local/Temp/x')
        self.assertEqual(layout.physical('/TESTS/LAN/W.EXE'), '/TESTS/LAN/W.EXE')
        self.assertEqual(layout.physical('/WINDOWS/Profiles/U00000BAD/x'), '/CiukiOS/Users/U00000BAD/x')
        for logical in list(STAGED) + ['/Windows/COMMAND/X.COM', '/WINDOWS/Profiles/U000003E8/x']:
            self.assertFalse(layout.physical(logical).casefold().startswith('/windows'), logical)

    def test_explicit_views_win_and_uid_case_never_guesses_a_login(self):
        layout = native_paths.Layout(1, [('/Windows/Profiles/U000003E8', '/CiukiOS/Users/OldName'),
                                       ('/Windows/Profiles/U000003E8/Desktop', '/CiukiOS/Shared/Desktop')])
        for selector in ('U000003E8', 'u000003e8', 'u000003E8', 'U000003e8'):
            self.assertEqual(layout.physical('/wInDoWs/PrOfIlEs/' + selector + '/Documents/x'),
                             '/CiukiOS/Users/OldName/Documents/x')
            self.assertEqual(layout.physical('/Windows/Profiles/' + selector + '/Desktop/x'),
                             '/CiukiOS/Shared/Desktop/x')
            self.assertEqual(layout.profile_folders(selector), {selector.upper(), 'OLDNAME'})
            self.assertEqual(native_paths.login_for(selector), 'CiukiUser')  # separate seed convenience
        self.assertEqual(native_paths.Layout(1).physical('/Windows/Profiles/u000003e8/x'),
                         '/CiukiOS/Users/u000003e8/x')  # exactly the runtime view, no CiukiUser guess
        committed = native_paths.Layout(1, profiles={1000: '/CiukiOS/Users/BeforeRename'})
        self.assertEqual(committed.profile_folders('u000003e8'), {'U000003E8', 'BEFORERENAME'})

    def test_committed_allocation_selection_and_corruption(self):
        import hashlib
        import struct
        import zlib
        def envelope(magic, span):
            row = bytearray(512)
            struct.pack_into('<4sHHII4QII', row, 0, magic, 1, 64, 512, 0, 2, 9, 7, 7, 0, span)
            return row
        def seal(row):
            struct.pack_into('<I', row, 48, zlib.crc32(row))
            return bytes(row)
        row = envelope(b'CAFR', 288)
        struct.pack_into('<IIQQQ', row, 64, 1000, 1, 21, 5, 7)
        row[140:147] = b'OldName'
        root = b'/CiukiOS/Users/OldName'
        row[192:192+len(root)] = root
        payload = seal(row)
        table = envelope(b'CTBL', 56)
        struct.pack_into('<4sIIIQ', table, 64, b'CAFR', 1, 512, 0, 512)
        table[88:120] = hashlib.sha256(payload).digest()
        data = seal(table) + payload
        blob = bytearray(64) + data
        blob[:8] = b'CIABLOB1'
        struct.pack_into('<IIQQ', blob, 8, len(blob), 0, 2, 0)
        blob[32:64] = hashlib.sha256(blob).digest()
        self.assertEqual(native_paths.allocation_profiles([bytes(blob)]), {1000: root.decode()})
        damaged = bytearray(blob); damaged[-1] ^= 1
        with self.assertRaises(ValueError):
            native_paths.allocation_profiles([damaged])
        with self.assertRaises(ValueError):
            native_paths.allocation_profiles([bytes(blob), bytes(blob[:-1])])
        self.assertEqual(native_paths.allocation_profiles([]), {})

    def test_layout0_is_identity(self):
        layout = native_paths.Layout(0)
        for logical in list(STAGED) + ['/WINDOWS/Profiles/U000003E8/x']:
            self.assertEqual(layout.physical(logical), logical)
            self.assertEqual(layout.logical(logical), logical)
        self.assertEqual(layout.profile_folders('U000003E8'), {'U000003E8'})
        self.assertEqual(native_paths.Layout(1).profile_folders('U000003E8'), {'U000003E8'})

    def test_reverse_views_and_profile_roots(self):
        layout = native_paths.Layout(1, native_paths.parse_marker(MARKER))
        cases = {
            '/CiukiOS/System/Compat/Windows/WIN.INI': '/Windows/WIN.INI',
            '/CiukiOS/System/LOGS/SELFTEST.LOG': '/System/LOGS/SELFTEST.LOG',
            '/CiukiOS/Shared/Desktop/Game.lnk': '/Windows/Desktop/Game.lnk',
            '/CiukiOS/Shared/Start Menu/Programs/Game.lnk': '/Windows/Start Menu/Programs/Game.lnk',
            '/CiukiOS/Shared/Documents/beta.txt': '/Documents/beta.txt',
            '/CiukiOS/Shared/Music/song.mid': '/Documents/Music/song.mid',
            '/CiukiOS/System/Applications/calc/calc': '/Programs/calc/calc',
            '/Programs/Game/Game.exe': '/Program Files/Game/Game.exe',
            '/CiukiOS/System/Profiles/Default/Desktop/x.lnk': '/Windows/Profiles/Default/Desktop/x.lnk',
            '/CiukiOS/Users/CiukiUser/Start Menu/Programs/Game.lnk': '/Windows/Profiles/CiukiUser/Start Menu/Programs/Game.lnk',
            '/ciukios/users/guest/Desktop/x.lnk': '/Windows/Profiles/guest/Desktop/x.lnk',
            '/CiukiOS/Users/CiukiAdministrator': '/Windows/Profiles/CiukiAdministrator',
            '/CiukiOS/Users/NewLogin/Documents/x': '/Windows/Profiles/NewLogin/Documents/x',
            '/CiukiOS/Users/CiukiUser/AppData/Local/Temp/x': '/Windows/Profiles/CiukiUser/AppData/Local/Temp/x',
            '/System/DOS/UNIFIED.IMG': '/System/DOS/UNIFIED.IMG',
            '/System/Update/NATIVE.LAY': '/System/Update/NATIVE.LAY',
            '/TESTS/W.EXE': '/TESTS/W.EXE',
            '/CiukiOS/Systematic/x': '/CiukiOS/Systematic/x',
            '/CiukiOS/UsersExtra/x': '/CiukiOS/UsersExtra/x',
        }
        for physical, logical in cases.items():
            with self.subTest(physical=physical):
                self.assertEqual(layout.logical(physical), logical)
                self.assertEqual(layout.physical(logical).casefold(), physical.casefold())
        self.assertEqual(layout.logical('/CiukiOS/Shared'), '/Windows/Profiles/All Users')
        self.assertEqual(layout.logical('/CiukiOS/Users'), '/Windows/Profiles')
        with self.assertRaises(ValueError):
            layout.logical('relative/file')

    def test_reverse_rejects_shadowed_views(self):
        layout = native_paths.Layout(1, [('/Documents/Moved', '/Elsewhere')])
        self.assertEqual(layout.logical('/Elsewhere/x'), '/Documents/Moved/x')
        # /Documents/Moved/x no longer reaches this physical file. Preserve
        # its native spelling rather than falsely reporting that logical path.
        self.assertEqual(layout.logical('/CiukiOS/Shared/Documents/Moved/x'),
                         '/Windows/Profiles/All Users/Documents/Moved/x')
        self.assertEqual(layout.logical('/CiukiOS/System/Compat/Windows/Start Menu/x'),
                         '/System/Compat/Windows/Start Menu/x')

    def test_reverse_profiles_follow_explicit_views_without_seed_guesses(self):
        layout = native_paths.Layout(1, [('/Windows/Profiles/U000003E8', '/CiukiOS/Users/OldName'),
                                       ('/Windows/Profiles/U000003E8/Desktop', '/CiukiOS/Shared/Desktop')])
        for physical, logical in (
                ('/ciukios/users/oldname/Documents/x', '/Windows/Profiles/U000003E8/Documents/x'),
                ('/CiukiOS/Users/CiukiUser/Documents/x', '/Windows/Profiles/CiukiUser/Documents/x'),
                ('/CiukiOS/Users/OldName/Desktop/x', '/Windows/Profiles/OldName/Desktop/x')):
            with self.subTest(physical=physical):
                self.assertEqual(layout.logical(physical), logical)
                self.assertEqual(layout.physical(logical).casefold(), physical.casefold())
                self.assertIn(logical, layout.logical_spellings(physical))
        self.assertNotIn('/Windows/Profiles/U000003E8/Desktop/x',
                         layout.logical_spellings('/CiukiOS/Users/OldName/Desktop/x'))

    def test_marker_format(self):
        with self.assertRaises(ValueError):
            native_paths.parse_marker(b'CIUKI-NATIVE-LAYOUT 2\nend\n')
        with self.assertRaises(ValueError):
            native_paths.parse_marker(b'CIUKI-NATIVE-LAYOUT 1\nview\t/a\n')
        layout_image = (ROOT / 'scripts/native_layout_image.py').read_text()
        self.assertIn("MARKER = '%s'" % native_paths.MARKER, layout_image)
        self.assertIn("HEADER = '%s\\n'" % native_paths.HEADER, layout_image)

    def test_reader_helpers(self):
        class Volume:
            def content(self, record):
                return MARKER
        marker = {'C:\\SYSTEM\\UPDATE\\NATIVE.LAY': {'directory': False}}
        layout = native_paths.from_fat(Volume(), marker)
        self.assertEqual(layout.layout, 1)
        self.assertEqual(native_paths.from_fat(Volume(), {}).layout, 0)
        self.assertEqual(native_paths.dos_physical(layout, 'C:\\SYSTEM\\LOGS\\SELFTEST.LOG'),
                         'C:\\CiukiOS\\System\\LOGS\\SELFTEST.LOG')
        self.assertEqual(native_paths.dos_physical(layout, 'C:\\SYSTEM\\DOS\\UNIFIED.IMG'), 'C:\\System\\DOS\\UNIFIED.IMG')
        self.assertEqual(native_paths.dos_physical(native_paths.Layout(0), 'C:\\SYSTEM\\LOGS\\X'), 'C:\\SYSTEM\\LOGS\\X')
        self.assertEqual(native_paths.mtools_physical(layout, '::/SYSTEM/TESTS'), '::/CiukiOS/System/TESTS')
        self.assertEqual(native_paths.mtools_physical(layout, '::/Windows/'), '::/CiukiOS/System/Compat/Windows/')
        self.assertEqual(native_paths.dos_logical(layout, 'c:\\CiukiOS\\System\\LOGS\\X'), 'C:\\System\\LOGS\\X')
        self.assertEqual(native_paths.dos_logical(layout, 'D:\\CiukiOS\\System\\X'), 'D:\\CiukiOS\\System\\X')
        self.assertEqual(native_paths.dos_logical(native_paths.Layout(0), 'C:\\WINDOWS\\X'), 'C:\\WINDOWS\\X')
        with tempfile.TemporaryDirectory() as folder:
            missing = Path(folder) / 'not-fat.img'
            missing.write_bytes(b'fixture')
            with self.assertRaises(ValueError):
                native_paths.detect(missing)  # fail closed, as the kernel probe
            self.assertEqual(native_paths.detect(missing, strict=False).layout, 0)

    def test_accounts_match_the_image_seed(self):
        tree = ast.parse((ROOT / 'scripts/build_image.py').read_text())
        records = next(ast.literal_eval(node.value) for node in tree.body if isinstance(node, ast.Assign)
                       and any(getattr(t, 'id', None) == 'READY_RECORDS' for t in node.targets))
        self.assertEqual({r[0]: r[3] for r in records}, native_paths.ACCOUNTS)


@unittest.skipUnless(TOOLS, 'mtools/dosfstools required')
class Staging(unittest.TestCase):
    def volume(self, folder, layout):
        volume = Path(folder) / 'volume.img'
        with volume.open('wb') as stream:
            stream.truncate(8 * 1024 * 1024)
        subprocess.run(['mkfs.fat', '--invariant', str(volume)], check=True, stdout=subprocess.DEVNULL)
        if layout:
            marker = Path(folder) / 'NATIVE.LAY'
            marker.write_bytes(MARKER)
            for d in ('/System', '/System/Update', '/CiukiOS', '/CiukiOS/System', '/CiukiOS/Users', '/CiukiOS/Shared'):
                subprocess.run(['mmd', '-i', str(volume), '::' + d], check=True)
            subprocess.run(['mcopy', '-i', str(volume), str(marker), '::/System/Update/NATIVE.LAY'], check=True)
        return str(volume)

    def listing(self, volume):
        out = subprocess.run(['mdir', '-/', '-a', '-b', '-i', volume, '::/'], check=True, capture_output=True,
                             env={'MTOOLS_SKIP_CHECK': '1', 'LC_ALL': 'C', 'PATH': '/usr/bin:/bin'}).stdout
        return out.decode(errors='replace').casefold()

    def test_layout1_stage_leaves_no_physical_windows(self):
        with tempfile.TemporaryDirectory() as folder:
            volume = self.volume(folder, 1)
            records = dos_games.copy_files(volume, STAGED, folder)
            self.assertEqual({r['path'] for r in records}, set(STAGED))  # evidence keeps logical paths
            listing = self.listing(volume)
            self.assertNotIn('::/windows/', listing)
            self.assertNotIn('::/system/media', listing)
            for logical, physical in EXPECTED.items():
                data = subprocess.run(['mtype', '-i', volume, '::' + physical], check=True, capture_output=True).stdout
                self.assertEqual(data, STAGED[logical], physical)
            subprocess.run(['fsck.fat', '-n', volume], check=True, stdout=subprocess.DEVNULL)

    def test_layout0_stage_keeps_logical_paths(self):
        with tempfile.TemporaryDirectory() as folder:
            volume = self.volume(folder, 0)
            dos_games.copy_files(volume, STAGED, folder)
            for logical in STAGED:
                data = subprocess.run(['mtype', '-i', volume, '::' + logical], check=True, capture_output=True).stdout
                self.assertEqual(data, STAGED[logical], logical)


if __name__ == '__main__':
    unittest.main()
