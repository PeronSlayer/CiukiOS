#!/usr/bin/env python3
"""`make test-host`: the host tests of the serial target, run as bounded units in parallel.

fx-hostpar (2026-12-23). The target used to run, one after another:

    bash scripts/test/host_kernel_tests.sh
    python3 tests/loader_stub/test_static.py
    python3 -m unittest discover -s tests/host
    python3 -B -m unittest discover -s tests/host/font

This sweep runs the same tests as units, CIUKI_HOST_JOBS at a time:

* `script:host_kernel_tests.sh` (with --without-suite-groups: the script skips the
  kernel_loader groups, which the sweep runs, and its `sweep_unit` lines, the
  invocations that only repeat a sweep unit) and `script:loader_stub`;
* `module:<name>` for every module (or package with `load_tests`) that
  `unittest discover -s tests/host` collects, named and imported as discovery
  imports it, in its own process; the enumeration reads the directory tree
  only, by the rules of unittest/loader.py, and never imports a test module;
* `group:<module>/<group>` for the modules of tests/host/suite_groups.json,
  the groups of one module one after another (they share a build directory);
* `discover:font`, the separate font discovery.

A unit that runs longer than CIUKI_HOST_TIMEOUT (default 900 s, or its bound in
tests/host/host_sweep.json) is killed with its process group and session and is
a TIMEOUT. Units listed in one chain of tests/host/host_sweep.json run one after
another (they write the same fixed build paths); in a chain with a `hub`, only
the hub excludes the others: it runs first and alone among them, and the other
members then run in parallel with each other. The exit status is 0 only when
every unit exited 0. Each unit's output goes to its own log under
build/host/sweep/<UTC stamp>/ (the three newest runs are kept; the units'
temporary directory is its tmp/, removed at the end); stdout gets one line per unit and a
summary.

    host_sweep.py                    run the sweep
    host_sweep.py --only FILE        run only the units FILE names (one name or fnmatch pattern per line)
    host_sweep.py --list             print the units (unit, chains, estimate) without running them
    host_sweep.py --check-coverage   compare the enumeration with unittest's own discovery (imports)
    host_sweep.py --run-module NAME  (internal) run one discovery module as discovery would
See docs/design/test-architecture.md, "Parallel host sweep (fx-hostpar)".
"""
import ast
import ctypes
import fnmatch
import json
import os
import re
import shutil
import signal
import subprocess
import sys
import threading
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
TOP = 'tests/host'                      # `python3 -m unittest discover -s tests/host`
FONT_TOP = 'tests/host/font'            # `python3 -B -m unittest discover -s tests/host/font`
PATTERN = 'test*.py'                    # unittest's default discovery pattern
GROUPS = ROOT / 'tests/host/suite_groups.json'
CONFIG = ROOT / 'tests/host/host_sweep.json'
SWEEP_DIR = ROOT / 'build/host/sweep'
TIMINGS = SWEEP_DIR / 'timings.json'    # the previous run's unit times (not checked in)
GROUP_PREFIX = 'tests.host.'            # suite_groups.json names modules from the repository root
DEFAULT_TIMEOUT = 900
DEFAULT_ESTIMATE = 10
TAIL_LINES = 40
PR_SET_CHILD_SUBREAPER = 36             # prctl(2), <linux/prctl.h>
TAIL_WIDTH = 400
KEEP_RUNS = 3                           # run directories kept under build/host/sweep (the newest)
RUN_DIR = re.compile(r'^\d{8}T\d{6}Z(?:-\d+)?$')   # a run directory's name (UTC stamp)


# ---------------------------------------------------------------------------
# Enumeration (no test module is imported)

def _valid_module_name():
    import unittest.loader
    return unittest.loader.VALID_MODULE_NAME


def _defines_load_tests(init):
    """True when a package's __init__.py binds `load_tests` at module level (read, not imported)."""
    try:
        tree = ast.parse(Path(init).read_bytes(), filename=str(init))
    except (SyntaxError, ValueError, OSError):
        return True  # discovery would fail to import it: keep it a unit so the failure is seen
    return _binds(tree.body, 'load_tests')


def _binds(body, name):
    for node in body:
        if isinstance(node, (ast.FunctionDef, ast.AsyncFunctionDef, ast.ClassDef)) and node.name == name:
            return True
        if isinstance(node, (ast.Import, ast.ImportFrom)):
            if any((alias.asname or alias.name.split('.')[0]) == name or alias.name == '*' for alias in node.names):
                return True
        targets = []
        if isinstance(node, ast.Assign):
            targets = node.targets
        elif isinstance(node, (ast.AnnAssign, ast.AugAssign)):
            targets = [node.target]
        for target in targets:
            if any(isinstance(n, ast.Name) and n.id == name for n in ast.walk(target)):
                return True
        if isinstance(node, (ast.If, ast.Try, ast.With, ast.For, ast.While)):
            inner = list(node.body) + list(getattr(node, 'orelse', [])) + list(getattr(node, 'finalbody', []))
            for handler in getattr(node, 'handlers', []):
                inner += handler.body
            if _binds(inner, name):
                return True
    return False


def _may_define_tests(init):
    """A package without load_tests contributes the TestCases of its __init__.py: none when the
    file holds nothing but a docstring or `pass` (any other statement could bind a TestCase)."""
    try:
        tree = ast.parse(Path(init).read_bytes(), filename=str(init))
    except (SyntaxError, ValueError, OSError):
        return True
    for index, node in enumerate(tree.body):
        if isinstance(node, ast.Pass):
            continue
        if index == 0 and isinstance(node, ast.Expr) and isinstance(node.value, ast.Constant) \
                and isinstance(node.value.value, str):
            continue
        return True
    return False


