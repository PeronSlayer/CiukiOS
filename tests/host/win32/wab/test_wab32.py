"""fx-bc-net7 round 4: wab32.dll, the Windows Address Book COM API (NW-9).

Host tests: the production wab32 sources over the host Win32 model, driven
through their vtables by the authored client fixture (WABCLIENT.EXE's
source) and by the API scenarios; the store they read and write is checked
against the native Address Book code of Mail and News and Find People
(apps/files/people.c, apps/mail/wab.c, apps/mail/groups.c). The PE builds
export mingw-w64's wab32.def set and the client binds only those exports."""
# SPDX-License-Identifier: LGPL-2.1-or-later
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[4]
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))
HERE = ROOT / 'tests/host/win32/wab'
# COM calls go through vtables with the object as void *; UBSan's function
# check would flag every such call, so it is the one check left out.
SANITIZE = ['nice', '-n', '19', 'clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined',
            '-fno-sanitize=function', '-fno-sanitize-recover=all']
PE_FLAGS = ['--target=i686-pc-windows-msvc', '-march=pentiumpro', '-ffreestanding', '-fno-builtin', '-fno-stack-protector',
            '-fno-omit-frame-pointer', '-mno-sse', '-mno-sse2', '-mno-mmx', '-O1', '-Wall', '-Wextra', '-Werror']
BOOK = 'c/Users/Ann/Application Data/CiukiOS/Address Book'


def work():
    parent = ROOT / 'build/host/win32/wab'
    parent.mkdir(parents=True, exist_ok=True)
    return tempfile.TemporaryDirectory(prefix='wab-', dir=parent)


