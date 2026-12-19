"""fx-regcase: registry key and value names compare as Windows compares them.

Owner decision 2026-12-18: the registry stops using Unicode full case folding. Windows compares registry names one
UTF-16 code unit at a time after RtlUpcaseUnicodeChar (ReactOS sdk/lib/cmlib/cmname.c CmpCompareCompressedName,
CmpFindNameInList; Wine 10.0 dlls/ntdll/locale.c RtlCompareUnicodeStrings and server/registry.c find_subkey); the
table is Windows XP's (ntfs-3g libntfs-3g/unistr.c ntfs_upcase_table_build). sdk/libreg/upcase.h is the one
implementation; docs/design/registry-contract.md records the sources.

This test proves:
- the table the C function returns for every BMP unit is the Windows XP $UpCase table (the MD5 ntfs-3g records,
  6fa3db2468275286210751e869d36373), the header's rows are its canonical run encoding, ASCII maps a-z only, no unit
  at or above U+0080 maps below it, UTF-8 lengths are kept, surrogates and supplementary scalars map to themselves,
  and scripts/win32/registry_names.py (the hive table generators' identity) reads the same table;
- with Wine 10.0's NLS table on the host (build/external/wine-10.0/nls/l_intl.nls), every XP mapping is also Wine's
  except U+03C2 (final sigma, dropped after XP), and neither maps a non-ASCII unit to ASCII;
- apps/w32srv wr_equal and sdk/libreg reg_name_equal (extracted from their sources) are ciuki_reg_name_same, with
  the rows that changed (U+017F, U+212A, U+00DF, U+0131, U+0130, ligatures) and the rows that must not;
- every key and value name of the production hives (the machine hive with all component defaults, the hardware
  branch, the single-user profile hive, a secured server's primary and mounted user hives, built by the production
  w32srv code in tests/host/win32/registry_names_test.c) and of the image's native libreg roots compares the same
  under the retired Unicode full folding (Python str.casefold, the generator of the old casefold.h) and under the
  Windows comparison: the partition of the names is identical, globally and within every key. The harness itself
  checks that every name is found again under its ASCII case variants and that no two siblings are one name.

Order: the Win32 registry enumerates keys and values in insertion order and libreg serialises in list order, so no
stored order depends on the comparison; the generated component tables keep their str.casefold output order.
SPDX-License-Identifier: MIT"""
import hashlib
import importlib.util
import os
from pathlib import Path
import re
import struct
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
UPCASE = ROOT / 'sdk/libreg/upcase.h'
XP_UPCASE_MD5 = '6fa3db2468275286210751e869d36373'   # ntfs-3g unistr.c: "md5 for $UpCase from Winxp"
WINE_NLS = ROOT / 'build/external/wine-10.0/nls/l_intl.nls'
sys.path.insert(0, str(ROOT))


def function(path, start, first=None):
    """Lines of path from the line starting with `first` (or `start`) through the closing brace of the function
    whose header line starts with `start`."""
    lines = Path(path).read_text().split('\n')
    def find(prefix):
        hits = [i for i, line in enumerate(lines) if line.startswith(prefix)]
        if len(hits) != 1:
            raise AssertionError('%s: expected one line starting %r, found %d' % (path, prefix, len(hits)))
        return hits[0]
    begin, head = find(first or start), find(start)
    end = next(i for i in range(head, len(lines)) if lines[i] == '}')
    return '#line %d "%s"\n%s\n' % (begin + 1, path, '\n'.join(lines[begin:end + 1]))


def runs(table):
    """The canonical run encoding of a 65,536-entry table, as upcase.h renders it."""
    out = []
    for unit in range(65536):
        delta = table[unit] - unit
        if not delta:
            continue
        if out and out[-1][3] == delta:
            first, last, step, _ = out[-1]
            gap = unit - last
            if (first == last and gap in (1, 2)) or (first != last and gap == step):
                out[-1] = [first, unit, gap, delta]
                continue
        out.append([unit, unit, 1, delta])
    return out


def build(work, name, sources, extra=()):
    binary = work / name
    subprocess.run(['nice', '-n', '19', 'clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                    '-fsanitize=address,undefined', '-fno-sanitize-recover=all', *extra, *map(str, sources), '-o',
                    str(binary)], check=True, timeout=600)
    return binary


def run(binary, *args, timeout=600):
    result = subprocess.run([str(binary), *map(str, args)], capture_output=True, timeout=timeout,
                            env=dict(os.environ, ASAN_OPTIONS='detect_leaks=0'))
    return result


