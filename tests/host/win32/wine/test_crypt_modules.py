"""fx-gap61 g61w32r3 (W32-2): CryptoAPI 1.0 and the port configuration provider.

The Windows 98 ADVAPI32 4.80 CryptoAPI client is the reused Wine 10.0 advapi32
crypt.c built as ADVCRYPT.DLL (patch 0043); the authored ADVAPI32 forwards the
39 Crypt* exports Windows 98 has to it. RSAENH.DLL (the Microsoft Base
Cryptographic Provider image, patch 0045), BCRYPT.DLL (its hashes, patch 0044)
and SERIALUI.DLL (KERNEL32's CommConfigDialog / Get/SetDefaultCommConfig
provider, patch 0046) are appended Wine upper modules.

Offline checks need no build. The production-PE checks run only when the cached
upper build (build/win32/upper, make upper) holds the four PEs qualified by the
recorded H0/H1 evidence and the built core exists; otherwise they are skipped
by name, never passed:

  nice -n 19 python3 -B -m unittest tests.host.win32.wine.test_crypt_modules

They execute the real PEs on the H1 adapter: the W32CORE probe's w32.crypt and
w32.serialui checks and Wine's own conformance units (dlls/advapi32/tests
`crypt`, dlls/rsaenh/tests `rsaenh`, dlls/serialui/tests `confdlg`, built by
`wine_upper.py conformance-build` with these modules in CONFORMANCE).
SPDX-License-Identifier: LGPL-2.1-or-later
"""
import json
from pathlib import Path
import re
import shutil
import tempfile
import unittest

from scripts.win32 import census, facades, stub_signatures, wine_upper as wu, win98_exports

ROOT = Path(__file__).resolve().parents[4]
NEW = ('advcrypt', 'bcrypt', 'rsaenh', 'serialui')
PATCHES = ('0043-advcrypt-module.patch', '0044-bcrypt-hash-only.patch', '0045-rsaenh-no-dpapi.patch',
           '0046-serialui-msvcrt.patch')
RECORD = json.loads(wu.RECORD.read_text())
FROZEN = json.loads((ROOT / 'config/win98-exports.json').read_text())['dlls']['advapi32.dll']['names']
CRYPT98 = sorted(n for n in FROZEN if n.startswith('Crypt'))
# What the hash modules export beyond the Windows 98 CryptoAPI (the NTDLL digests and RtlGenRandom
# the reused BCRYPT and RSAENH link against, because Windows 98 has no NTDLL).
EXTRA = ('A_SHAFinal', 'A_SHAInit', 'A_SHAUpdate', 'MD4Final', 'MD4Init', 'MD4Update', 'MD5Final', 'MD5Init',
         'MD5Update', 'SystemFunction036')


def built(name):
    path = wu.CACHE / 'pe' / (name + '.dll')
    if not path.is_file() or wu.sha(path) != RECORD['dlls'][name + '.dll']['sha256']:
        return None
    return census.PE(path.read_bytes())


def eager_imports(pe):
    return {item['dll'].lower(): set(item['symbols']) for item in pe.imports(False)}


