"""XP x86 export inventory and entry ABI, checked on the production PE."""
# SPDX-License-Identifier: LGPL-2.1-or-later
import re
import struct
import subprocess
import unittest
from pathlib import Path

from scripts.win32.builtins import build_ntdll
from scripts.win32.census import PE
from scripts.win32 import symtab


class XpNtdll(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        out = Path(__file__).resolve().parents[3] / 'build/host/win32/xp-ntdll'
        build_ntdll(out, map_file=out / 'ntdll.map')
        cls.out = out
        # fx-gtasysinfo: lld-link's map names the body each service slot holds.
        cls.symbols = {}
        for line in (out / 'ntdll.map').read_text().splitlines():
            parts = line.split()
            if (len(parts) >= 4 and re.fullmatch(r'[0-9a-f]{4}:[0-9a-f]{8}', parts[0])
                    and re.fullmatch(r'[0-9a-f]{8,16}', parts[2])):
                cls.symbols.setdefault(parts[1], (int(parts[2], 16), parts[-1]))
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
        self.assertEqual((base, count, named), (1, 1361, len(self.exports)))
        self.assertEqual(pe.words(table, 1), (0,))
        self.assertEqual((pe.sa, pe.fa), (4096, 512))
        # fx-hostred2: since fx-hlfps (6bda55e9d) build_ntdll appends the
        # profiler's function table (scripts/win32/symtab.py, read by the
        # kernel's src/kernel/proc/win32/csym.h) as a fifth, last section:
        # read-only initialized data (IMAGE_SCN_CNT_INITIALIZED_DATA |
        # IMAGE_SCN_MEM_READ), placed after .reloc so nothing else moves.
        self.assertEqual([(s['name'], s['flags']) for s in pe.sections],
                         [('.text', 0x60000020), ('.data', 0xc0000040),
                          ('.rsrc', 0x40000040), ('.reloc', 0x42000040),
                          ('.csym', 0x40000040)])
        reloc, csym = pe.sections[-2:]
        self.assertEqual(csym['rva'], -(-(reloc['rva'] + reloc['span']) // 4096) * 4096)
        self.assertEqual(pe.size, -(-(csym['rva'] + csym['virtual_size']) // 4096) * 4096)
        self.assertEqual(csym['raw_size'] % 512, 0)
        self.assertGreaterEqual(csym['raw_size'], csym['virtual_size'])
        magic, version, count, names = struct.unpack('<4sIII', pe.read(csym['rva'], 16))
        self.assertEqual((magic, version, names), (b'CSYM', 1, 16 + 8 * count))
        self.assertTrue(0 < count <= 32768)
        rvas = pe.words(csym['rva'] + 16, 2 * count)[0::2]
        self.assertEqual(list(rvas), sorted(set(rvas)))
        text = pe.sections[0]
        self.assertTrue(all(0 <= rva - text['rva'] < text['span'] for rva in rvas))
        self.assertEqual(symtab.lookup(pe.data, self.exports['KiFastSystemCall'][1]),
                         ('KiFastSystemCall', 0))
        self.assertEqual(pe.dirs[0][0] % 4096, 0)
        self.assertEqual(list(self.exports), sorted(self.exports))
        self.assertEqual(len(self.exports), len(pe.exports()))
        self.assertFalse(any(e['forwarder'] for e in pe.exports()))
        self.assertEqual(len(self.exports.keys() - self.expected.keys()), 46)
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

    def test_export_stub_and_direct_call_reach_one_body(self):
        """fx-gtasysinfo item 5: GTA III takes ZwQuerySystemInformation from
        the export table (EAT[1071], ordinal 1072) and calls that address.
        The export is the XP stub (mov eax,173; mov edx,KUSER.SystemCall;
        call [edx]; ret 16); KiFastSystemCall enters KiIntSystemCall, whose
        slot 173 must be the C body that the host models call directly
        (NT_SERVICE(NtQuerySystemInformation) in sysinfo.c). Every other
        service slot must equally hold its own xp_Nt body."""
        pe = self.pe
        gate = pe.read(self.exports['KiIntSystemCall'][1], 64)
        vector = struct.unpack_from('<I', gate, gate.index(b'\x8b\x0c\xc5') + 3)[0] - pe.base
        self.assertEqual(pe.read(self.exports['KiFastSystemCall'][1], 2)[0], 0xeb)  # jmp KiIntSystemCall
        jump = pe.read(self.exports['KiFastSystemCall'][1], 2)
        self.assertEqual(self.exports['KiFastSystemCall'][1] + 2 + struct.unpack('<b', jump[1:])[0],
                         self.exports['KiIntSystemCall'][1])
        base, count, _, eat = pe.words(pe.dirs[0][0], 10)[4:8]
        table = pe.words(eat, count)
        zw, nt = self.exports['ZwQuerySystemInformation'], self.exports['NtQuerySystemInformation']
        self.assertEqual((zw[0], nt[0]), (1072, 263))
        self.assertEqual(table[1072 - base], zw[1])
        self.assertEqual(table[1071], zw[1])                 # the EAT slot the trial read
        self.assertEqual(zw[1], nt[1])
        stub = struct.pack('<BIBI3BH', 0xb8, 173, 0xba, 0x7ffe0300, 0xff, 0x12, 0xc2, 16)
        self.assertEqual(pe.read(zw[1], len(stub)), stub)
        body, source = self.symbols['_xp_NtQuerySystemInformation@16']
        self.assertEqual(source, 'ntdll-sysinfo.obj')
        target, pop = pe.words(vector + 8 * 173, 2)
        self.assertEqual((target, pop), (body, 16))
        for name, (kind, number, size, _, _) in self.expected.items():
            if not name.startswith('Nt') or number == '-' or name not in self.exports:
                continue
            with self.subTest(service=name):
                target, pop = pe.words(vector + 8 * int(number), 2)
                self.assertEqual(target, self.symbols['_xp_%s@%s' % (name, size)][0])
                self.assertEqual(pop, int(size))
