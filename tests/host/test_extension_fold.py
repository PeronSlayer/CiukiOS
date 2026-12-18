"""fx-f9update round 5 (review r4 finding 1): extension checks fold case as the registry does.

The shell resolves a file's type through HKCR (HKLM\\Software\\Classes), whose key names the registry compares
with Unicode 16 default full case folding (apps/w32srv/registry.c wr_equal, sdk/libreg/registry.c
reg_name_equal, table sdk/libreg/casefold.h from https://www.unicode.org/Public/16.0.0/ucd/CaseFolding.txt).
Mail's program/script list and the shell's shortcut checks compared with ASCII strcasecmp, so "x.j<U+017F>"
(HKCR\\.js, JSFile) and "x.ln<U+212A>" (lnkfile) passed them. Every such check now uses
sdk/libreg/extfold.h.

This test proves that helper equal to the registry's own comparison:
- the eleven non-ASCII scalars whose full folding is ASCII are derived from casefold.h and must be the
  helper's table exactly (a regenerated table that adds one fails here);
- for every Unicode scalar, alone and inside extension-shaped names, and for 300,000 seeded random names
  (the eleven, ASCII, near misses, ill-formed UTF-8), ciuki_reg_name_is gives the result of wr_equal and of
  reg_name_equal (both extracted verbatim from their sources) against ASCII targets; the UTF-16 variant
  agrees for every BMP unit;
- a source guard: no case-insensitive comparison of a dotted extension literal whose text the eleven can
  produce ("s", "k", "ff", "fi", "fl") remains in the native programs, except the audited ones below.
SPDX-License-Identifier: MIT"""
import os
from pathlib import Path
import re
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
CASEFOLD = ROOT / 'sdk/libreg/casefold.h'
EXTFOLD = ROOT / 'sdk/libreg/extfold.h'


def function(path, start, first=None):
    """Lines of path from the line starting with `first` (or `start`) through the closing brace of the
    function whose header line starts with `start`."""
    lines = Path(path).read_text().split('\n')
    def find(prefix):
        hits = [i for i, line in enumerate(lines) if line.startswith(prefix)]
        if len(hits) != 1:
            raise AssertionError('%s: expected one line starting %r, found %d' % (path, prefix, len(hits)))
        return hits[0]
    begin, head = find(first or start), find(start)
    end = next(i for i in range(head, len(lines)) if lines[i] == '}')
    return '#line %d "%s"\n%s\n' % (begin + 1, path, '\n'.join(lines[begin:end + 1]))


def ascii_foldings():
    """{scalar: folding} for every non-ASCII scalar whose casefold.h folding is ASCII only."""
    rows = re.findall(r'\{0x([0-9a-f]+), \{0x([0-9a-f]+),0x([0-9a-f]+),0x([0-9a-f]+)\}\}', CASEFOLD.read_text())
    assert len(rows) > 1500, len(rows)
    out = {}
    for source, *target in rows:
        scalar, target = int(source, 16), [int(t, 16) for t in target if int(t, 16)]
        if scalar >= 0x80 and all(t < 0x80 for t in target):
            out[scalar] = ''.join(map(chr, target))
    return out


