#!/usr/bin/env python3
"""Reviewed single-player calibration, using the complete Games acceptance path.

Invoked by dos_calibrate.py --gameplay. Exploration never passes acceptance;
only the lead's explicit promotion writes the checkpoint and input manifest.
"""
import copy
import hashlib
import html
import json
from pathlib import Path
import re
import shutil

import acceptance
import dos_calibrate as cal
import dos_fixtures
import dos_games as games
import dos_titles

PLANS = 'tests/dos-titles/gameplay'
OUTPUT = 'build/calibration/gameplay'
ARTIFACTS = {'checkpoint.ppm', 'checkpoint.png', 'checkpoint.log'}
# Input phases whose screens an exploration captures before each key or wait (fx-gamecal).
INPUT_STEPS = ('start-game', 'enter-game', 'begin-game', 'play', 'quit')


def validate_steps(value, title):
    fields = {'schema_version', 'title', 'profile', 'enter', 'play', 'quit', 'region', 'verified'}
    cal.require(isinstance(value, dict) and fields <= set(value) <= fields | {'start', 'begin'}, 'gameplay step file fields')
    cal.require(type(value['schema_version']) is int and value['schema_version'] == 1 and value['title'] == title['id']
                and value['profile'] == cal.PROFILE, 'gameplay step identity')
    for phase in phases(value):
        games.validate_inputs(value[phase])
    region = value['region']
    cal.require(isinstance(region, list) and len(region) == 4 and all(type(v) is int and 0 <= v <= 2048 for v in region)
                and min(region[2:]) > 0, 'gameplay checkpoint region')
    cal.require(type(value['verified']) is bool, 'gameplay verified boolean')
    return value


def phases(value):
    """The input phases a step file or title carries; `start` only when present (an absent
    `start` keeps the step identity and the generated case of a title unchanged)."""
    return (('start',) if 'start' in value else ()) + ('enter',) + (('begin',) if 'begin' in value else ()) + ('play', 'quit')


def with_inputs(title, value):
    """The title with the step file's input phases; a `start` the step file does not have is dropped."""
    title = {k: v for k, v in title.items() if k not in ('start', 'begin')}
    return {**title, **{p: value[p] for p in phases(value)}}


def load_steps(identity, root=games.ROOT):
    title, _ = games.title_for(identity, root)
    return validate_steps(json.loads(cal.local(root, PLANS + '/' + identity + '.json').read_text()), title)


def steps_identity(value):
    return hashlib.sha256(cal.canonical({k: v for k, v in value.items() if k != 'verified'}).encode()).hexdigest()


def recipe(value, replace=False, root=games.ROOT):
    title, _ = games.title_for(value['title'], root)
    validate_steps(value, title)
    title = with_inputs(title, value)
    case = games.acceptance_case(title)
    del case['dos_game']
    case.update(id='explore-gameplay-' + title['id'], title=title['name'] + ' gameplay exploration', blocking=False)
    case['_dos_gameplay'] = {'title': title['id'], 'steps': value, 'replace': replace}
    return case


def validate_case(case, root=games.ROOT):
    spec = case.get('_dos_gameplay')
    cal.require(isinstance(spec, dict) and set(spec) == {'title', 'steps', 'replace'} and type(spec['replace']) is bool,
                'gameplay exploration spec')
    cal.require(spec['title'] == spec['steps']['title'], 'gameplay exploration title')
    cal.require({k: v for k, v in case.items() if k not in ('_run_id', '_prune_keep')} == recipe(spec['steps'], spec['replace'], root),
                'gameplay exploration requires the complete acceptance recipe')
    return acceptance.validate_case({k: v for k, v in case.items() if k != '_dos_gameplay'}, root)


def validate_provenance(c):
    cal.check_reviewer(c['reviewer'])
    cal.require(isinstance(c['run_id'], str) and re.fullmatch('[0-9a-f]{8}', c['run_id'])
                and isinstance(c['when'], str) and re.fullmatch(r'\d{4}-\d\d-\d\dT\d\d:\d\d:\d\dZ', c['when'])
                and isinstance(c['steps_identity'], str) and dos_titles.SHA.fullmatch(c['steps_identity']), 'gameplay run provenance')
    cal.require(isinstance(c['captures'], dict) and set(c['captures']) == ARTIFACTS
                and all(isinstance(s, str) and dos_titles.SHA.fullmatch(s) for s in c['captures'].values()), 'gameplay capture hashes')


