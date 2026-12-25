"""Host-only DOS game catalog, media pins and paired-run failure controls.

Every payload/serial/frame below is synthetic. No game, guest, daemon or image
build is executed; real mtools tests use small throwaway FAT volumes only.
"""
import copy
from contextlib import contextmanager
import hashlib
import io
import json
from pathlib import Path
import shutil
import struct
import re
import subprocess
import sys
import tempfile
import threading
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'scripts/test'))
import acceptance
import dos_games as games
import dos_titles
import lan_runner
import resources as res
import run as runner
from evidence import EvidenceError, EvidenceNotRun
from tests.host.test_acceptance import FakeQMP, ppm

SCRATCH = ROOT / 'build/host/games20'
SCRATCH.mkdir(parents=True, exist_ok=True)


def catalog_root(folder):
    """Copy small manifests, never game bytes or existing installed trees."""
    folder = Path(folder)
    for path in (games.CATALOG, games.PINS, games.INSTALL_PLANS, 'tests/dos-titles/extenders.json'):
        dest = folder / path; dest.parent.mkdir(parents=True, exist_ok=True)
        dest.write_bytes((ROOT / path).read_bytes())
    pins = json.loads((ROOT / games.PINS).read_text())['titles']
    for pin in pins:
        source = pin.get('provenance', pin['licence']['source'])
        if not source.startswith('third_party/'):
            candidate = 'third_party/games/' + pin['id'] + '-shareware/UPSTREAM.json'
            if (ROOT / candidate).is_file(): source = candidate
        if source.startswith('third_party/'):
            dest = folder / source; dest.parent.mkdir(parents=True, exist_ok=True)
            dest.write_bytes((ROOT / source).read_bytes())
    # The fixtures exercise a pending candidate: heretic before pin/term review.
    catalog = json.loads((folder / games.CATALOG).read_text())
    for title in catalog['titles']:
        if title['id'] == 'heretic': title['terms_reviewed'] = False
        # The installer fixtures exercise doom as a title not yet calibrated, pinned
        # or given comparison exceptions, whatever the real catalog has promoted.
        if title['id'] == 'doom': title['installed']['files'] = []
    (folder / games.CATALOG).write_text(json.dumps(catalog))
    plans = json.loads((folder / games.INSTALL_PLANS).read_text())
    for plan in plans['titles']:
        if plan['id'] == 'doom':
            for step in plan['steps']:
                step.pop('calibration', None); step['status'] = 'needs-lead-calibration'
            plan['comparison'] = {name: [] for name in plan['comparison']}
    (folder / games.INSTALL_PLANS).write_text(json.dumps(plans, indent=2) + '\n')
    data = json.loads((folder / games.PINS).read_text())
    for pin in data['titles']:
        if pin['id'] == 'heretic':pin.update(status='lead-pins', sha256='lead-pins', size=None)
    (folder / games.PINS).write_text(json.dumps(data, indent=2) + '\n')
    path = folder / 'third_party/games/heretic-shareware/UPSTREAM.json'; upstream = json.loads(path.read_text())
    upstream.update(status='lead-pins', sha256='lead-pins', size=None); path.write_text(json.dumps(upstream))
    return folder


def save_title(root, title):
    path = root / games.CATALOG; data = json.loads(path.read_text())
    data['titles'] = [title if t['id'] == title['id'] else t for t in data['titles']]
    path.write_text(json.dumps(data))


def ready_title(root, ident='heretic', image_sha='a' * 64):
    title, pin = games.title_for(ident, root)
    cache = root / games.CACHE; cache.mkdir(parents=True, exist_ok=True)
    archive = b'Synthetic archive, never a game'; (cache / pin['archive']).write_bytes(archive)
    pin.update(status='pinned', sha256=hashlib.sha256(archive).hexdigest(), size=len(archive))
    data = json.loads((root / games.PINS).read_text())
    data['titles'] = [pin if p['id'] == ident else p for p in data['titles']]
    (root / games.PINS).write_text(json.dumps(data))
    path = root / pin.get('provenance', pin['licence']['source']); upstream = json.loads(path.read_text())
    upstream.update(status='pinned', sha256=pin['sha256'], size=pin['size']); path.write_text(json.dumps(upstream))
    directory = root / title['installed']['directory']; directory.mkdir()
    executable = (b'MZ synthetic fixture DOS/4GW Professional Protected Mode Run-time\x00Copyright synthetic\x00date\x00'
                  + title['coverage_targets']['extender_version'].split()[-1].encode() + b'\x00')
    (directory / title['executable']).write_bytes(executable)
    title['installed']['files'] = [{'path': title['executable'], 'size': len(executable), 'sha256': hashlib.sha256(executable).hexdigest()}]
    title['coverage_targets']['extender_evidence'] = {
        'archive':pin['archive'], 'archive_sha256':pin['sha256'],
        'files':[dict(title['installed']['files'][0], identifiers=[{'offset':0,'text':'MZ'}])]}
    title['terms_reviewed'] = True
    frame = {'region': [0, 0, 4, 4], 'sha256': hashlib.sha256(bytes((10, 20, 30)) * 16).hexdigest()}
    title['calibration'] = {'image_sha256': image_sha, 'profile': 'qemu-t23', 'reviewer': 'synthetic host fixture',
                            'single': frame, 'host': frame, 'join': frame}
    if title['lan'] is not None:
        title['lan'] = {'host_args': '-nodes 2', 'join_args': '-nodes 2', 'host_input': ['ret'], 'join_input': ['ret'], 'host_executable': title['executable'], 'join_executable': title['executable']}
    save_title(root, title)
    return title, pin


