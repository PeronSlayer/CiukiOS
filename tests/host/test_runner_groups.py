"""Host runner accounting must preserve each group's fail-fast semantics."""
import ast
from contextlib import redirect_stdout
import io
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class RunnerTests(unittest.TestCase):
    def run_script(self, body):
        with tempfile.TemporaryDirectory() as directory:
            return subprocess.run(
                ['bash', '-c', 'set -euo pipefail\nsource "$1/tests/host/runner.sh"\n' + body,
                 'runner-test', str(ROOT)], cwd=directory, text=True, capture_output=True)

    def test_multiple_failures_and_later_success(self):
        result = self.run_script('''
bad_build() { echo 'error: compiler fixture'; false; echo STALE_BINARY_RAN; }
bad_test() { echo 'FAIL 42: fixture assertion'; return 7; }
good() { echo LATER_GROUP_RAN; }
host_run_group build bad_build
host_run_group test bad_test
host_run_group later good
host_summary fixture
''')
        self.assertEqual(result.returncode, 1, result.stdout + result.stderr)
        self.assertNotIn('STALE_BINARY_RAN', result.stdout)
        self.assertIn('LATER_GROUP_RAN', result.stdout)
        self.assertIn('SUMMARY fixture: groups=3 failed=2', result.stdout)
        self.assertIn('FAILED build: exit=1 first=error: compiler fixture', result.stdout)
        self.assertIn('FAILED test: exit=7 first=FAIL 42: fixture assertion', result.stdout)

    def test_substitution_pipeline_and_explicit_exit(self):
        result = self.run_script('''
substitution() { value=$(false; echo MASKED_SUBSTITUTION); echo MASKED_GROUP; }
pipeline() { false | cat; echo MASKED_PIPELINE; }
explicit() { echo 'FAIL explicit exit'; exit 3; }
host_run_group substitution substitution
host_run_group pipeline pipeline
host_run_group explicit explicit
host_run_group last true
host_summary fixture
''')
        self.assertEqual(result.returncode, 1, result.stdout + result.stderr)
        self.assertNotIn('\nMASKED_', result.stdout)
        self.assertIn('SUMMARY fixture: groups=4 failed=3', result.stdout)
        self.assertIn('FAILED explicit: exit=3 first=FAIL explicit exit', result.stdout)

    def test_blocked_prerequisite_and_arguments(self):
        result = self.run_script("""
blocked() { [[ $1 == 'one argument' ]]; echo 'H57 fork build blocked: fixture'; return 2; }
host_run_group cached blocked 'one argument'
host_run_group later true
host_summary fixture
""")
        self.assertEqual(result.returncode, 1, result.stdout + result.stderr)
        self.assertIn('SUMMARY fixture: groups=2 failed=1', result.stdout)
        self.assertIn('FAILED cached: exit=2 first=H57 fork build blocked: fixture', result.stdout)

    def test_h57_independent_failures_continue(self):
        source = ROOT / 'tests/host/dos/unified_file.py'
        module = ast.parse(source.read_text())
        function = next(node for node in module.body
                        if isinstance(node, ast.FunctionDef) and node.name == 'independent_group')
        failures, results, reached = [], [], []

        def check(condition, message):
            if not condition:
                failures.append(message)

        namespace = {'failures': failures, 'group_results': results, 'check': check}
        exec(compile(ast.Module(body=[function], type_ignores=[]), str(source), 'exec'), namespace)
        run = namespace['independent_group']

        def broken():
            raise RuntimeError('fixture harness failed')

        with redirect_stdout(io.StringIO()):
            run('assertion', lambda: check(False, 'fixture check failed'))
            run('exception', broken)
            run('later', lambda: reached.append(True))
        self.assertEqual(reached, [True])
        self.assertEqual(len(failures), 2)
        self.assertEqual(results[0], ('assertion', 'fixture check failed'))
        self.assertEqual(results[1], ('exception', 'exception: RuntimeError: fixture harness failed'))
        self.assertEqual(results[2], ('later', None))

    def test_all_pass(self):
        result = self.run_script('host_run_group one true\nhost_run_group two true\nhost_summary fixture\n')
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn('SUMMARY fixture: groups=2 failed=0', result.stdout)


if __name__ == '__main__':
    unittest.main()