class Session(acceptance.Session):
    def __init__(self, case, run_id, directory, root=games.ROOT, host=None, image=None, **kwargs):
        self.spec = case['_dos_gameplay']
        super().__init__({k: v for k, v in case.items() if k != '_dos_gameplay'}, run_id, directory, root, **kwargs)
        self.host, self.image = host, Path(image)
        self.output = cal.local(root, OUTPUT + '/' + self.spec['title'])
        self.checkpoint = None
        self.prepared = False
        self.installed = None
        self.input_screens = {}

    def precheck(self):
        title, pin = games.title_for(self.spec['title'], self.root)
        games.payload(title, pin, self.root)
        self.installed = copy.deepcopy(title['installed']['files'])
        super().precheck()
        if self.output.exists():
            cal.require(self.spec['replace'], str(self.output) + ' exists: review it or explore with --replace')
            shutil.rmtree(self.output)
        self.output.mkdir(parents=True)
        self.prepared = True

    def stage(self, overlay):
        return games.stage(self.host, {'title': self.spec['title'], 'role': 'single'}, self.image, overlay,
                           self.directory, self.root, calibrating=True)

    def _perform(self, item, qmp, now):
        """Exploration only (fx-gamecal): before each key or timed wait of an input phase, a PNG
        of the screen as that input meets it, so the lead reviews every screen of the route.
        The recipe, its pacing and the acceptance case are unchanged; acceptance never dumps."""
        step = self.steps[self.index]['name']
        if step in INPUT_STEPS and ('chord' in item or 'sleep' in item):
            ctx = self.input_screens.setdefault(step, [0])
            ctx[0] += 1
            what = '+'.join(item['chord']) if 'chord' in item else 'w%g' % item['sleep']
            name = 'input-%02d-%s-%02d-%s.png' % (self.index, step, ctx[0], re.sub('[^a-z0-9.+-]', '-', what.lower()))
            qmp.command('screendump', {'filename': str(self.directory / name), 'format': 'png'})
            if name not in self.screens:
                self.screens.append(name)   # kept with the run (run.py keeps the session's screens)
        return super()._perform(item, qmp, now)

    def _check_screen(self, step, qmp):
        super()._check_screen(step, qmp)
        if self.steps[self.index]['name'] != 'gameplay':
            return
        path = self.directory / self.state[self.index]['screen_file']
        width, height, _ = self.read_ppm(path)
        x, y, w, h = self.spec['steps']['region']
        if x + w > width or y + h > height:
            raise acceptance.StepFailure('gameplay region outside screen', 'screen')
        shutil.copyfile(path, self.output / 'checkpoint.ppm')
        qmp.command('screendump', {'filename': str(self.output / 'checkpoint.png'), 'format': 'png'})
        (self.output / 'checkpoint.log').write_text('\n'.join(r['text'] for r in self.parser.lines[-cal.LOG_LINES:]) + '\n')
        self.checkpoint = {'region': self.spec['steps']['region'], 'sha256': acceptance.screen_hash(self.read_ppm, path, self.spec['steps']['region'])}

    def finish(self, result, disk=None, selftest=None):
        super().finish(result, disk, selftest)
        report = {'kind': 'dos-gameplay-exploration', 'title': self.spec['title'], 'profile': cal.PROFILE,
                  'run_id': self.run_id, 'image_sha256': result['image']['sha256'],
                  'steps_identity': steps_identity(self.spec['steps']), 'installed': self.installed,
                  'checkpoint': self.checkpoint, 'acceptance': result['acceptance'],
                  'tree': result.get('dos_game_tree'),
                  'runner': {'outcome': result['outcome'], 'reason': result['reason'],
                             'clean': bool(result.get('cleanup', {}).get('clean'))},
                  'complete': bool(result['outcome'] == 'pass' and result.get('cleanup', {}).get('clean')
                                   and self.done and self.checkpoint and all(s['status'] == 'pass' for s in self.state)),
                  'captures': {n: dos_fixtures.sha(self.output / n) for n in sorted(ARTIFACTS) if (self.output / n).is_file()}}
        if self.prepared:
            cal.write_json(self.output / 'run.json', report)
        result['dos_gameplay_calibration'] = report
        if result['outcome'] == 'pass':
            result.update(outcome='not_run', reason='gameplay exploration requires lead review and promotion')
        return report


def load_report(identity, root=games.ROOT):
    output = cal.local(root, OUTPUT + '/' + identity)
    report = json.loads((output / 'run.json').read_text())
    cal.require(report['kind'] == 'dos-gameplay-exploration' and report['title'] == identity and report['profile'] == cal.PROFILE,
                'gameplay report identity')
    for name, digest in report['captures'].items():
        cal.require(name in ARTIFACTS, 'gameplay capture name')
        path = output / name
        cal.require(path.is_file() and not path.is_symlink() and path.stat().st_size <= 16 * 1024**2
                    and dos_fixtures.sha(path) == digest, 'gameplay capture changed: ' + name)
    return output, report


