"""Authored CAB tables and independent zlib payloads, no driver execution."""
import os
from pathlib import Path
import random
import struct
import subprocess
import tempfile
import unittest
import zlib

ROOT = Path(__file__).resolve().parents[3]
OUT = ROOT / 'build/host/ndis/cab'
LIMIT = 4 * 1024 * 1024


def checksum(data):
    result = 0
    at = 0
    while at + 4 <= len(data):
        result ^= int.from_bytes(data[at:at + 4], 'little')
        at += 4
    return result ^ int.from_bytes(data[at:], 'big')


def cabinet(folders, files, reserve=(0, 0, 0), checksums=True):
    """folders: (ordinary bytes, codec, level, strategy); files: name/folder/start/size."""
    rh, rf, rd = reserve
    extra = struct.pack('<HBB', rh, rf, rd) + b'H' * rh if any(reserve) else b''
    coff_files = 36 + len(extra) + len(folders) * (8 + rf)
    entries = bytearray()
    for entry in files:
        name, f, start, size = entry[:4]
        encoded = name.encode() if isinstance(name, str) else name
        attrs = entry[4] if len(entry) == 5 else 0x20 | (0x80 if any(c >= 128 for c in encoded) else 0)
        entries += struct.pack('<IIHHHH', size, start, f, 0, 0, attrs) + encoded + b'\0'
    at = coff_files + len(entries)
    table, payload = bytearray(), bytearray()
    for plain, codec, level, strategy in folders:
        blocks = bytearray()
        count = 0
        for pos in range(0, len(plain), 32768):
            chunk = plain[pos:pos + 32768]
            if codec:
                args = {'zdict': plain[max(0, pos - 32768):pos]} if pos else {}
                c = zlib.compressobj(level, zlib.DEFLATED, -15, 8, strategy, **args)
                data = b'CK' + c.compress(chunk) + c.flush()
            else:
                data = chunk
            sizes = struct.pack('<HH', len(data), len(chunk))
            check = checksum(data) ^ checksum(sizes) if checksums else 0
            blocks += struct.pack('<I', check) + sizes + b'D' * rd + data
            count += 1
        table += struct.pack('<IHH', at, count, codec) + b'F' * rf
        at += len(blocks)
        payload += blocks
    header = struct.pack('<4sIIIII BBHHHHH', b'MSCF', 0, at, 0, coff_files, 0,
                         3, 1, len(folders), len(files), 4 if extra else 0, 123, 0)
    return header + extra + table + entries + payload


class CabinetTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        OUT.mkdir(parents=True, exist_ok=True)
        cls.binary = OUT / 'stream'
        subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                        '-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-I.',
                        'tests/host/ndis/pack_stream_driver.c', '-o', str(cls.binary)], cwd=ROOT, check=True)

    def run_cab(self, data, member=None, env=None):
        with tempfile.TemporaryDirectory(dir=OUT) as temp:
            source = Path(temp) / 'input.cab'
            source.write_bytes(data)
            return subprocess.run([self.binary, source, *([member] if member is not None else [])],
                                  cwd=ROOT, env=env or dict(os.environ), capture_output=True, timeout=60)

    def good(self, data, plain, member=None):
        r = self.run_cab(data, member)
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertEqual(r.stdout, plain)

    def bad(self, data, member=None):
        r = self.run_cab(data, member)
        self.assertNotEqual(r.returncode, 0, r.stderr)
        self.assertEqual(r.stdout, b'', r.stderr)  # preflight before destination allocation/write

    def test_blocks_members_reserves_and_history(self):
        rng = random.Random(32167)
        frame = rng.randbytes(32768)
        plain = frame * 3 + b'END'
        for codec, level, strategy in ((0, 0, 0), (1, 0, 0), (1, 6, zlib.Z_FIXED), (1, 9, 0)):
            for reserve in ((0, 0, 0), (31, 7, 3), (65535, 255, 255)):
                for checksums in (False, True):
                    data = cabinet([(b'unrelated', 0, 0, 0), (plain, codec, level, strategy)],
                                   [('other.dat', 0, 0, 9), ('dir/Mini.sys', 1, 32761, 40001),
                                    ('last.dat', 1, len(plain) - 3, 3)], reserve, checksums)
                    self.good(data, plain[32761:32761 + 40001], 'DIR\\MINI.SYS')
                    self.good(data, plain[32761:32761 + 40001], 'mini.sys')
                    self.good(data, b'END', 'last.dat')
                    self.bad(data)  # no implicit choice in multi-member cabinets
                    self.bad(data, 'missing.sys')
        for n in range(1, 40):
            plain = bytes(range(n))
            self.good(cabinet([(plain, 0, 0, 0)], [('one.dat', 0, 0, n)]), plain)

    def test_unique_basename_selection_and_explicit_paths(self):
        for codec in (0, 1):
            folders = [(b'ROOTNESTOTHER', codec, 9, 0)]
            for name in ('dir/mini.sys', 'DIR\\Mini.sys', 'a/b/c/mini.sys'):
                data = cabinet(folders, [(name, 0, 4, 4), ('unrelated.dat', 0, 8, 5)])
                self.good(data, b'NEST', 'MINI.SYS')
                self.good(data, b'NEST', name)
                self.bad(data, 'wrong/mini.sys')
            # Exact-looking root matches cannot suppress a conflicting nested
            # basename. Explicit relative paths can disambiguate deliberately.
            for names in (('mini.sys', 'dir/MINI.SYS'),
                          ('one/Mini.sys', 'two/MINI.SYS'),
                          ('dir/mini.sys', 'DIR\\MINI.SYS')):
                for ordered in (names, tuple(reversed(names))):
                    data = cabinet(folders, [(ordered[0], 0, 0, 4), (ordered[1], 0, 4, 4)])
                    self.bad(data, 'mini.sys')
                    if names[0] != 'dir/mini.sys':
                        selected = next(n for n in ordered if '/' in n)
                        self.good(data, b'ROOT' if selected == ordered[0] else b'NEST', selected)
                    else:
                        self.bad(data, 'dir/mini.sys')
            # An invalid entry after a valid basename must still fail before
            # producing any output. Selection never short-circuits validation.
            data = cabinet(folders, [('dir/mini.sys', 0, 0, 4), ('../evil.dat', 0, 4, 4)])
            self.bad(data, 'mini.sys')

    def test_utf8_names_and_selected_identity_ambiguity(self):
        for codec in (0, 1):
            folders = [(b'ROOTNESTOTHER', codec, 9, 0)]
            for name in ('schede di rete (98)/Mini.sys', 'r\u00e9seau/\u4e2d\u6587/MINI.SYS',
                         '\U0001f415\\drivers\\Mini.sys', 'a[1]+b,;=/mini.sys',
                         '\u00e9' * 63 + '/mini.sys'):
                data = cabinet(folders, [(name, 0, 4, 4), ('other.dat', 0, 8, 5)])
                self.good(data, b'NEST', 'mini.sys')
                if name.isascii() and ' ' not in name and '[' not in name:
                    self.good(data, b'NEST', name)
            # Even a one-member cabinet validates its complete Unicode name.
            for name in ('\u4e2d\u6587.sys', '\U0001f415.sys', '\u00c9t\u00e9.sys'):
                self.good(cabinet(folders, [(name, 0, 4, 4)]), b'NEST')
            # NT simple-uppercase aliases, without normalization or expanding
            # folds. An ASCII match must not hide an alternate Unicode match.
            for names in (('mini.sys', 'dir/mini.\u017fys'), ('s.sys', 'dir/\u017f.sys')):
                for ordered in (names, tuple(reversed(names))):
                    self.bad(cabinet(folders, [(ordered[0], 0, 0, 4), (ordered[1], 0, 4, 4)]), names[0])
            self.good(cabinet(folders, [('dir/mini.\u017fys', 0, 4, 4)]), b'NEST', 'mini.sys')
            # Unknown legacy page: no guessed CP1252/Latin-1 or UTF-8 decode.
            for name in (b'caf\xe9/mini.sys', b'caf\xc3\xa9/mini.sys'):
                self.bad(cabinet(folders, [(name, 0, 4, 4, 0x20)]), 'mini.sys')
            malformed = (b'\x80', b'\xc0\xaf', b'\xc1\xbf', b'\xc2', b'\xe0\x80\xaf',
                         b'\xed\xa0\x80', b'\xe2\x82', b'\xf0\x80\x80\xaf', b'\xf0\x9f\x90',
                         b'\xf4\x90\x80\x80', b'\xf5\x80\x80\x80', b'\xff')
            unsafe = ('../evil', '/absolute', 'dir/../evil', 'C:evil', 'a//b',
                      'a\\\\b', '.hidden', 'a./b', 'a /b', 'a.', 'a ', 'a\x01b',
                      'a\x7fb', 'a<b', 'a>b', 'a:b', 'a"b', 'a|b', 'a?b', 'a*b',
                      '\u00e9' * 64, '\U0001f415' * 48, 'a/' * 96 + 'x')
            for name in (*malformed, *(s.encode() for s in unsafe)):
                # Validate an unrelated malformed entry even after selection.
                self.bad(cabinet(folders, [('mini.sys', 0, 0, 4), (name, 0, 4, 4, 0xa0)]), 'mini.sys')
            # Selectors still follow the source-list ASCII policy, separately
            # from the larger cabinet's valid internal name language.
            data = cabinet(folders, [('caf\u00e9/mini.sys', 0, 4, 4)])
            self.bad(data, 'caf\u00e9/mini.sys')
            self.good(data, b'NEST', 'mini.sys')

    def test_metadata_corruption_and_boundaries(self):
        plain = b'A' * 40000
        valid = cabinet([(plain, 1, 9, 0)], [('one.dat', 0, 0, len(plain))])
        for at, fmt, values in ((4, '<I', [1]), (8, '<I', [0, len(valid) - 1, len(valid) + 1]),
                                (12, '<I', [1]), (16, '<I', [0, 35, 43, len(valid)]),
                                (20, '<I', [1]), (24, '<B', [2, 4]), (25, '<B', [0, 2]),
                                (26, '<H', [0, 33, 65535]), (28, '<H', [0, 4097, 65535]),
                                (30, '<H', [1, 2, 8]), (36, '<I', [0, 43, len(valid)]),
                                (40, '<H', [0, 65535]), (42, '<H', [2, 3, 0x101]),
                                (44, '<I', [LIMIT + 1]), (48, '<I', [LIMIT, 0xffffffff]),
                                (52, '<H', [1, 0xfffd, 0xfffe, 0xffff])):
            for value in values:
                broken = bytearray(valid)
                struct.pack_into(fmt, broken, at, value)
                self.bad(broken)
        # Fewer than four bytes cannot identify any compressed-source magic.
        for i in range(4, len(valid)):
            self.bad(valid[:i])
        self.bad(valid + b'X')
        # The declared bounded counts are inclusive, without dynamic tables.
        data = cabinet([(b'X', 0, 0, 0)] * 32, [(f'f{i}.dat', i, 0, 1) for i in range(32)])
        self.good(data, b'X', 'f31.dat')
        data = cabinet([(b'X', 0, 0, 0)], [(f'f{i}.dat', 0, 0, 1) for i in range(4096)])
        self.good(data, b'X', 'f4095.dat')
        for name in ('../evil', '/absolute', 'dir/../evil', 'C:evil', 'dir//one.dat', '.hidden',
                     'dir/trailing.', 'a' * 64 + '.dat', 'a/' * 96 + 'x'):
            self.bad(cabinet([(plain, 1, 9, 0)], [(name, 0, 0, len(plain))]))
        duplicate = cabinet([(plain, 1, 9, 0)], [('one.dat', 0, 0, 10), ('ONE.DAT', 0, 10, 10)])
        self.bad(duplicate, 'one.dat')
        # Invalid overlapping folder data and file tables running into CFDATA.
        two = bytearray(cabinet([(b'a', 0, 0, 0), (b'b', 0, 0, 0)],
                                [('a.dat', 0, 0, 1), ('b.dat', 1, 0, 1)]))
        two[44:48] = two[36:40]
        self.bad(two, 'a.dat')
        for n in (LIMIT, LIMIT + 1):
            data = cabinet([(b'A' * n, 1, 9, 0)], [('large.dat', 0, 0, n)])
            if n == LIMIT:
                self.good(data, b'A' * n)
            else:
                self.bad(data)
        # Source ceiling applies even when the selected interval is tiny.
        self.bad(valid + b'X' * LIMIT)

    def test_block_faults_checksums_and_callbacks(self):
        plain = b'ABCD' * 20000
        valid = cabinet([(plain, 1, 9, 0)], [('one.dat', 0, 3, 70000)])
        data_at = struct.unpack_from('<I', valid, 36)[0]
        for at, fmt, values in ((data_at, '<I', [1, 0xffffffff]),
                                (data_at + 4, '<H', [0, 1, 38913, 65535]),
                                (data_at + 6, '<H', [0, 32767, 32769])):
            for value in values:
                broken = bytearray(valid)
                struct.pack_into(fmt, broken, at, value)
                self.bad(broken)
        broken = bytearray(valid)
        broken[data_at + 8] ^= 1
        self.bad(broken)
        # Recalculate checksum to reach the malformed CK/DEFLATE validation.
        for payload in (b'XX\x01\0\0\xff\xff', b'CK\x07', b'CK\x01\x01\0\xfe\xffAextra'):
            data = bytearray(cabinet([(b'A', 0, 0, 0)], [('one.dat', 0, 0, 1)]))
            pos = struct.unpack_from('<I', data, 36)[0]
            data[pos:] = struct.pack('<IHH', 0, len(payload), 1) + payload
            struct.pack_into('<I', data, 8, len(data))
            struct.pack_into('<H', data, 42, 1)
            self.bad(data)
        failures = 0
        for at in range(1, 600):
            r = self.run_cab(valid, env=dict(os.environ, PACK_TEST_FAIL_READ=str(at)))
            if r.returncode == 0:
                self.assertEqual(r.stdout, plain[3:70003])
                break
            failures += 1
        else:
            self.fail('read callback bound exceeded')
        self.assertGreater(failures, 30)
        for at in (1, 2, 68):
            r = self.run_cab(valid, env=dict(os.environ, PACK_TEST_FAIL_WRITE=str(at)))
            self.assertNotEqual(r.returncode, 0)
        print(f'PASS CAB read failures at all {failures} callback boundaries; bounded write refusals')


if __name__ == '__main__':
    unittest.main()
