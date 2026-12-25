#!/usr/bin/env python3
"""Run a long host suite in the groups of tests/host/suite_groups.json.

fx-testfix: three suites outgrew the 15-minute bound of one host command
(tests.host.win32.gl.test_gl, tests.host.test_presenter_display,
tests.host.test_hlmenu6). Each is split here into groups that finish on their
own; together the groups hold every test of the module exactly once, which
`check` (and tests/host/test_suite_groups.py) verifies against the module's own
discovery, so a new test cannot fall outside every group.

    suite_groups.py list                  every "<module> <group>" pair
    suite_groups.py check                 groups cover each module's tests exactly once
    suite_groups.py run <module> <group>  run one group (a unittest run, exit 0 on success)

Groups hold unittest names relative to the module: a class ("GLTests") or a
test ("GLTests.test_scenes"). One test that is itself longer than the bound is
a "partition": the manifest names the environment variable by which the test
selects a subset of its own work and the function that lists the whole
universe; each group then holds {"test": ..., "env": {VAR: "a,b,c"}} and the
subsets must be disjoint and together equal the universe. Each group is an
independent unittest process; see docs/design/test-architecture.md for the
resource caps and the groups the final sweep may run side by side.

fx-hostred2b: a module that already divides itself into verified parts
(tests/host/test_render3d.py: PARTS, check_parts(), run_part(n), whose
entries shard single tests by call range) names them under "parts"
({"list": ..., "check": ..., "run": ...}, attributes of the module) and each
group holds {"part": n} entries. `check` then requires every part in exactly
one group, the module's own check to report nothing, and the parts to name
every test of the module; `run` runs the group's parts through the module's
run function, so the parts stay the one definition of the split.
"""
import importlib
import json
import os
import sys
import time
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
MANIFEST = HERE / 'suite_groups.json'


def load():
    return json.loads(MANIFEST.read_text())['suites']


def _tests(suite):
    for item in suite:
        if isinstance(item, unittest.TestSuite):
            yield from _tests(item)
        else:
            yield item


def discovered(module):
    """Every test id of `module`, relative to it (Class.test), as the module's own discovery finds them."""
    # As `unittest discover` loads it (loadTestsFromModule with the discovery pattern): a load_tests hook
    # sees that pattern, so tests/host/desktop/test_desktop.py does not add the sibling modules that
    # discovery already runs as their own (loadTestsFromName would pass pattern None and add them).
    suite = unittest.defaultTestLoader.loadTestsFromModule(importlib.import_module(module), pattern='test*.py')
    tests = [test.id() for test in _tests(suite)]
    foreign = [name for name in tests if not name.startswith(module + '.')]
    if foreign:
        raise SystemExit(f'{module}: tests of other modules in its discovery: {foreign}')
    return sorted(name[len(module) + 1:] for name in tests)


def _name(entry):
    return entry['test'] if isinstance(entry, dict) else entry


def expand(module, names, known):
    """The test ids a group's entries stand for; an unknown entry is an error."""
    ids = []
    for name in map(_name, names):
        matched = [t for t in known if t == name or t.startswith(name + '.')]
        if not matched:
            raise SystemExit(f'{module}: group entry {name!r} matches no test')
        ids.extend(matched)
    return ids


def _parts_module(module, spec):
    """(module object, its parts, check function, run function) of a module that divides itself into parts."""
    mod = importlib.import_module(module)
    names = spec['parts']
    return mod, getattr(mod, names['list']), getattr(mod, names['check']), getattr(mod, names['run'])


def check_parts(module, spec, known):
    """Problems of a module whose groups are its own parts (see the module docstring)."""
    problems = []
    _mod, parts, own_check, _run = _parts_module(module, spec)
    problems += [f'{module}: {p}' for p in own_check()]
    seen = {}
    for group, entries in spec['groups'].items():
        for entry in entries:
            if not isinstance(entry, dict) or set(entry) != {'part'}:
                problems.append(f'{module}: group {group} entry {entry!r} is not {{"part": n}}')
                continue
            number = entry['part']
            if not isinstance(number, int) or not 1 <= number <= len(parts):
                problems.append(f'{module}: group {group} names part {number!r}, the module has 1..{len(parts)}')
            elif number in seen:
                problems.append(f'{module}: part {number} is in groups {seen[number]} and {group}')
            else:
                seen[number] = group
    for number in range(1, len(parts) + 1):
        if number not in seen:
            problems.append(f'{module}: part {number} is in no group')
    # The parts name test methods (entry "name" or "name@shard"); together they must be the module's tests.
    named = {str(entry).partition('@')[0] for part in parts for entry in part}
    methods = {test.rpartition('.')[2] for test in known}
    if len({test.rpartition('.')[0] for test in known}) > 1:
        problems.append(f'{module}: parts name methods of one TestCase class; the module has several')
    for name in sorted(methods - named):
        problems.append(f'{module}: {name} is in no part')
    for name in sorted(named - methods):
        problems.append(f'{module}: part entry {name} matches no test')
    return problems


