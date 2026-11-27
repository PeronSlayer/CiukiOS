"""fx-inst-acceptance: the authored installer CD and the acc-installers suite.

Offline checks (always run): the stage record, the generated suite and the
documented table agree; the local-only cases name media, never carry them.

Host twins (H1, i386 PE code in the confined adapter with the production DLLs
of this tree): every authored family of tests/suites/acc-installers.json runs
here from a read-only D: holding exactly the files of the QEMU installer CD
(scripts/test/iso_fixtures.py `installer_files`), so that a QEMU case that
fails while its twin passes points at the guest and not at the fixture.

  nice -n 19 python3 -B -m unittest tests.host.win32.installers.test_installer_media -v
"""
# SPDX-License-Identifier: LGPL-2.1-or-later
import hashlib
import json
from pathlib import Path
import shutil
import sys
import tempfile
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[4]
sys.path.insert(0, str(ROOT / 'scripts/test'))
import installer_cases  # noqa: E402
import iso_fixtures  # noqa: E402

from . import census_stages  # noqa: E402

OUT = ROOT / 'build/host/win32/installers/media'


def read_only_disc(media):
    """fx-instacc: the twin's D: answers as the QEMU CD does. The kernel's ISO 9660
    driver gives every file and folder FILE_ATTRIBUTE_READONLY (src/kernel/fs/iso9660.c
    FS_RO_READONLY), as Wine 10.0 does for a read-only mount (dlls/ntdll/unix/file.c
    get_file_attributes: no write bit -> FILE_ATTRIBUTE_READONLY); the H1 adapter reports
    the bit for a host file without write permission (host_services.Session.fat_attributes).
    Before this, the twin's CD files were writable, so a program that copies a CD file
    (CopyFile keeps the attributes) and later deletes the copy passed here and failed on
    QEMU (acc-installer-iexpress 9e3ea3e8: DeleteFile ...\\fixture.cab error 5)."""
    for path in sorted(Path(media).rglob('*'), reverse=True):
        path.chmod(0o555 if path.is_dir() else 0o444)
    Path(media).chmod(0o555)


def writable_tree(media):
    """Undo read_only_disc so that the cleanup can remove the folder."""
    media = Path(media)
    if not media.is_dir():
        return
    media.chmod(0o755)
    for path in sorted(media.rglob('*')):
        path.chmod(0o755 if path.is_dir() else 0o644)


def suite():
    return json.loads(installer_cases.SUITE.read_text())


class StageRecordTests(unittest.TestCase):
    def test_record_is_consistent_with_the_census(self):
        census_stages.check(census_stages.load())

    def test_documented_table_is_generated_from_the_record(self):
        self.assertTrue(census_stages.check_document(census_stages.load()),
                        'docs/validation/fx-instcensus.md table is stale: census_stages --write')

    def test_floors_never_move_backwards(self):
        import copy
        record = copy.deepcopy(census_stages.load())
        record['families']['inno-4']['floor'] = 'ui'
        record['families']['inno-4']['measured'] = {'stage': 'ui', 'seconds': 1}
        lowered = copy.deepcopy(record)
        lowered['families']['inno-4']['floor'] = 'started'
        lowered['families']['inno-4']['measured'] = None
        with self.assertRaisesRegex(ValueError, 'backwards'):
            census_stages.check(lowered, record)
        with self.assertRaisesRegex(ValueError, 'regressed'):
            census_stages.merge(record, [{'id': 'inno-4', 'stage': 'started'}])
        census_stages.merge(record, [{'id': 'inno-4', 'stage': 'ui'}])   # equal: fine

    def test_floors_do_not_drop_below_the_committed_record(self):
        import subprocess
        shown = subprocess.run(['git', 'show', 'HEAD:tests/host/win32/installers/census_stages.json'], cwd=ROOT,
                               capture_output=True, text=True)
        if shown.returncode:
            self.skipTest('census_stages.json is not in HEAD yet (or git is unavailable)')
        census_stages.check(census_stages.load(), json.loads(shown.stdout))

    def test_a_better_measurement_raises_the_floor(self):
        record = census_stages.load()
        merged = census_stages.merge(record, [{'id': 'inno-4', 'stage': 'completed', 'seconds': 1.5}], 'abc')
        self.assertEqual(merged['families']['inno-4']['floor'], 'completed')
        self.assertEqual(merged['families']['inno-4']['measured'], {'stage': 'completed', 'seconds': 1.5, 'base': 'abc'})
        census_stages.check(merged, record)

    def test_stage_ranks(self):
        rank = census_stages.rank
        self.assertEqual([rank(s) for s in ('absent', 'skipped: H1 core', 'not-run (NE: x)', 'harness-error')], [0, 0, 0, 0])
        self.assertLess(rank('started'), rank('ui'))
        self.assertLess(rank('ui'), rank('copied'))
        self.assertLess(rank('copied'), rank('completed'))


