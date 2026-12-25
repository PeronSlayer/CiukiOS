"""fx-f9update round 5 (review r4 finding 1), fx-regcase: extension checks compare as the registry does.

The shell resolves a file's type through HKCR (HKLM\\Software\\Classes). Every check that decides from an extension
whether a file is a program, a script or a shortcut uses sdk/libreg/extfold.h, so it cannot disagree with that
lookup. fx-regcase (owner decision 2026-12-18): the registry compares names as Windows does, one UTF-16 unit at a time
after the Windows XP uppercase table (sdk/libreg/upcase.h, apps/w32srv/registry.c wr_equal, sdk/libreg/registry.c
reg_name_equal). That table maps no non-ASCII unit to ASCII, so against an ASCII extension the comparison is ASCII
case-insensitive and extfold.h is exactly that: "x.j<U+017F>" is not .js and "x.ln<U+212A>" is not .lnk, as on
Windows XP.

This test proves that helper equal to the registry's own comparison:
- the reduction is derived from upcase.h: no unit at or above U+0080 uppercases below it and ASCII maps a-z only
  (a table that maps one to ASCII fails here), and extfold.h carries no folding table of its own;
- for every Unicode scalar, alone and inside extension-shaped names, and for 300,000 seeded random names (the
  retired round-5 spellings, ASCII, near misses, ill-formed UTF-8), ciuki_reg_name_is gives the result of wr_equal
  and of reg_name_equal (both extracted verbatim from their sources) against ASCII targets; the UTF-16 variant
  agrees for every BMP unit; Files' property_suffix (extracted) agrees with ciuki_reg_suffix;
- a source guard: no case-insensitive comparison of a dotted extension literal in the round-5 scope (literals
  containing "s", "k", "ff", "fi" or "fl", the extensions Unicode full folding could reach) remains in the native
  programs or in the C the Win32 build scripts generate (scripts/win32/*.py), directly or through the wrappers
  property_suffix and fm_same_path, except the audited ones below; property_suffix must route through the helper.
SPDX-License-Identifier: MIT"""
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
UPCASE = ROOT / 'sdk/libreg/upcase.h'
EXTFOLD = ROOT / 'sdk/libreg/extfold.h'
sys.path.insert(0, str(ROOT))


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


def one_liner(path, header):
    """A function of path whose header line starts with `header`, through the first line that ends with '}'."""
    lines = Path(path).read_text().split('\n')
    hits = [i for i, line in enumerate(lines) if line.startswith(header)]
    if len(hits) != 1:
        raise AssertionError('%s: expected one line starting %r, found %d' % (path, header, len(hits)))
    end = next(i for i in range(hits[0], len(lines)) if lines[i].rstrip().endswith('}'))
    return '#line %d "%s"\n%s\n' % (hits[0] + 1, path, '\n'.join(lines[hits[0]:end + 1]))