HARNESS = r'''
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "extfold.h"
#include "casefold.h"
int wr_equal(const char *, const char *);
int reg_name_equal(const char *, const char *);
static unsigned failures;
#define FAIL(...) do { if (failures++ < 8) { fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); } } while (0)
static size_t enc(uint32_t c, char *o)
{
    if (c < 0x80) { o[0] = (char)c; return 1; }
    if (c < 0x800) { o[0] = (char)(0xc0 | c >> 6); o[1] = (char)(0x80 | (c & 63)); return 2; }
    if (c < 0x10000) { o[0] = (char)(0xe0 | c >> 12); o[1] = (char)(0x80 | ((c >> 6) & 63)); o[2] = (char)(0x80 | (c & 63)); return 3; }
    o[0] = (char)(0xf0 | c >> 18); o[1] = (char)(0x80 | ((c >> 12) & 63)); o[2] = (char)(0x80 | ((c >> 6) & 63)); o[3] = (char)(0x80 | (c & 63)); return 4;
}
/* The ASCII folding of c by the registry's table, or 0 when it has none. */
static int table_ascii(uint32_t c, char *out)
{
    size_t lo = 0, hi = sizeof(folds) / sizeof(*folds);
    while (lo < hi) { size_t m = (lo + hi) / 2; if (folds[m].from < c) lo = m + 1; else hi = m; }
    if (lo == sizeof(folds) / sizeof(*folds) || folds[lo].from != c) return 0;
    size_t n = 0;
    for (unsigned i = 0; i < 3 && folds[lo].to[i]; i++) { if (folds[lo].to[i] >= 0x80) return 0; out[n++] = (char)folds[lo].to[i]; }
    out[n] = 0; return 1;
}
static const char *const targets[] = {"ss", "s", "k", "ff", "fi", "fl", "ffi", "ffl", "st", "a", "", "SS", "K", "Fi", NULL};
static const char *const lists[] = {   /* Mail's list (apps/mail/attachment_open.h) and the shell's types */
    "ade", "adp", "app", "asp", "bas", "bat", "cer", "chm", "cmd", "com", "cpl", "crt", "csh", "der", "dll", "exe", "fxp",
    "hlp", "hta", "inf", "ins", "isp", "its", "js", "jse", "ksh", "lnk", "mad", "maf", "mag", "mam", "maq", "mar", "mas",
    "mat", "mau", "mav", "maw", "mda", "mdb", "mde", "mdt", "mdw", "mdz", "msc", "msh", "msi", "msp", "mst", "ocx", "ops",
    "pcd", "pif", "prf", "prg", "pst", "reg", "scf", "scr", "sct", "shb", "shs", "sys", "tmp", "url", "vb", "vbe", "vbs",
    "vxd", "ws", "wsc", "wsf", "wsh", "xnk", "desktop", "sh", "elf", "ciuki", "tiff", "sf2", "iso", "json", "csv", "asm",
    "LNK", "Js", "ss", "st", "ffl", NULL};
static void compare3(const char *name, const char *target)
{
    int a = ciuki_reg_name_is(name, target), b = wr_equal(name, target), c = reg_name_equal(name, target);
    if (a != b || a != c) {
        char hex[64] = ""; for (size_t i = 0; name[i] && i < 20; i++) snprintf(hex + 3 * i, 4, "%02x ", (unsigned char)name[i]);
        FAIL("name [%s] target %s: helper %d wr_equal %d reg_name_equal %d", hex, target, a, b, c);
    }
}
int main(void)
{
    unsigned special = 0, compared = 0;
    for (uint32_t c = 0x80; c <= 0x10ffff; c++) {
        if (c >= 0xd800 && c <= 0xdfff) continue;
        char s[8], want[8]; size_t n = enc(c, s); s[n] = 0;
        int has = table_ascii(c, want);
        size_t got_n = 0; const char *got = ciuki_reg_ascii_folding((const unsigned char *)s, n, &got_n);
        if (has != (got != NULL) || (has && (strcmp(want, got) || got_n != n))) FAIL("U+%04X: table %s helper %s", (unsigned)c, has ? want : "-", got ? got : "-");
        if (got && ciuki_reg_ascii_folding((const unsigned char *)s, n - 1, &got_n)) FAIL("U+%04X: matched a truncated sequence", (unsigned)c);
        special += has;
        if (c <= 0xffff) {
            const char *g16 = ciuki_reg_ascii_folding_u16((uint16_t)c);
            if (has != (g16 != NULL) || (has && strcmp(want, g16))) FAIL("U+%04X: UTF-16 helper %s", (unsigned)c, g16 ? g16 : "-");
        }
        for (const char *const *t = targets; *t; t++) {
            compare3(s, *t); compared++;
            if (c <= 0xffff) {
                uint16_t w[2] = {(uint16_t)c, 0};
                if (ciuki_reg_name_is_u16(w, *t) != wr_equal(s, *t)) FAIL("U+%04X UTF-16 vs %s", (unsigned)c, *t);
            }
        }
        char x[16];
        snprintf(x, sizeof(x), "j%s", s); compare3(x, "js");
        snprintf(x, sizeof(x), "%sh", s); compare3(x, "sh");
        snprintf(x, sizeof(x), "ln%s", s); compare3(x, "lnk");
        snprintf(x, sizeof(x), "de%sktop", s); compare3(x, "desktop");
        snprintf(x, sizeof(x), "m%s", s); compare3(x, "mst");
        compared += 5;
    }
    if (special != 11) FAIL("%u non-ASCII scalars fold to ASCII, expected 11", special);
    for (unsigned c = 1; c < 128; c++) {
        char s[2] = {(char)c, 0};
        for (const char *const *t = targets; *t; t++) compare3(s, *t);
        uint16_t w[2] = {(uint16_t)c, 0};
        for (const char *const *t = targets; *t; t++) if (ciuki_reg_name_is_u16(w, *t) != wr_equal(s, *t)) FAIL("ASCII %u UTF-16", c);
    }
    for (unsigned c = 0xd800; c <= 0xdfff; c++) { uint16_t w[2] = {(uint16_t)c, 0}; if (ciuki_reg_name_is_u16(w, "s")) FAIL("surrogate %04X", c); }
    /* Seeded random names over the eleven, ASCII, near misses and ill-formed sequences, against every list entry. */
    static const char *const alphabet[] = {"s", "S", "k", "K", "f", "F", "i", "I", "l", "L", "t", "T", "h", "j", "J", "v", "b", "w", "m", "n", "e", "c", "o", "p", "x", ".",
        "\xc3\x9f", "\xc5\xbf", "\xe1\xba\x9e", "\xe2\x84\xaa", "\xef\xac\x80", "\xef\xac\x81", "\xef\xac\x82", "\xef\xac\x83", "\xef\xac\x84", "\xef\xac\x85", "\xef\xac\x86",
        "\xc5\x9b", "\xc4\xb0", "\xe1\xba\x9b", "\xd0\x9a", "\xef\xac\x87", "\xef\xac\x93", "\xc3\x9e", "\xc4\xb1",
        "\xc5", "\xef\xac", "\xff", "\xc0\xaf", "\xed\xa0\x80", "\xf0\x9f\x8e\x89", "\xe2\x84", "\xc3"};
    uint64_t state = 0x9e3779b97f4a7c15u; unsigned randoms = 0;
    for (unsigned r = 0; r < 300000; r++) {
        char name[48] = ""; size_t at = 0;
        state ^= state << 13; state ^= state >> 7; state ^= state << 17;
        unsigned pieces = 1 + (unsigned)(state % 5);
        for (unsigned p = 0; p < pieces; p++) {
            state ^= state << 13; state ^= state >> 7; state ^= state << 17;
            const char *piece = alphabet[state % (sizeof(alphabet) / sizeof(*alphabet))]; size_t n = strlen(piece);
            if (at + n >= sizeof(name)) break;
            memcpy(name + at, piece, n); at += n; name[at] = 0;
        }
        for (const char *const *t = lists; *t; t++) compare3(name, *t);
        randoms++;
    }
    /* The rows the directive names, and the suffix helpers. */
    static const struct { const char *name, *target; int equal; } rows[] = {
        {"\xc3\x9f", "ss", 1}, {"\xc3\x9f", "s", 0}, {"\xc5\xbf", "s", 1}, {"\xe1\xba\x9e", "ss", 1}, {"\xe2\x84\xaa", "k", 1},
        {"\xef\xac\x80", "ff", 1}, {"\xef\xac\x81", "fi", 1}, {"\xef\xac\x82", "fl", 1}, {"\xef\xac\x83", "ffi", 1}, {"\xef\xac\x84", "ffl", 1},
        {"\xef\xac\x85", "st", 1}, {"\xef\xac\x86", "st", 1}, {"\xef\xac\x86", "ST", 1}, {"j\xc5\xbf", "js", 1}, {"ln\xe2\x84\xaa", "lnk", 1},
        {"vb\xc5\xbf", "vbs", 1}, {"m\xef\xac\x85", "mst", 1}, {"\xc5\xbf\xc5\xbf", "ss", 1}, {"\xc3\x9f", "SS", 1}, {"j\xc5\x9b", "js", 0},
        {"\xe2\x84\xaa", "K", 1}, {"\xc4\xb0", "i", 0}, {"exe", "EXE", 1}, {"ex", "exe", 0}, {"exee", "exe", 0}, {"", "", 1}};
    for (unsigned i = 0; i < sizeof(rows) / sizeof(*rows); i++) {
        if (ciuki_reg_name_is(rows[i].name, rows[i].target) != rows[i].equal) FAIL("row %u", i);
        compare3(rows[i].name, rows[i].target);
    }
    static const struct { const char *name, *suffix; long at; } suffixes[] = {
        {"x.lnk", ".lnk", 1}, {"/a/b/x.ln\xe2\x84\xaa", ".lnk", 6}, {"/a.lnk/x", ".lnk", -1}, {"C:\\d.lnk\\x", ".lnk", -1}, {"x.lnk.bak", ".lnk", -1},
        {".lnk", ".lnk", 0}, {"x.LNK", ".lnk", 1}, {"x", ".lnk", -1}, {"x.", ".lnk", -1}, {"x.ciu\xe2\x84\xaai", ".ciuki", 1}};
    for (unsigned i = 0; i < sizeof(suffixes) / sizeof(*suffixes); i++) {
        const char *p = ciuki_reg_suffix(suffixes[i].name, suffixes[i].suffix);
        long at = p ? (long)(p - suffixes[i].name) : -1;
        if (at != suffixes[i].at) FAIL("suffix %u: %ld", i, at);
    }
    static const char *const in_list[] = {"exe", "lnk", NULL};
    if (!ciuki_reg_extension_in("ln\xe2\x84\xaa", in_list) || ciuki_reg_extension_in("ln", in_list) || ciuki_reg_extension_in(NULL, in_list)) FAIL("extension_in");
    if (failures) { fprintf(stderr, "%u failures\n", failures); return 1; }
    printf("PASS extension fold: 11 ASCII-folding scalars, %u scalar comparisons, %u random names, equal to wr_equal and reg_name_equal\n", compared, randoms);
    return 0;
}
'''

