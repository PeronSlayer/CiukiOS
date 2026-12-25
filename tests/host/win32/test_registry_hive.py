"""fx-xf5: Win32 RegLoadKey/RegUnLoadKey/RegSaveKey/RegReplaceKey over the registry service.

The production ADVAPI32 client and w32srv service (registry_hive_test.c) run under ASan+UBSan;
the CREG files they write are read back here by the independent reader of the fx-gap61 fixtures
(tests/host/win32/formats/regfixtures.py, built from the libyal libcreg specification), and files
authored by that fixture's writer are loaded by the service. Round 3: the loaded hives are written by the
service through the files the loading process opened and handed (the NT model, a log record first), by the
lazy rule and at shutdown; the hive logs and the service's LOADED.CRG record (version 2, with the boot
identity) are read by independent parsers.
Run: nice -n 19 python3 -m unittest tests.host.win32.test_registry_hive
SPDX-License-Identifier: LGPL-2.1-or-later
"""
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import unittest
import zlib

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT))
from tests.host.win32.formats import regfixtures as F  # noqa: E402

OUT = ROOT / 'build/host/win32/registry-hive'
CP1252 = {0x80: 0x20ac, 0x82: 0x201a, 0x83: 0x192, 0x84: 0x201e, 0x85: 0x2026, 0x86: 0x2020, 0x87: 0x2021,
          0x88: 0x2c6, 0x89: 0x2030, 0x8a: 0x160, 0x8b: 0x2039, 0x8c: 0x152, 0x8e: 0x17d, 0x91: 0x2018,
          0x92: 0x2019, 0x93: 0x201c, 0x94: 0x201d, 0x95: 0x2022, 0x96: 0x2013, 0x97: 0x2014, 0x98: 0x2dc,
          0x99: 0x2122, 0x9a: 0x161, 0x9b: 0x203a, 0x9c: 0x153, 0x9e: 0x17e, 0x9f: 0x178}
TO_UNIT = {b: CP1252.get(b, b) for b in range(256)}      # 0x81, 0x8d, 0x8f, 0x90, 0x9d map to themselves
TO_BYTE = {u: b for b, u in TO_UNIT.items()}