HARNESS = r'''
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "extfold.h"
int wr_equal(const char *, const char *);
int reg_name_equal(const char *, const char *);
int property_suffix(const char *, const char *);
static unsigned failures;
#define FAIL(...) do { if (failures++ < 8) { fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); } } while (0)
static size_t enc(uint32_t c, char *o)
{
    if (c < 0x80) { o[0] = (char)c; return 1; }
    if (c < 0x800) { o[0] = (char)(0xc0 | c >> 6); o[1] = (char)(0x80 | (c & 63)); return 2; }
    if (c < 0x10000) { o[0] = (char)(0xe0 | c >> 12); o[1] = (char)(0x80 | ((c >> 6) & 63)); o[2] = (char)(0x80 | (c & 63)); return 3; }
    o[0] = (char)(0xf0 | c >> 18); o[1] = (char)(0x80 | ((c >> 12) & 63)); o[2] = (char)(0x80 | ((c >> 6) & 63)); o[3] = (char)(0x80 | (c & 63)); return 4;
}
static const char *const targets[] = {"ss", "s", "k", "ff", "fi", "fl", "ffi", "ffl", "st", "a", "", "SS", "K", "Fi", "\x7f", "_", NULL};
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
    unsigned compared = 0;
    for (uint32_t c = 0x80; c <= 0x10ffff; c++) {
        if (c >= 0xd800 && c <= 0xdfff) continue;
        char s[8]; size_t n = enc(c, s); s[n] = 0;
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
        snprintf(x, sizeof(x), "x.ln%s", s);
        if (!!property_suffix(x, ".lnk") != !!ciuki_reg_suffix(x, ".lnk") || ciuki_reg_suffix(x, ".lnk")) FAIL("U+%04X: x.ln? is a shortcut", (unsigned)c);
        compared += 6;
    }
    for (unsigned c = 1; c < 128; c++) {
        char s[2] = {(char)c, 0};
        for (const char *const *t = targets; *t; t++) compare3(s, *t);
        uint16_t w[2] = {(uint16_t)c, 0};
        for (const char *const *t = targets; *t; t++) if (ciuki_reg_name_is_u16(w, *t) != wr_equal(s, *t)) FAIL("ASCII %u UTF-16", c);
    }
    for (unsigned c = 0xd800; c <= 0xdfff; c++) { uint16_t w[2] = {(uint16_t)c, 0}; if (ciuki_reg_name_is_u16(w, "s")) FAIL("surrogate %04X", c); }
    /* Seeded random names over the retired round-5 spellings, ASCII, near misses and ill-formed sequences. */
    static const char *const alphabet[] = {"s", "S", "k", "K", "f", "F", "i", "I", "l", "L", "t", "T", "h", "j", "J", "v", "b", "w", "m", "n", "e", "c", "o", "p", "x", ".",
        "\xc3\x9f", "\xc5\xbf", "\xe1\xba\x9e", "\xe2\x84\xaa", "\xef\xac\x80", "\xef\xac\x81", "\xef\xac\x82", "\xef\xac\x83", "\xef\xac\x84", "\xef\xac\x85", "\xef\xac\x86",
        "\xc5\x9b", "\xc4\xb0", "\xe1\xba\x9b", "\xd0\x9a", "\xef\xac\x87", "\xef\xac\x93", "\xc3\x9e", "\xc4\xb1", "\xef\xbc\xb3", "\xef\xbd\x93",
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
    /* The rows round 5 named, now with Windows' answer, and the suffix helpers. */
    static const struct { const char *name, *target; int equal; } rows[] = {
        {"\xc3\x9f", "ss", 0}, {"\xc3\x9f", "s", 0}, {"\xc5\xbf", "s", 0}, {"\xe1\xba\x9e", "ss", 0}, {"\xe2\x84\xaa", "k", 0},
        {"\xef\xac\x80", "ff", 0}, {"\xef\xac\x81", "fi", 0}, {"\xef\xac\x82", "fl", 0}, {"\xef\xac\x83", "ffi", 0}, {"\xef\xac\x84", "ffl", 0},
        {"\xef\xac\x85", "st", 0}, {"\xef\xac\x86", "st", 0}, {"\xef\xac\x86", "ST", 0}, {"j\xc5\xbf", "js", 0}, {"ln\xe2\x84\xaa", "lnk", 0},
        {"vb\xc5\xbf", "vbs", 0}, {"m\xef\xac\x85", "mst", 0}, {"\xc5\xbf\xc5\xbf", "ss", 0}, {"\xc3\x9f", "SS", 0}, {"j\xc5\x9b", "js", 0},
        {"\xe2\x84\xaa", "K", 0}, {"\xc4\xb0", "i", 0}, {"\xc4\xb1", "I", 0}, {"\xef\xbd\x93", "s", 0}, {"exe", "EXE", 1}, {"ex", "exe", 0},
        {"exee", "exe", 0}, {"", "", 1}, {"Js", "js", 1}, {"LnK", "lnk", 1}, {"DESKTOP", "desktop", 1}, {"_", "\x7f", 0}};
    for (unsigned i = 0; i < sizeof(rows) / sizeof(*rows); i++) {
        if (ciuki_reg_name_is(rows[i].name, rows[i].target) != rows[i].equal) FAIL("row %u", i);
        compare3(rows[i].name, rows[i].target);
    }
    static const struct { const char *name, *suffix; long at; } suffixes[] = {
        {"x.lnk", ".lnk", 1}, {"/a/b/x.ln\xe2\x84\xaa", ".lnk", -1}, {"/a/b/x.LNK", ".lnk", 6}, {"/a.lnk/x", ".lnk", -1},
        {"C:\\d.lnk\\x", ".lnk", -1}, {"x.lnk.bak", ".lnk", -1}, {".lnk", ".lnk", 0}, {"x.LNK", ".lnk", 1}, {"x", ".lnk", -1},
        {"x.", ".lnk", -1}, {"x.ciu\xe2\x84\xaai", ".ciuki", -1}, {"x.CIUKI", ".ciuki", 1}, {"disk.i\xc5\xbfo", ".iso", -1}, {"disk.ISO", ".iso", 4}};
    for (unsigned i = 0; i < sizeof(suffixes) / sizeof(*suffixes); i++) {
        const char *p = ciuki_reg_suffix(suffixes[i].name, suffixes[i].suffix);
        long at = p ? (long)(p - suffixes[i].name) : -1;
        if (at != suffixes[i].at) FAIL("suffix %u: %ld", i, at);
        /* review r5 finding 1: Files' Shortcut page, Find Target and ISO mount decide by the same helper. */
        if (!!property_suffix(suffixes[i].name, suffixes[i].suffix) != (at >= 0)) FAIL("property_suffix %u", i);
    }
    static const char *const in_list[] = {"exe", "lnk", NULL};
    if (ciuki_reg_extension_in("ln\xe2\x84\xaa", in_list) || !ciuki_reg_extension_in("LNK", in_list) || ciuki_reg_extension_in("ln", in_list) ||
        ciuki_reg_extension_in(NULL, in_list)) FAIL("extension_in");
    static const uint16_t wsh[] = {'W', 'S', 'h', 0}, wsf_long_s[] = {'w', 0x17f, 'f', 0};   /* scripts/win32/wsh.py dispatch */
    if (!ciuki_reg_name_is_u16(wsh, "wsh") || ciuki_reg_name_is_u16(wsf_long_s, "wsf")) FAIL("WSH dispatch");
    if (failures) { fprintf(stderr, "%u failures\n", failures); return 1; }
    printf("PASS extension fold: ASCII case-insensitive, %u scalar comparisons, %u random names, equal to wr_equal and reg_name_equal\n", compared, randoms);
    return 0;
}
'''

