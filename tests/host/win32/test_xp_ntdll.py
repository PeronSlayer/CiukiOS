"""XP x86 export inventory and entry ABI, checked on the production PE."""
# SPDX-License-Identifier: LGPL-2.1-or-later
import struct
import subprocess
import unittest
from pathlib import Path

from scripts.win32.builtins import build_ntdll
from scripts.win32.census import PE


class XpNtdll(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        out = Path(__file__).resolve().parents[3] / 'build/host/win32/xp-ntdll'
        build_ntdll(out)
        cls.out = out
        cls.pe = pe = PE((out / 'ntdll.dll').read_bytes())
        cls.expected = {}
        for row in Path(__file__).with_name('xp_ntdll.tsv').read_text().splitlines():
            if row.startswith('#'):
                continue
            name, kind, number, size, xp_ordinal, ordinal = row.split()
            cls.expected[name] = (kind, number, size, int(xp_ordinal), ordinal)
        base, count, named, eat, pointers, ordinals = pe.words(pe.dirs[0][0], 10)[4:]
        functions = pe.words(eat, count)
        indices = struct.unpack('<%dH' % named, pe.read(ordinals, 2 * named))
        cls.exports = {pe.string(rva): (index + base, functions[index])
                       for rva, index in zip(pe.words(pointers, named), indices)}

    def test_crt_and_arithmetic(self):
        root = Path(__file__).resolve().parents[3]
        program = self.out / 'xp-crt'
        subprocess.run(['clang', '-std=c17', '-DW32_HOST_MODEL', '-Wall', '-Wextra', '-Werror',
                        '-O1', '-g', '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                        '-Isdk/win32/include', 'sdk/win32/ntdll/xp_crt.c', 'sdk/win32/ntdll/divide.c',
                        'tests/host/win32/xp_crt_test.c', '-o', program], cwd=root, check=True)
        subprocess.run([program], check=True, timeout=30)

    def test_inventory_and_sections(self):
        pe = self.pe
        self.assertEqual(len(self.expected), 1315)
        base, count, named, table = pe.words(pe.dirs[0][0], 10)[4:8]
        self.assertEqual((base, count, named), (1, 1360, len(self.exports)))
        self.assertEqual(pe.words(table, 1), (0,))
        self.assertEqual((pe.sa, pe.fa), (4096, 512))
        self.assertEqual([(s['name'], s['flags']) for s in pe.sections],
                         [('.text', 0x60000020), ('.data', 0xc0000040),
                          ('.rsrc', 0x40000040), ('.reloc', 0x42000040)])
        self.assertEqual(pe.dirs[0][0] % 4096, 0)
        self.assertEqual(list(self.exports), sorted(self.exports))
        self.assertEqual(len(self.exports), len(pe.exports()))
        self.assertFalse(any(e['forwarder'] for e in pe.exports()))
        self.assertEqual(len(self.exports.keys() - self.expected.keys()), 45)
        self.assertEqual({row[3] for row in self.expected.values()}, set(range(1, 1316)))
        by_number = {ordinal: name for name, (ordinal, _) in self.exports.items()}
        for name, (kind, _, _, xp_ordinal, ordinal) in self.expected.items():
            with self.subTest(export=name):
                if ordinal == '-':
                    self.assertNotIn(name, self.exports, 'update the audited XP coverage')
                    self.assertNotIn(xp_ordinal, by_number)
                    continue
                actual, rva = self.exports[name]
                self.assertEqual(actual, xp_ordinal)
                self.assertEqual(actual, int(ordinal))
                section = next(s for s in pe.sections if 0 <= rva - s['rva'] < s['span'])
                self.assertEqual(section['name'], '.data' if kind == 'data' else '.text')
        self.assertEqual(pe.words(self.exports['NlsAnsiCodePage'][1], 1), (1252,))

    def test_xp_pairs_and_dispatch(self):
        pe = self.pe
        self.assertEqual(self.exports['KiFastSystemCall'][1] + pe.base, 0x70001000)
        self.assertEqual(self.exports['KiFastSystemCallRet'][1] + pe.base, 0x70001010)
        self.assertEqual(pe.read(0x1010, 1), b'\xc3')
        # Locate the dispatch vector via the linked "mov table(,eax,8),ecx".
        gate = pe.read(self.exports['KiIntSystemCall'][1], 64)
        self.assertEqual(gate[:5], b'\x3d\x1c\x01\x00\x00')
        vector = struct.unpack_from('<I', gate, gate.index(b'\x8b\x0c\xc5') + 3)[0] - pe.base
        services = {int(v[1]): name for name, v in self.expected.items()
                    if name.startswith('Nt') and v[1] != '-'}
        self.assertEqual(set(services), set(range(284)))
        for number, name in services.items():
            with self.subTest(service=name):
                alias = 'Zw' + name[2:]
                self.assertEqual(self.expected[name][:3], self.expected[alias][:3])
                self.assertEqual(name in self.exports, alias in self.exports)
                target, pop = pe.words(vector + 8 * number, 2)
                if name not in self.exports:
                    self.assertEqual((target, pop), (0, 0))
                    continue
                size = int(self.expected[name][2])
                rva = self.exports[name][1]
                self.assertEqual(rva, self.exports[alias][1])
                expected = struct.pack('<BIBI3BH', 0xb8, number, 0xba, 0x7ffe0300, 0xff, 0x12, 0xc2, size)
                self.assertEqual(pe.read(rva, len(expected)), expected)
                self.assertEqual(pop, size)
                self.assertTrue(0x1000 < target - pe.base < pe.dirs[0][0])
        self.assertEqual({name for name in self.exports if name.startswith(('Nt','Zw'))}
                         - self.expected.keys(), set())
        self.assertEqual(self.expected['NtCurrentTeb'][1], '-')
