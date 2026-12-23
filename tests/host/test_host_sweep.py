"""fx-hostpar: scripts/test/host_sweep.py, the parallel `make test-host`.

Checks the enumeration against unittest's own discovery on a fake tree, the
module runner against discovery's loading rules, the grouped modules, the chain
scheduling, the timeout kill of a unit with its children, the exit status and
the unittest result parsing, and that `--list` on the real tree covers every
discovered module exactly once without importing any test module.
"""
import importlib.util
import json
import os
import subprocess
import sys
import tempfile
import textwrap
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
        groups = json.loads((ROOT / 'tests/host/suite_groups.json').read_text())['suites']
        for module, spec in groups.items():
            chain = {'groups:' + module}
            members = [u for u in units.values() if u.name.startswith(f'group:{module}/')]
            self.assertEqual(len(members), len(spec['groups']))
            self.assertTrue(all(chain <= u.chains for u in members))
            self.assertNotIn('host-kernel-script', set().union(*(u.chains | u.shared for u in members)))

    def test_script_filters_grouped_modules_only_with_the_flag(self):
        text = (ROOT / 'scripts/test/host_kernel_tests.sh').read_text()
        start = text.index('presenter_tests=(')
        end = text.index('(cd "$root" && python3 -B -m unittest "${presenter_tests[@]}")')
        block = text[start:end] + 'printf "%s\\n" "${presenter_tests[@]}"\n'
        for flag, expect_grouped in ((1, False), (0, True)):
            out = subprocess.run(['bash', '-c', f'set -euo pipefail; root={ROOT}; suite_groups_external={flag}\n'
                                  + block], stdin=subprocess.DEVNULL, capture_output=True, text=True,
                                 timeout=60, check=True).stdout.split()
            self.assertIn('tests.host.test_hlmenu5', out)
            self.assertEqual('tests.host.test_presenter_display' in out, expect_grouped)
            self.assertEqual('tests.host.test_hlmenu6' in out, expect_grouped)

    def test_chain_configuration(self):
        config = json.loads(hs.CONFIG.read_text())
        self.assertTrue(all(chain.get('reason') for chain in config['chains']))
        units = {u.name: u for u in hs.build_units()}
        # the script is the hub: it runs alone among the modules it also runs, and they run in parallel
        hub = {n for n, u in units.items() if 'host-kernel-script' in u.chains}
        self.assertEqual(hub, {'script:host_kernel_tests.sh'})
        members = {n for n, u in units.items() if 'host-kernel-script' in u.shared}
        # modules the script runs by path, by discover -p and by dotted name
        for name in ('module:test_hardware_check', 'module:desktop.test_animation_trace', 'module:test_hlmenu5',
                     'module:test_optical'):
            self.assertIn(name, members)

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


if __name__ == '__main__':
    unittest.main()