class AddressBookApiTests(unittest.TestCase):
    def build(self, temp):
        model = Path(temp) / 'wab32_test'
        subprocess.run([*SANITIZE, '-DW32_HOST_MODEL', '-I' + str(ROOT / 'sdk/win32/include'), '-I' + str(ROOT / 'src/kernel/include'),
                        *map(str, sorted((ROOT / 'sdk/win32/wab32').glob('*.c'))), str(ROOT / 'src/probes/win32_wab/client.c'),
                        str(HERE / 'win32_fake.c'), str(HERE / 'wab32_test.c'), '-lpthread', '-o', str(model)], check=True)
        include = Path(temp) / 'include'
        include.mkdir()
        (include / 'ciuki').symlink_to(ROOT / 'sdk/sysroot-overlay/include/ciuki', target_is_directory=True)
        peer = Path(temp) / 'native_peer'
        # fx-mail: mime.c's charsets (apps/mail/charset.c) use NetSurf's libparserutils codecs.
        from apps.mail import parserutils
        pu_flags, pu_libs = parserutils.prepare(ROOT / 'build/host/mail-parserutils', 'clang', ['-O1', '-g', '-fsanitize=address,undefined'])
        subprocess.run([*SANITIZE, *pu_flags, '-D_POSIX_C_SOURCE=200809L', '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections',
                        '-include', str(ROOT / 'tests/host/desktop/replay_base.h'), '-I', str(ROOT / 'apps/libdeskui'),
                        '-I', str(ROOT / 'apps/desktop'), '-I', str(ROOT / 'src/kernel/include'), '-I', str(include),
                        '-idirafter', str(ROOT / 'sdk/sysroot-overlay/include'), str(HERE / 'native_peer.c'),
                        *(str(ROOT / s) for s in ('apps/files/people.c', 'apps/mail/wab.c', 'apps/mail/wab_format.c', 'apps/mail/groups.c', 'apps/mail/mime.c',
                                                  'apps/mail/charset.c')), *pu_libs,
                        '-o', str(peer)], check=True)
        return model, peer

    def run_tool(self, temp, *args):
        root = Path(temp) / 'root'
        env = dict(os.environ, WAB_TEST_DIR=str(root), WAB_TEST_PROFILE='C:\\Users\\Ann', ASAN_OPTIONS='detect_leaks=1', LC_ALL='C')
        result = subprocess.run(['nice', '-n', '19', *map(str, args)], capture_output=True, text=True, env=env, timeout=240,
                                errors='replace')
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        return result.stdout

    def test_client_api_and_native_store(self):
        with work() as temp:
            model, peer = self.build(temp)
            (Path(temp) / 'root/c').mkdir(parents=True)
            book = Path(temp) / 'root' / BOOK
            out = self.run_tool(temp, model, 'client')
            self.assertIn('PASS wab client', out)
            for step in ('duplicate: MAPI_E_COLLISION', 'row: Wab Client Fixture', 'resolved: wab.fixture@example.com',
                         'group: 1 member', 'one-off: ok', 'deleted: contact and group'):
                self.assertIn(step, out)
            # the client removed what it added: both files keep only their headers, and the
            # next entry ids stay past the deleted ones (an id is never given again)
            self.assertEqual((book / 'contacts.tsv').read_bytes(), b'CiukiOS Address Book 3 next=2\n')
            self.assertEqual((book / 'groups.tsv').read_bytes(), b'CiukiOS Address Book Groups 2 next=2\n')
            self.assertIn('PASS native write', self.run_tool(temp, peer, 'write', book))
            out = self.run_tool(temp, model, 'api', book)
            for line in ('PASS native store through wab32', 'PASS duplicate checks, replace, object changed, size limit, deleted ids',
                         'PASS contents table sort, bookmarks, FindRow, hierarchy', 'PASS MAPI buffers, caller allocators, WABCreateIProp',
                         'PASS WAB_PARAM file name opens a separate store',
                         'PASS profile lock shared with the native Address Book (live wait, stale reclaim)', 'PASS wab32 api'):
                self.assertIn(line, out)
            self.assertIn('PASS wab client', self.run_tool(temp, model, 'client', 'keep'))
            native = self.run_tool(temp, peer, 'read', book)
            # the edit made through IMailUser::SaveChanges is in the native record, other fields intact
            self.assertIn('C|Anna M\u00fcller|anna@example.com|+39 02 555 0199|first=Anna|last=M\u00fcller|nick=annam|company=Ciuki Kennels|'
                          'title=Breeder|emails=anna@work.example;a.m@example.org|bphone=+39 02 555 0199|mobile=+39 333 555 0101|'
                          'hcity=Milano|notes=line one\nback\\slash\n', native)
            self.assertIn('C|Wab Client Fixture|wab.fixture@example.com|+39 02 555 0100|first=Wab|company=CiukiOS|title=Tester|'
                          'hphone=+39 02 555 0100\n', native)
            self.assertIn('C|After Live Lock||\n', native)
            self.assertIn('C|After Stale Lock||\n', native)
            self.assertNotIn('Carla Write', native)
            self.assertIn('G|Native Group|Anna M\u00fcller <anna@example.com>|outside@example.net\n', native)
            self.assertIn('G|Wab Client Group|Wab Client Fixture <wab.fixture@example.com>\n', native)
            self.assertFalse((book / '.profile-lock').exists())
            self.assertEqual(sorted(p.name for p in book.iterdir()), ['contacts.tsv', 'groups.tsv'])
            print('\n'.join(l for l in out.splitlines() if l.startswith('PASS')))

    def test_methods_and_dialogs(self):
        """fx-gap61 round 3 (NW-9): VCardCreate/VCardRetrieve, Import of a
        binary .wab, Backup, named properties and the Address Book dialogs
        (NewEntry, Details, Address, Find, VCardDisplay, Import's Open)
        through the scripted USER model; the store they leave is read back
        with the native Address Book code."""
        with work() as temp:
            model, peer = self.build(temp)
            (Path(temp) / 'root/c/Users/Ann').mkdir(parents=True)
            book = Path(temp) / 'root' / BOOK
            out = self.run_tool(temp, model, 'dialogs')
            for line in ('PASS named properties', 'PASS NewEntry and Details property sheets', 'PASS VCardCreate and VCardRetrieve',
                         'PASS vCard named properties', 'PASS VCardDisplay', 'PASS Address (Select Recipients', 'PASS NetMeeting and Digital IDs tabs',
                         'PASS LDAPUrl', 'PASS Find People', 'PASS Import (.wab by name',
                         'PASS WAB_PARAM .wab file read and written back', 'PASS wab32 dialogs'):
                self.assertIn(line, out)
            contacts = (book / 'contacts.tsv').read_text(encoding='utf-8')
            # the named values are stored with the contact, the id map beside the book
            self.assertIn('\tx8000=Volpino\tl8001=-7', contacts)
            # fx-gap61 round 4: Dlg Tester's NetMeeting servers and Digital ID beside the store, under its entry id
            entries = sorted(p.name for p in (book / 'entries').iterdir())
            self.assertEqual(len(entries), 1)
            self.assertEqual(sorted(p.name for p in (book / 'entries' / entries[0]).iterdir()), ['1.cer', 'conf.tsv', 'ids.tsv'])
            names = (book / 'names.tsv').read_text(encoding='utf-8').splitlines()
            self.assertEqual(names, ['CiukiOS Address Book Names 1', '8000\t78563412bc9af0de0102030405060708\ts\tCiukiBreed',
                                     '8001\t78563412bc9af0de0102030405060708\ti\t4660',
                                     '8002\t78563412bc9af0de0102030405060708\ts\tCiukiColor'])   # created by a vCard's X- type
            native = self.run_tool(temp, peer, 'read', book)
            for entry in ('C|Dlg Tester|dlg.alt@example.org||first=Dlg|last=Tester|company=Kennel|emails=dlg@example.com|notes=Edited\nTwice\n',
                          'C|Inner|inner@example.com||first=Inner\n', 'C|Stream Person|stream@example.com|+39 333 1|first=Stream|last=Person|mobile=+39 333 1\n',
                          'C|Card Person|card@example.com||first=Card|last=Person\n', 'C|Wab Import One|one@import.example|\n',
                          'C|Wab Import Two|two@import.example|\n'):
                self.assertIn(entry, native)
            self.assertEqual(native.count('C|Card Person|'), 1)
            self.assertEqual(native.count('C|Wab Import One|'), 1)
            # fx-gap61 round 4: the .wab file's distribution list became a group, once
            self.assertIn('G|Imported List|Outside <outside@list.example>|Wab Import One <one@import.example>\n', native)
            self.assertEqual(native.count('G|Imported List|'), 1)
            self.assertFalse((book / '.profile-lock').exists())
            print('\n'.join(l for l in out.splitlines() if l.startswith('PASS')))

    def test_stable_entry_ids(self):
        """fx-gap61 round 4 (lead decision 2): an entry id never changes on
        edit. A version 2 contacts file and a version 1 groups file read
        with ids by position (the one-time migration), are stored as
        versions 3 and 2 by the first write, and keep their entry ids
        through wab32 edits and native (Find People, Mail) edits."""
        with work() as temp:
            model, peer = self.build(temp)
            book = Path(temp) / 'root' / BOOK
            book.mkdir(parents=True)
            (book / 'contacts.tsv').write_bytes(b'CiukiOS Address Book 2\nAnn Old\tann@example.com\t\nBob Old\tbob@example.com\t\tfirst=Bob\n')
            (book / 'groups.tsv').write_bytes(b'CiukiOS Address Book Groups 1\nOld Group\tann@example.com\n')
            out = self.run_tool(temp, model, 'ids')
            self.assertIn('PASS stable entry ids', out)
            ids = dict(line.split() for line in out.splitlines() if line.startswith(('ann ', 'group ')))
            self.assertEqual((book / 'contacts.tsv').read_text(encoding='utf-8'),
                             'CiukiOS Address Book 3 next=4\n1\tAnn New\tann.new@example.com\t\temails=ann@example.com\n3\tCara Third\t\t\n')
            self.assertEqual((book / 'groups.tsv').read_text(encoding='utf-8'),
                             'CiukiOS Address Book Groups 2 next=2\n1\tNew Group\tann@example.com\n')
            self.assertIn('PASS native rename', self.run_tool(temp, peer, 'rename', book))
            self.assertTrue((book / 'contacts.tsv').read_text(encoding='utf-8').startswith(
                'CiukiOS Address Book 3 next=4\n1\tAnn Native\tann.native@example.com\t\temails=ann@example.com\n'))
            self.assertIn('PASS entry ids kept across native edits', self.run_tool(temp, model, 'ids-after', ids['ann'], ids['group']))

    def test_pe_exports_and_client_binding(self):
        """wab32.dll exports mingw-w64's wab32.def names (stdcall bodies),
        imports kernel32, advapi32, user32 (the dialogs) and comctl32
        (PropertySheetA, as tapi32), fits the 4 KiB frame limit (the build
        passes -Wframe-larger-than=4096), and WABCLIENT.EXE binds only wab32
        exports that exist."""
        from scripts.win32 import census, wab32
        with work() as temp:
            record = wab32.build(temp, 0x7f000000, PE_FLAGS)
            image = (Path(temp) / 'wab32.dll').read_bytes()
            exports = {n for e in census.inspect(image)['exports'] for n in e['names']}
            self.assertEqual(exports, {'WABOpen', 'WABOpenEx', 'WABCreateIProp', 'DllRegisterServer', 'DllUnregisterServer'})
            self.assertEqual(record['version'], [0, 0, 0, 0])
            imported = {row['dll'].lower() for row in census.inspect(image)['imports']}
            self.assertEqual(imported, {'kernel32.dll', 'advapi32.dll', 'user32.dll', 'comctl32.dll'})
            program = wab32.build_programs(temp)[0]
            rows = census.inspect(program.read_bytes())['imports']
            bound = [s for r in rows if r['dll'].lower() == 'wab32.dll' for s in r['symbols']]
            self.assertEqual(bound, ['WABOpen'])
            self.assertLessEqual({r['dll'].lower() for r in rows}, {'kernel32.dll', 'wab32.dll'})
            # every kernel32/advapi32/user32 import is a function the builtins
            # define; comctl32 is Wine's (PropertySheetA only, as tapi32)
            for row in census.inspect(image)['imports']:
                if row['dll'].lower() == 'comctl32.dll':
                    self.assertEqual(row['symbols'], ['PropertySheetA'])
                    continue
                folder = row['dll'].lower()[:-4]
                text = ''.join(p.read_text(errors='replace') for p in (ROOT / 'sdk/win32' / folder).glob('*.c'))
                for symbol in row['symbols']:
                    self.assertRegex(text, r'W32API\s*\*?\s*' + re.escape(symbol) + r'\(', symbol)

    def test_builtin_store_and_registry_wiring(self):
        builtins = (ROOT / 'scripts/win32/builtins.py').read_text()
        self.assertIn("wab32.build(out,wab_base,flags)", builtins)
        self.assertIn('wab32.build_programs(fixture_source,out)', builtins)
        # appended after every earlier builtin, so no pinned base moves
        order = [m.start() for m in re.finditer(r"netapi32\.build\(out|wab32\.build\(out", builtins)]
        self.assertEqual(len(order), 2)
        self.assertLess(order[0], order[1])
        defaults = (ROOT / 'apps/w32srv/defaults.c').read_text()
        self.assertIn('{"Software\\\\Microsoft\\\\WAB\\\\DLLPath", "", "C:\\\\Program Files\\\\Common Files\\\\System\\\\wab32.dll"}', defaults)
        self.assertIn('!wab_install(s)', defaults)


if __name__ == '__main__':
    unittest.main()