class CatalogTests(unittest.TestCase):
    def test_wolf3d_observation_waits_in_quit_dialog_after_live_inputs(self):
        # fx-acc25: the supplied run loses a life; its long observation
        # leaves combat running. Verify the real exploration plan, not a
        # synthetic title with an idle field added only by this test.
        import dos_gameplay
        value = dos_gameplay.load_steps('wolf3d')
        title, _ = games.title_for('wolf3d')
        case = dos_gameplay.recipe(value)
        dos_gameplay.validate_case(case)
        steps = {s.get('name'): s for s in case['steps']}
        actions = steps['play']['actions']
        self.assertIn({'screendump': 'active-gameplay'}, actions)
        capture = actions.index({'screendump': 'active-gameplay'})
        self.assertEqual(actions[:capture], games.input_actions(value['play']) + [
            {'mouse': {'dx': 40, 'dy': -12, 'button': 'left'}, 'pause': 1},
            {'mouse': {'dx': -40, 'dy': 12}, 'pause': 1}])
        # Independently track the application's state while the production
        # plan runs: the audio wait must start inside the confirmation,
        # and the final key must confirm it rather than reopen gameplay.
        dialog, observed = False, False
        for action in actions[capture + 1:] + steps['quit']['actions']:
            for key in action.get('keys', []):
                if key == 'f10':
                    self.assertFalse(dialog)
                    dialog = True
                elif key == 'y':
                    self.assertTrue(dialog and observed)
                    dialog = False
                else:
                    self.fail('unexpected key in Wolf3D observation/exit: ' + key)
            if action.get('sleep') == 30:
                self.assertTrue(dialog, 'combat remains live during audio observation')
                observed = True
        self.assertTrue(observed)
        self.assertFalse(dialog)
        self.assertEqual(steps['quit']['actions'], games.input_actions(['y']))
        original = {s.get('name'): s for s in games.acceptance_case(title)['steps']}
        for name in ('enter-game', 'gameplay', 'digital', 'opl', 'returned', 'cleanup', 'desktop'):
            self.assertEqual(steps[name], original[name])

    def test_safe_observation_captures_live_input_before_menu_and_keeps_exit_checks(self):
        title, _ = games.title_for('doom')
        safe = {**title, 'idle': title['quit'][:2],
                'gameplay_note': 'Observe audio in the quit dialog after movement and attack.'}
        games.validate_gameplay_note(safe)
        case = games.acceptance_case(safe)
        with tempfile.TemporaryDirectory(dir=SCRATCH) as tmp:
            root = catalog_root(tmp)
            save_title(root, safe)
            acceptance.validate_case(case, root)
        steps = {s.get('name'): s for s in case['steps']}
        actions = steps['play']['actions']
        capture = actions.index({'screendump': 'active-gameplay'})
        self.assertEqual(actions[:capture], games.input_actions(title['play']) + [
            {'mouse': {'dx': 40, 'dy': -12, 'button': 'left'}, 'pause': 1},
            {'mouse': {'dx': -40, 'dy': 12}, 'pause': 1}])
        self.assertEqual(actions[capture + 1:], games.input_actions(safe['idle']) + [{'sleep': 30}])
        self.assertEqual(steps['quit']['actions'], games.input_actions(['y']))
        original = {s.get('name'): s for s in games.acceptance_case(title)['steps']}
        for name in ('gameplay', 'digital', 'opl', 'returned', 'cleanup', 'desktop'):
            self.assertEqual(steps[name], original[name])
        # A single-player menu does not pause an IPX game. Full exit remains.
        pair = {s.get('name'): s for s in games.acceptance_case(safe, 'host')['steps']}
        self.assertEqual(pair['play'], {s.get('name'): s for s in games.acceptance_case(title, 'host')['steps']}['play'])
        self.assertEqual(pair['quit']['actions'], games.input_actions(title['quit']))

    def test_safe_observation_validates_inputs_note_and_exit_prefix_in_catalog(self):
        with tempfile.TemporaryDirectory(dir=SCRATCH) as tmp:
            root = catalog_root(tmp)
            title, _ = games.title_for('doom', root)
            title.update(idle=title['quit'][:2], gameplay_note='Hold the quit dialog while the audio window completes.')
            save_title(root, title)
            games.load(root)
            for changes in ({'idle': []}, {'idle': ['made-up']}, {'idle': ['esc']},
                            {'idle': title['quit']}, {'gameplay_note': ''}, {'gameplay_note': 42}):
                with self.subTest(changes=changes):
                    save_title(root, {**title, **changes})
                    with self.assertRaises(ValueError):
                        games.load(root)
            changed = dict(title); del changed['gameplay_note']; save_title(root, changed)
            with self.assertRaisesRegex(ValueError, 'safe idle requires gameplay_note'):
                games.load(root)

    def test_all_dos_and_ipx_returns_check_desktop_after_resource_dismissal(self):
        suite = json.loads((ROOT / 'tests/suites/acc-t23.json').read_text())
        recipes = []
        for case in suite['cases']:
            if case['id'].startswith(('acc-dos-', 'acc-ipx-')):
                recipes.extend(case.get('guests', [case]))
        for case in recipes:
            with self.subTest(case=case['id']):
                acceptance.validate_case(case)
                returns = [s for s in case['steps'] if 'lifecycle stage=cleanup' in str(s.get('wait', ''))]
                desktops = [s for s in case['steps'] if s.get('dismiss_low_resources')]
                self.assertTrue(returns)
                self.assertEqual(len(desktops), len(returns))
                names = [s.get('name') for s in case['steps']]
                for returned, desktop in zip(returns, desktops):
                    anchor = desktop['dismiss_low_resources']
                    self.assertEqual(anchor, returned['name'])
                    if case['id'] == 'acc-dos-games':
                        self.assertEqual(desktop.get('on_fail'), 'continue')
                    self.assertLess(names.index(anchor), names.index(desktop['name']))
                    self.assertLess(names.index(returned['name']), names.index(desktop['name']))
                    self.assertEqual(desktop['screen'], {'geometry': [1024, 768], 'desktop': True})
                    self.assertTrue(desktop.get('required', True))
                    self.assertNotIn('known_failure', desktop)
                    self.assertNotIn('fallback', desktop)

    def test_dos_game_cases_forbid_lost_releases_in_the_input_audit(self):
        """fx-stuckfire r2 (lead decision 1): every DOS game gameplay case fails on
        a refused button release, a dropped key break or a key/button held that the
        device no longer holds, in any input-audit record (checkpoint or end). The
        patterns are checked against the kernel's own record format strings."""
        recipes = []
        for name in ('acc-t23.json', 'dos-vesa.json'):
            for case in json.loads((ROOT / 'tests/suites' / name).read_text())['cases']:
                if case['id'].startswith(('acc-dos-', 'acc-ipx-')) and case['id'] != 'acc-dos-extenders':
                    recipes.extend(case.get('guests', [case]))
        ids = {case['id'] for case in recipes}
        self.assertTrue({'acc-dos-duke3d', 'acc-dos-games', 'acc-dos-duke3d-host', 'acc-dos-duke3d-svga-800x600'} <= ids)
        for case in recipes:
            with self.subTest(case=case['id']):
                for pattern in games.INPUT_AUDIT_FORBID:
                    self.assertIn(pattern, case.get('forbid', []))
        source = (ROOT / 'src/kernel/vm/dosvm_kbd.c').read_text()
        formats = re.findall(r'klog\("(\[dosvm\] input-audit [^"]+)"', source)
        self.assertEqual([re.search(r'part=(\w+)', f).group(1) for f in formats], ['mouse', 'keys', 'keyloss', 'release'])

        def line(part, **values):
            fmt = next(f for f in formats if ' part=%s ' % part in f)
            fields = re.findall(r'(\w+)=(%u(?:/%u)*|%s)', fmt)
            out = fmt
            for key, spec in fields:
                value = values.get(key, {'vm': '3', 'gen': '4294967295', 'at': 'end'}.get(key, '/'.join(['0'] * spec.count('%u'))))
                out = out.replace(key + '=' + spec, key + '=' + value, 1)
            self.assertNotIn('%', out)
            return out

        forbidden = [re.compile(p) for p in games.INPUT_AUDIT_FORBID]
        def hit(text): return any(p.match(text) for p in forbidden)
        for at in ('focus', 'fullscreen', 'end'):
            self.assertFalse(hit(line('mouse', at=at, press='9/1/0', release='9/1/0', merged='4/0/0', forced='1/0/0')))
            self.assertFalse(hit(line('keyloss', at=at, forced='2/0/1', make_dropped='5', deferred='3', relay_ignored='7', queued_end='2')))
            self.assertFalse(hit(line('keys', at=at, make='1/2/3')) or hit(line('release', at=at, shift='2/1/1', late='1')))
            self.assertTrue(hit(line('mouse', at=at, refused='0/1/0')))
            self.assertTrue(hit(line('mouse', at=at, held_end='1')))
            self.assertTrue(hit(line('keyloss', at=at, dropped='0/0/2')))
            self.assertTrue(hit(line('keyloss', at=at, held_end='10')))
        for case in recipes:
            with self.subTest(case=case['id'], check='validate'):
                acceptance.validate_case(case)

    def test_only_complete_promotions_are_runnable_and_inputs_are_preserved(self):
        titles, _ = games.load()
        plans = games.installation_plans()
        # fx-acc28 moved these installers to optical media. Their former
        # D: routes cannot qualify the new E: inputs without lead calibration.
        pending = {'shadowwarrior', 'wacky', 'duke2', 'raptor', 'hocus'}
        self.assertEqual({ident for ident, plan in plans.items()
                          if any(s['status'] != 'calibrated' for s in plan['steps'])}, pending)
        for title in titles:
            plan = plans[title['id']]
            case = games.installation_case(title, plan)
            if title['id'] in pending:
                self.assertTrue(case['pending']['blocking'])
                self.assertNotIn('dos_install', case)
                for phase in plan['steps']:
                    self.assertEqual(phase['status'], 'needs-lead-calibration')
                    self.assertNotIn('calibration', phase)
                continue
            self.assertNotIn('pending', case)
            self.assertEqual(case['dos_install']['steps'], [
                {**{k: s[k] for k in ('name', 'actions', 'settle', 'expectation')}, 'group': p['name']}
                for p in plan['steps'] for s in p['calibration']['steps']])
            for field in ('actions', 'settle', 'expectation'):
                altered = copy.deepcopy(case)
                altered['dos_install']['steps'][0][field] = 'unreviewed expectation' if field == 'expectation' else None
                with self.assertRaises(res.Refusal):
                    acceptance.validate_case(altered)
            partial = copy.deepcopy(plan)
            partial['steps'][-1]['status'] = 'needs-lead-calibration'
            del partial['steps'][-1]['calibration']
            self.assertTrue(games.installation_case(title, partial)['pending']['blocking'])

    def test_timed_waits_in_title_inputs_are_sleeps_and_mouse_stays_before_play(self):
        held = {'pause': games.GAME_PAUSE, 'hold': games.GAME_HOLD}
        with tempfile.TemporaryDirectory(dir=SCRATCH) as tmp:
            root = catalog_root(tmp)
            title = next(t for t in games.load(root)[0] if t['id'] == 'wolf3d')
            self.assertTrue(title['coverage_targets']['mouse'])
            # Key-only inputs build exactly the actions they built before waits existed
            # (an explicit key-only list: the promoted wolf3d route itself has waits).
            steps = {s.get('name'): s for s in games.acceptance_case({**title, 'enter': ['ret', 'up', 'ret']})['steps']}
            self.assertEqual(steps['enter-game']['actions'], [{'keys': ['ret', 'up', 'ret'], **held}])
            title.update(enter=[{'wait': 4}, 'ret', {'wait': 6}, 'up', 'ret'], play=['up', {'wait': 3}, 'ctrl'])
            save_title(root, title)
            title = next(t for t in games.load(root)[0] if t['id'] == 'wolf3d')
            case = games.acceptance_case(title)
            for step in case['steps']:
                for action in step.get('actions', []):
                    acceptance.validate_action(action, 'waits fixture')
            steps = {s.get('name'): s for s in case['steps']}
            self.assertEqual(steps['enter-game']['actions'],
                             [{'sleep': 4}, {'keys': ['ret'], **held}, {'sleep': 6}, {'keys': ['up', 'ret'], **held}])
            play = steps['play']['actions']
            self.assertEqual(play[:3], [{'keys': ['up'], **held}, {'sleep': 3}, {'keys': ['ctrl'], **held}])
            self.assertEqual(play[3:], [
                {'mouse': {'dx': 40, 'dy': -12, 'button': 'left'}, 'pause': 1},
                {'mouse': {'dx': -40, 'dy': 12}, 'pause': 1},
                {'screendump': 'active-gameplay'},
                *games.input_actions(title['idle']), {'sleep': 30}])
            self.assertEqual(steps['quit']['actions'], games.input_actions(['y']))
            title['enter'] = [{'wait': 4}]
            save_title(root, title)
            with self.assertRaisesRegex(ValueError, '1..64 key chords'):
                games.load(root)

    def test_start_phase_runs_between_vm_and_graphics_and_absent_start_changes_nothing(self):
        # Lead 2026-10-30: some games wait for a key in text mode before switching to graphics
        # (Hexen demo's DOS/4GW banner, Keen 4 and Bio Menace's "Ready - Press a Key").
        held = {'pause': games.GAME_PAUSE, 'hold': games.GAME_HOLD}
        titles, _ = games.load()
        # Only the promoted text-mode-prompt titles carry a start phase (Hexen and Bio Menace,
        # promoted on 343a6682); every other title's case has no start-game step.
        self.assertLessEqual({t['id'] for t in titles if 'start' in t}, {'hexen', 'keen4', 'biomenace'})
        # The whole suite regenerates to the committed file.
        with tempfile.TemporaryDirectory(dir=SCRATCH) as tmp:
            suite = Path(tmp) / 'acc-t23.json'; suite.write_bytes((ROOT / 'tests/suites/acc-t23.json').read_bytes())
            games.write_cases(suite, titles)
            self.assertEqual(suite.read_bytes(), (ROOT / 'tests/suites/acc-t23.json').read_bytes())
        for title in titles:
            for role in ('single', 'host', 'join'):
                names = [st.get('name') for st in games.acceptance_case(title, role)['steps']]
                self.assertEqual('start-game' in names, 'start' in title)
        title = next(t for t in titles if t['id'] == 'wolf3d')
        self.assertNotIn('start', title)
        started = {**title, 'start': [{'wait': 8}, 'ret', {'wait': 2}]}
        for role in ('single', 'host', 'join'):
            case = games.acceptance_case(started, role)
            names = [st.get('name') for st in case['steps']]
            at = names.index('start-game')
            self.assertEqual(names[at - 1:at + 2], ['vm', 'start-game', 'graphics'])
            self.assertEqual(case['steps'][at], {'name': 'start-game', 'check': 'gameplay',
                                                 'actions': [{'sleep': 8}, {'keys': ['ret'], **held}, {'sleep': 2}]})
            plain = games.acceptance_case(title, role)
            self.assertEqual([st for st in case['steps'] if st.get('name') != 'start-game'], plain['steps'])
            for st in case['steps']:
                for action in st.get('actions', []):
                    acceptance.validate_action(action, 'start fixture')
        with tempfile.TemporaryDirectory(dir=SCRATCH) as tmp:
            root = catalog_root(tmp)
            for bad in ([], [{'wait': 5}], ['no-such-key'], ['ret'] * 65):
                broken = {**title, 'start': bad}
                save_title(root, broken)
                with self.subTest(start=bad), self.assertRaises(ValueError):
                    games.load(root)
            save_title(root, started)
            self.assertEqual(next(t for t in games.load(root)[0] if t['id'] == 'wolf3d')['start'], started['start'])

    def test_cd_audio_music_needs_a_note_and_keeps_the_effects_check(self):
        # Lead 2026-10-30: Quake's music is red-book CD audio and the shareware edition carries no
        # tracks; the catalog says so in music_note, no music check applies, the SB digital stays.
        titles, _ = games.load()
        quake = next(t for t in titles if t['id'] == 'quake')
        self.assertEqual((quake['audio'], quake['music']), ('digital', 'cd-audio'))
        self.assertIn('CD', quake['music_note'])
        names = [st.get('name') for st in games.acceptance_case(quake, 'single')['steps']]
        self.assertIn('digital', names)
        self.assertFalse({'opl', 'midi', 'menu-digital', 'menu-music-1'} & set(names))
        self.assertEqual([t['id'] for t in titles if 'music_note' in t], ['quake'])
        with tempfile.TemporaryDirectory(dir=SCRATCH) as tmp:
            root = catalog_root(tmp)
            for broken in ({k: v for k, v in quake.items() if k != 'music_note'},
                           {**quake, 'music': 'digital'},
                           {**quake, 'music_note': 'short'}):
                save_title(root, broken)
                with self.subTest(broken=sorted(broken)), self.assertRaises(ValueError):
                    games.load(root)

    def test_begin_phase_proves_menu_music_before_entering_the_game(self):
        # Lead 2026-10-30: a title whose music is mixed into the digital stream (Terminal Velocity)
        # must play it at the main menu, continuously, before any action; `begin` then enters the game.
        held = {'pause': games.GAME_PAUSE, 'hold': games.GAME_HOLD}
        titles, _ = games.load()
        # Only Terminal Velocity carries a begin phase (promoted on ee36794b); no other case
        # has the menu-music steps.
        self.assertEqual([t['id'] for t in titles if 'begin' in t], ['terminal'])
        for title in titles:
            if 'begin' in title:
                continue
            self.assertFalse([st for st in games.acceptance_case(title)['steps']
                              if st.get('name') in ('menu-digital', 'menu-music-1', 'menu-music-2', 'begin-game')])
        title = next(t for t in titles if t['id'] == 'terminal')
        self.assertEqual((title['audio'], title['music']), ('digital', 'digital'))
        begun = {**title, 'begin': ['ret', {'wait': 4}, 'ret']}
        case = games.acceptance_case(begun)
        names = [st.get('name') for st in case['steps']]
        at = names.index('enter-game')
        self.assertEqual(names[at:at + 6], ['enter-game', 'menu-digital', 'menu-music-1', 'menu-music-2', 'begin-game', 'digital'])
        steps = {st.get('name'): st for st in case['steps']}
        self.assertEqual(steps['begin-game']['actions'], [{'keys': ['ret'], **held}, {'sleep': 4}, {'keys': ['ret'], **held}])
        self.assertEqual(steps['menu-digital']['since'], 'boot')
        music = re.compile(steps['menu-music-1']['wait'].replace('<<game_vm>>', '1'))
        ok = '[vm-audio] vm=1 cadence blocks=40 late_acks=0 merged=0 ack_max_ms=5 irq_latency_max_us=5002 underruns=0'
        self.assertTrue(music.match(ok))
        for blocks in ('0', '8', '19'):
            self.assertFalse(music.match(ok.replace('blocks=40', 'blocks=' + blocks)))
        self.assertTrue(music.match(ok.replace('blocks=40', 'blocks=215')))
        self.assertFalse(music.match(ok.replace('vm=1', 'vm=2')))
        self.assertEqual(steps['menu-music-1']['wait'], steps['menu-music-2']['wait'])
        self.assertNotIn('since', steps['menu-music-1'])   # windows after the menu was reached, not since boot
        for role in ('host', 'join'):
            self.assertNotIn('begin-game', [st.get('name') for st in games.acceptance_case(begun, role)['steps']])
        for st in case['steps']:
            for action in st.get('actions', []):
                acceptance.validate_action(action, 'begin fixture')
        with tempfile.TemporaryDirectory(dir=SCRATCH) as tmp:
            root = catalog_root(tmp)
            for bad in ([], [{'wait': 3}], ['nope']):
                save_title(root, {**title, 'begin': bad})
                with self.subTest(begin=bad), self.assertRaises(ValueError):
                    games.load(root)

    def test_ownership_batch_uses_actual_root_and_exact_files(self):
        title = {'target': 'CUSTOM'}
        for target in ('C:\\', r'C:\ODD', r'C:\TOOLS\SHARED'):
            batch = games.ownership_batch(title, target, ['RUN.EXE', 'DATA/LEVEL.DAT']).decode('ascii')
            self.assertIn('ECHO ' + target + '>>C:\\CIUKOWN\\CUSTOM.TMP', batch)
            self.assertIn('REN C:\\CIUKOWN\\CUSTOM.TMP CUSTOM.OWN', batch)
            self.assertIn('O\t' + target.rstrip('\\') + r'\RUN.EXE', batch)
            self.assertNotIn('DELTREE', batch)
        for target in (r'C:\..\OTHER', r'D:\OTHER', r'C:\SYSTEM', r'C:\BAD&PATH'):
            with self.assertRaises(ValueError):
                games.ownership_batch(title, target, ['RUN.EXE'])

    def test_ownership_echo_does_not_inherit_installer_errorlevel(self):
        # Execute the generated command subset with FreeCOM's documented
        # ECHO/IF/GOTO status preservation and REN's independent return code.
        lines = games.ownership_lines({'target': 'CUSTOM'}, r'C:\ODD', ['RUN.EXE'])
        labels = {line[1:]: i for i, line in enumerate(lines) if line.startswith(':')}
        for initial in (0, 1, 23):
            for blocked in ('', 'write', 'rename', 'stale'):
                with self.subTest(initial=initial, blocked=blocked):
                    files = {r'C:\ODD\RUN.EXE': b'program', r'C:\CIUKOWN\NUL': b''}
                    if blocked == 'stale': files[r'C:\CIUKOWN\CUSTOM.TMP'] = b'stale'
                    errorlevel, pc, output = initial, 0, []
                    while pc < len(lines):
                        command = lines[pc]; pc += 1
                        if command.startswith(':'):
                            continue
                        if command.startswith('IF ERRORLEVEL '):
                            _, _, level, _, label = command.split()
                            if errorlevel >= int(level): pc = labels[label]
                        elif command.startswith(('IF EXIST ', 'IF NOT EXIST ')):
                            negate = command.startswith('IF NOT EXIST ')
                            rest = command[len('IF NOT EXIST ' if negate else 'IF EXIST '):]
                            name, action = rest.split(' ', 1)
                            if (name in files) != negate:
                                if action.startswith('GOTO '): pc = labels[action[5:]]
                                elif action.startswith('DEL '):
                                    if blocked != 'stale': files.pop(action[4:], None)
                                else: self.fail(action)
                        elif command.startswith('ECHO '):
                            if '>' not in command:
                                output.append(command[5:]); continue
                            payload, name = command[5:].split('>', 1)
                            append = name.startswith('>'); name = name.lstrip('>')
                            if blocked != 'write':
                                files[name] = (files.get(name, b'') if append else b'') + payload.encode('ascii') + b'\r\n'
                        elif command.startswith('REN '):
                            _, source, name = command.split()
                            errorlevel = int(blocked == 'rename' or source not in files)
                            if not errorlevel:
                                files[source.rsplit('\\', 1)[0] + '\\' + name] = files.pop(source)
                        elif command.startswith('GOTO '):
                            pc = labels[command[5:]]
                        else:
                            self.fail(command)
                    published = r'C:\CIUKOWN\CUSTOM.OWN'
                    if blocked:
                        self.assertNotIn(published, files)
                        self.assertEqual(output, ['CiukiOS ownership registration failed'])
                    else:
                        self.assertEqual(files[published], b'CIUKDOS1\r\nC:\\ODD\r\nO\tC:\\ODD\\RUN.EXE\r\n')
                        self.assertEqual(output, ['CiukiOS ownership registered'])

    def test_every_catalog_title_stages_its_ownership_record(self):
        """fx-calimg17: every staged batch that embeds an ownership record (G20RUN.BAT
        for each role, OWNREG.BAT at the install plan's target) is generable for every
        catalog title, once with echo off, exactly once per pinned file, before the game."""
        titles, _ = games.load()
        plans = games.installation_plans()
        self.assertEqual(len(titles), 20)
        for title in titles:
            pinned = [row['path'] for row in title['installed']['files']]
            if title['lan'] is not None:
                title = dict(title, lan={'host_args': '-nodes 2', 'join_args': '-nodes 2', 'host_input': ['ret'], 'join_input': ['ret'],
                                         'host_executable': title['executable'], 'join_executable': title['executable']})
            for role in ('single',) + (('host', 'join') if title['lan'] is not None else ()):
                with self.subTest(title=title['id'], role=role):
                    files = set(pinned) | set(games.network_setup(title, role, set(pinned)))
                    lines = games.batch(title, role, files).decode('ascii').split('\r\n')
                    target = 'C:\\GAME\\' + title['target']
                    record = 'C:\\CIUKOWN\\' + title['target'] + '.TMP'
                    owned = sorted(line for line in lines if line.startswith('ECHO O\t'))
                    self.assertEqual(owned, sorted('ECHO O\t' + target + '\\' + name.replace('/', '\\') + '>>' + record for name in files))
                    self.assertEqual(lines.count('@ECHO OFF'), 1)
                    self.assertLess(lines.index('REN ' + record + ' ' + title['target'] + '.OWN'), lines.index('CD \\GAME\\' + title['target']))
                    self.assertLess(max(i for i, line in enumerate(lines) if line.startswith('COPY /B ')), lines.index(':OWNEND') - len(owned))
            with self.subTest(title=title['id'], media='OWNREG.BAT'):
                plan = plans[title['id']]
                text = games.ownership_batch(title, plan['target'], pinned).decode('ascii')
                self.assertEqual(text.count('\tC:\\'), len(pinned))
                self.assertIn('ECHO ' + plan['target'] + '>>C:\\CIUKOWN\\' + title['target'] + '.TMP', text)

    def test_installer_pin_policy_never_exempts_missing_files_or_game_binary(self):
        title = {'installed': {'files': [{'path': n, 'size': 1, 'sha256': 'a' * 64} for n in ('GAME.EXE', 'GAME.CFG', 'SETUP.LOG')]}}
        plan = {'comparison': {'config': ['GAME.CFG'], 'installer_only': ['SETUP.LOG', 'NEW.LOG'], 'reference_only': []}}
        actual = copy.deepcopy(title['installed']['files'])
        actual[1]['sha256'] = 'b' * 64
        actual.append({'path': 'NEW.LOG', 'size': 1, 'sha256': 'a' * 64})
        self.assertEqual(games.compare_pinned(title, plan, actual)['status'], 'PASS')
        for name in ('GAME.EXE', 'GAME.CFG', 'SETUP.LOG'):
            with self.subTest(missing=name):
                self.assertEqual(games.compare_pinned(title, plan, [r for r in actual if r['path'] != name])['errors']['missing'], [name])
        actual[0]['sha256'] = 'b' * 64
        self.assertEqual(games.compare_pinned(title, plan, actual)['errors']['changed'], ['GAME.EXE'])

    def test_twenty_original_editions_coverage_and_static_case_wiring(self):
        titles, pins = games.load()
        tracked = dos_titles.load(ROOT / 'tests/dos-titles/tracked.json', True)['titles']
        self.assertEqual({t['id'] for t in tracked}, {t['id'] for t in titles})
        self.assertEqual(len(titles), 20)
        self.assertEqual({p['status'] for p in pins['titles']} - {'pinned', 'lead-pins'}, set())
        for pin in pins['titles'][6:]:
            self.assertEqual(pin['licence']['class'], 'test-media')
            # The lead pins each candidate with dos_games.py fetch --lead-pin.
            if pin['status'] == 'lead-pins':self.assertEqual(pin['sha256'], 'lead-pins')
            else:self.assertRegex(pin['sha256'], '^[0-9a-f]{64}$'); self.assertGreater(pin['size'], 0)
            self.assertNotIn('package', pin)  # canonical bundling path cannot ingest candidates
        self.assertTrue(all(1990 <= t['year'] <= 1998 for t in tracked))
        self.assertGreaterEqual(sum(t['lan'] is not None for t in titles), 6)
        self.assertTrue({'mode13h', 'modex', 'vesa'} <= {v for t in titles for v in t['coverage_targets']['video']})
        self.assertTrue({'general-midi', 'opl', 'digital'} <= {t['music'] for t in titles})
        suite = json.loads((ROOT / 'tests/suites/acc-t23.json').read_text())
        actual = [c for c in suite['cases'] if 'dos_game' in c or 'guests' in c or c['id'].startswith('acc-install-') or c.get('dos_extenders')]
        self.assertEqual(actual, games.acceptance_cases(titles))
        for case in actual:
            self.assertEqual(runner.case_kind(case), 'acceptance')
        listed = subprocess.run(['bash', 'scripts/test/acceptance.sh', '--list'], cwd=ROOT, capture_output=True, text=True, check=True)
        self.assertEqual({line.split()[0] for line in listed.stdout.splitlines() if not line.endswith(' cases valid') and line.split()[1:2]!=['operator']}, {c['id'] for c in suite['cases']})

    def test_downgraded_predicates_and_malformed_pairs_are_refused(self):
        title = games.load()[0][0]
        for change in ('sound', 'fullscreen', 'cleanup', 'gameplay', 'exit'):
            case = games.acceptance_case(title)
            case['steps'] = [s for s in case['steps'] if s.get('check') != change]
            with self.subTest(change=change), self.assertRaises(res.Refusal):
                acceptance.validate_case(case)
        pair = next(c for c in games.acceptance_cases([title]) if 'guests' in c)
        for count in (0, 1, 3, 4):
            bad = copy.deepcopy(pair); bad['guests'] = [bad['guests'][0]] * count
            with self.assertRaises(res.Refusal): acceptance.validate_case(bad)
        bad = copy.deepcopy(pair); bad['guests'][1] = bad['guests'][0]
        with self.assertRaises(res.Refusal): acceptance.validate_case(bad)

    def test_manifest_corruption_upstream_mismatch_and_paths(self):
        with tempfile.TemporaryDirectory(dir=SCRATCH) as tmp:
            root = catalog_root(tmp); title, pin = games.title_for('heretic', root)
            title['installed']['files'] = [{'path': '../ESCAPE.EXE', 'sha256': 'a' * 64, 'size': 1}]
            save_title(root, title)
            with self.assertRaises(ValueError): games.load(root)
            root = catalog_root(tmp)
            path = root / pin.get('provenance', pin['licence']['source']); upstream = json.loads(path.read_text()); upstream['sha256'] = 'f' * 64
            path.write_text(json.dumps(upstream))
            with self.assertRaises(ValueError): games.load(root)

    def test_member_citations_preserve_demo_provenance_checks(self):
        for ident in ('heretic', 'hexen', 'descent2'):
            with self.subTest(ident=ident), tempfile.TemporaryDirectory(dir=SCRATCH) as tmp:
                root = catalog_root(tmp)
                _, pin = games.title_for(ident, root)
                self.assertTrue(pin['licence']['source'].startswith(pin['archive'] + '!'))
                path = root / pin['provenance']
                upstream = json.loads(path.read_text())
                upstream['licence']['sha256'] = '0' * 64
                path.write_text(json.dumps(upstream))
                with self.assertRaisesRegex(ValueError, 'upstream licence mismatch'):
                    games.load(root)

    def test_existing_archive_name_is_checked_against_installed_provenance(self):
        with tempfile.TemporaryDirectory(dir=SCRATCH) as tmp:
            root = catalog_root(tmp)
            path = root / games.PINS; pins = json.loads(path.read_text())
            pin = next(p for p in pins['titles'] if p['id'] == 'duke3d')
            self.assertEqual(pin['archive'], '3dduke13.zip')
            pin['archive'] = 'wrong.zip'
            pin['url'] = pin['url'].rsplit('/', 1)[0] + '/wrong.zip'
            path.write_text(json.dumps(pins))
            with self.assertRaisesRegex(ValueError, 'installed package pin mismatch'): games.load(root)

    def test_pending_archive_terms_tree_and_calibration_do_not_pass(self):
        with tempfile.TemporaryDirectory(dir=SCRATCH) as tmp:
            root = catalog_root(tmp)
            spec = {'title': 'heretic', 'role': 'single'}
            with self.assertRaisesRegex(EvidenceNotRun, 'archive_pin_pending'): games.precheck(spec, root)
            title, pin = ready_title(root)
            self.assertEqual(games.precheck(spec, root, 'a' * 64)[0]['id'], 'heretic')
            # 2026-11-08: a reviewed calibration is not bound to the image (the gameplay frame is checked live).
            self.assertEqual(games.precheck(spec, root, 'b' * 64)[0]['id'], 'heretic')
            for field, value, message in [('terms_reviewed', False, 'terms_review'), ('installed', {**title['installed'], 'files': []}, 'tree_pending'), ('calibration', None, 'calibration_pending')]:
                bad = copy.deepcopy(title); bad[field] = value; save_title(root, bad)
                with self.assertRaisesRegex(EvidenceNotRun, message): games.precheck(spec, root)
                save_title(root, title)
            source = root / title['installed']['directory'] / title['executable']; source.write_bytes(b'changed')
            with self.assertRaisesRegex(ValueError, 'installed pin mismatch'): games.precheck(spec, root)

    def test_symlinked_payload_and_oversized_installed_tree_refused(self):
        with tempfile.TemporaryDirectory(dir=SCRATCH) as tmp:
            root = catalog_root(tmp); title, pin = ready_title(root)
            source = root / title['installed']['directory'] / title['executable']
            source.unlink(); source.symlink_to(ROOT / 'AGENTS.md')
            with self.assertRaisesRegex(ValueError, 'escape'): games.payload(title, pin, root)
            files = [{'path': 'BIG.EXE', 'size': games.MAX_BYTES + 1, 'sha256': 'a' * 64}]
            with self.assertRaises(ValueError): games.validate_files(files)

    def test_explicit_fetch_pinning_and_bad_download_never_replaces_cache(self):
        with tempfile.TemporaryDirectory(dir=SCRATCH) as tmp:
            root = catalog_root(tmp); title, pin = games.title_for('heretic', root)
            with patch.object(games.urllib.request, 'urlopen', return_value=io.BytesIO(b'archive')) as opened:
                with self.assertRaises(EvidenceNotRun): games.fetch(title, pin, root)
                opened.assert_not_called()
                result = games.fetch(title, pin, root, lead_pin=True)
                request = opened.call_args.args[0]
                self.assertEqual((request.full_url, request.get_header('User-agent')), (pin['url'], 'CiukiOS-dos-games/1'))
            self.assertEqual(result['sha256'], hashlib.sha256(b'archive').hexdigest())
            title, pin = games.title_for('heretic', root)
            with patch.object(games.urllib.request, 'urlopen', return_value=io.BytesIO(b'bad')):
                with self.assertRaisesRegex(ValueError, 'pin mismatch'): games.fetch(title, pin, root)
            cache = root / games.CACHE
            self.assertEqual((cache / pin['archive']).read_bytes(), b'archive')
            self.assertFalse(list(cache.glob('*.download')))
            self.assertFalse(title['terms_reviewed'])

    def test_shortcut_uses_real_codec_and_network_option(self):
        from win32_inventory import link_target
        title = games.load()[0][0]
        # Independent decoder from the installer inventory reads CIUKLNK3.
        self.assertEqual(link_target(games.shortcut(title, 'single')), '/Programs/dosbox')
        self.assertNotIn(b'--network', games.shortcut(title, 'single'))
        self.assertIn(b'--network=ipx', games.shortcut(title, 'join'))
        self.assertIn(b'G20RUN.BAT', games.shortcut(title, 'single'))
        self.assertNotIn(b'IPX', games.batch(title, 'single'))