def discover_modules(top, pattern=PATTERN):
    """The module names `unittest discover -s <top>` loads, by the rules of unittest/loader.py.

    Files: a valid identifier name (VALID_MODULE_NAME) matching the pattern (fnmatch, as
    TestLoader._match_path). Directories: only packages (an __init__.py file); a package is
    imported and its own TestCases loaded; a package whose __init__ defines `load_tests` is
    loaded through it and not recursed into. Returns (name, kind) pairs, kind 'module' or
    'package'; packages are returned only when they can contribute tests (load_tests, an
    __init__ holding more than a docstring, or a name that cannot be imported).
    """
    top = os.path.abspath(top)
    valid = _valid_module_name()
    found = []

    def name_of(path):
        rel = os.path.relpath(os.path.splitext(os.path.normpath(path))[0], top)
        return rel.replace(os.path.sep, '.')

    def walk(directory):
        for entry in sorted(os.listdir(directory)):
            full = os.path.join(directory, entry)
            if os.path.isfile(full):
                if valid.match(entry) and fnmatch.fnmatch(entry, pattern):
                    found.append((name_of(full), 'module'))
            elif os.path.isdir(full):
                init = os.path.join(full, '__init__.py')
                if not os.path.isfile(init):
                    continue
                name = name_of(full)
                if '.' in entry or _defines_load_tests(init):
                    # A dotted directory name cannot be imported: discovery records the failed
                    # import as a test and does not recurse; the unit fails the same way.
                    found.append((name, 'package'))
                    continue
                if _may_define_tests(init):
                    found.append((name, 'package'))
                walk(full)

    walk(top)
    return found


def _module_estimates(config, previous):
    estimates = dict(config.get('measured_seconds', {}))
    estimates.update(previous)
    return estimates


class Unit:
    """`chains`: chains the unit holds alone (no other member of them runs meanwhile); `shared`: hub
    chains the unit is an ordinary member of (it waits for the hub, not for the other members)."""

    def __init__(self, name, argv, chains=(), bound=None, estimate=DEFAULT_ESTIMATE, shared=()):
        self.name, self.argv, self.bound, self.estimate = name, argv, bound, estimate
        self.chains = set(chains)
        self.shared = set(shared)

    def chain_labels(self):
        return sorted(self.chains) + sorted(c + '(member)' for c in self.shared)

    def __repr__(self):
        return f'Unit({self.name!r})'


def load_config():
    return json.loads(CONFIG.read_text()) if CONFIG.is_file() else {}


def load_previous(path=TIMINGS):
    try:
        data = json.loads(Path(path).read_text())
        return {k: float(v) for k, v in data.items() if isinstance(v, (int, float))}
    except (OSError, ValueError, AttributeError):
        return {}


def build_units(root=ROOT, config=None, groups=None, previous=None, python=None):
    """Every unit of the sweep and the chains; raises SystemExit on an inconsistent configuration."""
    python = python or sys.executable
    config = load_config() if config is None else config
    groups = json.loads(GROUPS.read_text())['suites'] if groups is None else groups
    estimates = _module_estimates(config, load_previous() if previous is None else previous)
    script = str(Path(__file__).resolve())
    units = [
        Unit('script:host_kernel_tests.sh', ['bash', 'scripts/test/host_kernel_tests.sh', '--without-suite-groups']),
        Unit('script:loader_stub', ['python3', 'tests/loader_stub/test_static.py']),
    ]
    discovered = discover_modules(os.path.join(root, TOP))
    grouped = {}
    for name, kind in discovered:
        if GROUP_PREFIX + name in groups:
            grouped[name] = GROUP_PREFIX + name
            continue
        units.append(Unit('module:' + name, [python, script, '--run-module', name]))
    missing = sorted(m for m in groups if m[len(GROUP_PREFIX):] not in grouped)
    if missing:
        raise SystemExit(f'host_sweep: suite_groups.json names modules discovery does not collect: {missing}')
    for name, module in grouped.items():
        spec = groups[module]
        for group in spec['groups']:
            units.append(Unit(f'group:{module}/{group}',
                              [python, '-B', 'tests/host/suite_groups.py', 'run', module, group],
                              chains={'groups:' + module},
                              estimate=spec.get('measured_seconds', {}).get(group, DEFAULT_ESTIMATE)))
    units.append(Unit('discover:font', [python, '-B', '-m', 'unittest', 'discover', '-s', FONT_TOP]))
    by_name = {u.name: u for u in units}
    for unit in units:
        if unit.name in estimates and not unit.name.startswith('group:'):
            unit.estimate = estimates[unit.name]
        elif unit.name in estimates:
            unit.estimate = max(unit.estimate, estimates[unit.name])
    for name, spec in config.get('bounds', {}).items():
        if name not in by_name:
            raise SystemExit(f'host_sweep: bound for unknown unit {name}')
        by_name[name].bound = int(spec['seconds'])
    module_units = {u.name[len('module:'):]: u for u in units if u.name.startswith('module:')}
    names = [chain['name'] for chain in config.get('chains', [])]
    hubs = {}
    if len(set(names)) != len(names):
        raise SystemExit('host_sweep: chain names repeat')
    for chain in config.get('chains', []):
        cname = chain['name']
        if not chain.get('reason'):
            raise SystemExit(f'host_sweep: chain {cname} has no reason')
        members = []
        for pattern in chain.get('units', []):
            matched = [u for u in units if fnmatch.fnmatchcase(u.name, pattern)]
            if not matched:
                raise SystemExit(f'host_sweep: chain {cname}: {pattern} matches no unit')
            members += matched
        run_by = []
        if chain.get('modules_run_by'):
            run_by = [module_units[name] for name in
                      sorted(modules_run_by(root, chain['modules_run_by'], module_units))]
            members += run_by
        hub = chain.get('hub')
        if hub is not None and hub not in {u.name for u in members}:
            raise SystemExit(f'host_sweep: chain {cname}: hub {hub} is not a member')
        if chain.get('modules_run_by') and hub is None:
            raise SystemExit(f'host_sweep: chain {cname}: modules_run_by needs a hub')
        for unit in members:
            if hub is not None and unit.name != hub:
                unit.shared.add(cname)
            else:
                unit.chains.add(cname)
        if hub is not None:
            hubs[cname] = (by_name[hub], {by_name[hub].name} | {u.name for u in run_by})
    for cname, (hub, inside) in hubs.items():
        # The hub runs `inside` (itself and the modules it runs) within its own process; a unit that must
        # not run beside one of them (a common ordinary chain) must not run beside the hub either.
        for other in config.get('chains', []):
            if other.get('hub') is not None:
                continue
            holders = [u for u in units if other['name'] in u.chains]
            if any(u.name in inside for u in holders):
                for unit in holders:
                    if unit is not hub:
                        unit.shared.add(cname)
    for cname, (hub, _) in hubs.items():
        if hub.shared:
            # Its own members wait for it while it waits for the other hub: a cycle could leave
            # every worker waiting (the scheduler would end it with NOT RUN units).
            raise SystemExit(f'host_sweep: chain {cname}: hub {hub.name} is an ordinary member of the hub '
                             f'chain(s) {sorted(hub.shared)}')
    return units


