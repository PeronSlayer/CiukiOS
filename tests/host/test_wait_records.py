"""fx-betacases round 2: every acceptance-suite pattern against the records the code writes.

A pattern of an acceptance suite (step `wait`/`fail`, case `forbid`, `assertions`, `figures`) waits on a serial
line. The line's envelope depends on who writes it (fx-betacases round 1, acc-installer-progman and
acc-installer-restart):

- kernel `klog`/`w32_log`/... (files under src/kernel): the record as written, no envelope;
- a user process through diagnostic call 2 (DEBUG_WRITE, `ciuki_raw_debug_write`, w32srv `ws_log`, the desktop's
  `desk_diag_record`): `sys_debug_write` writes "[user <task>] <record>" (src/kernel/core/syscall.c);
- a user process on its standard streams (stdout/stderr on the console device): `device_write` writes
  "[console] <record>" (src/kernel/proc/devnodes.c).

For each pattern the audit takes its envelope (none, `[user N] `, `[console] `, or optional) and its literal head
(the bytes up to the first regular-expression operator). It then looks for C string literals of tracked sources
whose fixed head is compatible with it and, for each, decides the envelope of its call site. A pattern is a
finding when sources write records with that head but none in the envelope the pattern expects (`prefix`), or
when the envelope fits but no format can produce the head (`field`: a different field name or a value the format
cannot write). A head that no literal produces (records composed at run time, DOS/Win32 guest output, loader
lines) stays unresolved: the audit cannot judge it, and reports the count.

Run: nice -n 19 python3 -B tests/host/test_wait_records.py            (unit tests)
     nice -n 19 python3 -B tests/host/test_wait_records.py --report   (the full table)
SPDX-License-Identifier: GPL-2.0-only
"""
from pathlib import Path
import json
import re
import subprocess
import sys
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'scripts/test'))
import acceptance  # noqa: E402

SOURCE_SUFFIXES = ('.c', '.h', '.inc', '.cpp')
# Third-party code: its records are not CiukiOS acceptance records.
THIRD_PARTY = ('src/kernel/acpi/acpica/', 'src/kernel/net/lwip/src/', 'third_party/', 'legacy/')
SOURCE_ROOTS = ('src/', 'apps/', 'sdk/', 'tests/win32/')
KERNEL_ROOT = 'src/kernel/'

# The calls whose envelope is certain. Searched backwards from the literal inside its statement.
CONSOLE_CALLS = re.compile(r'\b(?:fprintf\s*\(\s*stderr|fprintf\s*\(\s*stdout|printf\s*\(|fputs\s*\(|puts\s*\(|'
                           r'dprintf\s*\(\s*[12]\b|perror\s*\()')
USER_CALLS = re.compile(r'\b(?:ws_log\s*\(|DEBUG_WRITE|ciuki_raw_debug_write|desk_diag_record|debug_write\s*\(|'
                        r'cu_debug\s*\(|w32_debug\s*\()')
# Indirect writers: a literal passed to a local wrapper whose envelope and suffix are fixed elsewhere in the file.
# (file, call text before the literal) -> (envelope, suffix appended by the wrapper as a printf format).
INDIRECT = {
    # apps/desktop/win32_native.c restart_record: fprintf(stderr,"%s value=%u\n",event,n)
    ('apps/desktop/win32_restart.c', 'record('): ('console', ' value=%u'),
    # fx-instacc round 2: the restart journals' records, desk_restart_journal.record ->
    # win32_native.c journal_record -> desk_diag_record (diagnostic call 2).
    ('apps/desktop/win32_restart.c', 'line(j,'): ('user', ''),
}

OPERATORS = set('.^$*+?()[]{}|')
ESCAPED_LITERAL = set('[](){}.*+?^$|\\/-=: #&,;<>!"\'@%_~`')