def check(suites=None):
    """Return a list of problems (empty when every module's tests are covered exactly once)."""
    problems = []
    for module, spec in (suites or load()).items():
        known = discovered(module)
        if 'parts' in spec:
            problems += check_parts(module, spec, known)
            continue
        partitions = spec.get('partitions', {})
        seen = {}
        values = {}
        for group, names in spec['groups'].items():
            for entry in names:
                for test in expand(module, [entry], known):
                    if test in partitions:
                        part = partitions[test]
                        chosen = ((entry.get('env') or {}).get(part['env'], '') if isinstance(entry, dict) else '')
                        chosen = [v for v in chosen.split(',') if v]
                        if not chosen:
                            problems.append(f'{module}: {test} in group {group} must select a subset with {part["env"]}')
                        for value in chosen:
                            if value in values.setdefault(test, {}):
                                problems.append(f'{module}: {test}[{value}] is in groups '
                                                f'{values[test][value]} and {group}')
                            values[test][value] = group
                        seen[test] = group
                        continue
                    if test in seen:
                        problems.append(f'{module}: {test} is in groups {seen[test]} and {group}')
                    seen[test] = group
        for test, part in partitions.items():
            if test not in known:
                problems.append(f'{module}: partition {test} matches no test')
                continue
            modname, func = part['universe'].split(':')
            universe = set(getattr(importlib.import_module(modname), func)())
            if set(values.get(test, {})) != universe:
                problems.append(f'{module}: {test} partition misses {sorted(universe - set(values.get(test, {})))} '
                                f'or invents {sorted(set(values.get(test, {})) - universe)}')
        for test in known:
            if test not in seen:
                problems.append(f'{module}: {test} is in no group')
    return problems


def group_environment(entries):
    """The environment variables a group's entries set; two different values for one variable are an error."""
    env = {}
    for entry in entries:
        for key, value in ((entry.get('env') or {}) if isinstance(entry, dict) else {}).items():
            if env.setdefault(key, value) != value:
                raise SystemExit(f'group sets {key} twice with different values')
    return env


class TimedResult(unittest.TextTestResult):
    """Prints each test's wall time, the numbers the group sizes are balanced from."""

    def startTest(self, test):
        self._started = time.monotonic()
        super().startTest(test)

    def stopTest(self, test):
        print(f'\nTIME {time.monotonic() - self._started:7.1f}s {test.id()}', flush=True)
        super().stopTest(test)


def main(argv):
    if not argv or argv[0] not in ('list', 'check', 'run'):
        print(__doc__)
        return 2
    sys.path.insert(0, str(ROOT))
    suites = load()
    if argv[0] == 'list':
        for module, spec in suites.items():
            for group in spec['groups']:
                print(module, group)
        return 0
    if argv[0] == 'check':
        problems = check(suites)
        print('\n'.join(problems) if problems else 'suite groups cover every test exactly once')
        return 1 if problems else 0
    module, group = argv[1:3]
    entries = suites[module]['groups'][group]
    if 'parts' in suites[module]:
        problems = check_parts(module, suites[module], discovered(module))
        if problems:
            print('\n'.join(problems))
            return 2
        _mod, _parts, _check, run_part = _parts_module(module, suites[module])
        codes = []
        for entry in entries:
            started = time.monotonic()
            codes.append(run_part(entry['part']))
            print(f'\nTIME {time.monotonic() - started:7.1f}s {module} part {entry["part"]}', flush=True)
        return 0 if not any(codes) else 1
    known = discovered(module)
    os.environ.update(group_environment(entries))
    names = expand(module, entries, known)
    result = unittest.TextTestRunner(verbosity=1, resultclass=TimedResult).run(
        unittest.defaultTestLoader.loadTestsFromNames([module + '.' + name for name in names]))
    return 0 if result.wasSuccessful() else 1


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