def select_units(units, path):
    """The units a --only file names: one unit name or fnmatch pattern per line, # comments."""
    patterns = [line.split('#', 1)[0].strip() for line in Path(path).read_text().splitlines()]
    patterns = [p for p in patterns if p]
    chosen = set()
    for pattern in patterns:
        matched = {u.name for u in units if fnmatch.fnmatchcase(u.name, pattern)}
        if not matched:
            raise SystemExit(f'host_sweep: --only: {pattern} matches no unit')
        chosen |= matched
    return [u for u in units if u.name in chosen]


_SCRIPT_REF = re.compile(r'(?<![A-Za-z0-9_.-])((?:tests|scripts)/[A-Za-z0-9_./-]+\.sh)\b')
_PY_REF = re.compile(r'(?<![A-Za-z0-9_.-])tests/host/([A-Za-z0-9_./-]+)\.py\b')
_DISCOVER_REF = re.compile(r'discover\s+-s\s+["\']?(?:\$root/|\$\{root\}/|\$ROOT/)?(tests/host[A-Za-z0-9_./-]*)["\']?'
                           r'\s+-p\s+["\']?([A-Za-z0-9_.*?\[\]-]+)["\']?')
_DOTTED_REF = re.compile(r'(?<![A-Za-z0-9_])tests\.host\.([A-Za-z0-9_.]+)')
_HEREDOC = re.compile(r'<<-?\s*([\'"]?)([A-Za-z_][A-Za-z0-9_]*)\1')
# `sweep_unit` as the first word of a simple shell statement (host_kernel_tests.sh --without-suite-groups)
SWEEP_UNIT_CALL = re.compile(r'(?:^\s*|[;&|({]\s*|\b(?:then|do|else)\s+)sweep_unit\s')
# A top-level block of host_kernel_tests.sh that only runs for a mode argument (`if [[ ${1:-} == --x ]]; then`)
_MODE_BLOCK = re.compile(r'^if \[\[ \$\{1:-\} == (--[A-Za-z0-9-]+)(?: \|\| \$\{1:-\} == --[A-Za-z0-9-]+)* \]\]; then$')
SWEEP_FLAG = '--without-suite-groups'


def script_statements(text):
    """The logical lines of a shell script as (first line number, text, kind): backslash continuations
    joined, kind 'shell'; the lines of a here-document body one by one, kind 'heredoc'."""
    lines = text.split('\n')
    result, index, heredoc = [], 0, None
    while index < len(lines):
        if heredoc is not None:
            if lines[index].strip() == heredoc:
                heredoc = None
            else:
                result.append((index + 1, lines[index], 'heredoc'))
            index += 1
            continue
        start, statement = index, lines[index]
        while statement.endswith('\\') and index + 1 < len(lines):
            index += 1
            statement = statement[:-1] + ' ' + lines[index].strip()
        if not statement.lstrip().startswith('#'):
            match = _HEREDOC.search(statement)
            if match and '<<<' not in statement:
                heredoc = match.group(2)
        result.append((start + 1, statement, 'shell'))
        index += 1
    return result


def is_sweep_unit_call(statement):
    return SWEEP_UNIT_CALL.search(statement) is not None


def default_path_statements(text, hub=True):
    """The statements of a script that can run under the sweep: comment lines and `sweep_unit` calls
    left out, and for the hub script (invoked with --without-suite-groups only) also its top-level
    mode-argument blocks. Here-document bodies stay (a heredoc may run anything)."""
    kept, skipping = [], False
    for number, statement, kind in script_statements(text):
        if skipping:
            if kind == 'shell' and re.match(r'^fi\b', statement):
                skipping = False
            continue
        if kind == 'shell':
            stripped = statement.strip()
            if not stripped or stripped.startswith('#') or is_sweep_unit_call(statement):
                continue
            mode = _MODE_BLOCK.match(statement) if hub else None
            if mode and mode.group(1) != SWEEP_FLAG:
                skipping = True
                continue
        kept.append((number, statement, kind))
    return kept


def modules_run_by(root, script, module_names):
    """Discovery modules a shell script (and the shell scripts it names) still runs under the sweep, read
    from its text: tests/host/<path>.py, `unittest discover -s tests/host[/dir] -p <pattern>` and
    tests.host.<name>. Comment lines and `sweep_unit` calls are not read, nor the hub script's own
    mode-argument blocks (default_path_statements). Names are the discovery names present in
    `module_names`; an over-approximation is intended."""
    root = Path(root)
    found, seen, queue = set(), set(), [(script, True)]
    while queue:
        rel, hub = queue.pop()
        if rel in seen or not (root / rel).is_file():
            continue
        seen.add(rel)
        text = '\n'.join(statement for _, statement, _ in
                         default_path_statements((root / rel).read_text(errors='replace'), hub=hub))
        queue += [(nested, False) for nested in _SCRIPT_REF.findall(text)]
        for path in _PY_REF.findall(text):
            found.add(path.replace('/', '.'))
        for directory, pattern in _DISCOVER_REF.findall(text):
            base = root / directory
            if base.is_dir():
                for path in base.rglob('*.py'):
                    if fnmatch.fnmatch(path.name, pattern):
                        found.add('.'.join(path.relative_to(root / TOP).with_suffix('').parts))
        for dotted in _DOTTED_REF.findall(text):
            parts = dotted.split('.')
            for size in range(len(parts), 0, -1):
                if '.'.join(parts[:size]) in module_names:
                    found.add('.'.join(parts[:size]))
                    break
    return {name for name in found if name in module_names}