def units_to_ansi(data):
    """The service's REG_SZ/EXPAND_SZ/MULTI_SZ UTF-16LE -> Windows 9x ANSI bytes: one byte per unit,
    a surrogate pair is one '?', an odd trailing byte is dropped."""
    units = struct.unpack('<%dH' % (len(data) // 2), data[:len(data) // 2 * 2])
    out = bytearray(); i = 0
    while i < len(units):
        u = units[i]
        if 0xd800 <= u < 0xdc00 and i + 1 < len(units) and 0xdc00 <= units[i + 1] < 0xe000:
            i += 1
        out.append(TO_BYTE.get(u, ord('?'))); i += 1
    return bytes(out)


def ansi_to_units(data):
    return b''.join(struct.pack('<H', TO_UNIT[b]) for b in data)


def name_to_ansi(name):
    """A name as a Windows 9x file stores it, read back as the independent reader decodes it."""
    return ''.join(chr(TO_UNIT[TO_BYTE.get(ord(c), ord('?'))]) for c in name)


def read_dump(path):
    """registry_hive_test.c dump lines -> {key path: [(name, type, bytes)]}."""
    tree = {}
    for line in Path(path).read_text(encoding='utf-8').splitlines():
        if line.startswith('K '):
            tree.setdefault(line[2:], [])
        else:
            assert line.startswith('V '), line
            key, name, kind, data = line[2:].split('|')
            tree.setdefault(key, []).append((name, int(kind), bytes.fromhex(data)))
    return tree


def expected_file(dump):
    """What a Windows 9x CREG of the dumped branch holds (names and strings in Windows-1252)."""
    out = {}
    for key, values in dump.items():
        path = '\\'.join(name_to_ansi(p) for p in key.split('\\')) if key else ''
        out[path] = [(name_to_ansi(n), t, units_to_ansi(d) if t in (1, 2, 7) else d) for n, t, d in values]
    return out


def expected_load(model):
    """What the service holds after loading a CREG model (independent reader output)."""
    out = {}
    for key, values in model.items():
        rows = []
        for n, t, d in values:
            if t == 1:
                d = ansi_to_units(d.rstrip(b'\0')) + b'\0\0'
            elif t in (2, 7):
                d = ansi_to_units(d)
            rows.append((n, t, d))
        out[key] = rows
    return out


def canonical(tree):
    """Key names compare case-insensitively and siblings in any order; values in order."""
    return {k.lower(): sorted(((n.lower(), t, d) for n, t, d in v)) for k, v in tree.items()}


def read_loaded_record(data):
    """Independent parser of the service's LOADED.CRG record (fx-xf5 round 2, apps/w32srv/hive.inc; round 3:
    version 2 starts the body with the boot identity) -> (sequence, boot, [(root, uid, path, name,
    {key path: [(name, type, bytes)]})]). Checks both CRC-32s."""
    assert data[:8] == b'CIUKILHV', data[:8]
    version, seq_lo, seq_hi, length, body_crc, head_crc = struct.unpack_from('<6I', data, 8)
    assert version in (1, 2) and head_crc == zlib.crc32(data[:28])
    body = data[32:32 + length]
    assert len(body) == length and zlib.crc32(body) == body_crc
    at = 0

    def u32():
        nonlocal at
        v, = struct.unpack_from('<I', body, at); at += 4
        return v

    def text():
        nonlocal at
        n = u32(); v = body[at:at + n].decode('utf-8'); at += n
        return v
    boot = u32() if version == 2 else 0
    hives = []
    for _ in range(u32()):
        root, uid, path, name = u32(), u32(), text(), text()
        keys = {}
        for _ in range(u32()):
            key = text(); rows = keys.setdefault(key, [])
            for _ in range(u32()):
                vname, vtype, n = text(), u32(), u32()
                rows.append((vname, vtype, body[at:at + n])); at += n
        hives.append((root, uid, path, name, keys))
    assert at == length
    return (seq_hi << 32) | seq_lo, boot, hives


class RegistryHiveTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        OUT.mkdir(parents=True, exist_ok=True)
        cls.env = dict(os.environ, ASAN_OPTIONS='detect_leaks=1', TMPDIR=str(OUT))
        cls.program = OUT / 'registry-hive-tests'
        sources = [ROOT / 'apps/w32srv' / n for n in ('registry.c', 'storage.c', 'defaults.c', 'directory.c',
                                                      'protocol.c', 'posix_io.c')]
        sources += [ROOT / 'sdk/win32/advapi32' / n for n in ('registry.c', 'registry_hive.c', 'text.c')]
        sources += [ROOT / 'sdk/win32/services/bytes.c', ROOT / 'tests/host/win32/registry_hive_test.c']
        subprocess.run(['clang', '-std=c17', '-DW32_HOST_MODEL', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                        '-Wno-unused-parameter', '-Wno-sign-compare', '-fsanitize=address,undefined',
                        '-fno-sanitize-recover=all', '-I' + str(ROOT / 'sdk/win32/include'),
                        '-I' + str(ROOT / 'src/kernel/include'), *map(str, sources), '-o', str(cls.program)],
                       check=True, env=cls.env)

    def run_mode(self, mode, *args):
        work = OUT / mode
        shutil.rmtree(work, ignore_errors=True); work.mkdir(parents=True)
        p = subprocess.run([str(self.program), mode, str(work), *map(str, args)], capture_output=True, text=True,
                           env=self.env, timeout=600, cwd=str(OUT))
        self.stderr = p.stderr
        self.assertEqual(p.returncode, 0, p.stdout + p.stderr)
        self.assertIn('PASS', p.stdout)
        print(p.stdout, end='')
        return work

    def test_wine_reg_load_key(self):
        self.run_mode('wine')

    def test_error_codes_and_stage_bounds(self):
        self.run_mode('errors')

    def test_save_read_by_independent_reader_and_reloaded(self):
        work = self.run_mode('roundtrip')
        saved = (work / 'roundtrip.dat').read_bytes()
        model = F.creg_read(saved)
        source = read_dump(work / 'source.txt')
        self.assertEqual(canonical(model), canonical(expected_file(source)))
        self.assertGreater(struct.unpack_from('<H', saved, 16)[0], 1)   # several RGDB blocks
        # the loaded copy is what the file holds, and saving it again gives the same bytes
        self.assertEqual(canonical(read_dump(work / 'copy.txt')), canonical(expected_load(model)))
        self.assertEqual((work / 'resaved.dat').read_bytes(), saved)
        # spot checks of the Windows 9x encoding
        root = dict((n, (t, d)) for n, t, d in model[''])
        self.assertEqual(root['Latin'], (1, b'caf\xe9 \x80 \x8a\0'))
        self.assertEqual(root['Wide'], (1, b'Omega ? ?\0'))
        self.assertEqual(root['Multi'], (7, b'one\0two\0\0'))
        self.assertEqual(root['Expand'], (2, b'%WINDIR%\\SYSTEM\0'))
        self.assertEqual(root['Counter'], (4, struct.pack('<I', 7)))
        self.assertEqual(root['Empty'], (3, b''))
        self.assertEqual(root['None'], (0, b'\0\1'))
        self.assertEqual(root[''], (1, b'default value\0'))
        self.assertIn('Caf\xe9', {k.split('\\')[0] for k in model})

    def test_load_of_authored_hive(self):
        for name, tree, split in (('fixture', F.CREG_TREE, 3), ('one-block', F.CREG_TREE, 100), ('types', TYPES_TREE, 2)):
            with self.subTest(name=name):
                data = F.creg_build(tree, split_after=split)
                path = OUT / (name + '.dat'); path.write_bytes(data)
                work = self.run_mode('import', path)
                self.assertEqual(canonical(read_dump(work / 'import.txt')), canonical(expected_load(F.creg_read(data))))

    def test_written_through_the_handed_files(self):
        self.run_mode('concurrent')

    def test_numeric_import_refuses_malformed_types(self):
        for kind, value in ((5, b'abc'), (11, b'abcdefg'), (65536, b'')):
            with self.subTest(kind=kind):
                data = F.creg_build({'values': [('Bad', kind, value)], 'children': []})
                path = OUT / ('invalid-type-' + str(kind) + '.dat'); path.write_bytes(data)
                self.run_mode('import-error', path)
        # REG_LINK (6) is not malformed: fx-ndis round 15 (88af6f4df, apps/w32srv/registry.c wr_put) stores it
        # as data, as Windows does in a key not created with REG_OPTION_CREATE_LINK (Wine 10.0
        # dlls/advapi32/tests/registry.c test_symlinks: "REG_LINK can be created in non-link keys"; Windows
        # 98's registry has no link keys). A hive holding one loads with its type and bytes intact.
        with self.subTest(kind=6):
            data = F.creg_build({'values': [('Link', 6, b'link')], 'children': []})
            path = OUT / 'link-type-6.dat'; path.write_bytes(data)
            work = self.run_mode('import', path)
            loaded = read_dump(work / 'import.txt')
            self.assertEqual(canonical(loaded), canonical(expected_load(F.creg_read(data))))
            self.assertEqual(loaded[''], [('Link', 6, b'link')])

    def test_atomic_files_and_log_recovery(self):
        work = self.run_mode('atomic')
        self.assertIn('[win32] registry loaded-hive recovered from its log', self.stderr)
        self.assertIn('[win32] registry loaded-hive torn log cut', self.stderr)
        model = F.creg_read((work / 'new.dat').read_bytes())
        self.assertIn('Changed', model)
        self.assertIn('Third', model)
        self.assertIn('NoLog', model)
        self.assertNotIn('Second', model)                 # its log record was cut: never in the file
        self.assertEqual((work / 'new.dat.LOG').exists(), False)

    def test_never_unloaded_hive_written_lazily_and_at_shutdown(self):
        """Lead decision 1: a program that never unloads its hive keeps its changes after a clean shutdown."""
        work = self.run_mode('lazy')
        files = [F.creg_read((work / f'lazy-{i}.dat').read_bytes()) for i in range(4)]
        self.assertEqual((work / 'lazy-0.dat').read_bytes(), (work / 'lazy-1.dat').read_bytes())   # not before 2000 ms
        self.assertNotIn('Lazy', files[1])
        self.assertEqual(files[2]['Lazy'], [('v', 1, b'1\0')])    # the lazy write, through the handed file
        self.assertNotIn('AtShutdown', files[2])
        self.assertEqual(files[3]['Lazy'], [('v', 1, b'1\0')])    # the clean shutdown's write
        self.assertEqual(files[3]['AtShutdown'], [('v', 1, b'2\0')])
        self.assertEqual(files[3][''], [('a', 1, b'b\0')])

    def test_path_swap_cannot_redirect_the_write(self):
        """Lead decision 1: the service writes the file the loading process opened, not a path."""
        work = self.run_mode('swap')
        self.assertEqual((work / 'swap.dat').read_bytes(), (work / 'decoy.dat').read_bytes())
        lazy = F.creg_read((work / 'moved-lazy.dat').read_bytes())
        self.assertEqual(lazy['AfterSwap'], [('v', 1, b'lazy\0')])
        final = F.creg_read((work / 'moved.dat').read_bytes())
        self.assertIn('AfterSwap', final)
        self.assertIn('AtUnload', final)

    def test_restored_hives_dropped_at_a_new_boot(self):
        """Lead decision 2: a restart of the service in the same boot mounts the loaded hives again, a new
        boot does not (and clears the record); an unknown boot identity restores as in round 2."""
        work = self.run_mode('boot')
        self.assertIn('[win32] registry loaded-hives dropped at a new boot count=1', self.stderr)
        sequence, boot, hives = read_loaded_record((work / 'boot-dropped.crg').read_bytes())
        self.assertEqual((boot, hives), (8, []))
        self.assertGreater(sequence, 1)

    def test_administrator_and_loader_rules(self):
        self.run_mode('secure')

    def test_saved_file_attributes(self):
        self.run_mode('attributes')

    def test_loaded_hive_survives_a_killed_broker(self):
        work = self.run_mode('persist')
        sequence, boot, hives = read_loaded_record((work / 'killed.crg').read_bytes())
        self.assertEqual((sequence, boot), (1, 7))
        by_name = {h[3]: h for h in hives}
        self.assertEqual(sorted(by_name), ['Kept', 'KeptM'])
        root, uid, path, _, keys = by_name['Kept']
        self.assertEqual((root, uid, path), (1, 1001, str(work / 'user.dat')))
        self.assertEqual(sorted(keys['Committed']), [('n', 4, struct.pack('<I', 42)), ('v', 1, 'user\0'.encode('utf-16-le'))])
        self.assertNotIn('Lost', keys)                       # changed after the lazy commit: lost with the broker
        root, uid, path, _, keys = by_name['KeptM']
        self.assertEqual((root, uid, path), (0, 1000, str(work / 'machine.dat')))
        self.assertEqual(keys['Committed'], [('v', 1, 'machine\0'.encode('utf-16-le'))])
        self.assertIn('Software\\XF5', keys)               # the whole machine hive
        # round 3: the lazy commit wrote the hive file through the handed descriptor (before the kill);
        # the owner's adoption and unload write it again
        lazy = F.creg_read((work / 'user-lazy.dat').read_bytes())
        before = F.creg_read((work / 'user-before.dat').read_bytes())
        after = F.creg_read((work / 'user-after.dat').read_bytes())
        for model in (lazy, before, after):
            self.assertEqual(sorted(model['Committed']), [('n', 4, struct.pack('<I', 42)), ('v', 1, b'user\0')])
            self.assertNotIn('Lost', model)

    def test_replace_machine_hive_at_next_start_and_loaded_hive(self):
        work = self.run_mode('replace')
        old = F.creg_read((work / 'system.old').read_bytes())
        self.assertIn('Software\\OldMarker', old)
        new = F.creg_read((work / 'system.new').read_bytes())
        self.assertIn('Software\\NewMarker', new)
        self.assertNotIn('Software\\OldMarker', new)


# Windows 9x ANSI strings plus exact numeric type codes and raw byte order.
TYPES_TREE = {'values': [('', 1, b'root default'), ('Expand', 2, b'%windir%\\x\0'), ('Multi', 7, b'a\0b\x80\0\0'),
                         ('None', 0, b''), ('BigEndian', 5, b'\0\0\0\1'), ('Bin', 3, bytes(range(40))),
                         ('Qword', 11, bytes.fromhex('ffeeddccbbaa9988')),
                         ('Opaque', 65535, bytes(range(256))), ('EmptyOpaque', 0x38, b'')],
              'children': [('Sub\xe9', {'values': [('Ansi\u0160', 1, b'\x81\x8d\xff')], 'children': [
                  ('Deep', {'values': [], 'children': []})]}),
                           ('Second', {'values': [('n', 4, struct.pack('<I', 0xdeadbeef))], 'children': []})]}


if __name__ == '__main__':
    unittest.main()