# Case-insensitive comparisons of a dotted extension literal in the round-5 scope, audited as outside the class
# (the result never decides how HKCR resolves a name to a program, script or shortcut). Path -> literals. Under the
# Windows comparison each of them also agrees with the registry (ASCII case-insensitive against an ASCII literal).
AUDITED = {
    'apps/accessories/help_chm.c': {'.hhk'},              # an index file inside a CHM help file
    'apps/control/programs.c': {'.isu'},                  # an uninstaller's log argument, parsed, never opened by type
    'apps/desktop/client.c': {'.sf2'},                    # SoundFont install admission (Control Panel), not a program type
    'apps/desktop/soundfont.c': {'.sf2', '.sf3'},         # SoundFont bank files
    # apps/files/app.c (below): Install SoundFont verb; Office document preview; the Backup archive
    'apps/desktop/folder.c': {'.xls'},                    # Office document preview
    'apps/files/thumbnails.inc': {'.xls'},                # Office document thumbnail
    'apps/files/recycle.inc': {'.bak', '.lck'},           # the Recycle Bin's own files
    'apps/printers/main.c': {'.csv'},                     # the export file the user names
    'sdk/win32/twain_discovery.inc': {'.ds'},             # TWAIN data source modules in the TWAIN folder
    'apps/files/app.c': {'.sf2', '.sf3', '.xls', '.cbk'}, # (fm_same_path, review r5) the Backup archive .cbk
}
CALL = re.compile(r'\b(strn?casecmp|_?stricmp|w32_stricmp|_?wcsn?icmp|lstrcmpi[AW]?|ascii_equal|compare|same|'
                  r'property_suffix|fm_same_path)\s*\([^;{}]*?L?"(\.[A-Za-z0-9]{1,10})"')
FOLDABLE = re.compile(r's|k|ff|fi|fl', re.I)
# Wrappers the guard sees through: their calls are the helper's when their body routes through it.
WRAPPERS = {'property_suffix': ('apps/files/shortcut_page.inc', 'static int property_suffix(')}