class SuiteTests(unittest.TestCase):
    def test_gentee_start_matches_the_kernel_diagnostic_path(self):
        # Actual candidate-B record; diag_path sanitizes only the log token,
        # not the Joliet directory entry or the name passed to the program.
        import re
        case = next(c for c in suite()['cases'] if c['id'] == 'acc-installer-gentee')
        steps = {s['name']: s for s in case['steps'] if 'name' in s}
        record = (r'[win32] start pid=12 exe=D:\Setup_Generator.ver.2000.2.6.Multi__eng_.exe '
                  'pe=37fb2583:00008000 shims= tick_ms=46596')
        pattern = re.compile(steps['installer-start']['wait'])
        self.assertEqual(pattern.match(record)['inst'], '12')
        self.assertIsNone(pattern.match(record.replace('2000.2.6', '2000.2.7')))
        self.assertIn('Setup Generator.ver.2000.2.6.Multi (eng).exe',
                      steps['run-type']['actions'][0]['text'])

    def test_gentee_licence_checkbox_is_accepted_after_the_modal_page(self):
        case = next(c for c in suite()['cases'] if c['id'] == 'acc-installer-gentee')
        steps = {s['name']: s for s in case['steps'] if 'name' in s}
        self.assertIn('modal=1 state=shown', steps['installer-license']['wait'])
        self.assertIn('pid=<<inst>>', steps['installer-license']['wait'])
        self.assertEqual(steps['installer-license-accept']['actions'][-1], {'keys': 'spc'})
        self.assertTrue(steps['installer-exit'].get('required', True))
        self.assertEqual(steps['installer-exit']['wait'],
                         r'^\[win32\] exit pid=<<inst>> code=00000000 reason=normal ')

    def test_ghost_uses_the_fixture_licence_answers_on_its_wizard(self):
        import re
        case = next(c for c in suite()['cases'] if c['id'] == 'acc-installer-ghost-studio')
        step = next(s for s in case['steps'] if s.get('name') == 'installer-exit')
        driver = step['wizard']
        self.assertEqual(driver['keys'], ['ret', 'ret', 'ret', 'tab', 'spc'])
        self.assertEqual(driver['programs'], 'installer-start')
        for app, expected in (('GISplashWindow', False), ('GIPresetupWindow', False), ('files', False),
                              ('Ghost_Installer', True)):
            record = '[user 42] [desktop] focus pid=12 window=5 titled=1 internal=0 app=' + app
            self.assertEqual(bool(re.match(driver['press_when'], record)), expected)
        self.assertTrue(step.get('required', True))

    def test_suite_is_the_generated_one(self):
        self.assertEqual(installer_cases.SUITE.read_text(), installer_cases.text(),
                         'regenerate: python3 -B scripts/test/installer_cases.py --write')

    def test_every_family_has_exactly_one_case(self):
        record = census_stages.load()
        wanted = {f['case'] for f in (*record['families'].values(), *record['authored'].values())}
        cases = suite()['cases']
        self.assertEqual({c['id'] for c in cases}, wanted)
        self.assertEqual(len(cases), len(wanted))

    def test_runner_validates_every_case(self):
        sys.path.insert(0, str(ROOT / 'scripts/test'))
        import acceptance
        for case in suite()['cases']:
            with self.subTest(case=case['id']):
                self.assertEqual(acceptance.validate_case(case, ROOT), 'acceptance')

    def test_local_cases_name_media_and_never_carry_it(self):
        record = census_stages.load()
        by_case = {f['case']: f for f in record['families'].values()}
        for case in suite()['cases']:
            family = by_case.get(case['id'])
            if family is None:
                continue
            with self.subTest(case=case['id']):
                self.assertEqual(case['media']['orig'], {'generator': 'xorriso', 'level': 3, 'joliet': True,
                                                         'label': 'CIUKI_INSTALLER', 'content': 'local',
                                                         'source': family['source']})
                self.assertTrue(family['source'].startswith(('legacy/local/', 'build/downloads/win32/')))
                self.assertEqual(case['pending']['requires'], [family['source'] + '/' + family['entry']])
                self.assertTrue(case['pending']['blocking'])   # absent media: INCOMPLETE, never a pass
                for output in case.get('disk', {}).get('files', []):
                    self.assertNotIn('sha256', output)

    def test_floors_decide_which_checks_are_required(self):
        record = census_stages.load()
        by_case = {f['case']: f for f in record['families'].values()}
        for case in suite()['cases']:
            family = by_case.get(case['id'])
            if family is None:
                continue
            floor = census_stages.rank(family['floor'])
            steps = {s['name']: s for s in case['steps'] if 'name' in s}
            for step, stage in (('installer-ui', 'ui'), ('installer-exit', 'completed')):
                with self.subTest(case=case['id'], stage=stage):
                    # The retained guest records show these redistributables
                    # exit successfully without showing a wizard. Their exit
                    # and installed-state gates remain mandatory.
                    if step == 'installer-ui' and case['id'] in ('acc-installer-msi20', 'acc-installer-vb6-runtime'):
                        self.assertNotIn(step, steps)
                        self.assertNotIn('ui', case['items']['9'])
                        continue
                    required = steps[step].get('required', True)
                    # fx-instwin32 Round 2: the lead requires TA's keyboard
                    # exit 13 now. Keep the historical census floor until a
                    # new measurement; its case must no longer be an xfail.
                    keyboard_ta = case['id'] == 'acc-installer-vendor-ta' and stage == 'completed'
                    self.assertEqual(required, keyboard_ta or floor >= census_stages.rank(stage))
                    if keyboard_ta:
                        self.assertNotIn('known_failure', steps[step])
                        self.assertEqual(steps[step]['wait'],
                                         r'^\[win32\] exit pid=<<inst>> code=0000000d reason=normal ')
                    if not required:
                        self.assertEqual(steps[step]['known_failure']['directive'], family['advances'][0])
            self.assertEqual(case['disk'].get('required', True), floor >= census_stages.rank('copied'))

    def test_installer_stage_line(self):
        import acceptance
        checks = {n: {'status': 'pass'} for n in ('started', 'ui')}
        checks.update({'copied': {'status': 'fail'}, 'completed': {'status': 'not_run'}})
        self.assertEqual(acceptance.installer_stage(checks), 'ui')
        self.assertEqual(acceptance.installer_stage({'started': {'status': 'fail'}, 'completed': {'status': 'fail'}}), 'none')
        self.assertIsNone(acceptance.installer_stage({'boot': {'status': 'pass'}}))
        row = {'case': 'x', 'evidence': {'acceptance': {'checks': checks}}}
        self.assertIn('installer stage: ui', acceptance.describe(row))