# ---------------------------------------------------------------------------
# Running one discovery module (child mode)

def run_module(name, top=TOP):
    """Load and run one module the way `python3 -m unittest discover -s <top>` loads it.

    sys.path is [<top>, <cwd>, ...] as under `python3 -m unittest discover`; the module is
    imported by its discovery name, a package is marked as loading (so its load_tests may call
    loader.discover without recursing into itself), and the tests are loaded with
    loadTestsFromModule(module, pattern='test*.py') and run with unittest.main's runner settings.
    A module without tests passes, as it contributes nothing to the whole discovery.
    """
    import unittest
    import unittest.loader as uloader
    cwd = os.getcwd()
    sys.path[0] = cwd
    topdir = os.path.abspath(top)
    if topdir not in sys.path:
        sys.path.insert(0, topdir)
    sys.argv[:] = [os.path.basename(sys.executable) + ' -m unittest', 'discover', '-s', top]
    loader = unittest.TestLoader()
    loader._top_level_dir = topdir
    path = os.path.join(topdir, *name.split('.'))
    package = os.path.isdir(path)
    full_path = os.path.join(path, '__init__.py') if package else path + '.py'
    try:
        __import__(name)
        module = sys.modules[name]
    except unittest.SkipTest as e:
        suite = uloader._make_skipped_test(name, e, loader.suiteClass)
    except:  # noqa: E722 - discovery turns any import failure (SystemExit included) into a failed test
        suite, message = uloader._make_failed_import_test(name, loader.suiteClass)
        loader.errors.append(message)
    else:
        if not package:
            mod_file = os.path.abspath(getattr(module, '__file__', full_path))
            if os.path.splitext(os.path.realpath(mod_file))[0].lower() != \
                    os.path.splitext(os.path.realpath(full_path))[0].lower():
                raise ImportError(f'{name!r} module incorrectly imported from '
                                  f'{os.path.dirname(os.path.realpath(mod_file))!r}. Expected '
                                  f'{os.path.dirname(full_path)!r}. Is this module globally installed?')
        else:
            loader._loading_packages.add(name)
        try:
            suite = loader.loadTestsFromModule(module, pattern=PATTERN)
        finally:
            loader._loading_packages.discard(name)
    warnings = None if sys.warnoptions else 'default'
    result = unittest.TextTestRunner(verbosity=1, warnings=warnings).run(suite)
    return 0 if result.wasSuccessful() else 1


# ---------------------------------------------------------------------------
# Coverage check: the enumeration against unittest's own discovery (imports, in a child)

_COVERAGE_CHILD = r'''
import json, os, sys, unittest
top = sys.argv[1]
loaded, stack = {}, []
class Recorder(unittest.TestLoader):
    def loadTestsFromModule(self, module, *, pattern=None):
        name = module.__name__
        is_package = hasattr(module, '__path__')
        nested = bool(stack)
        stack.append(name)
        try:
            suite = super().loadTestsFromModule(module, pattern=pattern)
        finally:
            stack.pop()
        if not nested:
            loaded[name] = {'package': is_package, 'load_tests': getattr(module, 'load_tests', None) is not None,
                            'tests': suite.countTestCases(), 'file': getattr(module, '__file__', None)}
        return suite
def walk(suite):
    for test in suite:
        if isinstance(test, unittest.TestSuite):
            yield from walk(test)
        else:
            yield test
suite = Recorder().discover(top)
tests = list(walk(suite))
failed = sorted(t._testMethodName for t in tests if type(t).__name__ == '_FailedTest')
# unittest.loader._make_skipped_test: a module that raises SkipTest at import becomes one skipped test,
# class ModuleSkipped, named after the module; loadTestsFromModule never sees it.
skipped = sorted(t._testMethodName for t in tests if type(t).__name__ == 'ModuleSkipped')
with open(sys.argv[2], 'w') as handle:
    json.dump({'loaded': loaded, 'failed': failed, 'skipped': skipped}, handle)
'''


def discovery_modules_by_import(top, root=ROOT, timeout=None, details=None, empty=None):
    """Module names that unittest's discovery itself loads (imports every module, in a child whose
    output is discarded; it writes only the recorded names to a small JSON file): modules, packages
    with tests or load_tests, failed imports and modules that raise SkipTest at import. `details`, a
    dict, receives for each name the file discovery loaded it from, 'failed import' or 'skipped at
    import'; `empty`, a set, receives the packages discovery imported that contribute no test. The
    child's temporary directory is a scratch directory under <root>/build/host/sweep (imports may build things),
    removed afterwards."""
    import tempfile
    scratch_parent = Path(root) / 'build/host/sweep'
    scratch_parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix='coverage-', dir=scratch_parent) as temp:
        record = Path(temp) / 'loaded.json'
        scratch = Path(temp) / 'tmp'
        scratch.mkdir()
        proc = subprocess.Popen([sys.executable, '-c', _COVERAGE_CHILD, top, str(record)], cwd=root,
                                stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
                                start_new_session=True, env=dict(os.environ, TMPDIR=str(scratch)))
        try:
            proc.wait(timeout=timeout)
        except subprocess.TimeoutExpired:
            kill_unit(proc.pid)
            proc.wait()
            raise SystemExit(f'host_sweep: the coverage discovery ran longer than {timeout}s')
        finally:
            kill_unit(proc.pid, reaped=proc.returncode is not None)
        try:
            data = json.loads(record.read_text())
        except (OSError, ValueError):
            raise SystemExit(f'host_sweep: coverage child exited {proc.returncode} without a result')
    names = set(data['failed']) | set(data.get('skipped', []))
    for name, info in data['loaded'].items():
        if not info['package'] or info['load_tests'] or info['tests']:
            names.add(name)
        elif empty is not None:
            empty.add(name)
    if details is not None:
        for name in names:
            where = data['loaded'].get(name, {}).get('file')
            if name in data['failed']:
                details[name] = 'failed import'
            elif name in data.get('skipped', []):
                details[name] = 'skipped at import'
            else:
                details[name] = os.path.relpath(where, root) if where else '?'
    return names


