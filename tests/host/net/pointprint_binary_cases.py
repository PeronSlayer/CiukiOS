"""Independent authored PE32/NE byte layouts and import/export oracles."""
# SPDX-License-Identifier: MIT
import errno
import hashlib
from pathlib import Path
import struct
import subprocess
import tempfile
import time


def w16(b, off, n):
    struct.pack_into('<H', b, off, n)


def w32(b, off, n):
    struct.pack_into('<I', b, off, n)


def pe():
    b = bytearray(2048)
    b[:2] = b'MZ'; w32(b, 60, 64); b[64:68] = b'PE\0\0'
    w16(b, 68, 0x14c); w16(b, 70, 2); w16(b, 84, 224); w16(b, 86, 0x2102)
    o = 88
    for off, value in ((28, 0x10000000), (32, 4096), (36, 512), (56, 12288), (60, 512), (92, 16)):
        w32(b, o + off, value)
    w16(b, o, 0x10b); w16(b, o + 48, 4); w16(b, o + 68, 2)
    for i, (rva, raw, flags) in enumerate(((4096, 512, 0x60000020), (8192, 1024, 0x40000040))):
        at = 312 + i * 40
        for off, value in ((8, raw), (12, rva), (16, raw), (20, raw), (36, flags)):
            w32(b, at + off, value)
    b[512] = 0xcb  # inert return opcode, never executed
    # rdata file offset 1024 maps to RVA 8192
    def r(off):
        return 8192 + off
    def string(off, text):
        b[1024 + off:1024 + off + len(text) + 1] = text.encode() + b'\0'
    w32(b, o + 96, r(256)); w32(b, o + 100, 192)
    w32(b, o + 104, r(0)); w32(b, o + 108, 60)
    for off, value in ((0, r(80)), (12, r(144)), (16, r(100)),
                       (20, r(120)), (32, r(160)), (36, r(124)),
                       (80, r(176)), (84, 0x80000017), (100, r(176)), (104, 0x80000017)):
        w32(b, 1024 + off, value)
    string(144, 'KERNEL32.DLL'); string(160, 'EMPTY.DLL'); string(178, 'GetVersion')
    for off, value in ((16, 1), (20, 4), (24, 3), (28, r(320)), (32, r(336)), (36, r(348))):
        w32(b, 1024 + 256 + off, value)
    for i, value in enumerate((4096, r(400), r(700), 0)):
        w32(b, 1024 + 320 + i * 4, value)
    for i, (off, text) in enumerate(((360, 'Enable'), (368, 'Forward'), (376, 'Data'))):
        w32(b, 1024 + 336 + i * 4, r(off)); w16(b, 1024 + 348 + i * 2, i); string(off, text)
    string(400, 'KERNEL32.GetVersion')
    return b


def alias_dll(descriptors, thunks, directory_size):
    """fx-gta3 round 2 (F1): a DLL whose import descriptors all alias one thunk list.

    The layout of the reviewer's probe (build/lead-scratch/gta3-rev/probe/probe.c): one
    read-write section at RVA 0x1000 holding the descriptors, then the shared lookup/address
    list, one hint/name and the DLL name. Authored bytes only.
    """
    section = 0x1000
    raw = ((descriptors + 1) * 20 + (thunks + 1) * 4 + 64 + 0x1ff) & ~0x1ff
    virtual = (raw + 0xfff) & ~0xfff
    b = bytearray(0x200 + raw)
    b[:2] = b'MZ'; w32(b, 60, 0x40); b[0x40:0x44] = b'PE\0\0'
    w16(b, 0x44, 0x14c); w16(b, 0x46, 1); w16(b, 0x54, 0xe0); w16(b, 0x56, 0x2102)
    o = 0x58
    w16(b, o, 0x10b); w32(b, o + 16, 0x1000); w32(b, o + 28, 0x10000000); w32(b, o + 32, 0x1000)
    w32(b, o + 36, 0x200); w32(b, o + 56, section + virtual); w32(b, o + 60, 0x200)
    w16(b, o + 68, 2); w32(b, o + 92, 16)
    table = section + (descriptors + 1) * 20
    hint = table + (thunks + 1) * 4
    dll = hint + 16
    w32(b, o + 104, section); w32(b, o + 108, directory_size)
    t = o + 0xe0
    b[t:t + 5] = b'.data'
    for off, value in ((8, virtual), (12, section), (16, raw), (20, 0x200), (36, 0xc0000040)):
        w32(b, t + off, value)
    for i in range(descriptors):
        d = 0x200 + i * 20
        w32(b, d, table); w32(b, d + 12, dll); w32(b, d + 16, table)
    for i in range(thunks):
        w32(b, 0x200 + (table - section) + i * 4, hint)
    b[0x200 + (hint - section) + 2:0x200 + (hint - section) + 5] = b'Fn\0'
    b[0x200 + (dll - section):0x200 + (dll - section) + 6] = b'A.DLL\0'
    return b