class FrameTests(unittest.TestCase):
    def test_promoted_raptor_waits_for_registration_before_typing(self):
        import dos_gameplay
        value = dos_gameplay.load_steps('raptor')
        with tempfile.TemporaryDirectory(dir=SCRATCH) as tmp:
            session = acceptance.Session(dos_gameplay.recipe(value), '12345678', Path(tmp))
            session.launched = 0
            session.ctx = {'queue': session._expand(games.input_actions(value['enter']))}
            qmp = FakeQMP()
            now = 0
            with patch.object(session, '_pace_hash', return_value='loading'), patch.object(acceptance.time, 'sleep'):
                # The former recipe typed the pilot name after its fixed wait,
                # even if the game had not yet displayed the registration form.
                while now < 100:
                    now += max(.5, session._perform(session.ctx['queue'].pop(0), qmp, now))
                self.assertNotIn('a', qmp.pressed())
                barrier = session.ctx['queue'][0]['wait_screen']
            self.assertEqual(barrier['region'], [312, 264, 56, 18])
            # Both independent labels must settle before the first name key.
            for region in ([312, 264, 56, 18], [312, 286, 80, 18]):
                barrier = session.ctx['queue'][0]['wait_screen']
                self.assertEqual(barrier['region'], region)
                with patch.object(session, '_pace_hash', return_value=barrier['sha256']), patch.object(acceptance.time, 'sleep'):
                    for _ in range(3):
                        now += max(.5, session._perform(session.ctx['queue'].pop(0), qmp, now))
                self.assertNotIn('a', qmp.pressed())
            with patch.object(acceptance.time, 'sleep'):
                session._perform(session.ctx['queue'].pop(0), qmp, now)
            self.assertEqual(qmp.pressed()[-1], 'a')
            # The accepted registration route remains promoted; the changed
            # atomic checkpoint draft requires a fresh review.
            self.assertTrue(games.title_for('raptor')[0]['calibration'])
            self.assertFalse(value['verified'])

    def test_checkpoint_retains_the_matching_frame_instead_of_recapturing_live_animation(self):
        wanted = ppm((10, 20, 30), 256, 300)
        later = ppm((40, 50, 60), 256, 300)
        with tempfile.TemporaryDirectory(dir=SCRATCH) as tmp:
            root = Path(tmp)
            reference = root / 'reference.ppm'; reference.write_bytes(wanted)
            spec = {'region': [10, 10, 200, 200],
                    'sha256': acceptance.screen_hash(runner.read_ppm, reference, [10, 10, 200, 200]),
                    'timeout': 10, 'stable': 0, 'checkpoint': True}
            title = games.load()[0][0]
            session = acceptance.Session(games.acceptance_case(title), '12345678', root, read_ppm=runner.read_ppm)
            session.launched = 0; session.ctx = {'queue': []}
            qmp = FakeQMP([wanted, later])
            item = session._expand([{'wait_screen': spec}])[0]
            self.assertEqual(session._perform(item, qmp, 0), 0)
            self.assertFalse((root / acceptance.PACE_FILE).exists())
            checkpoint = session.gameplay_checkpoint
            self.assertEqual(checkpoint.read_bytes(), wanted)
            step = {'name': 'gameplay', 'screen': {'desktop': False, 'region': spec['region'], 'sha256': spec['sha256']}}
            session._check_screen(step, qmp)
            self.assertEqual(qmp.shots, 1)  # a second snapshot would fail
            self.assertEqual((root / session.state[0]['screen_file']).read_bytes(), wanted)
            self.assertFalse(checkpoint.exists())
            self.assertIsNone(session.gameplay_checkpoint)
            # The retained pixels still face the exact reviewed hash.
            session._perform(session._expand([{'wait_screen': spec}])[0], FakeQMP([wanted]), 1)
            step['screen']['sha256'] = '0' * 64
            with self.assertRaisesRegex(acceptance.StepFailure, 'does not match'):
                session._check_screen(step, qmp)

    def test_checkpoint_wait_keeps_stability_deadline_and_geometry_checks(self):
        with tempfile.TemporaryDirectory(dir=SCRATCH) as tmp:
            root = Path(tmp); wanted = ppm((10, 20, 30), 256, 300)
            reference = root / 'reference.ppm'; reference.write_bytes(wanted)
            region = [10, 10, 200, 200]
            spec = {'region': region, 'sha256': acceptance.screen_hash(runner.read_ppm, reference, region),
                    'timeout': 3, 'checkpoint': True}
            session = acceptance.Session(games.acceptance_case(games.load()[0][0]), '12345678', root, read_ppm=runner.read_ppm)
            session.launched = 0; session.ctx = {'queue': []}
            qmp = FakeQMP([wanted, ppm((0, 0, 0)), wanted, wanted, wanted])
            item = session._expand([{'wait_screen': spec}])[0]
            for now in (0, .5, 1, 1.5):
                session._perform(item, qmp, now)
                self.assertIs(session.ctx['queue'].pop(0), item)
                self.assertIsNone(session.gameplay_checkpoint)
                self.assertFalse((root / acceptance.PACE_FILE).exists())
            self.assertEqual(session._perform(item, qmp, 2), 0)
            self.assertEqual(session.gameplay_checkpoint.read_bytes(), wanted)
            # A too-small or unreadable display never matches a cropped hash.
            session.gameplay_checkpoint.unlink(); session.gameplay_checkpoint = None
            for frame in (ppm((10, 20, 30), 20, 20), b'not PPM'):
                item = session._expand([{'wait_screen': spec}])[0]
                session._perform(item, FakeQMP([frame]), 10)
                self.assertIs(session.ctx['queue'].pop(0), item)
                self.assertIsNone(session.gameplay_checkpoint)
                with self.assertRaisesRegex(acceptance.StepFailure, 'timed out'):
                    session._perform(item, FakeQMP([wanted]), 13)
                self.assertFalse((root / acceptance.PACE_FILE).exists())
            for change in ({'stable': True}, {'stable': -1}, {'stable': 3}, {'stable': float('nan')},
                           {'checkpoint': False}, {'checkpoint': 1}):
                with self.assertRaises(res.Refusal):
                    acceptance.validate_screen_wait({**spec, **change}, 'checkpoint')

    def test_checkpoint_marker_is_final_unique_and_bound_to_the_reviewed_rectangle(self):
        import dos_gameplay
        for identity in ('raptor', 'hocus'):
            value = dos_gameplay.load_steps(identity)
            marker = games.checkpoint_input(value)
            self.assertEqual(marker['region'], value['region'])
            for phase in ('enter', 'play', 'quit'):
                broken = copy.deepcopy(value)
                broken[phase].append(copy.deepcopy(value['enter'][-1]))
                with self.assertRaisesRegex(ValueError, 'exactly once'):
                    dos_gameplay.validate_steps(broken, games.title_for(identity)[0])
            broken = copy.deepcopy(value); broken['region'][2] -= 1
            with self.assertRaisesRegex(ValueError, 'complete gameplay region'):
                dos_gameplay.validate_steps(broken, games.title_for(identity)[0])
        hocus = dos_gameplay.load_steps('hocus')
        old = games.title_for('hocus')[0]['calibration']['single']
        self.assertEqual({k: games.checkpoint_input(hocus)[k] for k in ('region', 'sha256')}, old)
        with tempfile.TemporaryDirectory(dir=SCRATCH) as tmp:
            root = catalog_root(tmp); title, _ = ready_title(root)
            marker = {**title['calibration']['single'], 'timeout': 10, 'checkpoint': True}
            title['enter'].append({'wait_screen': marker})
            save_title(root, title); games.load(root)
            marker['sha256'] = '0' * 64
            save_title(root, title)
            with self.assertRaisesRegex(ValueError, 'reviewed gameplay checkpoint'):
                games.load(root)

    def test_review_png_contains_the_measured_pixels_and_valid_png_chunks(self):
        import dos_gameplay
        import zlib
        pixels = bytes((0, 1, 2, 250, 251, 252, 3, 4, 5, 253, 254, 255))
        png = dos_gameplay.checkpoint_png(2, 2, pixels)
        self.assertEqual(png[:8], b'\x89PNG\r\n\x1a\n')
        chunks = {}; offset = 8
        while offset < len(png):
            size = struct.unpack_from('>I', png, offset)[0]
            kind = png[offset + 4:offset + 8]; data = png[offset + 8:offset + 8 + size]
            self.assertEqual(struct.unpack_from('>I', png, offset + 8 + size)[0], zlib.crc32(kind + data))
            chunks[kind] = data; offset += 12 + size
        self.assertEqual(list(chunks), [b'IHDR', b'IDAT', b'IEND'])
        self.assertEqual(struct.unpack('>IIBBBBB', chunks[b'IHDR']), (2, 2, 8, 2, 0, 0, 0))
        self.assertEqual(zlib.decompress(chunks[b'IDAT']), b'\0' + pixels[:6] + b'\0' + pixels[6:])
        self.assertEqual(chunks[b'IEND'], b'')
        with self.assertRaisesRegex(ValueError, 'RGB dimensions'):
            dos_gameplay.checkpoint_png(2, 3, pixels)

    def test_terminal_candidate_waits_for_each_promo_before_acknowledging_it(self):
        import dos_gameplay
        value = dos_gameplay.load_steps('terminal')
        suffix = value['quit'][-4:]
        self.assertEqual(suffix[1::2], ['ret', 'ret'])
        with tempfile.TemporaryDirectory(dir=SCRATCH) as tmp:
            session = acceptance.Session(dos_gameplay.recipe(value), '12345678', Path(tmp))
            session.launched = 0; session.ctx = {'queue': session._expand(games.input_actions(suffix))}
            qmp = FakeQMP(); now = 0
            with patch.object(acceptance.time, 'sleep'):
                for action in suffix[::2]:
                    barrier = session.ctx['queue'].pop(0)
                    before = list(qmp.pressed())
                    with patch.object(session, '_pace_hash', return_value='loading'):
                        session._perform(barrier, qmp, now)
                    self.assertEqual(qmp.pressed(), before)
                    self.assertIs(session.ctx['queue'].pop(0), barrier)
                    with patch.object(session, '_pace_hash', return_value=action['wait_screen']['sha256']):
                        session._perform(barrier, qmp, now + 1)
                        self.assertIs(session.ctx['queue'].pop(0), barrier)
                        session._perform(barrier, qmp, now + 2)
                    session._perform(session.ctx['queue'].pop(0), qmp, now + 2)
                    self.assertEqual(qmp.pressed(), before + ['ret'])
                    now += 4
            self.assertEqual(session.ctx['queue'], [])

    def test_screen_barrier_holds_following_keys_through_slow_fades_and_fails_closed(self):
        spec = {'region': [10, 10, 20, 20], 'sha256': 'a' * 64, 'timeout': 10}
        action = {'wait_screen': spec}
        acceptance.validate_action(action, 'visual barrier')
        games.validate_inputs(['esc', action, 'up'])
        self.assertEqual(games.input_actions(['esc', action, 'up'])[1], action)
        with tempfile.TemporaryDirectory(dir=SCRATCH) as tmp:
            session = acceptance.Session(games.acceptance_case(games.load()[0][0]), '12345678', Path(tmp))
            session.launched = 0
            item, key = session._expand([action, {'keys': ['up']}])
            session.ctx = {'queue': [key]}
            # Preview, unreadable frame, partial fade, briefly matching frame,
            # another fade, then the expected region held for a full second.
            with patch.object(session, '_pace_hash', side_effect=['b' * 64, None, 'c' * 64,
                                                                 'a' * 64, 'b' * 64,
                                                                 'a' * 64, 'a' * 64, 'a' * 64]):
                for now in (0, 1, 3, 4, 5, 6, 6.5):
                    session._perform(item, None, now)
                    self.assertIs(session.ctx['queue'].pop(0), item)
                    self.assertEqual(session.ctx['queue'], [key])
                self.assertEqual(session._perform(item, None, 7), 0)
            self.assertEqual(session.ctx['queue'], [key])
            self.assertEqual(session.state[0]['stimuli'][-1]['result'], 'matched')
            # A new barrier has its own deadline; timeouts never send more keys.
            item = session._expand([action])[0]
            with patch.object(session, '_pace_hash', return_value=None):
                session._perform(item, None, 20)
                self.assertIs(session.ctx['queue'].pop(0), item)
                with self.assertRaisesRegex(acceptance.StepFailure, 'wait_screen timed out'):
                    session._perform(item, None, 30)
                self.assertEqual(session.ctx['queue'], [key])
            # A delayed host tick cannot turn a match after the bound into success.
            item['matched_since'] = 28
            with patch.object(session, '_pace_hash', return_value=spec['sha256']):
                with self.assertRaisesRegex(acceptance.StepFailure, 'wait_screen timed out'):
                    session._perform(item, None, 31)
            self.assertEqual(action, {'wait_screen': spec})  # runtime state stays out of recipe identity
        for bad in ({}, {**spec, 'timeout': True}, {**spec, 'timeout': float('nan')},
                    {**spec, 'timeout': 121}, {**spec, 'sha256': 'bad'},
                    {**spec, 'region': [0, 0, 0, 1]}, {**spec, 'extra': 1}):
            with self.subTest(spec=bad), self.assertRaises(res.Refusal):
                games.validate_inputs(['esc', {'wait_screen': bad}])
        with self.assertRaises(res.Refusal):
            acceptance.validate_action({**action, 'keys': ['up']}, 'mixed barrier')
        with self.assertRaisesRegex(ValueError, 'at most 600'):
            games.validate_inputs(['esc', *[{'wait_screen': {**spec, 'timeout': 120}} for _ in range(6)]])
        with self.assertRaises(ValueError):
            games.validate_inputs(['esc', {'wait': 2, 'wait_screen': spec}])

    def test_mouse_actions_use_balanced_real_qmp_events(self):
        action = {'mouse': {'dx': 40, 'dy': -12, 'button': 'left'}, 'hold': 0.01}
        acceptance.validate_action(action, 'mouse fixture')
        with tempfile.TemporaryDirectory(dir=SCRATCH) as tmp:
            session = acceptance.Session(games.acceptance_case(games.load()[0][0]), '12345678', Path(tmp))
            session.launched = 0
            class InputQMP:
                def __init__(self): self.inputs = []
                def input_events(self, events): self.inputs.append(events)
            qmp = InputQMP()
            session._perform(session._expand([action])[0], qmp, 0)
            self.assertEqual(qmp.inputs, [
                [{'type': 'rel', 'data': {'axis': 'x', 'value': 40}}, {'type': 'rel', 'data': {'axis': 'y', 'value': -12}}],
                [{'type': 'btn', 'data': {'button': 'left', 'down': True}}],
                [{'type': 'btn', 'data': {'button': 'left', 'down': False}}]])
        for value in ({'dx': True}, {'dx': 32768}, {'button': 'wheel-up'}, {'absolute': 1}):
            with self.assertRaises(res.Refusal): acceptance.validate_action({'mouse': value}, 'bad mouse')

    def test_calibration_is_applied_and_a_wrong_frame_fails(self):
        with tempfile.TemporaryDirectory(dir=SCRATCH) as tmp:
            root = catalog_root(tmp); title, _ = ready_title(root)
            case = games.acceptance_case(title)
            session = acceptance.Session(case, '12345678', root, root, read_ppm=runner.read_ppm)
            session.precheck()
            step = next(s for s in session.steps if s['name'] == 'gameplay')
            self.assertIn('sha256', step['screen'])
            session.index = session.steps.index(step)
            session._check_screen(step, FakeQMP([ppm((10, 20, 30), 256, 300)]))
            with self.assertRaisesRegex(acceptance.StepFailure, 'does not match'):
                session._check_screen(step, FakeQMP([ppm((1, 2, 3), 256, 300)]))
            step['screen']['region'] = [254, 0, 4, 4]
            with self.assertRaisesRegex(acceptance.StepFailure, 'outside screen'):
                session._check_screen(step, FakeQMP([ppm((10, 20, 30), 256, 300)]))

    def test_sound_pattern_rejects_detection_and_wrong_vm(self):
        title = next(t for t in games.load()[0] if t['id'] == 'keen4')
        pattern = next(s['wait'] for s in games.acceptance_case(title)['steps'] if s.get('name') == 'opl')
        compiled = re.compile(pattern.replace('<<game_vm>>', '2').replace('<<game_gen>>', '9'))
        self.assertTrue(compiled.fullmatch('[vm-audio] vm=2 gen=9 opl_writes=50 key_writes=3'))
        self.assertFalse(compiled.fullmatch('[vm-audio] vm=2 gen=8 opl_writes=50 key_writes=3'))
        self.assertFalse(compiled.fullmatch('[vm-audio] vm=2 gen=9 opl_writes=50 key_writes=0'))
        title = next(t for t in games.load()[0] if t['id'] == 'doom')
        pattern = next(s['wait'] for s in games.acceptance_case(title)['steps'] if s.get('name') == 'digital')
        compiled = re.compile(pattern.replace('<<game_vm>>', '2'))
        # play_dma is the 8237 channel, not the PCM bit depth.
        for channel in (1, 5):
            self.assertTrue(compiled.fullmatch('[vm-audio] vm=2 play_dma=%d hz=11025 units=511' % channel))
        self.assertFalse(compiled.fullmatch('[vm-audio] vm=2 play_dma=8 hz=11025 units=511'))