def check_coverage(units, top=TOP, root=ROOT, timeout=None):
    """Problems between the units and discovery's own module set (empty when they agree). A package
    discovery imports without any test may have a unit or not: either way it contributes nothing."""
    details, empty = {}, set()
    expected = discovery_modules_by_import(top, root, timeout, details, empty)
    listed = {}
    for unit in units:
        if unit.name.startswith('module:'):
            name = unit.name[len('module:'):]
        elif unit.name.startswith('group:'):
            name = unit.name[len('group:'):].split('/')[0][len(GROUP_PREFIX):]
        else:
            continue
        listed.setdefault(name, set()).add(unit.name.split(':')[0])
    problems = [f'discovery loads {name} ({details.get(name, "?")}), the sweep has no unit for it'
                for name in sorted(expected - set(listed))]
    problems += [f'the sweep runs {name}, discovery does not load it'
                 for name in sorted(set(listed) - expected - empty)]
    problems += [f'{name} is both a module unit and groups' for name, kinds in sorted(listed.items()) if len(kinds) > 1]
    return problems


# ---------------------------------------------------------------------------
# Results

_RAN = re.compile(r'^Ran (\d+) tests? in [0-9.]+s$')
_VERDICT = re.compile(r'^(OK|FAILED)(?: \((.*)\))?$')


def parse_results(text):
    """Sum every unittest result block (`Ran N tests in Xs`, blank line, `OK|FAILED (...)`) of a log."""
    totals = {'tests': 0, 'failures': 0, 'errors': 0, 'skipped': 0, 'expected_failures': 0,
              'unexpected_successes': 0, 'results': 0}
    lines = text.splitlines()
    for index, line in enumerate(lines):
        ran = _RAN.match(line.strip())
        if not ran:
            continue
        verdict = None
        for follow in lines[index + 1:index + 4]:
            verdict = _VERDICT.match(follow.strip())
            if verdict or follow.strip():
                break
        if not verdict:
            continue
        totals['tests'] += int(ran.group(1))
        totals['results'] += 1
        for part in (verdict.group(2) or '').split(','):
            if '=' not in part:
                continue
            key, value = (s.strip() for s in part.split('=', 1))
            key = key.replace(' ', '_')       # "expected failures", "unexpected successes"
            if key in totals and value.isdigit():
                totals[key] += int(value)
    return totals


def tail(path, count=TAIL_LINES, width=TAIL_WIDTH):
    """The last `count` lines of a log, read from its end (logs may be large), each cut to `width`."""
    try:
        with open(path, 'rb') as handle:
            handle.seek(0, os.SEEK_END)
            size = handle.tell()
            handle.seek(max(0, size - 256 * 1024))
            data = handle.read().decode('utf-8', 'replace')
    except OSError as e:
        return [f'(log unreadable: {e})']
    return [line[:width] + (' ...' if len(line) > width else '') for line in data.splitlines()[-count:]]


def read_log_text(path, limit=32 * 1024 * 1024):
    """A log's text for result parsing: whole up to 2 x limit bytes, else its first and last `limit` bytes."""
    try:
        with open(path, 'rb') as handle:
            size = os.fstat(handle.fileno()).st_size
            data = handle.read(limit)
            if size > 2 * limit:
                handle.seek(size - limit)
                data += b'\n' + handle.read(limit)
            else:
                data += handle.read()
        return data.decode('utf-8', 'replace')
    except OSError:
        return ''


# ---------------------------------------------------------------------------
# Processes

def _proc_table(with_state=False):
    """(pid, ppid, pgid, sid) of every process, with its state letter (proc_pid_stat(5) field 3) last
    when `with_state`."""
    table = []
    for entry in os.listdir('/proc'):
        if not entry.isdigit():
            continue
        try:
            with open(f'/proc/{entry}/stat', 'rb') as handle:
                stat = handle.read().decode('ascii', 'replace')
        except OSError:
            continue
        fields = stat[stat.rfind(')') + 2:].split()
        try:
            row = (int(entry), int(fields[1]), int(fields[2]), int(fields[3]))
        except (IndexError, ValueError):
            continue
        table.append(row + (fields[0],) if with_state else row)
    return table


def become_subreaper():
    """Make this process the child subreaper of its descendants (prctl(2) PR_SET_CHILD_SUBREAPER): a
    process a unit leaves behind in another session, whose parent then exits, is re-parented to the
    sweep instead of init or the user's systemd, so the sweep can still find and kill it."""
    try:
        libc = ctypes.CDLL(None, use_errno=True)
        return libc.prctl(PR_SET_CHILD_SUBREAPER, 1, 0, 0, 0) == 0
    except (OSError, AttributeError):
        return False


def _cmdline(pid):
    try:
        with open(f'/proc/{pid}/cmdline', 'rb') as handle:
            return handle.read(400).replace(b'\0', b' ').decode('utf-8', 'replace').strip()[:200]
    except OSError:
        return '?'


def unit_processes(leader, reaped=False):
    """Processes of a unit: its session/process group (leader = sid = pgid) and every descendant of
    them. While the leader is alive or a zombie its PID is held, so its children are walked too; once
    it has been reaped (`reaped`) the walk starts only from processes still in its session or process
    group (the kernel does not hand out a PID still used as a session or group ID), never from the
    freed PID, whose real children were re-parented when it exited."""
    table = _proc_table(with_state=True)
    children = {}
    for pid, ppid, _, _, _ in table:
        children.setdefault(ppid, []).append(pid)
    found = {pid for pid, _, pgid, sid, _ in table if sid == leader or pgid == leader}
    if not reaped and any(pid == leader for pid, _, _, _, _ in table):
        found.add(leader)                     # also a leader that heads no group (an orphan may not)
    stack = list(found) if reaped else [leader] + list(found)
    while stack:
        for child in children.get(stack.pop(), []):
            if child not in found:
                found.add(child)
                stack.append(child)
    found.discard(os.getpid())
    return found - {pid for pid, _, _, _, state in table if state in 'ZX'}   # ended, not yet reaped