def ne(module='KERNEL', identity='PRINTER', symbol='Foo', ordinal=23):
    b = bytearray(576); b[:2] = b'MZ'; w32(b, 60, 64); b[64:66] = b'NE'
    h = 64; b[h + 54] = 2; w16(b, h + 12, 0x8000); w16(b, h + 28, 2)
    w16(b, h + 30, 2); w16(b, h + 50, 4); w16(b, h + 62, 0x30a)
    for i, (sector, flags) in enumerate(((32, 0x100), (35, 1))):
        struct.pack_into('<HHHH', b, 128 + i * 8, sector, 16, flags, 16)
    at = 144
    w16(b, h + 34, 64); w16(b, h + 36, at - h); b[at:at + 4] = bytes(4); at += 4
    w16(b, h + 38, at - h)
    for text, entry_ordinal in ((identity, 0), ('Enable', 1), ('Data', 2), ('Constant', 3)):
        data = text.encode(); b[at] = len(data); at += 1
        b[at:at + len(data)] = data; at += len(data); w16(b, at, entry_ordinal); at += 2
    b[at] = 0; at += 1
    w16(b, h + 40, at - h); module_table = at; at += 4
    w16(b, h + 42, at - h); imported = at
    for i, text in enumerate((module, 'EMPTY')):
        w16(b, module_table + i * 2, at - imported)
        data = text.encode(); b[at] = len(data); b[at + 1:at + 1 + len(data)] = data; at += 1 + len(data)
    function = at - imported; data = symbol.encode(); b[at] = len(data)
    b[at + 1:at + 1 + len(data)] = data; at += 1 + len(data)
    w16(b, h + 4, at - h)
    entries = bytes((1, 1, 1, 0, 0, 1, 2, 1, 0, 0, 1, 254, 1, 7, 0, 0))
    b[at:at + len(entries)] = entries; w16(b, h + 6, len(entries))
    # Two independent linked import patches, each terminating at FFFF.
    w16(b, 512, 0xffff); w16(b, 516, 0xffff); w16(b, 528, 2)
    struct.pack_into('<BBHHH', b, 530, 3, 1, 0, 1, ordinal)
    struct.pack_into('<BBHHH', b, 538, 3, 2, 4, 1, function)
    return b