def pattern_envelope(pattern):
    """(envelope, rest) of a serial pattern: envelope is none/user/console/optional/unknown."""
    text = pattern
    if text.startswith('^'):
        text = text[1:]
    else:
        return 'unknown', text
    for env, regex in (('user', r'\\\[user (?:\\d\+|\d+|<<[a-z0-9_]+>>|\(\?P<[a-z0-9_]+>[^()]*\))\\\] '),
                       ('console', r'\\\[console\\\] ')):
        m = re.match(regex, text)
        if m:
            return env, text[m.end():]
    for regex in (r'\(\?:\\\[user \\d\+\\\] \)\?', r'\(\?:\\\[console\\\] \)\?',
                  r'\(\?:\\\[console\\\] \|\\\[user \\d\+\\\] \)\?', r'\(\?:\\\[user \\d\+\\\] \|\\\[console\\\] \)\?',
                  r'\(\?:\\\[console\\\]\|\\\[user \\d\+\\\]\) '):
        m = re.match(regex, text)
        if m:
            return 'optional', text[m.end():]
    return 'none', text


def literal_head(rest):
    """The bytes a pattern requires at the start of the record, up to its first operator."""
    out, i = [], 0
    while i < len(rest):
        c = rest[i]
        if c == '\\':
            if i + 1 < len(rest) and rest[i + 1] in ESCAPED_LITERAL:
                out.append(rest[i + 1]); i += 2
            else:
                break
        elif c in OPERATORS or rest.startswith('<<', i):
            break
        else:
            out.append(c); i += 1
        if i < len(rest) and rest[i] in '?*{':
            out.pop()   # the last literal is optional or repeated
            break
    return ''.join(out)


def c_unescape(text):
    return re.sub(r'\\(.)', lambda m: {'n': '\n', 't': '\t', 'r': '\r', '0': '\0'}.get(m[1], m[1]), text)


SPEC = re.compile(r'%[-+ #0]*(?:\*|\d+)?(?:\.(?:\*|\d*))?(?:hh|h|ll|l|z|j|t|L|q)?([A-Za-z%])')


def tokens(fmt):
    """A printf format as ('lit', text) and ('conv', letter) tokens; `PRIu32`-style macros are not expanded."""
    out, at = [], 0
    for m in SPEC.finditer(fmt):
        if m.start() > at:
            out.append(('lit', fmt[at:m.start()]))
        out.append(('lit', '%') if m[1] == '%' else ('conv', m[1]))
        at = m.end()
    if at < len(fmt):
        out.append(('lit', fmt[at:]))
    return out


def conv_ok(letter, ch):
    if letter in 'udi':
        return ch.isdigit() or (letter != 'u' and ch == '-')
    if letter in 'xXp':
        return ch in '0123456789abcdefABCDEFx'
    return True   # s, c and anything else: any byte


def can_start(fmt, head, open_end=False, generic=False):
    """True when some output of the printf format `fmt` starts with `head` (or `head` starts with all of it and
    the format is open-ended: the literal is completed by its caller).

    `generic` is for a format whose fixed head is only its tag ("[win32] %s check=%s ..."): its %s stands for one
    word, and the head must reach a literal byte after the first conversion. Otherwise "[win32] %s" would produce
    every [win32] record and the audit would accept any pattern."""
    toks = tokens(fmt)
    first = next((i for i, (kind, _) in enumerate(toks) if kind == 'conv'), len(toks))
    seen = set()

    def walk(t, off, h, anchored):
        if h == len(head):
            return anchored or not generic
        if (t, off, h, anchored) in seen:
            return False
        seen.add((t, off, h, anchored))
        if t == len(toks):
            return open_end and not generic
        kind, value = toks[t]
        if kind == 'lit':
            if off == len(value):
                return walk(t + 1, 0, h, anchored)
            return value[off] == head[h] and walk(t, off + 1, h + 1, anchored or t > first)
        # A conversion writes zero or more bytes (a %c exactly one).
        if value != 'c' and walk(t + 1, 0, h, anchored):
            return True
        k = h
        while k < len(head) and conv_ok(value, head[k]) and not (generic and value == 's' and head[k] == ' '):
            k += 1
            if walk(t + 1, 0, k, anchored):
                return True
            if value == 'c':
                break
        return k == len(head) and (anchored or not generic)
    return walk(0, 0, 0, False)