class RecordAndFacade(unittest.TestCase):
    def test_modules_and_patches_are_appended_so_that_no_recorded_base_moves(self):
        self.assertEqual(wu.MODULES[-4:], NEW)
        # The four patches stay one block in recipe order; later lanes append after it
        # (fx-sshchk's 0047), which moves no base: bases follow MODULES, checked below.
        at = wu.PATCHES.index(PATCHES[0])
        self.assertEqual(wu.PATCHES[at:at + 4], PATCHES)
        self.assertEqual(list(RECORD['recipe']['patches'])[at:at + 4], list(PATCHES))
        self.assertEqual(RECORD['modules'][-4:], list(NEW))
        old = [m + '.dll' for m in wu.MODULES[:-4]]
        top = max(RECORD['dlls'][n]['base'] + RECORD['dlls'][n]['size_of_image'] for n in old)
        bases = [RECORD['dlls'][m + '.dll']['base'] for m in NEW]
        self.assertEqual(bases, sorted(bases))
        self.assertGreaterEqual(bases[0], top)
        for m in NEW:
            entry = RECORD['dlls'][m + '.dll']
            self.assertEqual(entry['license'], 'LGPL-2.1-or-later')
            self.assertEqual(entry['base'] & 0xffff, 0)
        for name in PATCHES:
            text = (ROOT / 'third_party/wine/patches' / name).read_text()
            self.assertTrue(text.startswith('CiukiOS Wine 10.0: '), name)
            self.assertIn('LGPL-2.1-or-later', text.split('\n--- ')[0], name)

    def test_facade_forwards_exactly_the_windows_98_crypt_exports_to_advcrypt(self):
        self.assertEqual(len(CRYPT98), 39)
        self.assertEqual(sorted(facades.CRYPT_FORWARDS), CRYPT98)
        # No NT-only name rides along: A_SHA*/MD4*/SystemFunction* are not ADVAPI32 4.80 exports
        # (Chappell "ADVAPI32 Functions": 5.1 and higher / NT only), CryptGetLocalKeyLimits is 4.90 only.
        for name in ('CryptGetLocalKeyLimits', 'SystemFunction036', 'A_SHAInit', 'MD4Init'):
            self.assertNotIn(name, FROZEN)
            self.assertNotIn(name, facades.CRYPT_FORWARDS)
        table = win98_exports.ADVAPI32
        for name in CRYPT98:
            self.assertEqual(table[name], win98_exports.IMPL, name)
        with tempfile.TemporaryDirectory(dir=ROOT / 'build/host/win32') as directory:
            facades.build(Path(directory))
            exports = census.inspect((Path(directory) / 'advapi32.dll').read_bytes())['exports']
        forwarders = {n: e['forwarder'] for e in exports if e['forwarder'] for n in e['names']}
        self.assertEqual(forwarders, {n: 'advcrypt.' + n for n in CRYPT98})

    def test_new_modules_have_no_open_import(self):
        for module in NEW:
            row = RECORD['imports'][module + '.dll']
            self.assertEqual(row['eager_missing'], 0, module)
            self.assertEqual(row['forwarders_unresolved'], [], module)
            for dll, item in row['imports'].items():
                self.assertEqual(item['missing'], [], (module, dll))
        # Nothing Wine-private, no NT native call, no DPAPI/CRYPT32 and no UCRT is linked.
        for module in NEW:
            providers = set(RECORD['imports'][module + '.dll']['imports'])
            self.assertFalse(providers & {'ucrtbase.dll', 'crypt32.dll', 'ntdll.dll (delayed)'}, module)
        for decision in RECORD['decisions']:
            if decision['importer'] in {m + '.dll' for m in NEW}:
                self.assertEqual(decision['audit'], 'f5-20b', decision)

    def test_rsaenh_registry_and_container_paths_are_cryptoapi_not_wine(self):
        patch = (ROOT / 'third_party/wine/patches/0045-rsaenh-no-dpapi.patch').read_text()
        self.assertIn(r'Software\\Microsoft\\Cryptography\\UserKeys\\%s', patch)
        self.assertIn(r'Software\\Microsoft\\Cryptography\\MachineKeys\\%s', patch)
        self.assertNotIn('Software\\\\Wine\\\\Crypto', ''.join(l[1:] for l in patch.splitlines() if l.startswith('+')))