def binary_cases(test, binary, output):
    cases = []
    def case(label, source, change=None, error=0):
        data = bytearray(source)
        if change:
            change(data)
        cases.append((label, data, error))
    p, n = pe(), ne()
    case('pe', p); case('ne', n)
    for label, off, value, error in (
        ('machine', 68, 0x8664, errno.ENOEXEC), ('pe64', 88, 0x20b, errno.ENOEXEC),
        ('exe', 86, 0x102, errno.ENOEXEC), ('native', 156, 1, errno.ENOEXEC),
        ('console', 156, 3, errno.ENOEXEC), ('sections', 70, 97, errno.ENOEXEC)):
        case(label, p, lambda b, o=off, v=value: w16(b, o, v), -error)
    for label, off, value, error in (
        ('lfanew-wrap', 60, 0xffffffff, errno.ENOEXEC),
        ('image-limit', 144, 64 * 1024 * 1024, errno.EFBIG),
                ('import-table', 1024 + 12, 0xfffffffc, errno.ENOEXEC),
        ('ordinal-zero', 1024 + 84, 0x80000000, errno.ENOEXEC),
        ('ordinal-reserved', 1024 + 84, 0x80010001, errno.ENOEXEC),
        # fx-gta3: an OriginalFirstThunk outside the image now falls back to FirstThunk (ReactOS
        # LdrpSnapIAT), so the wrapping table is the address table.
        ('thunk-wrap', 1024 + 16, 0xfffffffc, errno.ENOEXEC),
        ('lookup-outside-image', 1024, 0xfffffffc, 0),
        ('export-wrap', 1024 + 256 + 16, 0xffffffff, errno.ENOEXEC),
        ('export-count', 1024 + 256 + 20, 4097, errno.E2BIG),
        ('export-name-count', 1024 + 256 + 24, 513, errno.E2BIG),
        ('export-unmapped', 1024 + 320, 7000, errno.ENOEXEC),
        ('duplicate-export', 1024 + 340, 8192 + 360, errno.EEXIST)):
        case(label, p, lambda b, o=off, v=value: w32(b, o, v), -error)
    # fx-gta3 round 2 (F1): the import walk ignores the directory Size, and so does the work
    # budget. Size 0 still loads an ordinary driver; with Size 0, more than NE_MAX_MODULES
    # descriptors or more than NE_MAX_RELOCS thunk reads are refused before the shared walk.
    # The 20000 x 65535 alias case cost 30.8 s of CPU before the fix; the per-case 30 s timeout
    # and the elapsed-time check below keep it quick.
    case('import-size-zero', p, lambda b: w32(b, 88 + 108, 0))
    case('import-size-zero-modules', alias_dll(257, 1, 0), error=-errno.E2BIG)
    case('import-size-zero-modules-256', alias_dll(256, 1, 0))
    case('import-size-zero-symbols', alias_dll(3, 3000, 0), error=-errno.E2BIG)
    case('import-size-zero-alias', alias_dll(20000, 65535, 0), error=-errno.E2BIG)
    case('import-sized-alias', alias_dll(20000, 65535, 20001 * 20), error=-errno.E2BIG)
    case('delay', p, lambda b: (w32(b, 88 + 96 + 13 * 8, 8192), w32(b, 88 + 100 + 13 * 8, 32)), -errno.EOPNOTSUPP)
    case('managed', p, lambda b: w32(b, 88 + 100 + 14 * 8, 72), -errno.ENOEXEC)
    case('core-import', p, lambda b: b.__setitem__(slice(1024 + 144, 1024 + 157), b'GDI32.DLL\0\0\0\0'))
    case('traversing-import', p, lambda b: b.__setitem__(slice(1024 + 144, 1024 + 157), b'..\\evil.dll\0\0'), -errno.EINVAL)
    # fx-gta3: EMPTY.DLL (empty lookup list) is skipped with its DLL, so the alias is put on the
    # module that is loaded; the skipped descriptor's name is still read and bounded.
    case('alias-import', p, lambda b: b.__setitem__(slice(1024 + 144, 1024 + 157), b'EVIL~1.DLL\0\0\0'), -errno.EINVAL)
    case('skipped-alias-import', p, lambda b: b.__setitem__(slice(1024 + 160, 1024 + 170), b'EVIL~1.DLL'))
    case('skipped-name-outside', p, lambda b: w32(b, 1024 + 32, 0x7ffffff0), -errno.ENOEXEC)
    case('bad-forward', p, lambda b: b.__setitem__(slice(1424, 1443), b'KERNEL32.#0\0' + bytes(7)), -errno.ENOEXEC)
    for label, off, value in (('ne-exe', 76, 0), ('ne-use32', 132, 0x2100),
                              ('ne-selfload', 76, 0x8800), ('ne-reloc-patch', 532, 15),
                              ('ne-reloc-module', 534, 3), ('ne-reloc-ordinal-zero', 536, 0),
                              ('ne-chain-cycle', 512, 0), ('ne-chain-overlap', 516, 0),
                              ('ne-chain-bounds', 512, 15), ('ne-entry-segment', 86, 3)):
        case(label, n, lambda b, o=off, v=value: w16(b, o, v), -errno.ENOEXEC)
    case('ne-os2', n, lambda b: b.__setitem__(118, 1), -errno.ENOEXEC)
    case('ne-name-control', n, lambda b: b.__setitem__(159, 10), -errno.EILSEQ)
    with tempfile.TemporaryDirectory(prefix='binary-', dir=output) as directory:
        path = Path(directory) / 'driver.bin'
        for label, data, error in cases:
            with test.subTest(binary=label):
                path.write_bytes(data)
                started = time.monotonic()
                run = subprocess.run([binary, str(path), str(error)], capture_output=True, text=True, timeout=30)
                elapsed = time.monotonic() - started
                test.assertEqual(run.returncode, 0, run.stdout + run.stderr)
                if label.startswith('import-size'):
                    test.assertLess(elapsed, 5, f'{label} took {elapsed:.1f} s')
                if not error:
                    test.assertIn(hashlib.sha256(data).hexdigest(), run.stdout)
                    if label in ('pe', 'ne'):
                        kind = 2 if label == 'pe' else 1
                        test.assertIn('EXPORT Enable 0 1 1 -', run.stdout)
                        test.assertIn('ORDINAL 4 -2 0 0', run.stdout)
                        if label == 'pe':
                            # fx-gta3: EMPTY.DLL's lookup list is empty, so the PE walk skips the
                            # descriptor and its DLL, as Wine 10.0 import_dll ("Skipping unused
                            # import") and the Win32 loader do; NE still lists every module.
                            test.assertIn('INFO 2 1 2 3 ', run.stdout)
                            test.assertNotIn('IMPORT 1 empty', run.stdout)
                        else:
                            test.assertIn('INFO 1 2 2 3 ', run.stdout)
                            test.assertIn('IMPORT 1 empty', run.stdout)
                        if label == 'pe':
                            test.assertIn('IMPORT 0 kernel32.dll GetVersion 0', run.stdout)
                            test.assertIn('IMPORT 0 kernel32.dll - 23', run.stdout)
                            test.assertIn('EXPORT enable -2 0 0 -', run.stdout)
                            test.assertIn('EXPORT Forward 0 4 2 KERNEL32.GetVersion', run.stdout)
                            test.assertIn('EXPORT Data 0 2 3 -', run.stdout)
                        else:
                            test.assertIn('IMPORT 0 kernel Foo 0', run.stdout)
                            test.assertIn('IMPORT 0 kernel - 23', run.stdout)
                            test.assertIn('EXPORT enable 0 1 1 -', run.stdout)
                            test.assertIn('EXPORT Constant 0 3 3 -', run.stdout)
        for source in (p, n):
            path.write_bytes(source)
            subprocess.run([binary, str(path), 'fuzz'], check=True, timeout=60)
    print(f'PASS {len(cases)} binary cases and 4096 malformed PE/NE inputs', flush=True)