# Case-insensitive comparisons of a dotted extension literal the eleven can produce, audited as outside the
# class (the result never decides how HKCR resolves a name to a program, script or shortcut) or as a
# documented remaining gap. Path -> literals.
AUDITED = {
    'apps/accessories/help_chm.c': {'.hhk'},              # an index file inside a CHM help file
    'apps/control/programs.c': {'.isu'},                  # an uninstaller's log argument, parsed, never opened by type
    'apps/desktop/client.c': {'.sf2'},                    # SoundFont install admission (Control Panel), not a program type
    'apps/desktop/soundfont.c': {'.sf2', '.sf3'},         # SoundFont bank files
    'apps/files/app.c': {'.sf2', '.sf3', '.xls'},         # Install SoundFont verb; Office document preview
    'apps/desktop/folder.c': {'.xls'},                    # Office document preview
    'apps/files/thumbnails.inc': {'.xls'},                # Office document thumbnail
    'apps/files/recycle.inc': {'.bak', '.lck'},           # the Recycle Bin's own files
    'apps/printers/main.c': {'.csv'},                     # the export file the user names
    'sdk/win32/twain_discovery.inc': {'.ds'},             # TWAIN data source modules in the TWAIN folder
    'sdk/win32/wsh_settings.inc': {'.wsh'},               # remaining gap: WSH settings recursion guard (PE build)
}
CALL = re.compile(r'\b(strn?casecmp|_?stricmp|w32_stricmp|_?wcsn?icmp|lstrcmpi[AW]?|ascii_equal|compare|same)\s*\('
                  r'[^;{}]*?L?"(\.[A-Za-z0-9]{1,10})"')