class MediaTests(unittest.TestCase):
    def test_win16_folder_is_required_on_the_installer_cd(self):
        """fx-betacases round 2: without Open Watcom the CD is not mastered, instead of being mastered without
        WIN16\\WINEXEC.EXE (acc-installer-win16-winexec-pe/-bat start it from D:)."""
        sys.path.insert(0, str(ROOT))
        from scripts.win32 import compat_fixture
        fake = {'compat.exe': b'c', 'compatchild.exe': b'k', 'exit3.exe': b'e', 'setupb.bat': b'b', 'pipe.exe': b'p',
                'setupw.bat': b'w'}
        with tempfile.TemporaryDirectory(dir=ROOT / 'build') as root, patch.object(compat_fixture, 'build', return_value=fake):
            with patch('tests.host.win16.app_fixtures.watcom', return_value=None):
                with self.assertRaisesRegex(FileNotFoundError, 'WINEXEC'):
                    compat_fixture.medium_files(Path(root))
                twin = compat_fixture.medium_files(Path(root), win16_required=False)
                self.assertNotIn('WIN16/WINEXEC.EXE', twin)
            with patch.object(compat_fixture, 'win16', return_value=b'NE'):
                files = compat_fixture.medium_files(Path(root))
        self.assertEqual(sorted(n for n in files if n.startswith('WIN16/')), sorted(compat_fixture.WIN16_FOLDER))
        self.assertEqual(files['WIN16/WINEXEC.EXE'], b'NE')
        # Every D:\\WIN16 program a generated case starts is in the folder.
        for case in suite()['cases']:
            for step in case['steps']:
                for action in step.get('actions', []):
                    text = action.get('text', '')
                    if text.upper().startswith('D:\\WIN16\\'):
                        self.assertIn(text.split()[0][3:].replace('\\', '/').upper(), compat_fixture.WIN16_FOLDER, case['id'])

    def test_open_watcom_is_found_in_the_main_tree_of_any_worktree(self):
        """A worktree outside the main checkout's parent folder (~/Desktop/CiukiDEV/<name>) finds the pinned
        installer through its .git file; before, only <parent>/CiukiOS was tried."""
        from tests.host.win16 import app_fixtures
        with tempfile.TemporaryDirectory(dir=ROOT / 'build') as root:
            main = Path(root) / 'main'
            worktree = Path(root) / 'dev' / 'CiukiOS-wt-x'
            (main / '.git/worktrees/x').mkdir(parents=True)
            worktree.mkdir(parents=True)
            (worktree / '.git').write_text('gitdir: %s\n' % (main / '.git/worktrees/x'))
            self.assertIsNone(app_fixtures.installer(worktree))
            archive = main / 'build/downloads/openwatcom/open-watcom-c-linux-1.9'
            archive.parent.mkdir(parents=True)
            archive.write_bytes(b'zip')
            self.assertEqual(app_fixtures.main_tree(worktree), main)
            self.assertEqual(app_fixtures.installer(worktree), archive)
            local = worktree / 'build/downloads/openwatcom/open-watcom-c-linux-1.9'
            local.parent.mkdir(parents=True)
            local.write_bytes(b'zip')
            self.assertEqual(app_fixtures.installer(worktree), local)

    def test_local_media_is_mastered_from_a_private_directory_only(self):
        with tempfile.TemporaryDirectory(dir=ROOT / 'build') as root:
            home = Path(root)
            with self.assertRaises(ValueError):
                iso_fixtures.local_source('../etc', home)
            with self.assertRaises(ValueError):
                iso_fixtures.local_source('tests/suites', home)
            with self.assertRaises(ValueError):
                iso_fixtures.local_source('legacy/local/../../etc', home)
            with self.assertRaises(FileNotFoundError):
                iso_fixtures.local_source('legacy/local/installers/absent', home)
            (home / 'legacy/local/installers/demo').mkdir(parents=True)
            self.assertEqual(iso_fixtures.local_source('legacy/local/installers/demo', home),
                             home / 'legacy/local/installers/demo')

    def test_local_medium_keeps_long_names_and_leaves_receipts_out(self):
        with tempfile.TemporaryDirectory(dir=ROOT / 'build') as root:
            home = Path(root)
            source = home / 'legacy/local/installers/demo'
            source.mkdir(parents=True)
            (source / 'Long Installer Name.exe').write_bytes(b'MZ' + bytes(100))
            (source / 'Long Installer Name.exe.receipt.json').write_text('{}')
            with patch.object(iso_fixtures, 'ROOT', home):
                manifest = iso_fixtures.generate({'content': 'local', 'source': 'legacy/local/installers/demo',
                                                  'joliet': True, 'label': 'CIUKI_T'}, home / 'iso', media_name='loc')
            self.assertEqual(manifest['root_entries'], ['/Long Installer Name.exe'])
            self.assertEqual(manifest['source'], 'legacy/local/installers/demo')
            self.assertEqual(manifest['declared_files'],
                             {'Long Installer Name.exe': hashlib.sha256(b'MZ' + bytes(100)).hexdigest()})

    def test_local_content_needs_a_source_and_only_it(self):
        with tempfile.TemporaryDirectory(dir=ROOT / 'build') as root:
            with self.assertRaises(ValueError):
                iso_fixtures.generate({'content': 'local'}, Path(root) / 'a', media_name='x')
            with self.assertRaises(ValueError):
                iso_fixtures.generate({'content': 'is5', 'source': 'legacy/local/installers/x'}, Path(root) / 'b', media_name='x')

    def test_installed_disk_check_counts_files_outside_temp_and_windows(self):
        import acceptance
        rows = [{'path': 'C:\\Program Files\\Demo\\a.dll', 'kind': 'file'}, {'path': 'C:\\WINDOWS\\TEMP\\b.tmp', 'kind': 'file'},
                {'path': 'C:\\WINDOWS\\SYSTEM\\c.dll', 'kind': 'file'}, {'path': 'C:\\GAMES\\Demo', 'kind': 'directory'},
                {'path': 'C:\\GAMES\\Demo\\game.exe', 'kind': 'file'}, {'path': 'C:\\Documents\\x.txt', 'kind': 'file'}]
        self.assertEqual(acceptance.installed_check({'installed': {'min_files': 2}}, {'added': rows}),
                         ({'min_files': 2, 'found': 3}, True))
        self.assertEqual(acceptance.installed_check({'installed': {'min_files': 2, 'skip': ['Documents', 'Program Files']}},
                                                    {'added': rows}), ({'min_files': 2, 'found': 1}, False))
        self.assertEqual(acceptance.installed_check({'installed': {'min_files': 1}}, {'error': 'no overlay', 'added': rows})[1], False)
        self.assertEqual(acceptance.installed_check({}, {'added': rows}), (None, True))
        result = acceptance.disk_check({'check': 'copied', 'installed': {'min_files': 1}, 'menu_links': False},
                                       {'added': rows[:1], 'changed': [], 'removed': [], 'links': [], 'menu_links': []})
        self.assertEqual((result['status'], result['installed']), ('pass', {'min_files': 1, 'found': 1}))
        result = acceptance.disk_check({'check': 'copied', 'installed': {'min_files': 1}, 'menu_links': False},
                                       {'added': rows[1:3], 'changed': [], 'removed': [], 'links': [], 'menu_links': []})
        self.assertEqual(result['status'], 'fail')

    def test_installed_spec_is_validated(self):
        import acceptance
        case = next(c for c in suite()['cases'] if c['id'] == 'acc-installer-inno4')
        for bad in ({'min_files': 0}, {'min_files': 1, 'extra': 1}, {'skip': ['x']}, {'min_files': 1, 'skip': [1]}):
            broken = json.loads(json.dumps(case))
            broken['disk']['installed'] = bad
            with self.assertRaises(Exception, msg=str(bad)):
                acceptance.validate_case(broken, ROOT)

    def test_authored_cd_files(self):
        with tempfile.TemporaryDirectory(dir=ROOT / 'build') as root:
            try:
                files = iso_fixtures.installer_files(Path(root))
            except FileNotFoundError as error:
                self.skipTest(str(error))
        expected_files = ['CABSFX/FIXTURE.CAB', 'CABSFX/SETUP.EXE', 'COMPAT/CHILD2.EXE', 'COMPAT/COMPAT.EXE', 'COMPAT/EXIT3.EXE',
                          'COMPAT/PIPE.EXE', 'COMPAT/SETUPB.BAT', 'COMPAT/SUB/CHILD.EXE', 'COMPAT/SUB/GUICHILD.EXE', 'COMPAT/SUB/SETUP.EXE',
                          'INFCHAIN/CHAIN.INF', 'INFCHAIN/FIXTURE.CAB', 'INFCHAIN/SETUP.EXE', 'MSI/MSIDRIVE.EXE', 'MSI/SRC/MSICA.DLL',
                          'MSI/SRC/MSIMARK.EXE', 'MSI/SRC/PAYLOAD.CAB', 'NSIS2/SETUP.EXE', 'NSIS3/SETUP.EXE', 'README.TXT',
                          'WIN16/CHILD16.EXE', 'WIN16/SETUPW.BAT', 'WIN16/WINEXEC.EXE', 'WIZARD/DLGTHREAD.EXE']
        self.assertEqual(sorted(files), expected_files)
        # Every program the generated cases start from the CD is on it, and every CD folder is used by a case.
        commands = ' '.join(step.get('actions', [{}])[0].get('text', '') for case in suite()['cases'] for step in case['steps']
                            if step.get('actions'))
        for program in ('D:\\NSIS2\\SETUP.EXE', 'D:\\NSIS3\\SETUP.EXE', 'D:\\CABSFX\\SETUP.EXE', 'D:\\INFCHAIN\\SETUP.EXE',
                        'D:\\MSI\\MSIDRIVE.EXE', 'D:\\COMPAT\\COMPAT.EXE', 'D:\\WIN16\\WINEXEC.EXE'):
            self.assertIn(program, commands)
            self.assertIn(program[3:].replace('\\', '/'), files)
        expected = json.loads((ROOT / 'tests/win32/fixtures/nsis/expected.json').read_text())
        self.assertEqual(hashlib.sha256(files['CABSFX/FIXTURE.CAB']).hexdigest(), hashlib.sha256(files['INFCHAIN/FIXTURE.CAB']).hexdigest())
        self.assertEqual(hashlib.sha256(files['NSIS2/SETUP.EXE']).hexdigest(), expected['artifacts']['ciuki-installer-fixture.exe'])
        self.assertEqual(hashlib.sha256(files['CABSFX/SETUP.EXE']).hexdigest(), expected['artifacts']['selfextract.exe'])
        self.assertEqual(hashlib.sha256(files['INFCHAIN/SETUP.EXE']).hexdigest(), expected['artifacts']['infchain.exe'])
        self.assertEqual(hashlib.sha256(files['INFCHAIN/CHAIN.INF']).hexdigest(), expected['artifacts']['chain.inf'])
        # The expectations of the suite are the ones the fixtures document.
        self.assertEqual(installer_cases.NSIS_PAYLOAD['sha256'], expected['inf']['payload_sha256'])
        self.assertEqual(installer_cases.CHILD, {'size': expected['identities']['child.exe']['size'],
                                                 'sha256': expected['identities']['child.exe']['sha256']})
        self.assertEqual(installer_cases.NSIS_UNINSTALLER, {'size': expected['identities']['uninstall.exe']['size'],
                                                            'sha256': expected['identities']['uninstall.exe']['sha256']})