def promote(identity, reviewer, root=games.ROOT):
    import run as runner
    cal.check_reviewer(reviewer)
    value = load_steps(identity, root)
    output, report = load_report(identity, root)
    cal.require(value['verified'], 'gameplay inputs and first in-game checkpoint not confirmed (verified: false)')
    cal.require(report['steps_identity'] == steps_identity(value), 'gameplay steps changed since the run: explore again')
    cal.require(report['complete'] and report['runner']['outcome'] == 'pass' and report['runner']['clean']
                and all(s['status'] == 'pass' for s in report['acceptance']['steps'])
                and set(report['captures']) == ARTIFACTS, 'incomplete or unclean gameplay exploration')
    cal.require((output / 'checkpoint.png').read_bytes().startswith(b'\x89PNG\r\n\x1a\n'), 'gameplay checkpoint is not PNG')
    checkpoint = report['checkpoint']
    width, height, _ = runner.read_ppm(output / 'checkpoint.ppm')
    x, y, w, h = value['region']
    cal.require(x + w <= width and y + h <= height and checkpoint['region'] == value['region']
                and checkpoint['sha256'] == acceptance.screen_hash(runner.read_ppm, output / 'checkpoint.ppm', value['region']),
                'gameplay checkpoint does not match captured pixels')
    title, pin = games.title_for(identity, root)
    cal.require(title['calibration'] is None, 'gameplay calibration already present: never overwritten')
    games.payload(title, pin, root)
    cal.require(title['installed']['files'] == report['installed'], 'installed pin changed since gameplay exploration')
    c = {'image_sha256': report['image_sha256'], 'profile': cal.PROFILE, 'reviewer': reviewer,
         'when': cal.utc_now(), 'run_id': report['run_id'], 'steps_identity': report['steps_identity'], 'captures': report['captures'],
         'single': checkpoint, 'host': None, 'join': None}
    games.validate_calibration(c)
    title = {**with_inputs(title, value), 'calibration': c}
    path = cal.local(root, games.CATALOG)
    data = json.loads(path.read_text())
    data['titles'] = [title if t['id'] == identity else t for t in data['titles']]
    cal.write_json(path, data)
    return path


def dispatch(args, root=games.ROOT):
    """CLI counterpart of the installer generate/explore/review/promote loop."""
    root = Path(root)
    if args.action == 'validate':
        paths = sorted((root / PLANS).glob('*.json'))
        for path in paths:
            load_steps(path.stem, root)
        print('PASS: %d gameplay step files' % len(paths))
        return 0
    cal.require(args.title is not None and dos_titles.ID.fullmatch(args.title), 'gameplay needs explicit --title')
    title, _ = games.title_for(args.title, root)
    if args.action == 'generate':
        path = cal.local(root, PLANS + '/' + args.title + '.json')
        if not path.exists():
            path.parent.mkdir(parents=True, exist_ok=True)
            cal.write_json(path, {'schema_version': 1, 'title': args.title, 'profile': cal.PROFILE,
                                  **{p: title[p] for p in phases(title)},
                                  'region': [0, 32, 640, 336], 'verified': False})
        print('Gameplay step file (never overwritten):', path)
        return 0
    value = load_steps(args.title, root)
    if args.action == 'explore':
        cal.require(not args.archive_dir and not args.text_records, 'gameplay uses the pinned installed tree, no installer/text-record options')
        case = recipe(value, args.replace, root)
        return cal.run_exploration(case, root, args.image)
    if args.action == 'review':
        output, report = load_report(args.title, root)
        path = output / 'review.html'
        path.write_text('<!doctype html><html lang="en"><meta charset="utf-8"><title>Gameplay review</title><style>' + cal.STYLE +
                        '</style><h1>' + html.escape(title['name']) + ' gameplay review</h1><p>Confirm the first in-game screen, input, '
                        'play, natural return and cleanup. Set verified: true in the gameplay step file, then promote.</p>' +
                        '<img src="checkpoint.png" alt="Gameplay checkpoint"><pre>' + html.escape(json.dumps(report, indent=2)) + '</pre></html>')
        print(path)
        return 0
    cal.require(args.reviewer is not None, 'promote needs --reviewer')
    print('Promoted to', promote(args.title, args.reviewer, root))
    print('Regenerate the cases: python3 -B scripts/test/dos_games.py write-cases')
    return 0