TABLE_DUMP = r'''
#include <stdio.h>
#include "upcase.h"
int main(void)
{
    for (uint32_t c = 0; c < 0x10000; c++) { uint16_t u = (uint16_t)ciuki_reg_upcase(c); fputc(u & 255, stdout); fputc(u >> 8, stdout); }
    for (uint32_t c = 0x10000; c <= 0x10ffff; c++) if (ciuki_reg_upcase(c) != c) { fprintf(stderr, "U+%X changed\n", (unsigned)c); return 1; }
    return 0;
}
'''

COMPARE = r'''
#include <stdio.h>
#include <string.h>
#include "upcase.h"
#include "registry_names.h"   /* driver-pack ownership names (fx-ndis): ciuki_reg_compare */
int wr_equal(const char *, const char *);
int reg_name_equal(const char *, const char *);
static unsigned failures;
#define FAIL(...) do { if (failures++ < 8) { fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); } } while (0)
static void check(const char *a, const char *b, int want)
{
    int x = ciuki_reg_name_same(a, b), y = wr_equal(a, b), z = reg_name_equal(a, b), r = ciuki_reg_name_same(b, a);
    int c = ciuki_reg_compare(a, 0, b, 0, 0), cr = ciuki_reg_compare(b, 0, a, 0, 0);
    if (x != want || y != want || z != want || r != want || c != want || cr != want)
        FAIL("[%s] [%s]: same %d wr_equal %d reg_name_equal %d reversed %d compare %d/%d, want %d", a, b, x, y, z, r, c, cr, want);
}
int main(void)
{
    static const struct { const char *a, *b; int same; } rows[] = {
        {"Software", "SOFTWARE", 1}, {"software\\classes", "SOFTWARE\\Classes", 1}, {".js", ".JS", 1}, {"", "", 1},
        {"a", "", 0}, {"ab", "a", 0}, {"_", "\x7f", 0}, {"[", "{", 0}, {"@", "`", 0}, {"^", "~", 0},
        /* the round-5 spellings: no longer the ASCII letters (Windows maps none of them to ASCII) */
        {".j\xc5\xbf", ".js", 0}, {"\xc5\xbf", "S", 0}, {".ln\xe2\x84\xaa", ".lnk", 0}, {"\xe2\x84\xaa", "K", 0},
        {"\xc3\x9f", "ss", 0}, {"\xc3\x9f", "SS", 0}, {"\xe1\xba\x9e", "\xc3\x9f", 0}, {"\xef\xac\x80", "ff", 0},
        {"\xef\xac\x81", "FI", 0}, {"\xef\xac\x85", "\xef\xac\x86", 0}, {"\xc4\xb1", "I", 0}, {"\xc4\xb0", "i", 0},
        {"\xc4\xb0", "\xc4\xb1", 0},
        /* one-to-one mappings Windows XP keeps */
        {"\xc3\xa9", "\xc3\x89", 1}, {"\xc3\xbf", "\xc5\xb8", 1}, {"\xce\xb1\xcf\x82", "\xce\x91\xce\xa3", 1},
        {"\xcf\x82", "\xcf\x83", 1}, {"\xd0\xb6", "\xd0\x96", 1}, {"\xef\xbd\x81", "\xef\xbc\xa1", 1},
        {"\xe2\x85\xb0", "\xe2\x85\xa0", 1}, {"\xe2\x93\x90", "\xe2\x92\xb6", 1}, {"\xe1\xb8\x81", "\xe1\xb8\x80", 1},
        /* not in the XP table (later Unicode or titlecase): unchanged */
        {"\xc7\x85", "\xc7\x86", 0}, {"\xc7\x85", "\xc7\x84", 0}, {"\xe2\xb0\xb0", "\xe2\xb0\x80", 0}, {"\xc2\xb5", "\xce\x9c", 0},
        {"\xc8\x99", "\xc8\x98", 0}, {"\xef\xbd\x81", "a", 0}, {"\xef\xbc\xa1", "A", 0},
        /* supplementary characters are two units without a mapping: only themselves */
        {"\xf0\x90\x90\xa8", "\xf0\x90\x90\x80", 0}, {"\xf0\x90\x90\xa8", "\xf0\x90\x90\xa8", 1}, {"\xf0\x9f\x8e\x89x", "\xf0\x9f\x8e\x89X", 1},
        /* no normalization: a precomposed letter is not its decomposition */
        {"\xc3\xa9", "e\xcc\x81", 0}, {"E\xcc\x81", "e\xcc\x81", 1},
        /* ill-formed UTF-8 never matches, not even itself */
        {"\xff", "\xff", 0}, {"\xc0\xaf", "\xc0\xaf", 0}, {"\xed\xa0\x80", "\xed\xa0\x80", 0}, {"a\xc3", "a\xc3", 0},
        {"x\xff", "x", 0}, {"\xf4\x90\x80\x80", "\xf4\x90\x80\x80", 0}};
    for (unsigned i = 0; i < sizeof(rows) / sizeof(*rows); i++) check(rows[i].a, rows[i].b, rows[i].same);
    if (ciuki_reg_name_same(NULL, "") || ciuki_reg_name_same("", NULL) || reg_name_equal(NULL, NULL)) FAIL("NULL matched");
    if (ciuki_reg_compare(NULL, 0, "", 0, 0) || ciuki_reg_compare("", 0, NULL, 0, 0)) FAIL("compare: NULL matched");
    /* The driver-pack records hold names in the system ACP (Windows-1252 on English/Italian installs):
     * the same comparison after conversion, and key prefixes end at a whole component. */
    static const struct { const char *a; int aa; const char *b; int ba; int prefix, same; } mixed[] = {
        {"\xe9", 1, "\xc3\x89", 0, 0, 1}, {"\xc9T\xc9", 1, "\xc3\xa9t\xc3\xa9", 0, 0, 1}, {"\xdf", 1, "SS", 0, 0, 0},
        {"\x9a", 1, "\xc5\xa0", 0, 0, 1}, {"\xff", 1, "\xc5\xb8", 0, 0, 1}, {"\x80", 1, "\xe2\x82\xac", 0, 0, 1},
        {"System\\CurrentControlSet\\Services\\E100B", 1, "SYSTEM\\currentcontrolset", 1, 1, 1},
        {"System\\CurrentControlSet", 1, "SYSTEM\\currentcontrolset", 1, 1, 1},
        {"System\\CurrentControlSetX", 1, "SYSTEM\\currentcontrolset", 1, 1, 0},
        {"Software\\Stra\xdf" "e", 1, "SOFTWARE\\STRASSE", 1, 1, 0}, {"Software\\Stra\xdf" "e", 1, "software\\stra\xc3\x9f", 0, 1, 0},
        {"Software\\Stra\xdf" "e\\x", 1, "software\\stra\xc3\x9f" "e", 0, 1, 1}, {"a\xc3", 0, "a\xc3", 0, 1, 0}};
    for (unsigned i = 0; i < sizeof(mixed) / sizeof(*mixed); i++)
        if (ciuki_reg_compare(mixed[i].a, mixed[i].aa, mixed[i].b, mixed[i].ba, mixed[i].prefix) != mixed[i].same)
            FAIL("compare row %u: want %d", i, mixed[i].same);
    /* Seeded random pairs: the three functions agree and the relation is symmetric. */
    static const char *const alphabet[] = {"a", "A", "s", "S", "k", "K", "z", "Z", "_", "\\", ".", "\xc3\xa9", "\xc3\x89", "\xc5\xbf",
        "\xe2\x84\xaa", "\xc3\x9f", "\xcf\x82", "\xcf\x83", "\xce\xa3", "\xef\xbd\x81", "\xef\xbc\xa1", "\xf0\x90\x90\xa8", "\xff", "\xc3"};
    unsigned long long state = 0x2545f4914f6cdd1dull; unsigned pairs = 0;
    for (unsigned r = 0; r < 200000; r++) {
        char a[40] = "", b[40] = ""; char *t[2] = {a, b};
        for (unsigned side = 0; side < 2; side++) {
            size_t at = 0; state ^= state << 13; state ^= state >> 7; state ^= state << 17;
            for (unsigned n = 1 + (unsigned)(state % 4), p = 0; p < n; p++) {
                state ^= state << 13; state ^= state >> 7; state ^= state << 17;
                const char *piece = alphabet[state % (sizeof(alphabet) / sizeof(*alphabet))]; size_t len = strlen(piece);
                if (at + len >= sizeof(a)) break;
                memcpy(t[side] + at, piece, len); at += len; t[side][at] = 0;
            }
        }
        int x = ciuki_reg_name_same(a, b);
        if (x != wr_equal(a, b) || x != reg_name_equal(a, b) || x != ciuki_reg_name_same(b, a) || x != ciuki_reg_compare(a, 0, b, 0, 0))
            FAIL("random pair %u", r);
        pairs++;
    }
    if (failures) { fprintf(stderr, "%u failures\n", failures); return 1; }
    printf("PASS registry comparison: %u rows, %u random pairs, wr_equal == reg_name_equal == ciuki_reg_name_same == ciuki_reg_compare\n",
           (unsigned)(sizeof(rows) / sizeof(*rows)), pairs);
    return 0;
}
'''