def kill_unit(leader, reaped=False):
    """SIGKILL a unit's process group, session and descendants; returns how many processes were signalled.
    `reaped`: the leader's exit status has been collected (see unit_processes)."""
    count = 0
    for _ in range(3):
        pids = unit_processes(leader, reaped)
        if not pids:
            break
        try:
            os.killpg(leader, signal.SIGKILL)
        except OSError:
            pass
        for pid in pids:
            try:
                os.kill(pid, signal.SIGKILL)
                count += 1
            except OSError:
                pass
        time.sleep(0.05)
    return count


def prune_runs(sweep_dir=SWEEP_DIR, keep=KEEP_RUNS):
    """Delete all but the newest `keep` run directories (UTC-stamp names) under build/host/sweep; returns
    the deleted names. Nothing else there is touched (timings.json, other files)."""
    try:
        runs = sorted(entry.name for entry in Path(sweep_dir).iterdir() if entry.is_dir() and RUN_DIR.match(entry.name))
    except OSError:
        return []
    old = runs[:-keep] if keep > 0 else runs
    for name in old:
        shutil.rmtree(Path(sweep_dir) / name, ignore_errors=True)
    return old


class Sweep:
    """Runs units on `jobs_count` workers. Units that hold a chain never run at the same time as another
    member of it; the members of a hub chain (`Unit.shared`) wait until its hub has run and then run in
    parallel with each other. A free worker takes the runnable unit with the most remaining work (its
    own estimate, or the remaining estimate of its longest chain), so long units and long chains start
    first. Every unit's temporary directory is `tmp_dir` (created at the start of run(), removed at its end) when one
    is given; the rest of the environment is passed through unchanged."""

    def __init__(self, units, jobs_count, timeout, log_dir, out=sys.stdout, root=ROOT, reaper=False, tmp_dir=None):
        self.units, self.jobs_count, self.timeout, self.log_dir, self.out = units, jobs_count, timeout, log_dir, out
        self.root = root
        self.reaper = reaper                  # this process is a child subreaper (become_subreaper)
        self.tmp_dir = Path(tmp_dir) if tmp_dir is not None else None
        self.env = None
        self.leaders = set()                  # unit processes subprocess still has to wait for
        self.orphans_killed = []              # (pid, argv text) of orphans killed at the end
        # Reentrant: kill_orphans and stop may run in the main thread while it already holds them.
        self.lock = threading.RLock()         # output, results, running processes, `stopping`
        self.cond = threading.Condition(threading.RLock())   # scheduling state
        self.pending = list(units)
        self.busy = set()                     # chains held alone by a running unit
        self.members = {}                     # hub chain -> running ordinary members
        self.holders = {}                     # chain -> pending units that will hold it alone
        self.remaining = {}
        for unit in units:
            for chain in unit.chains:
                self.remaining[chain] = self.remaining.get(chain, 0) + unit.estimate
                self.holders[chain] = self.holders.get(chain, 0) + 1
        self.results = {}
        self.running = {}                     # unit name -> Popen
        self.active = 0                       # units taken by a worker and not yet finished
        self.stopping = False
        self.deadlock = []                    # units left when nothing could run (a configuration error)
        self.threads = []
        self.timings = None                   # where save_timings keeps the unit times (main: TIMINGS)

    def emit(self, line):
        with self.lock:
            self.out.write(line + '\n')
            self.out.flush()

    def log_path(self, unit):
        return self.log_dir / (re.sub(r'[^A-Za-z0-9_.-]+', '_', unit.name) + '.log')

    def run_unit(self, unit):
        bound = unit.bound or self.timeout
        log = self.log_path(unit)
        started = time.monotonic()
        status, code, leftovers, stopped = 'ERROR', None, 0, False
        with open(log, 'wb') as handle:
            handle.write(f'# unit {unit.name}\n# argv {unit.argv}\n# timeout {bound}s\n'.encode())
            if self.env is not None:
                handle.write(f'# temporary directory {self.tmp_dir}\n'.encode())
            handle.flush()
            proc = None
            try:
                # One section: a unit is either started and registered before stop() looks at `running`,
                # or not started at all; and never reaped as an orphan before subprocess waits for it.
                with self.lock:
                    if self.stopping:
                        handle.write(b'# not started: the sweep was stopping\n')
                        return
                    proc = subprocess.Popen(unit.argv, cwd=self.root, stdin=subprocess.DEVNULL, stdout=handle,
                                            stderr=subprocess.STDOUT, start_new_session=True, env=self.env)
                    self.leaders.add(proc.pid)
                    self.running[unit.name] = proc
            except OSError as e:
                handle.write(f'# could not start: {e}\n'.encode())
            if proc is not None:
                try:
                    code = proc.wait(timeout=bound)
                    status = 'PASS' if code == 0 else ('ERROR' if code < 0 else 'FAIL')
                except subprocess.TimeoutExpired:
                    status = 'TIMEOUT'
                    killed = kill_unit(proc.pid)          # not reaped yet: its PID is still held
                    code = proc.wait()
                    handle.write(f'\n# TIMEOUT after {bound}s: killed {killed} process(es)\n'.encode())
                finally:
                    with self.lock:
                        self.running.pop(unit.name, None)
                        if proc.returncode is not None:
                            self.leaders.discard(proc.pid)
                if status != 'TIMEOUT':
                    leftovers = kill_unit(proc.pid, reaped=True)
                    if leftovers:
                        handle.write(f'\n# {leftovers} process(es) of the unit were still running at its exit; '
                                     f'killed\n'.encode())
                stopped = self.stopping and status != 'PASS'
                if stopped:
                    status = 'ERROR'
                handle.write(f'\n# exit {code} status {status}\n'.encode())
        seconds = time.monotonic() - started
        counts = parse_results(read_log_text(log))
        with self.lock:
            self.results[unit.name] = {'status': status, 'seconds': seconds, 'exit': code, 'log': str(log),
                                       'counts': counts, 'leftovers': leftovers, 'started': started,
                                       'ended': started + seconds, 'stopped': stopped}
        self.emit(f'{status} {unit.name} {seconds:.0f}s')
        if self.reaper:
            self.reap_orphans()

    def _orphan_roots(self):
        """Children of this process that are not unit leaders: processes re-parented to the subreaper."""
        me = os.getpid()
        return [(pid, state) for pid, ppid, _, _, state in _proc_table(with_state=True)
                if ppid == me and pid not in self.leaders]

    def reap_orphans(self):
        """Collect the exit status of orphans that have ended, so that they do not stay zombies."""
        with self.lock:
            for pid, state in self._orphan_roots():
                if state in 'ZX':
                    try:
                        os.waitpid(pid, os.WNOHANG)
                    except ChildProcessError:
                        pass

    def kill_orphans(self):
        """At the end of the sweep every orphan still alive is a leftover of some unit: kill it with its
        session, process group and descendants."""
        if not self.reaper:
            return
        with self.lock:
            for _ in range(3):
                roots = [pid for pid, state in self._orphan_roots() if state not in 'ZX']
                if not roots:
                    break
                for pid in roots:
                    self.orphans_killed.append((pid, _cmdline(pid)))
                    kill_unit(pid)                        # our child, not reaped: its PID is held
                time.sleep(0.05)
        self.reap_orphans()

    def _pick(self):
        best, best_key = None, None
        for unit in self.pending:
            if (unit.chains | unit.shared) & self.busy:
                continue
            if any(self.members.get(c) for c in unit.chains):
                continue                      # a hub waits for running members to finish
            if any(self.holders.get(c) for c in unit.shared):
                continue                      # members wait for their pending hub
            work = max([unit.estimate] + [self.remaining[c] for c in unit.chains])
            key = (-work, -unit.estimate, unit.name)
            if best_key is None or key < best_key:
                best, best_key = unit, key
        return best

    def worker(self):
        while True:
            with self.cond:
                while True:
                    if self.stopping or not self.pending:
                        return
                    unit = self._pick()
                    if unit is not None:
                        break
                    if not self.active:
                        # Nothing runs and nothing can start: only a chain configuration that build_units
                        # should have rejected gets here. End the sweep; the units left are NOT RUN.
                        self.deadlock = [u.name for u in self.pending]
                        with self.lock:
                            self.stopping = True
                        self.cond.notify_all()
                        return
                    self.cond.wait()
                self.pending.remove(unit)
                self.active += 1
                self.busy |= unit.chains
                for chain in unit.chains:
                    self.holders[chain] -= 1
                for chain in unit.shared:
                    self.members[chain] = self.members.get(chain, 0) + 1
            try:
                self.run_unit(unit)
            finally:
                with self.cond:
                    self.active -= 1
                    self.busy -= unit.chains
                    for chain in unit.shared:
                        self.members[chain] -= 1
                    for chain in unit.chains:
                        self.remaining[chain] -= unit.estimate
                    self.cond.notify_all()

    def stop(self, *_):
        """Stop starting units and kill the running ones (also callable from the main thread while it
        holds the locks)."""
        with self.lock:
            self.stopping = True
            running = list(self.running.values())
        with self.cond:
            self.cond.notify_all()
        for proc in running:
            kill_unit(proc.pid, reaped=proc.returncode is not None)

    def join_workers(self, timeout=60):
        """Wait (bounded) for the workers to record the units stop() killed."""
        deadline = time.monotonic() + timeout
        for thread in self.threads:
            thread.join(max(0, deadline - time.monotonic()))

    def setup_tmp(self):
        if self.tmp_dir is None:
            return
        shutil.rmtree(self.tmp_dir, ignore_errors=True)   # left by an interrupted earlier sweep
        self.tmp_dir.mkdir(parents=True, exist_ok=True)
        self.env = dict(os.environ, TMPDIR=str(self.tmp_dir))

    def remove_tmp(self):
        """Remove the units' temporary directory (every unit has ended); returns False when something is left."""
        if self.tmp_dir is None:
            return True
        shutil.rmtree(self.tmp_dir, ignore_errors=True)
        return not self.tmp_dir.exists()

    def run(self):
        self.setup_tmp()
        self.threads = [threading.Thread(target=self.worker, daemon=True)
                        for _ in range(max(1, min(self.jobs_count, len(self.units))))]
        for thread in self.threads:
            thread.start()
        for thread in self.threads:
            while thread.is_alive():
                thread.join(0.5)
        self.kill_orphans()
        self.remove_tmp()                     # main() removes it after an interrupt, once the units are killed