def fixed_head(fmt):
    m = SPEC.search(fmt)
    return fmt[:m.start()] if m else fmt


def tag(text):
    """The record's tag: "[name] ", or a lower-case program word followed by ": " or a space ("dosbox: ",
    "startup: ", "sectest "), the forms the user-space programs write on their standard streams."""
    m = re.match(r'\[[A-Za-z0-9_ -]+\] ?|[a-z][a-z0-9_-]{2,}:? (?=[a-z])', text)
    return m.group(0) if m else ''


def call_context(text, offset):
    """The statement text before a literal: from the previous `;`, `{` or `}` up to the literal."""
    start = max(text.rfind(';', 0, offset), text.rfind('{', 0, offset), text.rfind('}', 0, offset)) + 1
    return text[start:offset]


def literal_offsets(text):
    """(offset, literal) of each string literal, comments removed, adjacent literals joined."""
    out, i, n = [], 0, len(text)
    while i < n:
        if text.startswith('/*', i):
            end = text.find('*/', i + 2); i = n if end < 0 else end + 2
        elif text.startswith('//', i):
            end = text.find('\n', i); i = n if end < 0 else end
        elif text[i] == "'":
            i += 1
            while i < n and text[i] != "'":
                i += 2 if text[i] == '\\' else 1
            i += 1
        elif text[i] == '"':
            start, parts = i, []
            while i < n and text[i] == '"':
                j = i + 1
                while j < n and text[j] != '"':
                    j += 2 if text[j] == '\\' else 1
                parts.append(text[i + 1:j])
                i = j + 1
                k = i
                while k < n and text[k] in ' \t\r\n':
                    k += 1
                if k < n and text[k] == '"':
                    i = k
            out.append((start, ''.join(parts)))
        else:
            i += 1
    return out


def source_records(root=ROOT):
    """Every C literal that starts with a "[tag] " record head: dicts with path, line, fmt, envelopes, open_end."""
    listed = subprocess.run(['git', 'ls-files', *SOURCE_ROOTS], cwd=root, check=True, capture_output=True,
                            text=True).stdout.split()
    records = []
    for path in listed:
        if not path.endswith(SOURCE_SUFFIXES) or path.startswith(THIRD_PARTY):
            continue
        try:
            text = (root / path).read_text(errors='replace')
        except OSError:
            continue
        for offset, raw in literal_offsets(text):
            if not tag(raw):
                continue
            fmt = c_unescape(raw).rstrip('\n')
            context = call_context(text, offset)
            line = text.count('\n', 0, offset) + 1
            indirect = next((v for (p, call), v in INDIRECT.items() if p == path and call in context), None)
            if indirect:
                env, suffix = indirect
                records.append({'path': path, 'line': line, 'fmt': fmt + suffix, 'envelopes': {env}, 'open_end': False})
                continue
            if path.startswith(KERNEL_ROOT):
                envelopes = {'none'}
            elif CONSOLE_CALLS.search(context):
                envelopes = {'console'}
            elif USER_CALLS.search(context):
                envelopes = {'user'}
            else:
                envelopes = {'user', 'console'}   # user space, writer not determined statically
            # A literal outside a printf call may be completed by its caller ("[desktop] " + more).
            certain = CONSOLE_CALLS.search(context) or USER_CALLS.search(context) or \
                re.search(r'\b(?:klog|w32_log|kprintf|snprintf|vsnprintf|sprintf)\s*\(', context)
            records.append({'path': path, 'line': line, 'fmt': fmt, 'envelopes': envelopes, 'open_end': not certain})
    return records


def acceptance_suites(root=ROOT):
    out = []
    for path in sorted((root / 'tests/suites').glob('*.json')):
        suite = json.loads(path.read_text())
        if 'acceptance' in suite:
            out.append((path.stem, suite))
    return out