class ExtensionFoldTests(unittest.TestCase):
    def test_reduction_is_derived_from_upcase(self):
        from scripts.win32 import registry_names
        table = registry_names.table()   # the rows of upcase.h (test_registry_names.py checks them against the C function)
        self.assertEqual({c: u for c, u in table.items() if c < 0x80}, {c: c - 32 for c in range(0x61, 0x7b)})
        self.assertEqual(sorted(c for c, u in table.items() if c >= 0x80 and u < 0x80), [])
        text = EXTFOLD.read_text()
        self.assertNotIn('ciuki_reg_ascii_folding', text)   # the round-5 table of eleven is gone
        self.assertIn('sdk/libreg/upcase.h', text)
        self.assertNotRegex(text, r'0x(00df|017f|212a|fb0[0-6])')

    def test_helper_equals_registry(self):
        parent = ROOT / 'build/host'
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='extfold-', dir=parent) as temp:
            work = Path(temp)
            head = '#include <stdint.h>\n#include <stddef.h>\n#include <string.h>\n#include "upcase.h"\n'
            (work / 'w32srv.c').write_text(head + function(ROOT / 'apps/w32srv/registry.c', 'int wr_equal('))
            (work / 'libreg.c').write_text(head + function(ROOT / 'sdk/libreg/registry.c', 'int reg_name_equal('))
            suffix = one_liner(ROOT / 'apps/files/shortcut_page.inc', 'static int property_suffix(')
            (work / 'files.c').write_text('#include "extfold.h"\n' + suffix.replace('static int property_suffix(', 'int property_suffix(', 1))
            (work / 'main.c').write_text(HARNESS)
            binary = work / 'extfold'
            subprocess.run(['nice', '-n', '19', 'clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                            '-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-I', str(ROOT / 'sdk/libreg'),
                            str(work / 'main.c'), str(work / 'w32srv.c'), str(work / 'libreg.c'), str(work / 'files.c'),
                            '-o', str(binary)], check=True, timeout=300)
            result = subprocess.run([str(binary)], capture_output=True, text=True, timeout=600,
                                    env=dict(os.environ, ASAN_OPTIONS='detect_leaks=0'))
            print(result.stdout[-2000:], end='')
            self.assertEqual(result.returncode, 0, result.stderr[-3000:])
            self.assertIn('PASS extension fold', result.stdout)

    def test_no_ascii_only_extension_check_left(self):
        for name, (path, header) in WRAPPERS.items():   # a wrapper the guard sees through routes through the helper
            self.assertIn('ciuki_reg_suffix(', one_liner(ROOT / path, header), name)
        found = {}
        sources = [p for base in ('apps', 'sdk/win32', 'sdk/netsurf/port', 'sdk/libciuki', 'src/shared')
                   for p in sorted((ROOT / base).rglob('*')) if p.suffix in ('.c', '.h', '.inc') and p.is_file()]
        sources += sorted((ROOT / 'scripts/win32').glob('*.py'))   # review r5 finding 2: C the Win32 build generates
        for path in sources:
            text = path.read_text(errors='replace')
            if path.suffix == '.py':
                text = text.replace('\\"', '"')
            for line in text.splitlines():
                for match in CALL.finditer(line):
                    if match.group(1) in WRAPPERS or not FOLDABLE.search(match.group(2)):
                        continue
                    found.setdefault(str(path.relative_to(ROOT)), set()).add(match.group(2))
        self.assertEqual(found, AUDITED)
        # review r5 finding 1: the desktop icon chooser and Files' pages use the helper.
        self.assertNotRegex((ROOT / 'apps/desktop/shell.c').read_text(), r'fm_same_path\([^;]*"\.lnk"')
        self.assertNotRegex((ROOT / 'apps/files/shortcut_page.inc').read_text(), r'strcasecmp\(p\+n-e,ext\)')
        # review r5 finding 2: the WSH host dispatches .wsh/.wsf through the helper, in wsh.py's patch and in the
        # settings recursion guard; both carry the helper as ciuki_extfold.h.
        wsh = (ROOT / 'scripts/win32/wsh.py').read_text()
        self.assertEqual(len(re.findall(r'ciuki_reg_name_is_u16\(\(const uint16_t \*\)ext \+ 1, \\"ws[hf]\\"\)', wsh)), 2)
        self.assertIn("'sdk/libreg/extfold.h'", wsh)
        settings = (ROOT / 'sdk/win32/wsh_settings.inc').read_text()
        self.assertIn('ciuki_reg_name_is_u16((const uint16_t *)dot + 1, "wsh")', settings)
        self.assertIn('#include "ciuki_extfold.h"', settings)
        # shell32's icon and type-name helper compares bare extensions with its own ASCII 'same': display only, and
        # under the Windows comparison an ASCII case-insensitive test is the registry's answer.
        icons = (ROOT / 'sdk/win32/shell/icons.c').read_text()
        self.assertEqual(len(re.findall(r'same\(ext,"lnk"\)', icons)), 2)
        launch = (ROOT / 'apps/files/operations.inc').read_text()
        self.assertNotRegex(launch, r'compare\(ext,"(lnk|pif|exe|com|bat)"\)')


if __name__ == '__main__':
    unittest.main()