class BuiltModules(unittest.TestCase):
    def setUp(self):
        self.pes = {m: built(m) for m in NEW}
        if not all(self.pes.values()):
            self.skipTest('the cached upper build holds no matching ADVCRYPT/BCRYPT/RSAENH/SERIALUI: make upper')

    def test_advcrypt_exports_with_the_windows_stack_widths(self):
        exports = {n: e['ordinal'] for e in self.pes['advcrypt'].exports() for n in e['names']}
        self.assertEqual(sorted(exports), sorted(CRYPT98 + list(EXTRA)))
        for name in CRYPT98:
            signature = stub_signatures.signature('advapi32.dll', name)
            self.assertEqual(signature['calling'], 'stdcall', name)
            # The PE exports the undecorated name; its stack bytes are the Wine spec widths, which the
            # forwarder (ADVAPI32 -> ADVCRYPT) leaves to the callee.
            self.assertGreaterEqual(sum(signature['widths']), 4, name)

    def test_imports_stay_inside_the_windows_98_core_and_the_modules(self):
        advcrypt = eager_imports(self.pes['advcrypt'])
        self.assertEqual(set(advcrypt), {'advapi32.dll', 'msvcrt.dll', 'kernel32.dll'})
        bcrypt = eager_imports(self.pes['bcrypt'])
        self.assertEqual(bcrypt['advcrypt.dll'], set(EXTRA))
        self.assertNotIn('ntdll.dll', bcrypt)
        rsaenh = eager_imports(self.pes['rsaenh'])
        self.assertEqual(rsaenh['advcrypt.dll'], {'SystemFunction036'})
        self.assertEqual(rsaenh['bcrypt.dll'], {'BCryptCreateHash', 'BCryptDestroyHash', 'BCryptDuplicateHash',
                                                'BCryptFinishHash', 'BCryptHashData'})
        self.assertNotIn('crypt32.dll', rsaenh)
        serialui = eager_imports(self.pes['serialui'])
        self.assertLessEqual(serialui['advapi32.dll'], {'RegCloseKey', 'RegConnectRegistryW', 'RegCreateKeyW',
                                                        'RegOpenKeyW', 'RegQueryValueExW', 'RegSetValueExW'})
        for dll, symbols in {**advcrypt, **bcrypt, **rsaenh, **serialui}.items():
            self.assertFalse(any(s.startswith(('wine_', '__wine_')) for s in symbols), dll)

    def test_serialui_exports_the_provider_entry_points_kernel32_loads(self):
        exports = {n: e['ordinal'] for e in self.pes['serialui'].exports() for n in e['names']}
        self.assertEqual(exports, {'EnumPropPages': 1, 'drvCommConfigDialogW': 2, 'drvCommConfigDialogA': 3,
                                   'drvSetDefaultCommConfigW': 4, 'drvSetDefaultCommConfigA': 5,
                                   'drvGetDefaultCommConfigW': 6, 'drvGetDefaultCommConfigA': 7})
        # KERNEL32 (sdk/win32/kernel32/comm.c) looks the W entry points up by these names.
        source = (ROOT / 'sdk/win32/kernel32/comm.c').read_text()
        for name in ('drvCommConfigDialogW', 'drvGetDefaultCommConfigW', 'drvSetDefaultCommConfigW'):
            self.assertIn(name, source)
        self.assertIn('LoadLibraryA("serialui.dll")', source)


# Wine 10.0 assertions that cannot hold on the Windows 98 personality or on the H1 adapter (every other
# assertion of the three units passes). Exactly these, each at most once, with the reason.
EXCUSED_ASSERTIONS = (
    # dlls/advapi32/tests/crypt.c test_container_sd: PP_KEYSET_SEC_DESCR of a machine key set reads the
    # NT security descriptor of the container's registry key (GetSecurityInfo); Windows 98 has no object
    # ACLs and its ADVAPI32 answers ERROR_CALL_NOT_IMPLEMENTED (120).
    ('crypt.c', 1267, 'PP_KEYSET_SEC_DESCR needs NT registry key security descriptors (Windows 2000)'),
    ('crypt.c', 1268, 'PP_KEYSET_SEC_DESCR needs NT registry key security descriptors (Windows 2000)'),
    ('crypt.c', 1269, 'PP_KEYSET_SEC_DESCR needs NT registry key security descriptors (Windows 2000)'),
    ('crypt.c', 1273, 'PP_KEYSET_SEC_DESCR needs NT registry key security descriptors (Windows 2000)'),
    # dlls/rsaenh/tests/rsaenh.c: the default container name is the user name; the H1 adapter has no
    # logon session, so GetUserNameA answers ERROR_NOT_LOGGED_ON (1245, 0x4dd); a logged-on guest session
    # answers the user name (QEMU evidence: rerun the unit there).
    ('rsaenh.c', 3237, 'H1 adapter: no logon session for the default container name'),
    ('rsaenh.c', 3263, 'H1 adapter: no logon session for the default container name'),
    ('rsaenh.c', 3266, 'H1 adapter: follows the failed 3263 acquire'),
    ('rsaenh.c', 3269, 'H1 adapter: follows the failed 3263 acquire'),
)


def qualified_and_staged():
    return all(RECORD['dlls'][m + '.dll']['qualified'] is True for m in NEW)