def default_jobs():
    try:
        cpus = len(os.sched_getaffinity(0))
    except AttributeError:
        cpus = os.cpu_count() or 1
    return max(1, min(12, cpus - 2))


def _int_env(name, default):
    value = os.environ.get(name, '').strip()
    if not value:
        return default
    try:
        number = int(value)
    except ValueError:
        raise SystemExit(f'host_sweep: {name} must be an integer, not {value!r}')
    if number < 1:
        raise SystemExit(f'host_sweep: {name} must be at least 1')
    return number


def summarize(sweep, wall, out=sys.stdout):
    """The final summary; returns the exit status (0 only when every unit passed)."""
    totals = {'tests': 0, 'failures': 0, 'errors': 0, 'skipped': 0, 'expected_failures': 0,
              'unexpected_successes': 0}
    statuses = {}
    for name, result in sweep.results.items():
        statuses[result['status']] = statuses.get(result['status'], 0) + 1
        for key in totals:
            totals[key] += result['counts'].get(key, 0)
    not_run = [u.name for u in sweep.units if u.name not in sweep.results]
    failing = sorted((name for name, r in sweep.results.items() if r['status'] != 'PASS'))
    lines = ['', 'SUMMARY host sweep',
             f'units {len(sweep.units)}: ' + ', '.join(f'{k.lower()} {v}' for k, v in sorted(statuses.items())) +
             (f', not run {len(not_run)}' if not_run else ''),
             f'tests run {totals["tests"]}, failures {totals["failures"]}, errors {totals["errors"]}, '
             f'skipped {totals["skipped"]}, expected failures {totals["expected_failures"]}, '
             f'unexpected successes {totals["unexpected_successes"]} (from the unittest result lines of the logs)',
             f'wall time {wall:.0f}s ({wall / 60:.1f} min), workers {sweep.jobs_count}, timeout {sweep.timeout}s',
             f'logs {sweep.log_dir}']
    slowest = sorted(sweep.results.items(), key=lambda kv: -kv[1]['seconds'])[:10]
    lines.append('slowest: ' + ', '.join(f'{name} {r["seconds"]:.0f}s' for name, r in slowest))
    if sweep.orphans_killed:
        lines.append(f'orphaned processes left by units, killed at the end: {len(sweep.orphans_killed)}')
        lines.extend(f'    {pid} {argv}' for pid, argv in sweep.orphans_killed[:10])
    if failing or not_run:
        lines.append(f'FAILING UNITS ({len(failing)})' + (f', NOT RUN ({len(not_run)})' if not_run else ''))
        for name in failing:
            result = sweep.results[name]
            lines.append(f'--- {result["status"]} {name} (exit {result["exit"]}, {result["seconds"]:.0f}s, '
                         f'log {result["log"]})')
            lines.extend('    ' + line for line in tail(result['log']))
        if sweep.deadlock:
            lines.append('--- the chains left no runnable unit while none was running (a chain configuration '
                         'error): the units left were not run')
        for name in not_run:
            lines.append(f'--- NOT RUN {name}')
    ok = not failing and not not_run
    lines.append('HOST SWEEP ' + ('PASS' if ok else 'FAIL'))
    text = '\n'.join(lines) + '\n'
    out.write(text)
    out.flush()
    try:
        (sweep.log_dir / 'summary.txt').write_text(text)
    except OSError:
        pass
    return 0 if ok else 1


