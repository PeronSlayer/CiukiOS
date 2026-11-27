"""fx-inst-acceptance: the per-family stage floors of the installer census.

`census_stages.json` (next to this file) is the one record of what every
installer family must reach on the H1 host. Each family has

  family      its name; source/entry the medium directory (relative to the main
              tree) and the program the census and the QEMU case start;
  floor       the stage it must reach at least (the tests fail below it);
  measured    the last census measurement (stage, seconds, base commit);
  advances    the fx-inst lanes that move the floor forward (merged later);
  gate        the stage upd12 needs (every family: completed);
  case        the QEMU acceptance case of tests/suites/acc-installers.json.

`authored` lists the families and behaviours whose program is authored by the
project (an engine free to build, or a probe): their medium is generated
(scripts/test/iso_fixtures.py content "installers", or the image's
/System/Win32/Fixtures), the host twin (`twin`, a test id) runs them on H1
and the same case runs on QEMU. `qemu_only` names what only QEMU covers (a
case with no twin at all names its reason there). A family without an engine
yet has the floor `not-run` (its case is pending).

Floors only move forward: `merge()` refuses to lower one and `check()` fails
a record whose floor is below the previous record's. Stages are the census
stages of census.py (`started` < `ui` < `copied` < `completed`); a family
whose entry point is not a PE (`not-run`, 16-bit) or whose medium is absent
ranks below `started`, so the floor `not-run` only says "not measurable here".

  python3 -B -m tests.host.win32.installers.census_stages --render      # the Markdown table
  python3 -B -m tests.host.win32.installers.census_stages --check       # record and docs agree
  python3 -B -m tests.host.win32.installers.census_stages --merge census.jsonl [--write]

The Markdown table of docs/validation/fx-instcensus.md between the markers
`<!-- census-stages:begin -->` and `<!-- census-stages:end -->` is generated
from the JSON (`--write` rewrites it); the JSON carries only CiukiOS's own
measurements, never installer text or file names.
"""
# SPDX-License-Identifier: LGPL-2.1-or-later
import json
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[3]
RECORD = HERE / 'census_stages.json'
DOCUMENT = ROOT / 'docs/validation/fx-instcensus.md'
BEGIN, END = '<!-- census-stages:begin -->', '<!-- census-stages:end -->'
ORDER = ('not-run', 'started', 'ui', 'copied', 'completed')


def rank(stage):
    """Position of a census stage in ORDER; 'absent', 'skipped: ...', a
    harness error and the NE 'not-run (...)' text all rank 0 (no measure)."""
    stage = (stage or '').split(' ', 1)[0].rstrip(':')
    return ORDER.index(stage) if stage in ORDER else 0


def load(path=RECORD):
    return json.loads(Path(path).read_text())


def check(record, previous=None):
    """Structural rules; the first violation is raised as ValueError."""
    if record.get('schema') != 1 or tuple(record.get('order', ())) != ORDER:
        raise ValueError('stage order differs from census_stages.ORDER')
    families = record['families']
    from . import census
    if set(families) != set(census.FAMILIES):
        raise ValueError('families differ from census.FAMILIES: %s' % sorted(set(families) ^ set(census.FAMILIES)))
    for name, (title, medium, entry, _) in census.FAMILIES.items():
        family = families[name]
        if family['family'] != title or family['entry'] != entry or \
                Path(medium).relative_to(census.main_tree()).as_posix() != family['source']:
            raise ValueError('%s: family, source or entry differ from census.FAMILIES' % name)
    cases = [f['case'] for f in (*families.values(), *record['authored'].values())]
    if len(set(cases)) != len(cases):
        raise ValueError('two families share one acceptance case')
    for name, family in record['authored'].items():
        if family['gate'] != 'completed' or family['floor'] not in ('not-run', 'completed'):
            raise ValueError('%s: an authored family is completed or pending' % name)
        if (family['floor'] == 'completed') != bool(family['twin'] or family.get('qemu_only')):
            raise ValueError('%s: a completed authored family needs its host twin (or, with no twin, the `qemu_only` reason), a pending one has neither' % name)
        if not family['case'].startswith('acc-installer-'):
            raise ValueError('%s: case names start with acc-installer-' % name)
    for name, family in families.items():
        for key in ('floor', 'gate'):
            if family[key] not in ORDER:
                raise ValueError('%s: %s is not a stage' % (name, key))
        if not family['case'].startswith('acc-installer-'):
            raise ValueError('%s: case names start with acc-installer-' % name)
        if rank(family['gate']) < rank(family['floor']):
            raise ValueError('%s: floor above the gate' % name)
        if family['gate'] != 'completed':
            raise ValueError('%s: upd12 ships only with every family completed' % name)
        measured = family.get('measured')
        if measured and rank(measured['stage']) < rank(family['floor']):
            raise ValueError('%s: measured %s is below the floor %s' % (name, measured['stage'], family['floor']))
        if previous is not None:
            before = previous['families'].get(name)
            if before and rank(family['floor']) < rank(before['floor']):
                raise ValueError('%s: the floor moved backwards (%s -> %s)' % (name, before['floor'], family['floor']))
    return True


