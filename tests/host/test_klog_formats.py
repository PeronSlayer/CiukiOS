"""fx-q3kernel: the kernel formatter and every format string the kernel passes it.

1. tests/host/klog_format_test.c runs src/kernel/lib/fmt.c against the C
   library's snprintf (ASan/UBSan on).
2. Every conversion specification in a string literal of src/kernel (comments
   removed) is one fmt.c implements: flags '-' and '0' ('#' with x/X only,
   fx-integfix10 for fx-audioemu10k1's emuproc.c), a width and a
   precision (decimal or '*'), the l/ll length modifiers and s c d i u x X p %.
   A specification fmt.c does not implement prints itself and leaves its
   argument unconsumed, which shifts every later field of the record (the
   class of `peer=6:%.15s` on beta-img14).

Run: nice -n 19 python3 -B tests/host/test_klog_formats.py
SPDX-License-Identifier: GPL-2.0-only
"""
from pathlib import Path
import re
import subprocess
import unittest

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / 'build/host'
# Third-party code with its own (disabled) printf routing.
EXCLUDED = ('src/kernel/acpi/acpica/', 'src/kernel/net/lwip/src/')
SPEC = re.compile(r'%([-+ #0]*)(\*|\d+)?(?:\.(\*|\d*))?(hh|h|ll|l|z|j|t|L|q)?([A-Za-z%])')
SUPPORTED_FLAGS = set('-0')
SUPPORTED_LENGTH = {None, 'l', 'll'}
SUPPORTED_CONVERSIONS = set('scdiuxXp%')
# '#' is C11's alternative form only where fmt.c implements it (0x/0X on a
# nonzero %x/%X); with any other conversion it stays unsupported.
ALT_CONVERSIONS_FLAG = set('#')
ALT_CONVERSIONS = set('xX')


def literals(text):
    """String literals of a C file, outside comments and character constants."""
    out, i, n = [], 0, len(text)
    while i < n:
        c = text[i]
        if text.startswith('/*', i):
            end = text.find('*/', i + 2)
            i = n if end < 0 else end + 2
        elif text.startswith('//', i):
            end = text.find('\n', i)
            i = n if end < 0 else end
        elif c == "'":
            i += 1
            while i < n and text[i] != "'":
                i += 2 if text[i] == '\\' else 1
            i += 1
        elif c == '"':
            j, buf = i + 1, []
            while j < n and text[j] != '"':
                if text[j] == '\\':
                    buf.append(text[j:j + 2])
                    j += 2
                else:
                    buf.append(text[j])
                    j += 1
            out.append((text.count('\n', 0, i) + 1, ''.join(buf)))
            i = j + 1
        else:
            i += 1
    return out


def unsupported(literal):
    bad = []
    for m in SPEC.finditer(literal):
        flags, _, _, length, conversion = m.groups()
        if conversion == '%' and m.group(0) == '%%':
            continue
        allowed = SUPPORTED_FLAGS | (ALT_CONVERSIONS_FLAG if conversion in ALT_CONVERSIONS else set())
        if set(flags) - allowed or length not in SUPPORTED_LENGTH or \
                conversion not in SUPPORTED_CONVERSIONS:
            bad.append(m.group(0))
    return bad


class KlogFormatTests(unittest.TestCase):
    def test_formatter_matches_c11(self):
        OUT.mkdir(parents=True, exist_ok=True)
        binary = OUT / 'klog_format_test'
        subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                        '-fsanitize=address,undefined', '-fno-sanitize-recover=undefined',
                        '-I', str(ROOT / 'src/kernel/include'), str(ROOT / 'tests/host/klog_format_test.c'),
                        str(ROOT / 'src/kernel/lib/fmt.c'), '-o', str(binary)], check=True)
        done = subprocess.run([str(binary)], capture_output=True, text=True)
        self.assertEqual(done.returncode, 0, done.stdout[-4000:] + done.stderr[-4000:])
        self.assertIn('PASS fx-q3kernel klog formatter', done.stdout)

    def test_scanner_finds_the_old_defect_class(self):
        self.assertEqual(unsupported('peer=%u:%.15s'), [])
        self.assertEqual(unsupported('%zu %hu %lu %+d %#x %Lf'), ['%zu', '%hu', '%+d', '%Lf'])
        self.assertEqual(unsupported('%#X %#08x %#d %#u %#s %#p %#zx'), ['%#d', '%#u', '%#s', '%#p', '%#zx'])
        self.assertEqual(literals('a("x%u"); /* "%zu" */ // "%hu"\n b(\'"\', "y%s")'), [(1, 'x%u'), (2, 'y%s')])

    def test_every_kernel_format_is_implemented(self):
        problems, scanned = [], 0
        for path in sorted((ROOT / 'src/kernel').rglob('*.[ch]')):
            rel = path.relative_to(ROOT).as_posix()
            if rel.startswith(EXCLUDED):
                continue
            for line, literal in literals(path.read_text(errors='replace')):
                if '%' not in literal:
                    continue
                scanned += 1
                bad = unsupported(literal)
                if bad:
                    problems.append(f'{rel}:{line}: {" ".join(bad)} in "{literal[:80]}"')
        self.assertGreater(scanned, 1000)
        self.assertEqual(problems, [], '\n'.join(problems))


if __name__ == '__main__':
    unittest.main()