class Win16WinExecTests(unittest.TestCase):
    """acc-installer-win16-winexec-pe and -bat on the production Win16 host (the hosted harness of
    tests/host/win16): winexec16.exe from the authored CD folder WIN16."""

    def run_setup(self, command):
        import os
        import subprocess
        from tests.host.win16 import app_fixtures, test_apps
        tools = app_fixtures.watcom()
        if tools is None:
            self.skipTest('pinned Open Watcom installer absent')
        with tempfile.TemporaryDirectory(dir=ROOT / 'build') as scratch:
            files = iso_fixtures.installer_files(Path(scratch) / 'build')
            disc = Path(scratch) / 'disc'
            for name, data in files.items():
                if name.startswith('WIN16/'):
                    (disc / name).parent.mkdir(parents=True, exist_ok=True)
                    (disc / name).write_bytes(data)
            test_apps.setup_media()
            log = Path(scratch) / 'winexec16.log'
            image = Path(scratch) / 'WINEXEC.EXE'
            image.write_bytes(files['WIN16/WINEXEC.EXE'])
            with log.open('w') as stream:
                result = subprocess.run([str(test_apps.production_binary())], stdout=stream, stderr=subprocess.STDOUT, timeout=300,
                                        env=dict(os.environ, ASAN_OPTIONS=os.environ.get('ASAN_OPTIONS', '') + ':detect_stack_use_after_return=0',
                                                 CIUKI_APP16_DLL=str(test_apps.OUT / 'CIUKIDLL.DL_'), CIUKI_APP16_IMAGE=str(image),
                                                 CIUKI_APP16_COMMAND=command, CIUKI_APP16_GUEST='D:\\WIN16\\WINEXEC.EXE',
                                                 CIUKI_APP16_CDROM=str(disc)))
            text = log.read_text()
        self.assertEqual(result.returncode, 0, text[-3000:])
        self.assertIn('status=0 exit=0 faults=0', text, text[-3000:])
        return [line for line in text.splitlines() if line.startswith('APP16_LAUNCH_PE')], text

    def test_winexec_of_a_pe_reaches_createprocess(self):
        launches, text = self.run_setup('')
        self.assertEqual(len(launches), 1, text[-3000:])
        self.assertTrue(launches[0].endswith('"D:\\WIN16\\CHILD16.EXE" six \\WIN16\\CHILD16.EXE *'), launches[0])

    def test_winexec_of_a_batch_reaches_createprocess(self):
        """`bat nowait` (the hosted harness has no DOS Box to run the batch): WinExec of the full path beside the
        setup reaches CreateProcess as the quoted path, which the kernel starts as a DOS program (w32_dos_kind);
        the setup logged OK winexec-bat and exited 0."""
        launches, text = self.run_setup('bat nowait')
        self.assertEqual(len(launches), 1, text[-3000:])
        self.assertTrue(launches[0].endswith('"D:\\WIN16\\SETUPW.BAT"'), launches[0])
        self.assertEqual(launches[0].split()[1], 'show=1', launches[0])