FOLDABLE = re.compile(r's|k|ff|fi|fl', re.I)


class ExtensionFoldTests(unittest.TestCase):
    def test_table_is_derived_from_casefold(self):
        derived = ascii_foldings()
        self.assertEqual(len(derived), 11, derived)
        self.assertTrue(all(c <= 0xffff for c in derived))
        text = EXTFOLD.read_text()
        rows = re.findall(r'\{\{(0x[0-9a-f]+), (0x[0-9a-f]+), (0x[0-9a-f]+|0)\}, ([23]), (0x[0-9a-f]+), "([a-z]+)"\}', text)
        table = {}
        for b0, b1, b2, n, scalar, fold in rows:
            data = bytes(int(b, 16) for b in (b0, b1, b2))[:int(n)]
            self.assertEqual(data, chr(int(scalar, 16)).encode(), scalar)
            table[int(scalar, 16)] = fold
        self.assertEqual(table, derived)
        for scalar, fold in derived.items():   # the UTF-16 switch and the header comment name each one
            self.assertRegex(text, r'case 0x%04x:[^\n]*return "%s"|case 0x%04x: case[^\n]*return "%s"' % (scalar, fold, scalar, fold))
            self.assertIn('U+%04X %s' % (scalar, fold), text)

    def test_helper_equals_registry(self):
        parent = ROOT / 'build/host'
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='extfold-', dir=parent) as temp:
            work = Path(temp)
            head = '#include <stdint.h>\n#include <stddef.h>\n#include <string.h>\n#include "casefold.h"\n'
            (work / 'w32srv.c').write_text(head + function(ROOT / 'apps/w32srv/registry.c', 'static uint32_t scalar(const char **p)')
                                           + function(ROOT / 'apps/w32srv/registry.c', 'int wr_equal(', 'struct cursor {'))
            (work / 'libreg.c').write_text(head + function(ROOT / 'sdk/libreg/registry.c', 'static uint32_t scalar(const char **text)')
                                           + function(ROOT / 'sdk/libreg/registry.c', 'int reg_name_equal(', 'struct fold_cursor {'))
            (work / 'main.c').write_text(HARNESS)
            binary = work / 'extfold'
            subprocess.run(['nice', '-n', '19', 'clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                            '-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-I', str(ROOT / 'sdk/libreg'),
                            str(work / 'main.c'), str(work / 'w32srv.c'), str(work / 'libreg.c'), '-o', str(binary)],
                           check=True, timeout=300)
            result = subprocess.run([str(binary)], capture_output=True, text=True, timeout=600,
                                    env=dict(os.environ, ASAN_OPTIONS='detect_leaks=0'))
            print(result.stdout[-2000:], end='')
            self.assertEqual(result.returncode, 0, result.stderr[-3000:])
            self.assertIn('PASS extension fold', result.stdout)

    def test_no_ascii_only_extension_check_left(self):
        found = {}
        for base in ('apps', 'sdk/win32', 'sdk/netsurf/port', 'sdk/libciuki', 'src/shared'):
            for path in sorted((ROOT / base).rglob('*')):
                if path.suffix not in ('.c', '.h', '.inc') or not path.is_file():
                    continue
                for line in path.read_text(errors='replace').splitlines():
                    for match in CALL.finditer(line):
                        if FOLDABLE.search(match.group(2)):
                            found.setdefault(str(path.relative_to(ROOT)), set()).add(match.group(2))
        self.assertEqual(found, AUDITED)
        # shell32's icon and type-name helper compares bare extensions with its own ASCII 'same' (remaining gap,
        # display only: the PE build is not part of this round); Files' launch resolver no longer uses compare().
        icons = (ROOT / 'sdk/win32/shell/icons.c').read_text()
        self.assertEqual(len(re.findall(r'same\(ext,"lnk"\)', icons)), 2)
        launch = (ROOT / 'apps/files/operations.inc').read_text()
        self.assertNotRegex(launch, r'compare\(ext,"(lnk|pif|exe|com|bat)"\)')


if __name__ == '__main__':
    unittest.main()
