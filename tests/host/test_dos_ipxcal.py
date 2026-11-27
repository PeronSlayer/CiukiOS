"""IPX calibration host evidence: synthetic payloads, serials and frames only."""
import copy
import hashlib
import json
import os
from pathlib import Path
import sys
import threading
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'scripts/test'))
sys.path.insert(0, str(Path(__file__).resolve().parent))
import acceptance
import dos_calibrate as cal
import dos_gameplay as gameplay
import dos_games as games
import lan_runner
import resources as res
import run as runner
from test_acceptance import FakeQMP, boot_lines, drive, ppm
from test_dos_calibrate import Base, PNG, HAVE_FAT_TOOLS, SliceHost, disk_image, nested_image, write_nested
from test_dos_games20 import catalog_root, ready_title, save_title


class IPXTests(Base):
    def setUp(self):
        super().setUp()
        catalog_root(self.root)
        self.title, _ = ready_title(self.root)
        self.title['calibration']['host'] = self.title['calibration']['join'] = None
        save_title(self.root, self.title)
        self.single = copy.deepcopy(games.acceptance_case(self.title))
        self.original = copy.deepcopy(self.title['calibration'])
        cal.main(['generate', '--gameplay', '--ipx', '--title', 'heretic'], self.root)
        self.values = []
        for role in gameplay.ROLES:
            value = gameplay.load_steps('heretic', self.root, role)
            value.update(executable=self.title['executable'], region=[0, 0, 4, 4] if role == 'host' else [1, 1, 3, 3],
                         enter=[{'wait': 3 if role == 'host' else 5}, 'ret'],
                         play=['ctrl'] if role == 'host' else ['up'], quit=['y'] if role == 'host' else ['esc', 'y'])
            self.values.append(value)
            self.write(value)

    def write(self, value):
        cal.write_json(self.root / gameplay.step_path(value['title'], value['role']), value)

    def case(self):
        return gameplay.pair_recipe(copy.deepcopy(self.values), root=self.root)

    def explore_child(self, case, directory):
        directory.mkdir()
        session = gameplay.Session(case, 'abcd1234', directory, self.root,
                                   image=self.root / 'unused.raw', read_ppm=runner.read_ppm)
        session.precheck()
        class GameQMP(FakeQMP):
            def input_events(self, events):
                if all(e['type'] == 'key' for e in events):
                    return super().input_events(events)
                self.inputs.append(events)

            def command(self, name, arguments=None):
                if name == 'screendump' and arguments.get('format') == 'png':
                    Path(arguments['filename']).write_bytes(PNG + b'synthetic')
                    return {}
                return super().command(name, arguments)
        role = case['_dos_gameplay']['steps'].get('role', 'single')
        me, peer = ('020000000001', '020000000002') if role == 'host' else ('020000000002', '020000000001')
        traffic = ['[dos-ipx] vm=1 gen=7 event=tx count=1 src=' + me + ' dst=ffffffffffff',
                   '[dos-ipx] vm=1 gen=7 event=rx count=1 bytes=80 src=' + peer + ' dst=ffffffffffff']
        records = ['[launch-stage] name=dosbox pid=12 stage=vm-create window=' + self.title['name'],
                   '[dosvm] fullscreen_request vm=1 generation=7 mode=19',
                   '[dosvm] fullscreen=1 vm=1 generation=7 mode=19',
                   '[vm-audio] vm=1 play_dma=1 hz=22050 units=1024',
                   '[vm-audio] vm=1 gen=7 opl_writes=2 key_writes=1', *traffic]
        returned = ['[console] dosbox: program returned vm=1 generation=7 early=0',
                    '[dosvm] lifecycle stage=cleanup vm=1 generation=7 result=0 data_loss=0 retained=0']
        qmp = GameQMP([ppm((10, 20, 30), 1024, 768)],
                      {'n#1': boot_lines(), 'ret#2': records, 'y#1': returned}, session.parser)
        drive(session, qmp, until=600, lines=[(0, 'L:CPU signature=1'), (0.1, 'SELECT_READY')])
        self.assertTrue(session.done, session.failed or session.pending())
        self.assertIsNone(session.failed)
        result = {'outcome': 'pass', 'reason': 'complete', 'image': {'sha256': 'a' * 64}, 'cleanup': {'clean': True}}
        session.finish(result)
        (directory / 'serial.log').write_text('\n'.join(traffic) + '\n')
        return result, directory

    def run_pair(self, boot=None, memory=8 * res.GIB):
        image = self.root / 'canonical.raw'; image.write_bytes(b'canonical fixture')
        host = type('Host', (), {'preflight': lambda self, path: memory})()
        if boot is None:
            boot = lambda *a, **kw: self.explore_child(a[2], self.root / a[2]['_dos_gameplay']['steps']['role'])
        # The scripted child reports use this synthetic image digest.
        with patch.object(runner, 'sha', return_value='a' * 64):
            return lan_runner.run_pair(self.root, 'fixture', self.case(), {}, image, 'unused', 'unused', host, False, 'unused', boot)

    def test_pair_exploration_promotes_each_role_without_changing_single(self):
        result, _ = self.run_pair()
        self.assertEqual(result['outcome'], 'not_run', result['reason'])
        self.assertIn('dos_ipx_calibration', result)
        gameplay.load_pair('heretic', self.root)
        self.assertEqual(cal.main(['review', '--gameplay', '--ipx', '--title', 'heretic'], self.root), 0)
        for role in gameplay.ROLES:
            page = (self.root / gameplay.output_path('heretic', role) / 'review.html').read_text()
            self.assertIn('IPX ' + role, page)
            self.assertIn('Input screen', page)
            self.assertIn('cross_peer', page)
        with self.assertRaisesRegex(ValueError, 'not confirmed'):
            gameplay.promote('heretic', 'Lead', self.root, 'host')
        self.values[0]['verified'] = True; self.write(self.values[0])
        with patch.object(cal, 'utc_now', return_value='2026-11-03T00:00:00Z'):
            self.assertEqual(cal.main(['promote', '--gameplay', '--ipx', '--title', 'heretic', '--role', 'host', '--reviewer', 'Lead'], self.root), 0)
        title, _ = games.title_for('heretic', self.root)
        self.assertEqual(games.acceptance_case(title), self.single)
        self.assertEqual({k: title['calibration'][k] for k in self.original if k != 'host'},
                         {k: self.original[k] for k in self.original if k != 'host'})
        self.assertIsNone(title['calibration']['join'])
        with self.assertRaisesRegex(ValueError, 'never overwritten'):
            gameplay.promote('heretic', 'Lead', self.root, 'host')
        self.values[1]['verified'] = True; self.write(self.values[1])
        with patch.object(cal, 'utc_now', return_value='2026-11-03T00:00:00Z'):
            gameplay.promote('heretic', 'Lead', self.root, 'join')
        for role in gameplay.ROLES:
            title, _, _ = games.precheck({'title': 'heretic', 'role': role}, self.root, 'a' * 64)
            case = games.acceptance_case(title, role)
            acceptance.validate_case(case, self.root)
            session = acceptance.Session(case, 'abcd1234', self.root, self.root)
            session.precheck()
            steps = {s['name']: s for s in session.steps}
            self.assertEqual(steps['enter-game']['actions'], games.input_actions([{'wait': 3 if role == 'host' else 5}, 'ret']))
            self.assertEqual(steps['quit']['actions'], games.input_actions(['y'] if role == 'host' else ['esc', 'y']))
            self.assertEqual(steps['gameplay']['screen']['sha256'], title['calibration'][role]['sha256'])
            self.assertTrue({'ipx-tx', 'ipx-rx', 'returned', 'cleanup', 'desktop'} <= set(steps))
        self.assertNotEqual(title['calibration']['host'], title['calibration']['join'])

    def test_identity_covers_launch_inputs_region_and_role_but_not_review(self):
        value = self.values[0]; base = gameplay.steps_identity(value)
        self.assertEqual(base, gameplay.steps_identity({**value, 'verified': True}))
        for key, changed in [('role', 'join'), ('args', '-nodes 3'), ('executable', 'OTHER.EXE'),
                             ('region', [0, 1, 4, 4]), ('enter', [{'wait': 4}, 'ret']),
                             ('start', [{'wait': 2}, 'ret']), ('play', ['up']), ('quit', ['esc'])]:
            self.assertNotEqual(base, gameplay.steps_identity({**value, key: changed}), key)
        for changes in ({'role': 'single'}, {'args': None}, {'args': '-nodes 2&EXIT'},
                        {'executable': '../X.EXE'}, {'enter': [{'wait': True}, 'ret']},
                        {'enter': [{'wait': 121}, 'ret']}, {'enter': [{'wait': 1}]},
                        {'begin': ['ret']}, {'verified': 1}):
            with self.subTest(changes=changes), self.assertRaises(ValueError):
                gameplay.validate_steps({**value, **changes}, self.title)
        started = {**value, 'start': [{'wait': 8}, 'ret']}
        case = gameplay.recipe(started, root=self.root)
        names = [s.get('name') for s in case['steps']]
        self.assertEqual(names[names.index('start-game') - 1:names.index('start-game') + 2], ['vm', 'start-game', 'graphics'])
        self.assertEqual(games.acceptance_case(self.title), self.single)

    def test_cli_and_case_validation_cannot_drop_a_role_or_a_predicate(self):
        self.assertEqual(cal.main(['validate', '--gameplay', '--ipx'], self.root), 0)
        before = [gameplay.steps_identity(v) for v in self.values]
        cal.main(['generate', '--gameplay', '--ipx', '--title', 'heretic'], self.root)
        self.assertEqual(before, [gameplay.steps_identity(gameplay.load_steps('heretic', self.root, r)) for r in gameplay.ROLES])
        lan_runner.validate(self.case(), self.root)
        with patch.object(cal, 'run_exploration', return_value=0) as explore:
            self.assertEqual(cal.main(['explore', '--gameplay', '--ipx', '--title', 'heretic'], self.root), 0)
        self.assertEqual(explore.call_args.args[0], self.case())
        for mutate in ('drop', 'mixed', 'role', 'check', 'network'):
            pair = self.case()
            if mutate == 'drop': pair['guests'].pop()
            elif mutate == 'mixed': pair['guests'][1] = self.single
            elif mutate == 'role': pair['guests'][1]['_dos_gameplay']['steps']['role'] = 'host'
            elif mutate == 'check': pair['guests'][0]['steps'].pop()
            else: pair['guests'][0]['devices']['network'] = 'ne2k_pci'
            with self.subTest(mutate=mutate), self.assertRaises((ValueError, res.Refusal)):
                lan_runner.validate(pair, self.root)
        with self.assertRaisesRegex(ValueError, '--role'):
            cal.main(['promote', '--gameplay', '--ipx', '--title', 'heretic', '--reviewer', 'Lead'], self.root)

    def test_pair_resources_refuse_before_launch_and_failures_cancel_peer(self):
        boot = lambda *a, **kw: self.fail('guest started')
        result, _ = self.run_pair(boot, memory=4 * res.GIB - 1)
        self.assertEqual(result['outcome'], 'fail'); self.assertIn('MemAvailable', result['reason'])
        with patch.dict(os.environ, {'CIUKI_RUNNER_SLOTS': '1'}):
            result, _ = self.run_pair(boot)
        self.assertIn('two runner slots', result['reason'])
        entered = threading.Event()
        def failing(*a, cancel_event=None):
            role = a[2]['_dos_gameplay']['steps']['role']
            if role == 'host': self.assertTrue(entered.wait(5))
            else: entered.set(); self.assertTrue(cancel_event.wait(5))
            return {'outcome': 'fail', 'cleanup': {'clean': True}}, self.root
        result, _ = self.run_pair(failing)
        self.assertEqual(result['outcome'], 'fail'); self.assertTrue(result['cleanup']['clean'])
        self.assertNotIn('dos_ipx_calibration', result)

    def test_promotion_rejects_wrong_image_changed_steps_and_missing_pair(self):
        result, _ = self.run_pair(); self.assertIn('dos_ipx_calibration', result)
        self.values[0]['verified'] = True; self.write(self.values[0])
        title, _ = games.title_for('heretic', self.root)
        title['calibration']['image_sha256'] = 'b' * 64; save_title(self.root, title)
        with self.assertRaisesRegex(ValueError, 'image differs'):
            gameplay.promote('heretic', 'Lead', self.root, 'host')
        save_title(self.root, self.title)
        self.values[0]['args'] = '-nodes 3'; self.write(self.values[0])
        with self.assertRaisesRegex(ValueError, 'steps changed'):
            gameplay.promote('heretic', 'Lead', self.root, 'host')
        self.values[0]['args'] = '-nodes 2'; self.write(self.values[0])
        pair = self.root / gameplay.OUTPUT / 'ipx/heretic/pair.json'; pair.unlink()
        with self.assertRaises(FileNotFoundError): gameplay.promote('heretic', 'Lead', self.root, 'host')

    def test_pair_requires_distinct_peers_and_both_untampered_reports(self):
        result, _ = self.run_pair(); self.assertIn('dos_ipx_calibration', result)
        pair_path = self.root / gameplay.OUTPUT / 'ipx/heretic/pair.json'
        value = json.loads(pair_path.read_text())
        value['cross_peer']['join'] = copy.deepcopy(value['cross_peer']['host'])
        cal.write_json(pair_path, value)
        with self.assertRaisesRegex(ValueError, 'cross-peer traffic'):
            gameplay.load_pair('heretic', self.root)
        cal.write_json(pair_path, result['dos_ipx_calibration'])
        self.values[0]['verified'] = True; self.write(self.values[0])
        peer_log = self.root / gameplay.output_path('heretic', 'join') / 'checkpoint.log'
        peer_log.write_text('changed peer capture')
        with self.assertRaisesRegex(ValueError, 'capture changed'):
            gameplay.promote('heretic', 'Lead', self.root, 'host')

    def test_role_first_and_single_later_preserve_each_others_promotions(self):
        title = copy.deepcopy(self.title); title['calibration'] = None; save_title(self.root, title)
        result, _ = self.run_pair(); self.assertIn('dos_ipx_calibration', result)
        self.values[0]['verified'] = True; self.write(self.values[0])
        gameplay.promote('heretic', 'Lead', self.root, 'host')
        title, _ = games.title_for('heretic', self.root)
        self.assertIsNone(title['calibration']['single'])
        host = copy.deepcopy(title['calibration']['roles']['host'])
        single = {k: v for k, v in self.values[0].items() if k not in ('role', 'args', 'executable')}
        path = self.root / gameplay.step_path('heretic'); path.parent.mkdir(parents=True, exist_ok=True)
        cal.write_json(path, single)
        self.explore_child(gameplay.recipe(single, root=self.root), self.root / 'single')
        gameplay.promote('heretic', 'Lead', self.root)
        title, _, _ = games.precheck({'title': 'heretic', 'role': 'single'}, self.root, 'a' * 64)
        self.assertEqual(title['calibration']['roles']['host'], host)
        games.precheck({'title': 'heretic', 'role': 'host'}, self.root, 'a' * 64)

    @unittest.skipUnless(HAVE_FAT_TOOLS, 'dosfstools/mtools required')
    def test_role_stages_its_command_and_network_identity_without_a_checkpoint(self):
        import subprocess
        work = self.root / 'build/host/ipx-stage'; work.mkdir(parents=True)
        image = disk_image(work, nested_image(work)); before = image.read_bytes()
        backing = work / 'overlay-content.raw'; backing.write_bytes(before)
        case = self.case()['guests'][0]; case['_lan'] = lan_runner.pair_networks()[0]
        session = gameplay.Session(case, 'abcd1234', work, self.root, image=image, host=SliceHost(backing), read_ppm=runner.read_ppm)
        session.precheck(); staged = session.stage(work / 'run.qcow2')
        self.assertEqual(staged['role'], 'host'); self.assertEqual(image.read_bytes(), before)
        paths = {r['path'] for r in staged['files']}
        self.assertIn('/System/NETID.BIN', paths)
        offset, size = games.partition(backing)
        volume = work / 'view.fat'; volume.write_bytes(backing.read_bytes()[offset:offset + size])
        batch = subprocess.check_output(['mtype', '-i', str(volume), '::/SYSTEM/MEDIA/HERETIC/G20RUN.BAT'])
        self.assertIn(b'HERETIC.EXE -nodes 2\r\n', batch)

    @unittest.skipUnless(HAVE_FAT_TOOLS, 'dosfstools/mtools required')
    def test_commit_is_staged_copied_and_verified_only_in_the_private_guest(self):
        import subprocess
        title, _ = ready_title(self.root, 'terminal')
        folder = self.root / title['installed']['directory']
        for name in ('COMMIT.EXE',):
            content = b'MZ synthetic ' + name.encode('ascii'); (folder / name).write_bytes(content)
            title['installed']['files'].append({'path': name, 'size': len(content), 'sha256': hashlib.sha256(content).hexdigest()})
        title['calibration'] = None; save_title(self.root, title)
        value = gameplay.role_draft(title, 'host'); value.update(args='', executable='COMMIT.EXE')
        work = self.root / 'build/host/commit-stage'; work.mkdir(parents=True)
        image = disk_image(work, nested_image(work)); before = image.read_bytes()
        backing = work / 'overlay-content.raw'; backing.write_bytes(before)
        host = SliceHost(backing); spec = {'title': 'terminal', 'role': 'host'}
        games.stage(host, spec, image, work / 'run.qcow2', work, self.root,
                    calibrating=True, calibration_steps=value)
        expected = games.network_setup(title, 'host', {r['path'] for r in title['installed']['files']})['COMMIT.DAT']
        offset, size = games.partition(backing)
        with host.export_readonly(backing, work, offset, size) as view:
            commit = subprocess.check_output(['mtype', '-i', str(view), '::/SYSTEM/MEDIA/' + title['target'] + '/COMMIT.DAT'])
            batch = subprocess.check_output(['mtype', '-i', str(view), '::/SYSTEM/MEDIA/' + title['target'] + '/G20RUN.BAT'])
            self.assertEqual(commit, expected)
            self.assertIn(b'\\COMMIT.DAT > NUL\r\n', batch)
            self.assertTrue(batch.endswith(b'COMMIT.EXE\r\n'))
        self.assertFalse((folder / 'COMMIT.DAT').exists())
        prefix = '/GAME/' + title['target']
        copied = {prefix + '/' + r['path']: (folder / r['path']).read_bytes() for r in title['installed']['files']}
        copied[prefix + '/COMMIT.DAT'] = expected
        write_nested(backing, copied, work, directories=['/GAME', prefix])
        result = games.verify_copied(host, image, work / 'run.qcow2', work, spec, self.root)
        self.assertIn('COMMIT.DAT', result['added'])
        self.assertTrue(result['sealed'])
        backing.write_bytes(before)
        copied[prefix + '/COMMIT.DAT'] = b'wrong setup'
        write_nested(backing, copied, work, directories=['/GAME', prefix])
        with self.assertRaisesRegex(ValueError, "changed \\['COMMIT.DAT'\\]"):
            games.verify_copied(host, image, work / 'run.qcow2', work, spec, self.root)
        self.assertEqual(image.read_bytes(), before)


