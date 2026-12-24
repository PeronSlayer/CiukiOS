"""fx-hostpar: scripts/test/host_sweep.py, the parallel `make test-host`.

Checks the enumeration against unittest's own discovery on a fake tree, the
module runner against discovery's loading rules, the grouped modules, the chain
scheduling, the timeout kill of a unit with its children, the exit status and
the unittest result parsing, and that `--list` on the real tree covers every
discovered module exactly once without importing any test module. Round 2
(review rv-hostpar): the `sweep_unit` lines of host_kernel_tests.sh are pure
duplicates of sweep units and every kept discovery-module line is allowlisted
with its reason, `--ata` runs every ATA check, the hub rules, no start after a
stop, reentrant locks and signal handling, the units' TMPDIR, run retention
and the coverage check's import-time skips and empty packages.
"""
import ast
import fnmatch
import importlib.util
import json
import os
import re
import signal
import subprocess
import sys
import tempfile
import textwrap
import threading
import time
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SCRIPT = ROOT / 'scripts/test/host_sweep.py'
# Loaded by file location: no change to sys.path for the modules discovery imports after this one.
_SPEC = importlib.util.spec_from_file_location('host_sweep', SCRIPT)
hs = importlib.util.module_from_spec(_SPEC)
_SPEC.loader.exec_module(hs)

PASSING = 'import unittest\nclass T(unittest.TestCase):\n    def test_ok(self): pass\n'


def write(path, text=''):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(textwrap.dedent(text))


def fake_tree(base):
    """A discovery tree with packages, plain directories, odd names and load_tests."""
    top = base / 'top'
    write(top / 'test_a.py', PASSING)
    write(top / 'test_noclass.py', 'X = 1\n')                       # imported, contributes nothing
    write(top / 'helper.py', PASSING)                               # does not match test*.py
    write(top / 'test-bad.py', PASSING)                             # not a valid identifier
    write(top / '1test.py', PASSING)                                # no match, invalid identifier
    write(top / 'test_data.txt', 'x')
    write(top / 'Test_upper.py', PASSING)                           # fnmatch is case sensitive on POSIX
    write(top / 'pkg/__init__.py', '"""A package."""\n')
    write(top / 'pkg/test_c.py', PASSING)
    write(top / 'pkg/sub/__init__.py', '')
    write(top / 'pkg/sub/test_d.py', PASSING)
    write(top / 'pkg/plain/test_hidden.py', PASSING)                # not a package: not discovered
    write(top / 'plain/test_e.py', PASSING)                         # not a package: not discovered
    write(top / 'ltpkg/__init__.py', '''
        import os
        def load_tests(loader, tests, pattern):
            tests.addTests(loader.discover(os.path.dirname(__file__), pattern=pattern))
            return tests
        ''')
    write(top / 'ltpkg/test_f.py', PASSING)                         # loaded through the package's load_tests
    write(top / 'test_g.py', '''
        import unittest
        class G(unittest.TestCase):
            def test_g(self): pass
        class Extra(unittest.TestCase):
            def test_extra(self): pass
        def load_tests(loader, tests, pattern):
            assert pattern == 'test*.py', pattern
            return loader.loadTestsFromTestCase(G)
        ''')
    write(top / 'classpkg/__init__.py', PASSING)                    # a package that defines a TestCase
    write(top / 'classpkg/test_h.py', PASSING)
    return top


class EnumerationTests(unittest.TestCase):
    def test_enumeration_equals_unittest_discovery_on_a_fake_tree(self):
        with tempfile.TemporaryDirectory() as temp:
            base = Path(temp)
            top = fake_tree(base)
            listed = {name for name, _ in hs.discover_modules(top)}
            self.assertEqual(listed, {'test_a', 'test_noclass', 'pkg.test_c', 'pkg.sub.test_d', 'ltpkg',
                                      'test_g', 'classpkg', 'classpkg.test_h'})
            by_import = hs.discovery_modules_by_import(str(top.relative_to(base)), base, timeout=120)
            self.assertEqual(listed, by_import)

    def test_kinds_and_the_enumeration_imports_nothing(self):
        with tempfile.TemporaryDirectory() as temp:
            top = fake_tree(Path(temp))
            write(top / 'test_boom.py', 'raise SystemExit("imported")\n')
            found = dict(hs.discover_modules(top))
            self.assertEqual(found['ltpkg'], 'package')
            self.assertEqual(found['classpkg'], 'package')
            self.assertEqual(found['test_boom'], 'module')
            self.assertNotIn('test_boom', sys.modules)

    def test_import_failures_are_units_as_in_discovery(self):
        with tempfile.TemporaryDirectory() as temp:
            base = Path(temp)
            top = base / 'top'
            write(top / 'test_broken.py', 'import does_not_exist_anywhere\n')
            write(top / 'test_exit.py', 'raise SystemExit(3)\n')
            listed = {name for name, _ in hs.discover_modules(top)}
            self.assertEqual(listed, hs.discovery_modules_by_import('top', base, timeout=120))


class RunModuleTests(unittest.TestCase):
    """`--run-module` loads one module as `python3 -m unittest discover -s tests/host` does."""

    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.base = Path(self.temp.name)
        self.top = self.base / 'tests/host'

    def tearDown(self):
        self.temp.cleanup()

    def run_module(self, name):
        code = ('import sys; sys.path.insert(0, %r); import host_sweep; '
                'sys.exit(host_sweep.run_module(sys.argv[1]))' % str(ROOT / 'scripts/test'))
        return subprocess.run([sys.executable, '-c', code, name], cwd=self.base, stdin=subprocess.DEVNULL,
                              capture_output=True, text=True, timeout=120,
                              env=dict(os.environ, PYTHONDONTWRITEBYTECODE='1'))

    def test_paths_names_and_load_tests_pattern(self):
        write(self.top / 'helper_mod.py', 'VALUE = 7\n')
        write(self.base / 'rootpkg/__init__.py', 'ROOT_VALUE = 9\n')
        write(self.top / 'sub/__init__.py', '')
        write(self.top / 'sub/test_paths.py', '''
            import os, sys, unittest
            import helper_mod, rootpkg
            class P(unittest.TestCase):
                def test_paths(self):
                    self.assertEqual(__name__, 'sub.test_paths')
                    self.assertEqual(sys.path[0], os.path.abspath('tests/host'))
                    self.assertEqual(sys.path[1], os.getcwd())
                    self.assertEqual(sys.argv[1:], ['discover', '-s', 'tests/host'])
                    self.assertEqual((helper_mod.VALUE, rootpkg.ROOT_VALUE), (7, 9))
            def load_tests(loader, tests, pattern):
                assert pattern == 'test*.py'
                return tests
            ''')
        result = self.run_module('sub.test_paths')
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn('Ran 1 test', result.stderr)

    def test_verdicts(self):
        write(self.top / 'test_none.py', 'X = 1\n')
        write(self.top / 'test_fail.py', 'import unittest\nclass F(unittest.TestCase):\n'
                                         '    def test_f(self): self.fail("no")\n')
        write(self.top / 'test_importerror.py', 'import does_not_exist_anywhere\n')
        write(self.top / 'test_skipped.py', 'import unittest\nraise unittest.SkipTest("not here")\n')
        write(self.top / 'ltpkg/__init__.py', '''
            import os
            def load_tests(loader, tests, pattern):
                tests.addTests(loader.discover(os.path.dirname(__file__), pattern=pattern))
                return tests
            ''')
        write(self.top / 'ltpkg/test_inner.py', PASSING)
        expected = {'test_none': 0, 'test_fail': 1, 'test_importerror': 1, 'test_skipped': 0, 'ltpkg': 0}
        for name, code in expected.items():
            with self.subTest(module=name):
                result = self.run_module(name)
                self.assertEqual(result.returncode, code, result.stdout + result.stderr)
        self.assertIn('Ran 1 test', self.run_module('ltpkg').stderr)
        self.assertIn('skipped=1', self.run_module('test_skipped').stderr)