class AuthoredMediaTests(unittest.TestCase):
    """The authored families on H1, from the files of the QEMU installer CD."""

    def services(self):
        from . import test_is5boot
        OUT.mkdir(parents=True, exist_ok=True)
        media = Path(tempfile.mkdtemp(dir=OUT))
        self.addCleanup(shutil.rmtree, media, True)
        scratch = Path(tempfile.mkdtemp(dir=OUT))
        self.addCleanup(shutil.rmtree, scratch, True)
        # The Win32 families never start WIN16\\WINEXEC.EXE: the twins run without Open Watcom (fx-betacases round 2).
        for path, data in iso_fixtures.installer_files(scratch / 'build', win16_required=False).items():
            (media / path).parent.mkdir(parents=True, exist_ok=True)
            (media / path).write_bytes(data)
        read_only_disc(media)
        self.addCleanup(writable_tree, media)   # runs before the rmtree above (cleanups are LIFO)
        patcher = patch.object(test_is5boot, 'CD', media)
        patcher.start()
        self.addCleanup(patcher.stop)
        return test_is5boot.cd_services(self, scratch / 'root', 'defaults=4000,60'), test_is5boot

    def run_from_cd(self, command, seconds=300):
        service, is5 = self.services()
        image = command.split(' ', 1)[0]
        folder = image.rsplit('\\', 1)[0]
        child = service.start(image, '"%s"%s' % (image, command[len(image):]), folder)
        code, _ = child.finish(seconds)
        own = is5.diagnostics(service)
        self.assertEqual(code, 0, own[-4000:])
        refused = [line for line in own.splitlines() if line.startswith('REFUSE')]
        self.assertEqual(refused, [], own[-2000:])
        return service, service.root / 'C', own

    def file(self, root, relative, expected):
        path = root / relative
        self.assertTrue(path.is_file(), relative)
        raw = path.read_bytes()
        self.assertEqual((len(raw), hashlib.sha256(raw).hexdigest()), (expected['size'], expected['sha256']), relative)

    def test_nsis2(self):
        service, root, own = self.run_from_cd('D:\\NSIS2\\SETUP.EXE /S')
        directory = 'Program Files/Ciuki Installer Fixture/'
        self.file(root, directory + 'payload.txt', installer_cases.NSIS_PAYLOAD)
        self.file(root, directory + 'child.exe', installer_cases.CHILD)
        self.file(root, directory + 'uninstall.exe', installer_cases.NSIS_UNINSTALLER)
        links = sorted(p.name for p in root.rglob('*.lnk'))
        self.assertIn('Readme.lnk', links, own[-2000:])

    def test_nsis3(self):
        service, root, own = self.run_from_cd('D:\\NSIS3\\SETUP.EXE /S')
        directory = 'Program Files/Ciuki NSIS3 Fixture/'
        self.file(root, directory + 'payload.txt', installer_cases.NSIS_PAYLOAD)
        self.file(root, directory + 'child.exe', installer_cases.CHILD)
        self.assertTrue((root / directory / 'uninstall.exe').is_file(), own[-2000:])
        self.assertIn('Readme.lnk', sorted(p.name for p in root.rglob('*.lnk')), own[-2000:])
        key = service.registry.snapshot()
        name = 'hklm\\software\\microsoft\\windows\\currentversion\\uninstall\\ciukinsis3fixture@displayname'
        self.assertIn(name, key)

    def compat(self, mode):
        service, root, own = self.run_from_cd('D:\\COMPAT\\COMPAT.EXE ' + mode)
        log = (root / 'WINDOWS/TEMP/COMPAT.LOG').read_bytes()
        self.assertEqual(log, installer_cases.compat_report(mode)[1], log.decode(errors='replace') + own[-3000:])
        return root

    def test_compat_relative(self):
        self.compat('relative')

    def test_compat_shellexec(self):
        root = self.compat('shellexec')
        self.assertIn((root / 'WINDOWS/TEMP/COMPAT.INFO').read_text().strip(),
                      ('winexec-waited-for-input-idle=0', 'winexec-waited-for-input-idle=1'))

    def test_compat_dos_needs_the_desktop_dos_box(self):
        """The DOS checks are the QEMU case's: on H1 the DOS agent has no desktop, so the program
        reports failures (not a crash): the report names the checks and ends with a failure count."""
        service, is5 = self.services()
        image = 'D:\\COMPAT\\COMPAT.EXE'
        child = service.start(image, '"%s" dos' % image, 'D:\\COMPAT')
        code, _ = child.finish(300)
        log = (service.root / 'C/WINDOWS/TEMP/COMPAT.LOG').read_text()
        self.assertEqual(code, 1, log)
        self.assertEqual([l.split(' ')[1] for l in log.splitlines() if l.startswith(('OK ', 'FAIL '))],
                         list(installer_cases.COMPAT_CHECKS['dos']))
        self.assertEqual(log.splitlines()[-1], 'DONE 3', log)   # on H1 all three DOS checks fail

    def test_compat_dospipe_needs_the_desktop_dos_box(self):
        """acc-installer-dos-pipe is the QEMU case's: on H1 there are no native descriptors (CreatePipe fails) and the
        DOS agent has no desktop, so the program reports both failures by name, not a crash or a hang. The pipe
        and standard-handle plumbing is tested by tests/host/win32/console_test.c (CreatePipe, STARTF mapping) and the
        agent by test_dosagent / kernel_core_test test_dos_spawn."""
        service, is5 = self.services()
        image = 'D:\\COMPAT\\COMPAT.EXE'
        child = service.start(image, '"%s" dospipe' % image, 'D:\\COMPAT')
        code, _ = child.finish(300)
        log = (service.root / 'C/WINDOWS/TEMP/COMPAT.LOG').read_text()
        self.assertEqual(code, 1, log)
        self.assertEqual([l.split(' ')[1] for l in log.splitlines() if l.startswith(('OK ', 'FAIL '))],
                         list(installer_cases.COMPAT_CHECKS['dospipe']))
        self.assertEqual(log.splitlines()[-1], 'DONE 2', log)

    def test_compat_strict_winexec_needs_the_kernel_input_idle(self):
        """`shellexec strict` judges that WinExec waits for the child's first GetMessage. H1 has one GUI queue and
        answers the cross-process query with an error, so the strict check fails there by name: the kernel's rule is
        the host test tests/host/win32/user32 test_input_idle, the wait itself is the QEMU case."""
        service, is5 = self.services()
        image = 'D:\\COMPAT\\COMPAT.EXE'
        child = service.start(image, '"%s" shellexec strict' % image, 'D:\\COMPAT')
        code, _ = child.finish(300)
        log = (service.root / 'C/WINDOWS/TEMP/COMPAT.LOG').read_text()
        self.assertIn(code, (0, 1), log)
        self.assertEqual([l.split(' ')[1] for l in log.splitlines() if l.startswith(('OK ', 'FAIL '))],
                         list(installer_cases.COMPAT_CHECKS['shellexec']), log)

    def test_cab_sfx(self):
        service, root, own = self.run_from_cd('D:\\CABSFX\\SETUP.EXE')
        self.assertEqual([p.name for p in (root / 'WINDOWS/TEMP').glob('CIF*')], [])   # the stub removed its tree

    def test_iexpress_inf(self):
        # fx-instacc: from the read-only D: (read_only_disc) the stub's CopyFileA copy of
        # fixture.cab is read-only; exit 0 needs its DelNode-style cleanup (code 16 before
        # the fix, as acc-installer-iexpress 9e3ea3e8), and the temporary tree is gone.
        service, root, own = self.run_from_cd('D:\\INFCHAIN\\SETUP.EXE')
        directory = 'Program Files/Ciuki INF Fixture/'
        self.file(root, directory + 'payload.txt', installer_cases.NSIS_PAYLOAD)
        self.file(root, directory + 'child.exe', installer_cases.CHILD)
        self.assertTrue((root / 'WINDOWS/fixture.ini').is_file())
        self.assertEqual([p.name for p in (root / 'WINDOWS/TEMP').glob('CIC*')], [])

    def test_cd_files_are_read_only_as_on_the_iso(self):
        """fx-instacc: the twin's D: reports FILE_ATTRIBUTE_READONLY like the kernel's ISO 9660
        driver, so CopyFileA from it yields a read-only copy that DeleteFileA refuses (5)."""
        service, is5 = self.services()
        media = is5.CD
        self.assertTrue(all(not p.stat().st_mode & 0o222 for p in [media, *media.rglob('*')]))

    def test_msi(self):
        from scripts.win32 import wine_upper as wu
        service, is5 = self.services()
        root = service.root / 'C'
        shutil.copyfile(wu.CACHE / 'pe/msiexec.exe', root / 'WINDOWS/SYSTEM/msiexec.exe')
        child = service.start('D:\\MSI\\MSIDRIVE.EXE', '"D:\\MSI\\MSIDRIVE.EXE" all', 'D:\\MSI')
        code, _ = child.finish(480)
        own = is5.diagnostics(service)
        report = root / 'MSITEST/all.txt'
        text = report.read_bytes() if report.is_file() else b''
        self.assertEqual(code, 0, text.decode(errors='replace') + own[-4000:])
        self.assertEqual(text, installer_cases.MSI_REPORT_BYTES, text.decode(errors='replace'))
        self.assertEqual({'size': len(text), 'sha256': hashlib.sha256(text).hexdigest()}, installer_cases.MSI_REPORT)
        self.assertFalse((root / 'Program Files/Ciuki MSI Fixture').exists())
        self.assertEqual([p.name for p in root.rglob('Ciuki MSI*.lnk')], [])


if __name__ == '__main__':
    unittest.main()