class PairTests(unittest.TestCase):
    def pair(self):
        return next(c for c in games.acceptance_cases(games.load()[0]) if c['id'] == 'acc-ipx-heretic')

    def test_network_is_one_isolated_bus_with_distinct_identities(self):
        pair = self.pair(); networks = lan_runner.pair_networks()
        self.assertEqual(networks[0]['group'], networks[1]['group'])
        self.assertEqual(networks[0]['port'], networks[1]['port'])
        self.assertNotEqual(networks[0]['mac'], networks[1]['mac'])
        self.assertNotEqual(networks[0]['identity'], networks[1]['identity'])
        for guest, network in zip(pair['guests'], networks):
            lan_runner.validate_network(network)
            args = acceptance.qemu_args({**guest, '_lan': network})
            self.assertTrue(any(a.startswith('socket,id=ciuknet0,mcast=239.255.') for a in args))
            self.assertFalse(any(a.startswith('user,') for a in args))
        for key, value in [('group', '127.0.0.1'), ('port', True), ('identity', '0' * 32), ('mac', '52:54:00:00:00:01,hostfwd=bad')]:
            with self.assertRaises(res.Refusal): lan_runner.validate_network({**networks[0], key: value})

    def run_pair(self, root, boot):
        root = catalog_root(root)
        image = root / 'canonical.raw'; image.write_bytes(b'canonical fixture')
        host = type('Host', (), {'preflight': lambda self, p: 8 * res.GIB})()
        with patch.object(games, 'precheck', return_value=None):
            return lan_runner.run_pair(root, 'fixture', self.pair(), {}, image, 'fake', 'firmware', host, False, 'unused', boot)

    def test_failure_cancels_peer_and_waits_for_both_cleanups(self):
        with tempfile.TemporaryDirectory(dir=SCRATCH) as tmp:
            root = Path(tmp); entered = threading.Event(); cleaned = []
            def boot(*args, cancel_event=None, **kwargs):
                role = args[2]['dos_game']['role']
                if role == 'host':
                    self.assertTrue(entered.wait(5))
                else:
                    entered.set(); self.assertTrue(cancel_event.wait(5))
                cleaned.append(role)
                return {'outcome': 'fail', 'cleanup': {'clean': True}}, root
            result, directory = self.run_pair(root, boot)
            self.assertEqual(result['outcome'], 'fail')
            self.assertEqual(set(cleaned), {'host', 'join'})
            self.assertTrue(result['cleanup']['clean'])
            self.assertEqual(json.loads((directory / 'result.json').read_text())['outcome'], 'fail')

    def test_exception_also_cancels_peer(self):
        with tempfile.TemporaryDirectory(dir=SCRATCH) as tmp:
            root = Path(tmp); entered = threading.Event(); cleaned = []
            def boot(*args, cancel_event=None, **kwargs):
                role = args[2]['dos_game']['role']
                if role == 'host':
                    self.assertTrue(entered.wait(5)); raise OSError('synthetic launch failure')
                entered.set(); self.assertTrue(cancel_event.wait(5)); cleaned.append(role)
                return {'outcome': 'fail', 'cleanup': {'clean': True}}, root
            result, _ = self.run_pair(root, boot)
            self.assertEqual(result['outcome'], 'fail'); self.assertEqual(cleaned, ['join'])
            self.assertIn('synthetic launch failure', result['reason'])
            self.assertFalse(result['cleanup']['clean'])  # thrown child's ownership is not fabricated

    def test_both_serial_logs_must_prove_cross_peer_traffic(self):
        with tempfile.TemporaryDirectory(dir=SCRATCH) as tmp:
            root = Path(tmp)
            def boot(*args, cancel_event=None, **kwargs):
                role = args[2]['dos_game']['role']; folder = root / role; folder.mkdir()
                me, peer = ('020000000001', '020000000002') if role == 'host' else ('020000000002', '020000000001')
                (folder / 'serial.log').write_text('[dos-ipx] vm=1 gen=2 event=tx count=1 src=%s dst=ffffffffffff\n[dos-ipx] vm=1 gen=2 event=rx count=1 bytes=80 src=%s dst=ffffffffffff\n' % (me, peer))
                return {'outcome': 'pass', 'cleanup': {'clean': True}, 'acceptance': {'variables': {'game_vm': '1', 'game_gen': '2'}}}, folder
            result, _ = self.run_pair(root, boot)
            self.assertEqual(result['outcome'], 'pass')
            path = root / 'join/serial.log'; path.write_text(path.read_text().replace('src=020000000001', 'src=020000000002'))
            with self.assertRaises(EvidenceError): lan_runner.cross_peer(result['guests'])

    def test_pending_media_is_not_run_without_starting_any_guest(self):
        with tempfile.TemporaryDirectory(dir=SCRATCH) as tmp:
            root = catalog_root(tmp); image = root / 'image'; image.write_bytes(b'canonical')
            with patch.object(games, 'precheck', side_effect=EvidenceNotRun('lead-pins')), patch.object(runner.Host, 'launch') as launch:
                result, _ = lan_runner.run_pair(root, 'fixture', self.pair(), {}, image, 'unused', 'unused', runner.Host(), False, 'unused', lambda *a: self.fail('guest started'))
            self.assertEqual(result['outcome'], 'not_run'); self.assertTrue(result['cleanup']['clean']); launch.assert_not_called()