def suite_patterns(root=ROOT):
    """(suite, case, where, pattern) for every serial pattern of every acceptance suite."""
    out = []
    for name, suite in acceptance_suites(root):
        for case in suite.get('cases', []):
            if case.get('kind') != acceptance.KIND:
                continue
            for step in acceptance.expand_steps(case.get('steps', [])):
                for key in ('wait', 'fail'):
                    value = step.get(key)
                    for p in [value] if isinstance(value, str) else value or []:
                        out.append((name, case['id'], '%s.%s' % (step.get('name') or step.get('template'), key), p))
            for key in ('assertions', 'figures'):
                for item in case.get(key) or []:
                    if item.get('pattern'):
                        out.append((name, case['id'], '%s:%s' % (key, item.get('name')), item['pattern']))
            for item in case.get('forbid') or []:
                p = item if isinstance(item, str) else item.get('pattern') if isinstance(item, dict) else None
                if p:
                    out.append((name, case['id'], 'forbid', p))
    return out


def tag_envelope(envelope, t, same_tag, verdict, detail):
    """A pattern whose head names only the tag (or a record no literal spells out) still names its writers: when
    every literal with that tag is written in envelopes the pattern excludes, the pattern cannot match."""
    if not same_tag or envelope == 'unknown':
        return verdict, detail
    wanted = {'none'} if envelope == 'none' else {'user', 'console'} if envelope == 'optional' else {envelope}
    union = set().union(*(r['envelopes'] for r in same_tag))
    if union & wanted:
        return verdict, detail
    where = sorted({'%s:%d [%s]' % (r['path'], r['line'], '/'.join(sorted(r['envelopes']))) for r in same_tag})
    return 'prefix', 'envelope %s, every %s writer uses another: %s' % (envelope, t.strip(), ', '.join(where[:4]))


def judge(pattern, records):
    """('ok'|'prefix'|'field'|'unresolved'|'skipped', detail) for one pattern."""
    envelope, rest = pattern_envelope(pattern)
    if envelope == 'unknown':
        return 'skipped', 'not anchored'
    head = literal_head(rest)
    t = tag(head)
    if not t:
        return 'skipped', 'no record tag in head %r' % head
    same_tag = [r for r in records if r['fmt'].startswith(t.rstrip())]
    if len(head) <= len(t.rstrip()) + 1:
        return tag_envelope(envelope, t, same_tag, 'skipped', 'head %r is only a tag' % head)
    # Literals whose fixed head shares more than the tag with the pattern head.
    def related(r):
        fh = fixed_head(r['fmt'])
        common = len(t) + 1
        return (fh.startswith(head) or head.startswith(fh)) and len(fh) > len(t) and \
            (len(fh) >= common and len(head) >= common and fh[:common] == head[:common])
    wanted = {'none'} if envelope == 'none' else {'user', 'console'} if envelope == 'optional' else {envelope}
    generic = [r for r in same_tag if len(fixed_head(r['fmt'])) <= len(t) and r['envelopes'] & wanted]
    if any(can_start(r['fmt'], head, generic=True) for r in generic):
        return 'ok', head
    candidates = [r for r in same_tag if related(r)]
    if not candidates:
        word = re.match(r'[^ =]+', head[len(t):])
        stem = t + (word.group(0) if word else '')
        if len(stem) > len(t) and any(fixed_head(r['fmt']).startswith(stem + ' ') or
                                      fixed_head(r['fmt']).startswith(stem + '=') or fixed_head(r['fmt']) == stem
                                      for r in same_tag):
            candidates = [r for r in same_tag if fixed_head(r['fmt']).startswith(stem)]
        else:
            return tag_envelope(envelope, t, same_tag, 'unresolved', head)
    fit = [r for r in candidates if r['envelopes'] & wanted]
    if not fit:
        where = sorted({'%s:%d [%s]' % (r['path'], r['line'], '/'.join(sorted(r['envelopes']))) for r in candidates})
        return 'prefix', 'envelope %s, the writers use another: %s' % (envelope, ', '.join(where[:4]))
    if any(can_start(r['fmt'], head, r['open_end']) for r in fit):
        return 'ok', head
    where = sorted({'%s:%d %r' % (r['path'], r['line'], r['fmt'][:80]) for r in fit})
    return 'field', 'head %r is not produced by: %s' % (head, '; '.join(where[:4]))