def save_timings(sweep):
    """results.tsv beside the logs; the unit times into sweep.timings (main: build/host/sweep/timings.json)."""
    if sweep.timings is not None:
        previous = load_previous(sweep.timings)
        for name, result in sweep.results.items():
            if not result.get('stopped'):
                previous[name] = round(result['seconds'], 1)
        try:
            Path(sweep.timings).write_text(json.dumps(previous, indent=1, sort_keys=True) + '\n')
        except OSError:
            pass
    with open(sweep.log_dir / 'results.tsv', 'w') as handle:
        for name, result in sorted(sweep.results.items()):
            counts = result['counts']
            handle.write(f'{result["status"]}\t{result["seconds"]:.1f}\t{result["exit"]}\t{counts["tests"]}\t'
                         f'{counts["failures"]}\t{counts["errors"]}\t{counts["skipped"]}\t{name}\n')


def main(argv):
    if argv[:1] == ['--run-module']:
        if len(argv) != 2:
            print('usage: host_sweep.py --run-module NAME', file=sys.stderr)
            return 2
        return run_module(argv[1])
    only = None
    if argv[:1] == ['--only'] and len(argv) == 2:
        only, argv = argv[1], []
    if argv and (argv[0] not in ('--list', '--check-coverage') or len(argv) != 1):
        print(__doc__)
        return 2
    only = only and os.path.abspath(only)
    os.chdir(ROOT)
    units = build_units()
    if argv[:1] == ['--list']:
        for unit in units:
            print(f'{unit.name}\t{",".join(unit.chain_labels()) or "-"}\t{unit.estimate:.0f}')
        return 0
    timeout = _int_env('CIUKI_HOST_TIMEOUT', DEFAULT_TIMEOUT)
    if argv[:1] == ['--check-coverage']:
        problems = check_coverage(units, timeout=max(timeout, 3600))
        print('\n'.join(problems) if problems else
              f'host sweep units cover the discovery of {TOP} exactly ({sum(1 for u in units if u.name.startswith(("module:", "group:")))} units)')
        return 1 if problems else 0
    if only:
        units = select_units(units, only)
    jobs = _int_env('CIUKI_HOST_JOBS', default_jobs())
    stamp = time.strftime('%Y%m%dT%H%M%SZ', time.gmtime())
    log_dir = SWEEP_DIR / stamp
    suffix = 1
    while log_dir.exists():
        suffix += 1
        log_dir = SWEEP_DIR / f'{stamp}-{suffix}'
    log_dir.mkdir(parents=True)
    pruned = prune_runs()
    # A short fixed folder (one sweep per tree): tests bind AF_UNIX sockets in the units' temporary folder (test_release_signing,
    # test_release_detector_round9), whose paths are limited to 107 bytes (review rv-hostpar-r2).
    tmp_dir = SWEEP_DIR / 't'
    sweep = Sweep(units, jobs, timeout, log_dir, reaper=become_subreaper(), tmp_dir=tmp_dir)
    sweep.timings = TIMINGS
    print(f'host sweep: {len(units)} units, {jobs} workers, timeout {timeout}s; '
          f'logs in {log_dir}; temporary files in {tmp_dir}' +
          (f'; removed {len(pruned)} older run(s), keeping {KEEP_RUNS}' if pruned else ''), flush=True)
    return execute(sweep)


def execute(sweep):
    """Run a sweep with SIGINT/SIGTERM/SIGHUP handling, save the timings and print the summary; returns
    the exit status (130 after a signal). The units' temporary directory is removed in every case."""
    previous = {sig: signal.getsignal(sig) for sig in (signal.SIGINT, signal.SIGTERM, signal.SIGHUP)}
    interrupted = []

    def on_signal(signum, _frame):
        # Only raise: the stop runs in the except block below, outside any lock the main thread may
        # hold here. A further signal while it runs is ignored, so the cleanup is not cut short.
        if interrupted:
            return
        interrupted.append(signum)
        raise KeyboardInterrupt(signum)

    for sig in previous:
        signal.signal(sig, on_signal)
    started = time.monotonic()
    try:
        try:
            sweep.run()
            save_timings(sweep)              # inside the try: a signal here still gets the interrupt summary
            return summarize(sweep, time.monotonic() - started, out=sweep.out)
        except KeyboardInterrupt:
            interrupted.append(0)             # also a Ctrl-C delivered as KeyboardInterrupt directly
            sweep.stop()
            sweep.join_workers()
            sweep.kill_orphans()
            sweep.emit('host sweep: interrupted; running units killed')
            save_timings(sweep)
            summarize(sweep, time.monotonic() - started, out=sweep.out)
            return 130
    finally:
        if not sweep.remove_tmp():
            sweep.emit(f'host sweep: could not remove {sweep.tmp_dir}')
        for sig, handler in previous.items():
            signal.signal(sig, handler)


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