@unittest.skipUnless(shutil.which('mkfs.fat') and shutil.which('mcopy') and shutil.which('fsck.fat'), 'mtools/dosfstools required')
class StagingTests(unittest.TestCase):
    def test_nested_extent_follows_fat_and_refuses_fragmentation(self):
        from win32_inventory import FatVolume
        with tempfile.TemporaryDirectory(dir=SCRATCH) as tmp:
            root = Path(tmp); volume = root / 'toy.fat'
            with volume.open('wb') as stream: stream.truncate(16 * 1024**2)
            subprocess.run(['mkfs.fat', '--invariant', '-F', '16', str(volume)], check=True, stdout=subprocess.DEVNULL)
            nested = bytearray(16384); nested[450] = 6; nested[510:512] = b'\x55\xaa'
            struct.pack_into('<II', nested, 454, 1, 31)
            games.copy_files(volume, {'/SYSTEM/DOS/UNIFIED.IMG': bytes(nested)}, root)
            offset, size = games.nested_extent(volume)
            self.assertEqual(size, 31 * 512)
            with volume.open('rb') as stream:
                stream.seek(offset - 512); self.assertEqual(stream.read(512), nested[:512])
            with volume.open('r+b') as stream:
                fat = FatVolume(stream)
                first = next(e[2] for e in fat.entries(0) if e[0] == 'SYSTEM')
                first = next(e[2] for e in fat.entries(first) if e[0] == 'DOS')
                first = next(e[2] for e in fat.entries(first) if e[0] == 'UNIFIED.IMG')
                chain = fat.chain(first); self.assertGreaterEqual(len(chain), 4)
                for cluster, following in ((chain[0], chain[2]), (chain[2], chain[1]), (chain[1], chain[3])):
                    for table in range(fat.fats):
                        stream.seek(fat.reserved * fat.sector + table * len(fat.fat) + cluster * 2)
                        stream.write(struct.pack('<H', following))
            with self.assertRaisesRegex(ValueError, 'contiguous'): games.nested_extent(volume)

    def test_mtools_stages_shortcut_and_dos_tree_with_byte_readback(self):
        with tempfile.TemporaryDirectory(dir=SCRATCH) as tmp:
            root = Path(tmp); volume = root / 'toy.fat'
            with volume.open('wb') as stream: stream.truncate(16 * 1024**2)
            subprocess.run(['mkfs.fat', '--invariant', '-F', '16', str(volume)], check=True, stdout=subprocess.DEVNULL)
            title = games.load()[0][0]
            records = games.copy_files(volume, {'/DOOM/G20RUN.BAT': games.batch(title, 'single'),
                        '/Windows/Start Menu/Programs/Games/Trial.lnk': games.shortcut(title, 'single')}, root)
            self.assertEqual(len(records), 2)
            subprocess.run(['fsck.fat', '-n', str(volume)], check=True, stdout=subprocess.DEVNULL)
            data = subprocess.check_output(['mtype', '-i', str(volume), '::/Windows/Start Menu/Programs/Games/Trial.lnk'])
            self.assertEqual(data, games.shortcut(title, 'single'))

    def test_export_rejects_canonical_paths_before_a_daemon(self):
        with tempfile.TemporaryDirectory(dir=SCRATCH) as tmp:
            with patch.object(runner.subprocess, 'Popen') as popen:
                with self.assertRaises(res.Refusal):
                    with runner.Host().export_writable(ROOT / 'build/f0/ciukios.img', Path(tmp), 512, 512): pass
                popen.assert_not_called()


if __name__ == '__main__': unittest.main()