class ProductionRuntime(unittest.TestCase):
    """The real PEs on the H1 adapter (production loader, core PEs, H1 services)."""
    ENVIRONMENT = ('TEMP=C:\\WINDOWS\\TEMP\0TMP=C:\\WINDOWS\\TEMP\0WINDIR=C:\\WINDOWS\0'
                   'PATH=C:\\WINDOWS;C:\\WINDOWS\\SYSTEM\0WINETEST_PLATFORM=wine\0\0')

    def setUp(self):
        if not qualified_and_staged():
            self.skipTest('ADVCRYPT/BCRYPT/RSAENH/SERIALUI are not qualified by the recorded H0/H1 evidence yet')
        from tests.host.win32.wine import test_filedlg as fd
        self.fd = fd
        fd.OUT.mkdir(parents=True, exist_ok=True)
        self.folder = fd.scratch(self)
        self.service = fd.services(self, self.folder / 'root')
        self.service.environment = self.ENVIRONMENT.encode()

    def test_w32core_crypt_and_serialui_checks_pass(self):
        from tests.host.win32 import test_gap61_w32core as g61
        case = g61.W32CoreProbe('test_probe_links_against_production_kernel32')
        result = unittest.TestResult()
        case.run(result)
        self.assertTrue(result.wasSuccessful(), result.errors + result.failures)
        image = ROOT / 'build/host/win32/g61/w32core.exe'  # w32core_fixture.py names it in lower case
        shutil.copyfile(image, self.folder / 'root/C/TEST/W32CORE.EXE')
        code, output = self.fd.run(self.service, 'C:\\TEST\\W32CORE.EXE', '"C:\\TEST\\W32CORE.EXE"', 300)
        (self.fd.OUT / 'g61w32r3-w32core.log').write_text(output)
        self.assertRegex(output, r'(?m)^W32CORE PASS w32\.crypt\r?$')
        self.assertRegex(output, r'(?m)^W32CORE PASS w32\.serialui\r?$')

    def test_wine_conformance_units(self):
        path = wu.CACHE / 'tests-pe/programs.json'
        if not path.is_file():
            self.skipTest('upstream PE units absent: wine_upper.py conformance-build build/win32/upper')
        programs = json.loads(path.read_text())
        units = {'advapi32': ('crypt',), 'rsaenh': ('rsaenh',), 'serialui': ('confdlg',)}
        # The image registers the Windows 98 providers (Base, Enhanced). Wine's units also exercise the
        # Strong, SChannel and AES providers that RSAENH registers itself; this program registers them
        # (test-only) so a failure is the module's, not a missing registration.
        from scripts.win32 import installer_fixture
        seed = installer_fixture.authored_pe(self.folder, 'seed.exe', ROOT / 'tests/win32/fixtures/crypt/seed_providers.c',
                                             {n: 'advapi32' for n in ('RegCreateKeyExA', 'RegSetValueExA', 'RegCloseKey')})
        shutil.copyfile(seed, self.folder / 'root/C/TEST/seed.exe')
        code, output = self.fd.run(self.service, 'C:\\TEST\\seed.exe', '"C:\\TEST\\seed.exe"', 120)
        self.assertEqual(code, 0, output[-2000:])
        summary = re.compile(r'^\S+:(\w+): (\d+) tests executed \((\d+) marked as todo, (\d+) as flaky, '
                             r'(\d+) failures?\), (\d+) skipped\.', re.M)
        results = []
        EXCUSED = {(f, n) for f, n, _ in EXCUSED_ASSERTIONS}
        for module, names in units.items():
            if module not in programs:
                self.skipTest(module + ' unit program not built')
            info = programs[module]
            source = path.parent / info['program']
            self.assertEqual(wu.sha(source), info['sha256'])
            shutil.copyfile(source, self.folder / 'root/C/TEST' / source.name)
            image = 'C:\\TEST\\' + source.name
            for unit in names:
                with self.subTest(module=module, unit=unit):
                    code, output = self.fd.run(self.service, image, '"' + image + '" ' + unit, 300)
                    (self.fd.OUT / ('g61w32r3-' + module + '-' + unit + '.log')).write_text(output)
                    found = summary.search(output)
                    self.assertIsNotNone(found, output[-4000:])
                    name, executed, todo, flaky, failures, skipped = found.groups()
                    results.append({'module': module, 'unit': name, 'executed': int(executed), 'todo': int(todo),
                                    'flaky': int(flaky), 'failures': int(failures), 'skipped': int(skipped)})
                    self.assertGreater(int(executed), 0)
                    # The exit code is the failure count (Wine test.h); only the recorded assertions are
                    # excused, each at most once.
                    failed = re.findall(r'^(\w+\.c):(\d+): Test failed', output, re.M)
                    excused = [f for f in failed if (f[0], int(f[1])) in EXCUSED]
                    self.assertEqual(len(set(excused)), len(excused), excused)
                    self.assertEqual(int(failures), len(failed), output[-4000:])
                    self.assertEqual(int(failures) - len(excused), 0, output[-4000:])
                    self.assertEqual(code, len(excused), output[-4000:])
                    results[-1]['excused'] = [f'{n}:{l}' for n, l in excused]
                    self.assertNotIn('unhandled exception', output)
        (self.fd.OUT / 'g61w32r3-conformance.json').write_text(json.dumps(results, indent=2) + '\n')


if __name__ == '__main__':
    unittest.main()