def alternatives(pattern):
    """A pattern `^(?:A|B)rest` as [`^Arest`, `^Brest`]: each branch must be a record some writer produces, or it
    is dead (acc-hl `hl-display` waited on "[user32] display" without the envelope in one branch). Other patterns
    are returned as they are."""
    if not pattern.startswith('^(?:'):
        return [pattern]
    depth, i, cuts, in_class = 0, 1, [], False
    while i < len(pattern):
        c = pattern[i]
        if c == '\\':
            i += 2
            continue
        if in_class:
            in_class = c != ']'
        elif c == '[':
            in_class = True
        elif c == '(':
            depth += 1
        elif c == ')':
            depth -= 1
            if depth == 0:
                break
        elif c == '|' and depth == 1:
            cuts.append(i)
        i += 1
    if depth or not cuts or (i + 1 < len(pattern) and pattern[i + 1] in '?*{+'):
        return [pattern]
    body, rest = pattern[4:i], pattern[i + 1:]
    bounds = [3, *cuts, i]
    return ['^' + pattern[a + 1:b] + rest for a, b in zip(bounds, bounds[1:])] if body else [pattern]


SEVERITY = ('prefix', 'field', 'ok', 'unresolved', 'skipped')


def judge_all(pattern, records):
    """The verdict of a pattern over its branches: a dead branch is a finding."""
    # An envelope alternation ("(?:\[console\]|\[user \d+\]) ") tolerates either writer: not a dead branch.
    branches = [pattern] if pattern_envelope(pattern)[0] == 'optional' else alternatives(pattern)
    results = [judge(p, records) for p in branches]
    bad = [r for r in results if r[0] in ('prefix', 'field')]
    if bad:
        return bad[0]
    return min(results, key=lambda r: SEVERITY.index(r[0]))


def audit(root=ROOT):
    records = source_records(root)
    rows = []
    for suite, case, where, p in suite_patterns(root):
        verdict, detail = judge_all(p, records)
        rows.append({'suite': suite, 'case': case, 'where': where, 'pattern': p, 'verdict': verdict, 'detail': detail})
    return rows


class WaitRecordTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.records = source_records()

    def judge(self, pattern):
        return judge(pattern, self.records)[0]

    def test_envelope_and_head(self):
        self.assertEqual(pattern_envelope(r'^\[user \d+\] \[desktop\] x'), ('user', r'\[desktop\] x'))
        self.assertEqual(pattern_envelope(r'^\[console\] \[desktop\] x'), ('console', r'\[desktop\] x'))
        self.assertEqual(pattern_envelope(r'^(?:\[user \d+\] )?\[x\] y')[0], 'optional')
        self.assertEqual(pattern_envelope(r'^\[user (?P<child>[1-9]\d*)\] PASS x'), ('user', 'PASS x'))
        self.assertEqual(pattern_envelope(r'\[x\]')[0], 'unknown')
        self.assertEqual(literal_head(r'\[win32\] restart begin flags=2\b'), '[win32] restart begin flags=2')
        self.assertEqual(literal_head(r'\[win32\] exit pid=<<inst>> code'), '[win32] exit pid=')
        self.assertEqual(literal_head(r'\[a\] bc?d'), '[a] b')

    def test_alternatives(self):
        self.assertEqual(alternatives(r'^(?:\[a\] x|\[b\] (?:y|z))w'), [r'^\[a\] xw', r'^\[b\] (?:y|z)w'])
        self.assertEqual(alternatives(r'^(?:\[user \d+\] )?\[a\] x'), [r'^(?:\[user \d+\] )?\[a\] x'])
        self.assertEqual(alternatives(r'^\[a\] (?:x|y)'), [r'^\[a\] (?:x|y)'])
        self.assertEqual(judge_all(r'^(?:\[console\]|\[user \d+\]) startup: snapshot ready entries=\d+$', self.records)[0], 'ok')
        # The acc-hl hl-display figure before fx-betacases round 2: one branch could never match.
        self.assertEqual(judge_all(r'^(?:\[user32\] display phase=|\[display\] (?:present_lease|mode_path))', self.records)[0],
                         'prefix')
        self.assertEqual(judge_all(r'^(?:\[user \d+\] \[user32\] display phase=|\[display\] (?:present_lease|mode_path))',
                                   self.records)[0], 'ok')

    def test_format_walker(self):
        self.assertTrue(can_start('[win32] restart complete handed=%u', '[win32] restart complete handed=3'))
        self.assertFalse(can_start('[win32] restart complete handed=%u', '[win32] restart complete value=0'))
        self.assertTrue(can_start('[x] a=%s b=%x', '[x] a=foo bar b=1f'))
        self.assertFalse(can_start('[x] n=%u', '[x] n=ab'))
        self.assertTrue(can_start('[x] ', '[x] more', open_end=True))
        self.assertFalse(can_start('[x] ', '[x] more'))

    def test_the_round1_defects_are_detected(self):
        """The defects found by hand (round 1: progman, restart) and by the audit (round 2: dos agent, acc-hl) are
        what it reports on the old patterns, and the corrected patterns pass."""
        self.assertEqual(self.judge(r'^\[win32\] restart begin flags=2\b'), 'prefix')
        self.assertEqual(self.judge(r'^\[win32\] restart complete handed=3\b'), 'prefix')
        self.assertEqual(self.judge(r'^\[win32\] progman op=CreateGroup group=Ciuki'), 'prefix')
        self.assertEqual(self.judge(r'^\[user \d+\] \[win32\] restart complete handed=3$'), 'ok')
        self.assertEqual(self.judge(r'^\[console\] \[win32\] restart complete value=0$'), 'ok')
        # Each field belongs to one writer: handed= is w32srv's ("[user N] "), value= the desktop's ("[console] ").
        self.assertEqual(self.judge(r'^\[console\] \[win32\] restart complete handed=3$'), 'prefix')
        self.assertEqual(self.judge(r'^\[user \d+\] \[win32\] restart complete value=0$'), 'prefix')
        # A value the format cannot write, and the fail pattern of acc-installer-dos-pipe before round 2.
        self.assertEqual(self.judge(r'^\[user \d+\] \[win32\] restart complete handed=x'), 'field')
        self.assertEqual(self.judge(r'^\[win32\] dos agent-missing'), 'field')
        self.assertEqual(self.judge(r'^\[win32\] load check=dos-agent-missing '), 'ok')
        # acc-hl before round 2: user32.dll and opengl32.dll records go through DEBUG_WRITE.
        self.assertEqual(self.judge(r'^\[user32\] display phase=cds-ready '), 'prefix')
        self.assertEqual(self.judge(r'^\[user \d+\] \[user32\] display phase=cds-ready '), 'ok')
        self.assertEqual(self.judge(r'^\[gl\] '), 'prefix')
        self.assertEqual(self.judge(r'^\[win32\] start pid=\d+ exe='), 'ok')

    def test_restart_case_waits_match_the_writers(self):
        """acc-installer-restart: begin and complete come from the desktop's journal records in a logon session
        (fx-instacc round 2: desk_diag_record -> "[user N] ") and from w32srv's ws_log on an unsecured store (also
        "[user N] "), the desktop's own record from its stderr ("[console] ", value=), and the RunOnce children are
        kernel records."""
        suite = json.loads((ROOT / 'tests/suites/acc-installers.json').read_text())
        case = next(c for c in suite['cases'] if c['id'] == 'acc-installer-restart')
        step = next(s for s in case['steps'] if s.get('name') == 'restart-processed')
        lines = ['[user 9] [win32] restart begin flags=2',
                 '[win32] start pid=41 exe=C:\\WINDOWS\\TEMP\\ONCE.EXE pe=00000000:00001000 shims= tick_ms=1',
                 '[win32] start pid=42 exe=C:\\WINDOWS\\TEMP\\EX.EXE pe=00000000:00001000 shims= tick_ms=2',
                 '[user 9] [win32] restart complete handed=3',
                 '[console] [win32] restart complete value=0']
        self.assertEqual(len(step['wait']), len(lines))
        for pattern, line in zip(step['wait'], lines):
            self.assertTrue(re.match(pattern, line), (pattern, line))
            self.assertEqual(judge(pattern, self.records)[0], 'ok', pattern)
        fails = ['[user 9] [win32] restart begin result=commit-failed error=5',
                 '[user 9] [win32] restart end result=commit-failed error=5',
                 '[user 9] [win32] restart begin result=error error=29',
                 '[user 9] [win32] restart end result=error error=1062',
                 '[console] [win32] restart failed value=13',
                 '[console] [win32] restart runonce launch-failed value=2',
                 '[console] [win32] restart runonce watchdog value=44']
        for line in fails:
            self.assertTrue(any(re.match(p, line) for p in step['fail']), line)
        for line in lines:
            self.assertFalse(any(re.match(p, line) for p in step['fail']), line)
        # The formats the lines above stand for, read from the sources.
        w32 = (ROOT / 'apps/w32srv/restart.c').read_text()
        for fmt in ('"[win32] restart begin flags=%x"', '"[win32] restart complete handed=%u"',
                    '"[win32] restart begin result=commit-failed error=%u"', '"[win32] restart end result=commit-failed error=%u"'):
            self.assertIn('ws_log(s, ' + fmt, w32)
        self.assertIn('CU_CALL(DEBUG_WRITE', (ROOT / 'apps/w32srv/shell_fs.c').read_text())
        self.assertIn('fprintf(stderr,"%s value=%u\\n",event,n)', (ROOT / 'apps/desktop/win32_native.c').read_text())
        self.assertIn('"[win32] restart complete"', (ROOT / 'apps/desktop/win32_restart.c').read_text())
        self.assertIn('static const char prefix[] = "[console] ";', (ROOT / 'src/kernel/proc/devnodes.c').read_text())
        # The boot pass: the desktop starts it with flags 2 (EWX_REBOOT) when w32srv (unsecured) or the restart
        # journals (a logon session's boot check, fx-instacc round 2) report pending work.
        restart = (ROOT / 'apps/desktop/win32_restart.c').read_text()
        self.assertIn('if(r->disposition && !desk_restart_begin(s,o,0,2,now))s->replay=1;', restart)
        for fmt in ('"[win32] restart begin flags=%x"', '"[win32] restart complete handed=%u"',
                    '"[win32] restart begin result=error error=%u"', '"[win32] restart end result=error error=%u"'):
            self.assertIn('line(j,' + fmt, restart)
        native = (ROOT / 'apps/desktop/win32_native.c').read_text()
        self.assertIn('{(void)ctx;desk_diag_record(line,(int)strlen(line));}', native)
        self.assertIn('ciuki_raw_debug_write', (ROOT / 'apps/desktop/diag_record.h').read_text())

    def test_no_acceptance_pattern_contradicts_its_writer(self):
        bad = [r for r in audit() if r['verdict'] in ('prefix', 'field')]
        self.assertEqual([], ['%s %s %s %s: %s' % (r['suite'], r['case'], r['where'], r['pattern'], r['detail'])
                              for r in bad])


def report():
    rows = audit()
    counts = {}
    for r in rows:
        counts[r['verdict']] = counts.get(r['verdict'], 0) + 1
    unique = {}
    for r in rows:
        unique.setdefault((r['verdict'], r['pattern']), r)
    print('patterns %d (unique %d): %s' % (len(rows), len({r['pattern'] for r in rows}),
                                           ', '.join('%s %d' % kv for kv in sorted(counts.items()))))
    for (verdict, _), r in sorted(unique.items()):
        if verdict in ('prefix', 'field') or '--all' in sys.argv:
            print('%-10s %s %s %s\n           %s\n           %s' % (verdict, r['suite'], r['case'], r['where'],
                                                                 r['pattern'], r['detail']))


if __name__ == '__main__':
    if '--report' in sys.argv:
        report()
    else:
        unittest.main()