class CommitTests(unittest.TestCase):
    def test_documented_commit_script_for_all_three_pinned_launchers(self):
        for ident, exe in [('duke3d', 'DUKE3D.EXE'), ('shadowwarrior', 'SW.EXE'), ('terminal', 'TV.EXE')]:
            files = {'COMMIT.EXE': b'driver', exe: b'game'}; before = copy.deepcopy(files)
            expected = ('[Commit]\r\nCOMMTYPE = 3\r\nNUMPLAYERS = 2\r\nPAUSE = 0\r\nVECTOR = ~\r\n'
                        'SOCKETNUMBER = 34889\r\nINITSTRING = "ATZ"\r\nHANGUPSTRING = "' +
                        ('ATH0' if ident == 'terminal' else 'ATH0=0') + '"\r\nPHONENUMBER = ""\r\nLAUNCHNAME = "' + exe +
                        '"\r\nCONNECTTYPE = 0\r\nUSETONE = 1\r\nCOMPORT = 2\r\nIRQNUMBER = ~\r\nUARTADDRESS = ~\r\nPORTSPEED = ' +
                        ('19200' if ident == 'shadowwarrior' else '9600') + '\r\nSHOWSTATS = 0\r\n' +
                        ('' if ident == 'terminal' else 'SETUPFILE = "' + ('SW.CFG' if ident == 'shadowwarrior' else 'DUKE3D.CFG') + '"\r\n')).encode('ascii')
            title = {'id': ident}
            for role in gameplay.ROLES:
                self.assertEqual(games.network_setup(title, role, files), {'COMMIT.DAT': expected})
            self.assertEqual(files, before)
            self.assertEqual(games.network_setup(title, 'single', files), {})
            self.assertEqual(games.network_setup(title, 'host', {**files, 'COMMIT.DAT': b'existing'}), {})
            with self.assertRaisesRegex(ValueError, 'missing from pins'):
                games.network_setup(title, 'host', {'COMMIT.EXE': b'driver'})
        self.assertEqual(games.network_setup({'id': 'doom'}, 'host', {}), {})


if __name__ == '__main__':
    unittest.main()