def merge(record, results, commit=None):
    """New record with the measurements of a census run (list of the dicts
    census.py prints). A measurement below a floor is an error (the family
    regressed); one above it raises the floor (stages only move forward)."""
    import copy
    merged = copy.deepcopy(record)
    for result in results:
        family = merged['families'].get(result['id'])
        if family is None:
            raise ValueError('unknown census family: ' + result['id'])
        stage = result['stage']
        if rank(stage) == 0 and rank(family['floor']) == 0:
            family['measured'] = {'stage': stage.split(' (', 1)[0].split(':', 1)[0], 'seconds': result.get('seconds')}
        else:
            if rank(stage) < rank(family['floor']):
                raise ValueError('%s regressed: %s is below the floor %s' % (result['id'], stage, family['floor']))
            family['measured'] = {'stage': stage, 'seconds': result.get('seconds')}
            if rank(stage) > rank(family['floor']):
                family['floor'] = stage
        if commit:
            family['measured']['base'] = commit
    return merged


def render(record):
    """The per-family Markdown table (header and rows, no trailing newline)."""
    rows = ['| id | family | floor | measured | gate | advanced by | acceptance case |',
            '| --- | --- | --- | --- | --- | --- | --- |']
    for name, family in record['families'].items():
        measured = family.get('measured') or {}
        seconds = measured.get('seconds')
        rows.append('| %s | %s | %s | %s | %s | %s | `%s` |' % (
            name, family['family'], family['floor'],
            ((measured.get('stage') or '-') + (' (%s s)' % seconds if seconds else '')) if measured else '-',
            family['gate'], ', '.join(family['advances']) or '-', family['case']))
    for name, family in record['authored'].items():
        rows.append('| %s (authored) | %s | %s | %s | %s | - | `%s` |' % (
            name, family['family'], family['floor'],
            ('host twin' if family['twin'] else 'QEMU only') + (' (+ QEMU: %s)' % family['qemu_only'] if family.get('qemu_only') and family['twin'] else '')
            if family['floor'] == 'completed' else 'pending: no engine',
            family['gate'], family['case']))
    return '\n'.join(rows)


def document(text, table):
    """`text` with the generated region replaced by `table`."""
    if text.count(BEGIN) != 1 or text.count(END) != 1 or text.index(BEGIN) > text.index(END):
        raise ValueError('the census-stages markers are missing')
    head, _, rest = text.partition(BEGIN)
    _, _, tail = rest.partition(END)
    return head + BEGIN + '\n' + table + '\n' + END + tail


def check_document(record, text=None):
    text = DOCUMENT.read_text() if text is None else text
    return document(text, render(record)) == text


def main(argv):
    record = load()
    if '--render' in argv:
        print(render(record))
        return 0
    if '--check' in argv:
        check(record)
        if not check_document(record):
            print('docs/validation/fx-instcensus.md is stale: run --write', file=sys.stderr)
            return 1
        print('ok: %d families' % len(record['families']))
        return 0
    if '--merge' in argv:
        path = argv[argv.index('--merge') + 1]
        results = [json.loads(line) for line in Path(path).read_text().splitlines() if line.strip()]
        commit = next((a.split('=', 1)[1] for a in argv if a.startswith('--base=')), None)
        merged = merge(record, results, commit)
        check(merged, record)
        if '--write' in argv:
            RECORD.write_text(json.dumps(merged, indent=2) + '\n')
            DOCUMENT.write_text(document(DOCUMENT.read_text(), render(merged)))
        else:
            print(render(merged))
        return 0
    if '--write' in argv:
        DOCUMENT.write_text(document(DOCUMENT.read_text(), render(record)))
        return 0
    print(__doc__)
    return 2


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