def wine_upcase():
    data = WINE_NLS.read_bytes()
    words = struct.unpack('<%dH' % (len(data) // 2), data)
    table = words[2:1 + words[1]]   # version word, then the uppercase table's size and data
    return [(c + table[table[table[c >> 8] + ((c >> 4) & 15)] + (c & 15)]) & 0xffff for c in range(65536)]


def unescape(text):
    return re.sub(r'%([0-9A-F]{2})', lambda m: chr(int(m.group(1), 16)), text)


class RegistryNamesTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        parent = ROOT / 'build/host'
        parent.mkdir(parents=True, exist_ok=True)
        cls.temp = tempfile.TemporaryDirectory(prefix='regnames-', dir=parent)
        cls.work = Path(cls.temp.name)
        (cls.work / 'dump.c').write_text(TABLE_DUMP)
        result = run(build(cls.work, 'table', [cls.work / 'dump.c'], ['-I', str(ROOT / 'sdk/libreg')]), timeout=120)
        if result.returncode:
            raise AssertionError(result.stderr.decode()[-2000:])
        cls.table = list(struct.unpack('<65536H', result.stdout))
        cls.raw = result.stdout

    @classmethod
    def tearDownClass(cls):
        cls.temp.cleanup()

    def test_table_is_windows_xp(self):
        table = self.table
        self.assertEqual(hashlib.md5(self.raw).hexdigest(), XP_UPCASE_MD5)
        self.assertEqual(sum(table[c] != c for c in range(65536)), 636)
        self.assertEqual([table[c] for c in range(128)], [c - 32 if 0x61 <= c <= 0x7a else c for c in range(128)])
        self.assertEqual([c for c in range(0x80, 0x10000) if table[c] < 0x80], [])
        self.assertEqual([c for c in range(0xd800, 0xe000) if table[c] != c], [])
        self.assertEqual([c for c in range(0x10000) if len(chr(c).encode('utf-8', 'surrogatepass')) !=
                          len(chr(table[c]).encode('utf-8', 'surrogatepass'))], [])
        for unit in (0x017f, 0x0131, 0x0130, 0x212a, 0x00df, 0x1e9e, 0x00b5, 0x01c5, *range(0xfb00, 0xfb07)):
            self.assertEqual(table[unit], unit, hex(unit))
        self.assertEqual((table[0x03c2], table[0x03c3], table[0x00ff], table[0xff41]), (0x03a3, 0x03a3, 0x0178, 0xff21))
        # The header's rows are the canonical encoding of exactly this table.
        text = UPCASE.read_text()
        body = text[text.index('runs[] = {'):text.index('};', text.index('runs[] = {'))]
        rows = [[int(a, 16), int(b, 16), int(s), int(d)] for a, b, s, d in
                re.findall(r'\{0x([0-9a-f]{4}), 0x([0-9a-f]{4}), (\d+), (-?\d+)\}', body)]
        self.assertEqual(rows, runs(table))
        self.assertIn(XP_UPCASE_MD5, text)
        # The generators' identity reads the same table.
        from scripts.win32 import registry_names
        self.assertEqual({c: u for c, u in enumerate(table) if c != u}, registry_names.table())
        self.assertEqual(registry_names.name_key('Software\\Classes\\.jſ K é \U00010428'),
                         'SOFTWARE\\CLASSES\\.Jſ K É \U00010428')

    def test_wine_casemap_agrees(self):
        if not WINE_NLS.is_file():
            self.skipTest('link build/external/wine-10.0 (fresh-worktree prerequisite)')
        wine = wine_upcase()
        self.assertEqual([c for c in range(0x80, 0x10000) if wine[c] < 0x80], [])
        xp_only = [c for c in range(65536) if self.table[c] != c and self.table[c] != wine[c]]
        self.assertEqual(xp_only, [0x03c2])
        self.assertEqual(wine[0x03c2], 0x03c2)

    def test_comparison(self):
        head = '#include <stdint.h>\n#include <stddef.h>\n#include <string.h>\n#include "upcase.h"\n'
        (self.work / 'w32srv.c').write_text(head + function(ROOT / 'apps/w32srv/registry.c', 'int wr_equal('))
        (self.work / 'libreg.c').write_text(head + function(ROOT / 'sdk/libreg/registry.c', 'int reg_name_equal('))
        (self.work / 'compare.c').write_text(COMPARE)
        binary = build(self.work, 'compare', [self.work / n for n in ('compare.c', 'w32srv.c', 'libreg.c')],
                       ['-I', str(ROOT / 'sdk/libreg'), '-I', str(ROOT / 'sdk/private')])
        result = run(binary, timeout=300)
        print(result.stdout.decode()[-1000:], end='')
        self.assertEqual(result.returncode, 0, result.stderr.decode()[-3000:])
        # Every implementation goes through the shared header; the Unicode full folding table is gone.
        self.assertFalse((ROOT / 'sdk/libreg/casefold.h').exists())
        for path, call in (('apps/w32srv/registry.c', 'return ciuki_reg_name_same(a, b);'),
                           ('sdk/libreg/registry.c', 'return ciuki_reg_name_same(a, b);'),
                           ('apps/libdeskui/clipstore.c', 'return ciuki_reg_name_same(a,b);')):
            self.assertIn(call, (ROOT / path).read_text(), path)

    def test_production_hive_names(self):
        sources = [ROOT / 'tests/host/win32/registry_names_test.c'] + \
                  [ROOT / 'apps/w32srv' / (n + '.c') for n in ('registry', 'storage', 'defaults', 'directory', 'protocol', 'posix_io')]
        binary = build(self.work, 'hives', sources,
                       ['-DW32_HOST_MODEL', '-Wno-unused-parameter', '-Wno-sign-compare', '-pthread',
                        '-I', str(ROOT / 'apps/w32srv'), '-I', str(ROOT / 'sdk/win32/include'), '-I', str(ROOT / 'src/kernel/include')])
        plain, secure, dump = self.work / 'plain', self.work / 'secure', self.work / 'names.txt'
        plain.mkdir(); secure.mkdir()
        result = run(binary, plain, secure, dump)
        print(result.stdout.decode()[-1000:], end='')
        self.assertEqual(result.returncode, 0, result.stderr.decode()[-3000:])
        groups = {}   # (server and hive, parent path or key path, 'K' or 'V') -> names
        for line in dump.read_text(encoding='utf-8', errors='surrogateescape').splitlines():
            kind, hive, *rest = line.split('\t')
            if kind == 'K':
                parent, _, name = unescape(rest[0]).rpartition('\\')
                groups.setdefault((hive, parent, 'K'), set()).add(name)
            else:
                groups.setdefault((hive, unescape(rest[0]), 'V'), set()).add(unescape(rest[1]))
        # The image's native libreg roots (scripts/build_image.py registry_payloads).
        spec = importlib.util.spec_from_file_location('regnames_build_image', ROOT / 'scripts/build_image.py')
        image = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(image)
        native = self.work / 'native'
        roots, _ = image.registry_payloads(native)
        self.assertEqual(len(roots), 2)
        for path in sorted(native.glob('*.reg')):
            key = None
            for line in path.read_text(encoding='utf-8').splitlines():
                if line.startswith('['):
                    key = line[1:line.rindex(']')]
                    parent, _, name = key.rpartition('\\')
                    groups.setdefault(('native', parent, 'K'), set()).add(name)
                elif key and '=' in line and not line.startswith(';'):
                    groups.setdefault(('native', key, 'V'), set()).add(line.split('=', 1)[0].strip().strip('"'))
        from scripts.win32 import registry_names
        names = set().union(*groups.values())
        old_classes, new_classes = {}, {}
        for name in names:
            old_classes.setdefault(name.casefold(), set()).add(name)
            new_classes.setdefault(registry_names.name_key(name), set()).add(name)
        partition = lambda classes: sorted(sorted(c) for c in classes.values())
        self.assertEqual(partition(old_classes), partition(new_classes))
        for where, members in groups.items():   # within a key: every name distinct under both rules
            self.assertEqual(len({m.casefold() for m in members}), len(members), where)
            self.assertEqual(len({registry_names.name_key(m) for m in members}), len(members), where)
        non_ascii = sorted(n for n in names if not n.isascii())
        print('registry names: %d distinct names in %d keys, %d non-ASCII, same partition under full folding and '
              'the Windows comparison' % (len(names), len(groups), len(non_ascii)))


if __name__ == '__main__':
    unittest.main()