class FakeUnits:
    """Small units made of `python3 -c` programs."""

    @staticmethod
    def unit(name, code, chains=(), estimate=1, bound=None, shared=()):
        return hs.Unit(name, [sys.executable, '-c', textwrap.dedent(code)], chains=chains, estimate=estimate,
                       bound=bound, shared=shared)


class SchedulingTests(unittest.TestCase):
    def sweep(self, units, jobs=4, timeout=60):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        out = open(os.devnull, 'w')
        self.addCleanup(out.close)
        sweep = hs.Sweep(units, jobs, timeout, Path(temp.name), out=out, root=Path(temp.name))
        sweep.run()
        return sweep

    def test_chains_run_serially_and_other_units_in_parallel(self):
        sleep = 'import time; time.sleep(0.6)'
        units = [FakeUnits.unit(f'chain-{i}', sleep, chains={'shared'}) for i in range(3)]
        units += [FakeUnits.unit(f'free-{i}', sleep) for i in range(3)]
        units.append(FakeUnits.unit('both', sleep, chains={'shared', 'other'}))
        units.append(FakeUnits.unit('other', sleep, chains={'other'}))
        sweep = self.sweep(units, jobs=6)
        self.assertTrue(all(r['status'] == 'PASS' for r in sweep.results.values()))

        def overlap(a, b):
            ra, rb = sweep.results[a], sweep.results[b]
            return ra['started'] < rb['ended'] and rb['started'] < ra['ended']
        serial = ['chain-0', 'chain-1', 'chain-2', 'both']
        for i, a in enumerate(serial):
            for b in serial[i + 1:]:
                self.assertFalse(overlap(a, b), (a, b))
        self.assertFalse(overlap('both', 'other'))
        self.assertTrue(overlap('free-0', 'free-1') or overlap('free-1', 'free-2') or overlap('free-0', 'free-2'))

    def test_a_hub_runs_alone_and_its_members_in_parallel_after_it(self):
        sleep = 'import time; time.sleep(0.6)'
        units = [FakeUnits.unit(f'member-{i}', sleep, shared={'hub'}, estimate=9) for i in range(3)]
        units.append(FakeUnits.unit('hub', sleep, chains={'hub'}, estimate=1))
        units.append(FakeUnits.unit('free', sleep, estimate=1))
        sweep = self.sweep(units, jobs=4)
        self.assertTrue(all(r['status'] == 'PASS' for r in sweep.results.values()))
        results = sweep.results
        for i in range(3):
            # members never start before the hub ends, even with workers free and a larger estimate
            self.assertGreaterEqual(results[f'member-{i}']['started'], results['hub']['ended'])
        self.assertLess(results['hub']['started'], results['free']['ended'])
        starts = sorted(results[f'member-{i}']['started'] for i in range(3))
        ends = sorted(results[f'member-{i}']['ended'] for i in range(3))
        self.assertLess(starts[-1], ends[0])  # the three members overlap

    def test_hub_configuration(self):
        def unit(name):
            return hs.Unit(name, ['true'])
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            write(root / 'tests/host/test_a.py')
            write(root / 'tests/host/test_b.py')
            write(root / 'tests/host/test_c.py')
            config = {'chains': [{'name': 'h', 'hub': 'module:test_a', 'reason': 'r',
                                  'units': ['module:test_a', 'module:test_b']},
                                 {'name': 'c', 'reason': 'r', 'units': ['module:test_b', 'module:test_c']}]}
            units = {u.name: u for u in hs.build_units(root, config, {}, {}, sys.executable)}
            self.assertEqual((units['module:test_a'].chains, units['module:test_a'].shared), ({'h'}, set()))
            self.assertEqual((units['module:test_b'].chains, units['module:test_b'].shared), ({'c'}, {'h'}))
            self.assertEqual(units['module:test_b'].chain_labels(), ['c', 'h(member)'])
            for bad in ({'name': 'h', 'hub': 'module:test_c', 'reason': 'r', 'units': ['module:test_a']},
                        {'name': 'c', 'reason': 'r', 'units': ['module:test_a']}):
                with self.assertRaises(SystemExit):
                    hs.build_units(root, {'chains': config['chains'][1:] + [bad]}, {}, {}, sys.executable)
            only = root / 'only'
            only.write_text('# rerun\nmodule:test_[ab]\nmodule:test_c  # comment\n')
            self.assertEqual([u.name for u in hs.select_units(list(units.values()), only)],
                             ['module:test_a', 'module:test_b', 'module:test_c'])
            only.write_text('module:nothing\n')
            with self.assertRaises(SystemExit):
                hs.select_units(list(units.values()), only)

    def test_hub_rules_closure_and_what_the_hub_script_still_runs(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            for name in 'abcde':
                write(root / f'tests/host/test_{name}.py')
            write(root / 'scripts/test/hub.sh', textwrap.dedent('''\
                if [[ ${1:-} == --without-suite-groups ]]; then
                    shift
                fi
                if [[ ${1:-} == --mode ]]; then
                    python3 -B "$root/tests/host/test_c.py"
                    exit 0
                fi
                # python3 -B "$root/tests/host/test_e.py" is only a comment
                python3 -B "$root/tests/host/test_a.py" --m32
                sweep_unit python3 -B "$root/tests/host/test_d.py"
                (cd "$root" && sweep_unit nice -n 19 python3 -B -m unittest tests.host.test_e)
                '''))
            config = {'chains': [
                {'name': 'h', 'hub': 'script:host_kernel_tests.sh', 'reason': 'r',
                 'units': ['script:host_kernel_tests.sh'], 'modules_run_by': 'scripts/test/hub.sh'},
                {'name': 'c', 'reason': 'r', 'units': ['module:test_a', 'module:test_b']},
                {'name': 'e', 'reason': 'r', 'units': ['module:test_c', 'module:test_d']}]}
            units = {u.name: u for u in hs.build_units(root, config, {}, {}, sys.executable)}
            members = {n for n, u in units.items() if 'h' in u.shared}
            # test_a: the script runs it; test_b: an ordinary chain with test_a (closure); not test_c (mode
            # block), test_d/test_e (sweep_unit lines, a comment), nor the units of chain e
            self.assertEqual(members, {'module:test_a', 'module:test_b'})
            self.assertEqual(units['module:test_b'].chains, {'c'})
            # a hub that is an ordinary member of another hub chain is refused
            cycle = {'chains': [{'name': 'h1', 'hub': 'module:test_a', 'reason': 'r',
                                 'units': ['module:test_a', 'module:test_b']},
                                {'name': 'h2', 'hub': 'module:test_b', 'reason': 'r',
                                 'units': ['module:test_b', 'module:test_a']}]}
            with self.assertRaises(SystemExit):
                hs.build_units(root, cycle, {}, {}, sys.executable)
            with self.assertRaises(SystemExit):        # modules_run_by without a hub
                hs.build_units(root, {'chains': [{'name': 'x', 'reason': 'r', 'units': ['module:test_a'],
                                                  'modules_run_by': 'scripts/test/hub.sh'}]}, {}, {}, sys.executable)

    def test_long_chains_start_first(self):
        units = [FakeUnits.unit('short', 'pass', estimate=5)]
        units += [FakeUnits.unit(f'c{i}', 'pass', chains={'long'}, estimate=4) for i in range(3)]
        sweep = self.sweep(units, jobs=1)
        order = sorted(sweep.results, key=lambda n: sweep.results[n]['started'])
        self.assertEqual(order[0], 'c0')

    def test_a_hanging_unit_is_killed_with_its_children(self):
        with tempfile.TemporaryDirectory() as temp:
            pids = Path(temp) / 'pids'
            code = f'''
                import os, subprocess, sys, time
                child = subprocess.Popen([sys.executable, '-c', 'import time; time.sleep(600)'])
                detached = subprocess.Popen([sys.executable, '-c', 'import time; time.sleep(600)'],
                                            start_new_session=True)
                open({str(pids)!r}, 'w').write(f'{{child.pid}} {{detached.pid}}')
                time.sleep(600)
                '''
            started = time.monotonic()
            sweep = self.sweep([FakeUnits.unit('hang', code, bound=8)], jobs=1, timeout=60)
            self.assertLess(time.monotonic() - started, 60)
            result = sweep.results['hang']
            self.assertEqual(result['status'], 'TIMEOUT')
            self.assertIn('# TIMEOUT after 8s', Path(result['log']).read_text())
            for pid in map(int, pids.read_text().split()):
                deadline = time.monotonic() + 10
                while time.monotonic() < deadline and _alive(pid):
                    time.sleep(0.1)
                self.assertFalse(_alive(pid), pid)

    def test_leftover_processes_are_killed_after_a_unit_exits(self):
        with tempfile.TemporaryDirectory() as temp:
            pid_file = Path(temp) / 'pid'
            code = f'''
                import subprocess, sys
                p = subprocess.Popen([sys.executable, '-c', 'import time; time.sleep(600)'])
                open({str(pid_file)!r}, 'w').write(str(p.pid))
                '''
            sweep = self.sweep([FakeUnits.unit('leaves', code)], jobs=1)
            self.assertEqual(sweep.results['leaves']['status'], 'PASS')
            pid = int(pid_file.read_text())
            deadline = time.monotonic() + 10
            while time.monotonic() < deadline and _alive(pid):
                time.sleep(0.1)
            self.assertFalse(_alive(pid))

    def test_orphans_in_another_session_are_killed_at_the_end(self):
        # A unit's helper that leaves the unit's session and outlives its parent is re-parented to the
        # sweep (a child subreaper) and killed when the sweep ends; the unit's own verdict is unchanged.
        with tempfile.TemporaryDirectory() as temp:
            pid_file = Path(temp) / 'pid'
            unit = f'''
                import os, subprocess, sys
                if os.fork() == 0:
                    p = subprocess.Popen([sys.executable, '-c', 'import time; time.sleep(600)'],
                                         start_new_session=True)
                    open({str(pid_file)!r}, 'w').write(str(p.pid))
                    os._exit(0)
                os.wait()
                '''
            driver = f'''
                import importlib.util, os, sys, textwrap
                from pathlib import Path
                spec = importlib.util.spec_from_file_location('host_sweep', {str(SCRIPT)!r})
                hs = importlib.util.module_from_spec(spec); spec.loader.exec_module(hs)
                assert hs.become_subreaper()
                units = [hs.Unit('orphan', [sys.executable, '-c', textwrap.dedent({unit!r})]),
                         hs.Unit('ok', [sys.executable, '-c', 'pass'])]
                sweep = hs.Sweep(units, 2, 60, Path({temp!r}), out=open(os.devnull, 'w'), root=Path({temp!r}),
                                 reaper=True)
                sweep.run()
                print(sorted((n, r['status']) for n, r in sweep.results.items()), len(sweep.orphans_killed))
                '''
            done = subprocess.run([sys.executable, '-c', textwrap.dedent(driver)], stdin=subprocess.DEVNULL,
                                  capture_output=True, text=True, timeout=120)
            self.assertEqual(done.returncode, 0, done.stderr)
            self.assertEqual(done.stdout.strip(), "[('ok', 'PASS'), ('orphan', 'PASS')] 1")
            pid = int(pid_file.read_text())
            deadline = time.monotonic() + 10
            while time.monotonic() < deadline and _alive(pid):
                time.sleep(0.1)
            self.assertFalse(_alive(pid))

    def test_exit_status_and_summary(self):
        units = [FakeUnits.unit('ok', 'print("Ran 2 tests in 0.1s"); print(); print("OK (skipped=1)")'),
                 FakeUnits.unit('bad', 'import sys; print("Ran 3 tests in 0.1s\\n\\nFAILED (failures=1, errors=1)");'
                                       ' sys.exit(1)'),
                 FakeUnits.unit('killed', 'import os, signal; os.kill(os.getpid(), signal.SIGKILL)')]
        sweep = self.sweep(units, jobs=3)
        self.assertEqual({n: r['status'] for n, r in sweep.results.items()},
                         {'ok': 'PASS', 'bad': 'FAIL', 'killed': 'ERROR'})
        with tempfile.TemporaryFile('w+') as out:
            self.assertEqual(hs.summarize(sweep, 1.0, out=out), 1)
            out.seek(0)
            text = out.read()
        self.assertIn('tests run 5, failures 1, errors 1, skipped 1', text)
        self.assertIn('--- FAIL bad', text)
        self.assertIn('--- ERROR killed', text)
        self.assertTrue(text.rstrip().endswith('HOST SWEEP FAIL'))
        passing = self.sweep([FakeUnits.unit('ok', 'pass')], jobs=1)
        with tempfile.TemporaryFile('w+') as out:
            self.assertEqual(hs.summarize(passing, 1.0, out=out), 0)

    def test_worker_and_timeout_settings(self):
        self.assertGreaterEqual(hs.default_jobs(), 1)
        self.assertLessEqual(hs.default_jobs(), 12)
        old = os.environ.get('CIUKI_HOST_JOBS')
        try:
            os.environ['CIUKI_HOST_JOBS'] = '3'
            self.assertEqual(hs._int_env('CIUKI_HOST_JOBS', 9), 3)
            for bad in ('0', 'x'):
                os.environ['CIUKI_HOST_JOBS'] = bad
                with self.assertRaises(SystemExit):
                    hs._int_env('CIUKI_HOST_JOBS', 9)
            del os.environ['CIUKI_HOST_JOBS']
            self.assertEqual(hs._int_env('CIUKI_HOST_JOBS', 9), 9)
        finally:
            if old is not None:
                os.environ['CIUKI_HOST_JOBS'] = old


def _alive(pid):
    try:
        with open(f'/proc/{pid}/stat') as handle:
            return handle.read().rsplit(')', 1)[1].split()[0] != 'Z'
    except OSError:
        return False


class ParseTests(unittest.TestCase):
    def test_result_lines(self):
        cases = {
            'Ran 4 tests in 0.010s\n\nOK\n': (4, 0, 0, 0),
            'Ran 1 test in 0.001s\n\nOK (skipped=1)\n': (1, 0, 0, 1),
            '..\nRan 7 tests in 2.5s\n\nFAILED (failures=2, errors=1, skipped=3)\n': (7, 2, 1, 3),
            'Ran 2 tests in 1s\n\nOK (skipped=1, expected failures=1)\nRan 3 tests in 1s\n\nFAILED (errors=2)\n':
                (5, 0, 2, 1),
            'Ran 9 tests in 1s\nno verdict line\n': (0, 0, 0, 0),
            '': (0, 0, 0, 0),
        }
        for text, (tests, failures, errors, skipped) in cases.items():
            with self.subTest(text=text):
                counts = hs.parse_results(text)
                self.assertEqual((counts['tests'], counts['failures'], counts['errors'], counts['skipped']),
                                 (tests, failures, errors, skipped))
        self.assertEqual(hs.parse_results('Ran 2 tests in 1s\n\nOK (expected failures=1, unexpected successes=1)\n')
                         ['unexpected_successes'], 1)


class RealTreeTests(unittest.TestCase):
    def test_list_covers_every_discovered_module_once_without_imports(self):
        listing = subprocess.run([sys.executable, str(SCRIPT), '--list'], cwd=ROOT, stdin=subprocess.DEVNULL,
                                 capture_output=True, text=True, timeout=120, check=True).stdout
        names = [line.split('\t')[0] for line in listing.splitlines()]
        self.assertEqual(len(names), len(set(names)))
        groups = json.loads((ROOT / 'tests/host/suite_groups.json').read_text())['suites']
        discovered = {name for name, _ in hs.discover_modules(ROOT / 'tests/host')}
        modules = [n[len('module:'):] for n in names if n.startswith('module:')]
        grouped = {n[len('group:'):].split('/')[0] for n in names if n.startswith('group:')}
        self.assertEqual(grouped, set(groups))
        for module in groups:
            self.assertNotIn(module[len('tests.host.'):], modules)
            self.assertEqual({n for n in names if n.startswith(f'group:{module}/')},
                             {f'group:{module}/{g}' for g in groups[module]['groups']})
        self.assertEqual(sorted(modules + [m[len('tests.host.'):] for m in grouped]), sorted(discovered))
        self.assertIn('script:host_kernel_tests.sh', names)
        self.assertIn('script:loader_stub', names)
        self.assertIn('discover:font', names)
        probe = ('import sys; sys.path.insert(0, %r); import host_sweep; host_sweep.build_units(); '
                 'print(sorted(m for m in sys.modules if m.startswith("test") or m.startswith("tests")))'
                 % str(ROOT / 'scripts/test'))
        loaded = subprocess.run([sys.executable, '-c', probe], cwd=ROOT, stdin=subprocess.DEVNULL,
                                capture_output=True, text=True, timeout=120, check=True).stdout.strip()
        self.assertEqual(loaded, '[]')

    def test_grouped_modules_run_once(self):
        units = {u.name: u for u in hs.build_units()}
        script = units['script:host_kernel_tests.sh']
        self.assertEqual(script.argv[-1], '--without-suite-groups')
        text = (ROOT / 'scripts/test/host_kernel_tests.sh').read_text()
        self.assertIn('if ((!suite_groups_external)); then\n    kernel_loader_groups=', text)
        self.assertIn('    if ((!suite_groups_external)); then\n        local executor_groups group\n', text)
        # fx-hostred2b: test_render3d's parts are its groups; the script runs them only on its own.
        self.assertIn('if ((!suite_groups_external)); then\n    for part in $(python3 -B "$root/tests/host/'
                      'test_render3d.py" --list-parts', text)
        # rv-hostred2b: the radeon_kms_wgl native tier is the module's own unit under the sweep.
        self.assertIn('if ((!suite_groups_external)); then\n    nice -n 19 python3 -B "$root/tests/host/'
                      'test_mesa_radeon_kms_wgl.py"\nfi\n', text)
        groups = json.loads((ROOT / 'tests/host/suite_groups.json').read_text())['suites']
        # fx-hostred2b: a group waits for the script only through an ordinary chain that also holds the
        # script (win32.d3d9.test_d3dsav's groups through gallium-core), never as a module the script runs.
        with_script = {c['name'] for c in hs.load_config()['chains']
                       if c.get('hub') is None and 'script:host_kernel_tests.sh' in c.get('units', [])}
        for module, spec in groups.items():
            chain = {'groups:' + module}
            members = [u for u in units.values() if u.name.startswith(f'group:{module}/')]
            self.assertEqual(len(members), len(spec['groups']))
            self.assertTrue(all(chain <= u.chains for u in members))
            for unit in members:
                with self.subTest(unit=unit.name):
                    self.assertNotIn('host-kernel-script', unit.chains)
                    if not unit.chains & with_script:
                        self.assertNotIn('host-kernel-script', unit.shared)

    def test_sweep_unit_runs_the_command_only_without_the_flag(self):
        text = (ROOT / 'scripts/test/host_kernel_tests.sh').read_text()
        definition = [line for line in text.splitlines() if line.startswith('sweep_unit() {')]
        self.assertEqual(len(definition), 1)
        body = (definition[0] + '\nsweep_unit printf "%s|" a "b c"; echo\n'
                'sweep_unit false && echo "status 0" || echo "status $?"\n')
        outputs = {}
        for flag in (0, 1):
            outputs[flag] = subprocess.run(['bash', '-c', f'set -euo pipefail; suite_groups_external={flag}\n' + body],
                                           stdin=subprocess.DEVNULL, capture_output=True, text=True, timeout=60,
                                           check=True).stdout
        # Without the flag: the same command, arguments and exit status (as before the prefix).
        self.assertEqual(outputs[0], 'a|b c|\nstatus 1\n')
        # With it: printed, not run.
        self.assertEqual(outputs[1], 'SWEEP UNIT printf %s| a b c\n\nSWEEP UNIT false\nstatus 0\n')

    def test_chain_configuration(self):
        config = json.loads(hs.CONFIG.read_text())
        self.assertTrue(all(chain.get('reason') for chain in config['chains']))
        units = {u.name: u for u in hs.build_units()}
        hub_chains = {'host-kernel-script', 'host-kernel-script-paths', 'audio-symbol-scan'}
        for chain in hub_chains:
            # the script is the hub: it runs alone among these units, and they run in parallel after it
            self.assertEqual({n for n, u in units.items() if chain in u.chains}, {'script:host_kernel_tests.sh'})
        members = {n for n, u in units.items() if 'host-kernel-script' in u.shared}
        # what the script still runs: custom mains and mode arguments, a module a later line needs,
        # modules of nested scripts; test_optical (explicit); the closure over ordinary chains
        for name in ('module:test_chrome9_port', 'module:test_edid', 'module:test_bootmap3',
                     'module:win32.test_heap_observation', 'module:test_native_layout_contract',
                     'module:test_optical', 'module:test_native_layout_image', 'module:test_gallium_i915_e2e'):
            self.assertIn(name, members)
        # the duplicates the script leaves to the sweep (sweep_unit lines) no longer wait for it; nor do
        # the groups of a module the script runs only without --without-suite-groups (fx-hostred2b:
        # test_render3d's parts, test_hlmenu5 in the presenter line)
        for name in ('module:test_hardware_check', 'module:desktop.test_animation_trace',
                     'group:tests.host.test_hlmenu5/hlmenu5-desktop', 'group:tests.host.test_render3d/render3d-part-1',
                     'module:test_display_modes', 'module:test_mesa_wgl'):
            self.assertIn(name, units)
            self.assertNotIn(name, members)
        for chain, name in (('host-kernel-script-paths', 'module:test_netlog_recv'),
                            ('host-kernel-script-paths', 'module:security.test_dos_identity'),
                            ('host-kernel-script-paths', 'module:win32.test_kernel32'),
                            ('audio-symbol-scan', 'module:test_play_observer'),
                            ('audio-symbol-scan', 'module:security.test_devices'),
                            ('audio-symbol-scan', 'module:test_kernel_boot_statics')):
            self.assertIn(chain, units[name].shared, name)

    def test_modules_run_by_reads_nested_scripts(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            write(root / 'tests/host/pkg/test_a.py')
            write(root / 'tests/host/test_b.py')
            write(root / 'tests/host/test_c.py')
            write(root / 'tests/host/test_d.py')
            write(root / 'scripts/test/main.sh', 'python3 -B "$root/tests/host/test_b.py"\n'
                                                 'bash "$root/tests/host/more.sh"\n')
            write(root / 'tests/host/more.sh', 'python3 -B -m unittest discover -s "$root/tests/host/pkg" '
                                               '-p test_a.py\n(cd "$root" && python3 -m unittest tests.host.test_c.X)\n')
            found = hs.modules_run_by(root, 'scripts/test/main.sh', {'pkg.test_a', 'test_b', 'test_c', 'test_d'})
            self.assertEqual(found, {'pkg.test_a', 'test_b', 'test_c'})



KERNEL_SCRIPT = ROOT / 'scripts/test/host_kernel_tests.sh'
# Review rv-hostpar M1: custom main() without a TestCase, or argparse at import. Their units load no test
# (or fail to import), so host_kernel_tests.sh is their real run: never a sweep_unit line.
REVIEW_M1 = {
    'test_chrome9_port', 'test_chrome9_ddx', 'test_chrome9_owner', 'test_chrome9_nir26', 'test_savage_ddx',
    'test_savage_owner', 'test_savage_shadow', 'test_savage_bciwc', 'test_gallium_r300', 'test_gallium_svga',
    'test_gallium_svga_e2e', 'test_gallium_chrome9_e2e', 'test_edid', 'test_vmwgfx_port', 'test_i915_port',
    'test_via_drm', 'test_i810_drm', 'test_nv2d_render', 'test_gpuhist_window_present', 'test_bootmap2',
    'test_mesa_radeon_kms_wgl', 'test_bootmap3',
}
_NO_TESTCASE = 'custom main() without a TestCase: its unit loads no test (review M1)'
_ARGPARSE = 'argparse main() before unittest.main(): kept until its defaults are checked'
# Every discovery module a line host_kernel_tests.sh still runs under --without-suite-groups names, with the
# reason it is not a sweep_unit line (a pure duplicate of its unit).
KEPT = {
    'test_bootmap2': _NO_TESTCASE + ' (sys.argv[1:] dispatch: --core, --measure)',
    'test_bootmap3': _NO_TESTCASE + ' (argparse __main__: reservations() and --core)',
    'test_serial_peripheral': _ARGPARSE + ' (--sanitizer)',
    'test_vesa_ddx': _ARGPARSE + ' (--sanitizer)',
    'desktop.test_game_properties': _ARGPARSE + ' (--sanitizer)',
    'desktop.test_control_system_tools': _ARGPARSE + ' (--update-goldens)',
    'desktop.test_control_completion': _ARGPARSE + ' (--baseline)',
    'desktop.test_control_ui': _ARGPARSE + ' (--stage)',
    'test_gpuhist_window_present': _NO_TESTCASE + '; mode argument i740',
    'test_nv2d_render': _NO_TESTCASE,
    'test_i915_port': _NO_TESTCASE + '; mode arguments --mesa --freestanding-bufmgr',
    'test_voodoo': "custom main (sys.argv[1:] == ['--write-clocks'] dispatch) before unittest.main()",
    'test_opl3_tables': "custom main (sys.argv[1:] == ['--write'] dispatch) before unittest.main()",
    'test_savage_ddx': _NO_TESTCASE,
    'test_savage_shadow': _NO_TESTCASE,
    'test_savage_bciwc': _NO_TESTCASE,
    'test_savage_owner': _NO_TESTCASE,
    'test_render3d': 'mode argument --check-parts; its --list-parts/--part N loop runs only without '
                     '--without-suite-groups (fx-hostred2b: the sweep runs the parts as its suite groups)',
    'test_via_drm': _NO_TESTCASE + ' (--platform-only/--ubsan dispatch)',
    'test_i810_drm': _NO_TESTCASE + ' (--kernel-only/--ubsan dispatch)',
    'test_mesa_radeon_kms_wgl': 'fx-hostred2b: main(argv) and one TestCase (its unit runs the native tier); the '
                                'script runs main() only without --without-suite-groups (rv-hostred2b) and '
                                'mode argument --i386 (review M1)',
    'test_radeon_kms': 'mode argument --skip-h1 (its no-argument run is a sweep_unit line)',
    'test_mesa_tdfx': 'mode argument --sli (its no-argument run is a sweep_unit line)',
    'test_mesa_tdfx_wgl': 'mode argument --sli (its no-argument run is a sweep_unit line)',
    'test_gallium_r300': _NO_TESTCASE,
    'test_gallium_svga': _NO_TESTCASE,
    'test_gallium_svga_e2e': _NO_TESTCASE,
    'test_gallium_chrome9_e2e': _NO_TESTCASE,
    'test_chrome9_nir26': _NO_TESTCASE,
    'test_chrome9_port': _NO_TESTCASE + '; mode argument --m32',
    'test_chrome9_ddx': _NO_TESTCASE + '; mode argument --m32',
    'test_chrome9_owner': _NO_TESTCASE + '; mode arguments --ubsan, --module-stage, --m32',
    'test_vmwgfx_port': _NO_TESTCASE + '; mode argument --m32',
    'test_edid': _NO_TESTCASE + ' (argparse); mode arguments --loader, --boot-fallback, --indexed',
    'test_dosvesa_pm': 'only in the --dosvm-dosvesa branch of group_dosvm_default, never on the default path',
    'test_dosvesa_titles': 'only in the --dosvm-dosvesa branch of group_dosvm_default, never on the default path',
    'win32.test_heap_observation': 'the next line runs build/host/win32/heap-wine/observation-layout32, which '
                                   'this module builds (test_production_heap_layout)',
    'win32.test_kernel_loader': 'its groups loop runs only without --without-suite-groups (the sweep runs the groups)',
    'test_native_layout_executor': 'its groups loop (fx-hostred2a) runs only without --without-suite-groups '
                                   '(the sweep runs the groups)',
}
# __main__ blocks other than `unittest.main()` that run the module's TestCases with the same verdict.
EQUIVALENT_MAINS = {
    'test_intel_ddx': ("os.environ.setdefault('ASAN_OPTIONS', 'detect_leaks=1'); unittest.main()",
                       'detect_leaks=1 is the ASan default on Linux (sanitizer_flags.inc: detect_leaks defaults to '
                       '!SANITIZER_APPLE); a leaking -fsanitize=address program, x86_64 and -m32, reports the leak '
                       'with ASAN_OPTIONS unset on this host'),
    'test_s3virge_ddx': ("os.environ.setdefault('ASAN_OPTIONS', 'detect_leaks=1'); unittest.main()",
                         'as test_intel_ddx'),
    'test_kernel_task_start': ('sys.exit(0 if unittest.main(exit=False, verbosity=1).result.wasSuccessful() else 1)',
                               'unittest.main with the default argv and verbosity; exit 0 exactly when successful'),
}
# sys.argv reads of import-time scripts other than `'--x' in sys.argv`: (module, expression) -> why the
# discovery argv (`... -m unittest discover -s tests/host`) gives the same result as no argument.
EQUIVALENT_ARGV = {
    ('test_radeon_kms', "[a for a in sys.argv[1:] if a.startswith('-t')]"):
        'discover, -s and tests/host do not start with -t: an empty list either way',
}
# build/host paths kept lines read that no kept line writes in a form the check recognizes: the kept
# statement that produces each one.
PRODUCED_READS = {
    'build/host/audit_fixture.asm': (r'^fx="\$out/audit_fixture\.asm"$', 'written through $fx (cat > "$fx")'),
    'build/host/vm/pool-asan/pool.a': (r'tests/host/vm/pool_build\.py" "\$root" "\$out/vm"\)"$',
                                       'built by tests/host/vm/pool_build.py into $out/vm'),
    'build/host/vm/pool-plain/pool.a': (r'tests/host/vm/pool_build\.py" "\$root" "\$out/vm" --plain\)"$',
                                        'built by tests/host/vm/pool_build.py --plain into $out/vm'),
    'build/host/vm': (r'tests/host/vm/prepare_lifecycle\.py" "\$root" "\$out"$',
                      'the folder prepare_lifecycle.py and pool_build.py write'),
    'build/host/game-launch': (r'^launch="\$out/game-launch"$', 'created as $launch (mkdir -p "$launch/include/ciuki")'),
    'build/host/win32/heap-wine/observation-layout32': (r'-p test_heap_observation\.py$',
                                                        'built by the kept test_heap_observation line before it'),
}


def _script_modules(statement, names):
    """Discovery modules (or grouped modules) one statement names, as modules_run_by reads them."""
    found = set()
    for path in hs._PY_REF.findall(statement):
        found.add(path.replace('/', '.'))
    for directory, pattern in hs._DISCOVER_REF.findall(statement):
        for path in (ROOT / directory).rglob('*.py'):
            if fnmatch.fnmatch(path.name, pattern):
                found.add('.'.join(path.relative_to(ROOT / 'tests/host').with_suffix('').parts))
    for dotted in hs._DOTTED_REF.findall(statement):
        parts = dotted.split('.')
        for size in range(len(parts), 0, -1):
            if '.'.join(parts[:size]) in names:
                found.add('.'.join(parts[:size]))
                break
    return found & names


def _main_form(tree):
    blocks = [node for node in tree.body if isinstance(node, ast.If) and "'__main__'" in ast.unparse(node.test)]
    return '; '.join(ast.unparse(statement) for block in blocks for statement in block.body) if blocks else None


def _has_tests(tree):
    return any(isinstance(node, ast.ClassDef) and any('TestCase' in ast.unparse(b) for b in node.bases)
               for node in ast.walk(tree)) or \
        any(isinstance(node, ast.ImportFrom) and any('Test' in alias.name for alias in node.names)
            for node in ast.walk(tree))


def _argv_uses(module, tree):
    """sys.argv reads that are not `'--x' in/not in sys.argv` or `sys.argv.remove('--x')`."""
    parents = {}
    for node in ast.walk(tree):
        for child in ast.iter_child_nodes(node):
            parents[child] = node
    odd = []
    for node in ast.walk(tree):
        if not (isinstance(node, ast.Attribute) and node.attr == 'argv' and ast.unparse(node.value) == 'sys'):
            continue
        parent = parents.get(node)
        if isinstance(parent, ast.Compare) and node in parent.comparators and \
                all(isinstance(op, (ast.In, ast.NotIn)) for op in parent.ops) and \
                ast.unparse(parent.left).startswith(("'--", '"--')):
            continue                                    # '--x' in sys.argv, also '--' + name + '-only'

        call = parents.get(parent)
        if isinstance(parent, ast.Attribute) and parent.attr == 'remove' and isinstance(call, ast.Call) and \
                len(call.args) == 1 and isinstance(call.args[0], ast.Constant) and \
                str(call.args[0].value).startswith('--'):
            continue
        holder = parent
        while holder is not None and not isinstance(holder, ast.ListComp):
            holder = parents.get(holder)
        if holder is not None and (module, ast.unparse(holder)) in EQUIVALENT_ARGV:
            continue
        odd.append(ast.unparse(parent) if parent is not None else 'sys.argv')
    return odd


_SWEEP_LINE = re.compile(r'^\s*(?:\(cd "\$root" && |group_vme_arch\(\) \{ )?sweep_unit (?:host_h1 )?(?:nice -n 19 )?'
                         r'python3 (?:-B )?(?P<rest>.*?)(?P<close>\)|; \})?\s*$')
_DISCOVER_LINE = re.compile(r'^-m unittest discover -s "\$root/(?P<dir>tests/host[A-Za-z0-9_/]*)" '
                            r'-p (?P<file>[A-Za-z0-9_]+\.py)(?: -k (?P<k>[A-Za-z0-9_]+))?$')
_DOTTED_LINE = re.compile(r'^-m unittest(?P<names>(?:\s+tests\.host\.[A-Za-z0-9_.]+)+)$')
_PATH_LINE = re.compile(r'^"\$root/tests/host/(?P<path>[A-Za-z0-9_/]+)\.py"(?P<args>(?: [A-Za-z_][A-Za-z0-9_.]*)*)$')
_OUT_REF = re.compile(r'(?P<pre>(?:-o|>|>>|--out|mkdir -p|cp\b.*?|ln -s\S*\b.*?)?\s*)["\']?'
                      r'(?:\$out|\$\{out\}|\$root/build/host|\$\{root\}/build/host)(?P<path>(?:/[A-Za-z0-9_.+${}*-]+)*)')
_PY_WRITE = re.compile(r'(?:out|OUT)\s*/\s*["\']([A-Za-z0-9_./+-]+)["\']\)?\.(?:write_text|write_bytes|mkdir)')


class KernelScriptDedupTests(unittest.TestCase):
    """fx-hostpar round 2 (rv-hostpar decision 1): under --without-suite-groups host_kernel_tests.sh prints
    instead of running exactly the invocations that repeat a sweep unit (sweep_unit lines)."""

    @classmethod
    def setUpClass(cls):
        cls.units = {u.name: u for u in hs.build_units()}
        cls.modules = {n[len('module:'):] for n in cls.units if n.startswith('module:')}
        cls.grouped = {n[len('group:'):].split('/')[0][len('tests.host.'):] for n in cls.units
                       if n.startswith('group:')}
        cls.text = KERNEL_SCRIPT.read_text()
        cls.statements = hs.script_statements(cls.text)
        cls.kept = hs.default_path_statements(cls.text)

    def test_sweep_unit_lines_are_pure_duplicates(self):
        lines = [(n, st) for n, st, kind in self.statements if kind == 'shell' and hs.is_sweep_unit_call(st)]
        self.assertGreater(len(lines), 150)
        names = self.modules | self.grouped
        named = set()
        for number, statement in lines:
            with self.subTest(line=number):
                self.assertEqual(statement.count('sweep_unit'), 1, statement)
                match = _SWEEP_LINE.match(statement)
                self.assertIsNotNone(match, statement)          # no environment prefix, known wrappers only
                if statement.lstrip().startswith('(cd'):
                    self.assertEqual(match['close'], ')')
                rest = match['rest']
                discover, dotted = _DISCOVER_LINE.match(rest), _DOTTED_LINE.match(rest)
                if discover:
                    matched = {'.'.join(p.relative_to(ROOT / 'tests/host').with_suffix('').parts)
                               for p in (ROOT / discover['dir']).rglob(discover['file'])}
                    self.assertTrue(matched, statement)
                    self.assertLessEqual(matched, self.modules, statement)
                    named |= matched
                elif dotted:
                    found = _script_modules(rest, names)
                    for name in dotted['names'].split():
                        short = name[len('tests.host.'):]
                        self.assertTrue(any(short == m or short.startswith(m + '.') for m in found), name)
                    named |= found
                else:
                    path = _PATH_LINE.match(rest)
                    self.assertIsNotNone(path, statement)
                    module = path['path'].replace('/', '.')
                    # fx-hostred2b: a grouped module's line repeats its groups, which run every test
                    # of the module exactly once (suite_groups.py check).
                    self.assertIn(module, self.modules | self.grouped, statement)
                    named.add(module)
                    tree = ast.parse((ROOT / 'tests/host' / (path['path'] + '.py')).read_text())
                    main = _main_form(tree)
                    if main is None:
                        # an import-time script: discovery's import runs the same checks, with no argument
                        self.assertEqual(path['args'], '', statement)
                        self.assertFalse(_has_tests(tree), module)
                    elif module in EQUIVALENT_MAINS:
                        self.assertEqual(main, EQUIVALENT_MAINS[module][0], module)
                        self.assertTrue(_has_tests(tree), module)
                    else:
                        self.assertIn(main, ('unittest.main()', 'unittest.main(verbosity=2)'), module)
                        self.assertTrue(_has_tests(tree), module)
                    self.assertEqual(_argv_uses(module, tree), [], module)
        self.assertFalse(named & REVIEW_M1, sorted(named & REVIEW_M1))

    def test_kept_discovery_module_lines_are_allowlisted(self):
        names = self.modules | self.grouped
        found = set()
        for _, statement, _ in self.kept:
            found |= _script_modules(statement, names)
        self.assertEqual(found, set(KEPT), {'not allowlisted': sorted(found - set(KEPT)),
                                            'stale': sorted(set(KEPT) - found)})
        self.assertTrue(all(KEPT.values()))
        self.assertLessEqual(REVIEW_M1, set(KEPT))

    def test_kept_lines_read_only_build_files_the_script_writes(self):
        writes, reads = [], []
        for number, statement, kind in self.kept:
            if kind == 'heredoc':
                writes += ['build/host/' + m for m in _PY_WRITE.findall(statement)]
                continue
            for match in _OUT_REF.finditer(statement):
                path = 'build/host' + match['path']
                pre = (match['pre'] or '').strip()
                if pre in ('-o', '>', '>>', '--out', 'mkdir -p') or pre.startswith(('cp', 'ln')):
                    writes.append(path)
                else:
                    reads.append(path)

        def pattern(path):
            return ''.join('[^/]*' if part.startswith('$') else re.escape(part)
                           for part in re.split(r'(\$\{?[A-Za-z_][A-Za-z0-9_]*\}?)', path))
        patterns = [pattern(w) for w in writes if w != 'build/host']
        unexplained = {path for path in reads if path != 'build/host' and
                       not any(re.fullmatch(w, path) or re.match(w + '/', path) for w in patterns)}
        self.assertEqual(unexplained, set(PRODUCED_READS))
        kept_shell = [statement.strip() for _, statement, kind in self.kept if kind == 'shell']
        for path, (producer, reason) in PRODUCED_READS.items():
            self.assertTrue(reason)
            self.assertTrue(any(re.search(producer, statement) for statement in kept_shell), (path, producer))

    def test_without_the_flag_every_former_line_is_still_there(self):
        # Against the script before fx-hostpar (3bfd7eaea): with the sweep_unit prefixes taken away, every
        # command line is unchanged, except the kernel_loader block and the native-layout executor line (now
        # group loops inside the flag check; the executor loop is fx-hostred2a's) and the two
        # --ata blocks (merged into one that runs the layout gate and ata_chipset_run.sh, each `|| ata_status=1`).
        old = subprocess.run(['git', 'show', '3bfd7eaea:scripts/test/host_kernel_tests.sh'], cwd=ROOT,
                             stdin=subprocess.DEVNULL, capture_output=True, text=True, timeout=60)
        if old.returncode:
            self.skipTest('base revision 3bfd7eaea is not in this clone')
        new = {line.replace('sweep_unit ', '', 1).removesuffix(' || ata_status=1').strip()
               for line in self.text.splitlines()}
        moved = ('kernel_loader_groups', 'tests.host.win32.test_kernel_loader',
                 '"$root/tests/host/test_native_layout_executor.py"')
        missing = [line for line in old.stdout.splitlines()
                   if line.strip() and not line.lstrip().startswith('#') and line.strip() not in new
                   and not any(m in line for m in moved)
                   and line.strip() not in ('host_ata_build', 'host_ata_run')]
        self.assertEqual(missing, [])


class AtaModeTests(unittest.TestCase):
    """`host_kernel_tests.sh --ata` runs every ATA check it lists (it used to stop before the layout gate
    and before the pccard family)."""

    def test_ata_mode_runs_the_layout_gate_and_every_family(self):
        text = KERNEL_SCRIPT.read_text()
        blocks = re.findall(r'^if \[\[ \$\{1:-\} == --ata \]\]; then\n(.*?)^fi$', text, re.M | re.S)
        self.assertEqual(len(blocks), 1)
        self.assertEqual([line.strip() for line in blocks[0].strip().splitlines()],
                         ['ata_status=0',
                          'python3 -B "$root/scripts/native_layout_inventory.py" --check-classes --summary || ata_status=1',
                          'bash "$root/tests/host/ata_chipset_run.sh" || ata_status=1', 'exit "$ata_status"'])
        chipset = (ROOT / 'tests/host/ata_chipset_run.sh').read_text()
        run = text[text.index('host_ata_run() {'):]
        run = run[:run.index('\n}\n')]

        def families(source):
            loops = re.findall(r'for family in ([a-z0-9 -]+); do', source)
            self.assertEqual(len(loops), 1)
            return set(loops[0].split())
        self.assertEqual(families(chipset), families(run))
        self.assertIn('pccard', families(chipset))
        for check in ('tests/host/ata_eh_sources_test.py', 'tests/host/ata_eh_unit_test.c',
                      'build/host/ata_eh_unit_test\n', 'scripts/test/iso_fixtures.py --out build/host/optical --joliet',
                      'nice -n 19 build/host/ata_test\n', 'tests/host/test_setupui_boundaries.py',
                      'tests/host/pcmcia/test_kernel_ata.py'):
            self.assertIn(check, chipset)


class ProcessControlTests(unittest.TestCase):
    def make(self, units, jobs=2, timeout=60, tmp=False):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        out = open(os.devnull, 'w')
        self.addCleanup(out.close)
        base = Path(temp.name)
        return hs.Sweep(units, jobs, timeout, base, out=out, root=base, tmp_dir=base / 'tmp' if tmp else None), base

    def test_no_unit_starts_after_a_stop(self):
        with tempfile.TemporaryDirectory() as temp:
            marker = Path(temp) / 'started'
            unit = FakeUnits.unit('late', f'open({str(marker)!r}, "w")')
            sweep, _ = self.make([unit])
            sweep.stop()
            sweep.run_unit(unit)                    # picked just before the stop: not started, no result
            self.assertFalse(marker.exists())
            self.assertEqual(sweep.results, {})
            self.assertEqual(sweep.running, {})

    def test_locks_are_reentrant_for_the_main_thread(self):
        sweep, _ = self.make([FakeUnits.unit('a', 'pass')])
        done = []

        def body():
            with sweep.lock, sweep.cond:
                sweep.stop()
                sweep.kill_orphans()
                done.append(True)
        thread = threading.Thread(target=body, daemon=True)
        thread.start()
        thread.join(10)
        self.assertEqual(done, [True])

    def test_units_get_the_sweep_tmpdir_and_it_is_removed(self):
        with tempfile.TemporaryDirectory() as temp:
            record = Path(temp) / 'tmp.txt'
            code = (f'import os, tempfile; open({str(record)!r}, "w").write(os.environ["TMPDIR"] + "|" + '
                    f'tempfile.gettempdir())')
            sweep, base = self.make([FakeUnits.unit('t', code)], tmp=True)
            sweep.run()
            self.assertEqual(sweep.results['t']['status'], 'PASS')
            seen, used = record.read_text().split('|')
            self.assertEqual(seen, str(base / 'tmp'))
            self.assertEqual(used, str(base / 'tmp'))
            self.assertFalse((base / 'tmp').exists())

    def test_a_chain_cycle_ends_with_not_run_instead_of_waiting(self):
        units = [FakeUnits.unit('a', 'pass', chains={'h1'}, shared={'h2'}),
                 FakeUnits.unit('b', 'pass', chains={'h2'}, shared={'h1'})]
        sweep, _ = self.make(units)
        thread = threading.Thread(target=sweep.run, daemon=True)
        thread.start()
        thread.join(30)
        self.assertFalse(thread.is_alive())
        self.assertEqual(sweep.results, {})
        self.assertEqual(sorted(sweep.deadlock), ['a', 'b'])
        with tempfile.TemporaryFile('w+') as out:
            self.assertEqual(hs.summarize(sweep, 1.0, out=out), 1)
            out.seek(0)
            text = out.read()
        self.assertIn('--- NOT RUN a', text)
        self.assertIn('no runnable unit', text)

    def test_a_reaped_leader_is_not_walked_for_children(self):
        child = subprocess.Popen([sys.executable, '-c', 'import subprocess, sys, time; '
                                  'p = subprocess.Popen([sys.executable, "-c", "import time; time.sleep(60)"]); '
                                  'print(p.pid, flush=True); time.sleep(60)'],
                                 stdout=subprocess.PIPE, stdin=subprocess.DEVNULL, text=True)
        try:
            grandchild = int(child.stdout.readline())
            # not a session or group leader: only the walk from the (live) leader finds the grandchild
            self.assertIn(grandchild, hs.unit_processes(child.pid))
            self.assertNotIn(grandchild, hs.unit_processes(child.pid, reaped=True))
        finally:
            hs.kill_unit(child.pid)
            child.wait(10)
            child.stdout.close()

    def test_only_the_newest_run_directories_are_kept(self):
        with tempfile.TemporaryDirectory() as temp:
            base = Path(temp)
            runs = ['20261220T010000Z', '20261221T010000Z', '20261222T010000Z', '20261222T010000Z-2',
                    '20261223T010000Z']
            for name in runs + ['notes']:
                (base / name).mkdir()
                (base / name / 'x.log').write_text('x')
            (base / 'timings.json').write_text('{}')
            self.assertEqual(hs.prune_runs(base, keep=3), runs[:2])
            self.assertEqual(sorted(p.name for p in base.iterdir()), sorted(runs[2:] + ['notes', 'timings.json']))

    def test_a_second_signal_does_not_cut_the_stop_short(self):
        with tempfile.TemporaryDirectory() as temp:
            started = Path(temp) / 'started'
            unit = f"import time; open({str(started)!r}, 'w').write('1'); time.sleep(600)"
            driver = textwrap.dedent(f'''
                import importlib.util, os, sys
                from pathlib import Path
                spec = importlib.util.spec_from_file_location('host_sweep', {str(SCRIPT)!r})
                hs = importlib.util.module_from_spec(spec); spec.loader.exec_module(hs)
                out = open(os.path.join({temp!r}, 'out.txt'), 'w')
                units = [hs.Unit('sleeper', [sys.executable, '-c', {unit!r}]),
                         hs.Unit('other', [sys.executable, '-c', 'pass'])]
                sweep = hs.Sweep(units, 2, 60, Path({temp!r}), out=out, root=Path({temp!r}),
                                 tmp_dir=Path({temp!r}) / 'tmp')
                sys.exit(hs.execute(sweep))
                ''')
            proc = subprocess.Popen([sys.executable, '-c', driver], stdin=subprocess.DEVNULL,
                                    stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, start_new_session=True)
            try:
                deadline = time.monotonic() + 30
                while not started.exists() and time.monotonic() < deadline:
                    time.sleep(0.05)
                self.assertTrue(started.exists())
                proc.send_signal(signal.SIGTERM)
                proc.send_signal(signal.SIGTERM)
                code = proc.wait(timeout=60)
            finally:
                hs.kill_unit(proc.pid)
                proc.wait()
            stderr = proc.stderr.read().decode()
            proc.stderr.close()
            self.assertEqual(code, 130, stderr)
            text = (Path(temp) / 'out.txt').read_text()
            self.assertIn('interrupted; running units killed', text)
            self.assertIn('HOST SWEEP FAIL', text)
            self.assertFalse((Path(temp) / 'tmp').exists())
            self.assertIn('status ERROR', (Path(temp) / 'sleeper.log').read_text())


class CoverageTests(unittest.TestCase):
    def test_import_time_skips_and_empty_packages_match(self):
        with tempfile.TemporaryDirectory() as temp:
            base = Path(temp)
            top = base / 'tests/host'
            write(top / 'test_ok.py', PASSING)
            write(top / 'test_skipmod.py', 'import unittest\nraise unittest.SkipTest("not on this host")\n')
            write(top / 'codepkg/__init__.py', 'VALUE = 1\n')               # code, no test: imported, empty
            write(top / 'codepkg/test_inner.py', PASSING)
            write(top / 'docpkg/__init__.py', '"""Docs only."""\n')
            write(top / 'docpkg/test_y.py', PASSING)
            units = hs.build_units(base, {}, {}, {}, sys.executable)
            listed = {u.name for u in units if u.name.startswith('module:')}
            self.assertEqual(listed, {'module:test_ok', 'module:test_skipmod', 'module:codepkg',
                                      'module:codepkg.test_inner', 'module:docpkg.test_y'})
            self.assertEqual(hs.check_coverage(units, 'tests/host', base, timeout=120), [])
            # a module the sweep lacks is still reported
            self.assertTrue(hs.check_coverage([u for u in units if u.name != 'module:test_skipmod'],
                                              'tests/host', base, timeout=120))


if __name__ == '__main__':
    unittest.main()