def link_cases(test, binary, output):
    root, helper = pe(), pe()
    root[1168:1181] = b'HELPER.DLL\0\0\0'
    root[1202:1213] = b'Enable\0\0\0\0\0'
    w32(root, 1108, 0x80000002)
    w32(root, 1128, 0x80000002)
    # fx-gta3: 2 modules, not 4: EMPTY.DLL in the root and the helper has an empty lookup list and
    # is skipped with its DLL, as the Win32 loader and Wine 10.0 import_dll skip it.
    cases = [('ok', root, helper, 0, 'LINKS 2 4 1'),
             ('snapshot', root, helper, 0, 'LINKS 2 4 1')]
    for mode, error in (('missing-module', errno.ENOENT), ('duplicate', errno.EEXIST),
                        ('core-shadow', errno.EACCES), ('core-alias', errno.EACCES), ('noncanonical', errno.EINVAL),
                        ('path', errno.EINVAL), ('cancel', errno.ECANCELED),
                        ('positive', errno.EINVAL), ('no-host', errno.ENOENT),
                        ('missing-symbol', errno.ENOENT)):
        cases.append((mode, root, helper, -error, None))
    missing = bytearray(root); missing[1202:1213] = b'Absent\0\0\0\0\0'
    cases.append(('absent-package-export', missing, helper, -errno.ENOENT, None))
    case_sensitive = bytearray(root); case_sensitive[1202] = ord('e')
    cases.append(('case-sensitive-export', case_sensitive, helper, -errno.ENOENT, None))
    cycle = bytearray(helper); cycle[1424:1443] = b'HELPER.Forward\0' + bytes(4)
    cases.append(('forward-cycle', root, cycle, -errno.E2BIG, None))
    ordinal = bytearray(helper); ordinal[1424:1443] = b'KERNEL32.#23\0' + bytes(6)
    cases.append(('ordinal-forward', root, ordinal, 0, 'LINKS 2 4 1'))
    cross = ne()
    cases.append(('cross-format', root, cross, -errno.EOPNOTSUPP, None))
    stem = bytearray(root); stem[1168:1181] = b'HELPER\0' + bytes(6)
    cases.append(('ambiguous', stem, helper, -errno.EEXIST, None))
    cases.append(('extensionless', stem, helper, 0, 'LINKS 2 4 1'))
    # NE module resident identities may differ from package filenames.
    ne_root = ne(module='PRINTER', identity='ROOT', symbol='Enable', ordinal=1)
    cases.append(('ne-resident-alias', ne_root, ne(), 0, 'LINKS 4 4 0'))
    cases.append(('ne-core-identity', ne_root, ne(identity='KERNEL'), -errno.EACCES, None))
    cases.append(('ambiguous', ne_root, ne(), -errno.EEXIST, None))
    cycle_root = ne(module='HELPER', identity='ROOT', symbol='Enable', ordinal=1)
    cycle_helper = ne(module='ROOT', identity='HELPER', symbol='Enable', ordinal=1)
    cases.append(('ne-dependency-cycle', cycle_root, cycle_helper, 0, 'LINKS 4 4 0'))
    with tempfile.TemporaryDirectory(prefix='links-', dir=output) as directory:
        a, b = Path(directory) / 'driver.bin', Path(directory) / 'helper.bin'
        for mode, driver, dependency, error, expected in cases:
            with test.subTest(link=mode):
                a.write_bytes(driver); b.write_bytes(dependency)
                run = subprocess.run([binary, str(a), str(b), mode, str(error)],
                                     capture_output=True, text=True, timeout=30)
                test.assertEqual(run.returncode, 0, run.stdout + run.stderr)
                if expected:
                    test.assertIn(expected, run.stdout)
    print(f'PASS {len(cases)} complete import-graph cases', flush=True)
