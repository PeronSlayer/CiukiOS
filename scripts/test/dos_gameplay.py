#!/usr/bin/env python3
"""Reviewed single-player and paired IPX calibration through Games acceptance.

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
import struct
import zlib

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
ROLES = ('host', 'join')


def checkpoint_png(width, height, pixels):
    """Lossless PNG of the measured PPM pixels, without another guest capture.

    PNG RGB8, filter None: https://www.w3.org/TR/png-3/#11IHDR
    """
    def chunk(kind, data):
        return (struct.pack('>I', len(data)) + kind + data
                + struct.pack('>I', zlib.crc32(kind + data)))

    stride = width * 3
    cal.require(width > 0 and height > 0 and len(pixels) == stride * height, 'checkpoint RGB dimensions')
    rows = b''.join(b'\0' + pixels[y * stride:(y + 1) * stride] for y in range(height))
    return (b'\x89PNG\r\n\x1a\n'
            + chunk(b'IHDR', struct.pack('>IIBBBBB', width, height, 8, 2, 0, 0, 0))
            + chunk(b'IDAT', zlib.compress(rows)) + chunk(b'IEND', b''))


def validate_steps(value, title):
    fields = {'schema_version', 'title', 'profile', 'enter', 'play', 'quit', 'region', 'verified'}
    role = value.get('role') if isinstance(value, dict) else None
    if role is not None:
        fields |= {'role', 'args', 'executable'}
        cal.require(role in ROLES and title['lan'] is not None, 'IPX host/join title required')
    optional = {'start'} if role else {'start', 'begin', 'idle', 'gameplay_note'}
    cal.require(isinstance(value, dict) and fields <= set(value) <= fields | optional, 'gameplay step file fields')
    cal.require(type(value['schema_version']) is int and value['schema_version'] == 1 and value['title'] == title['id']
                and value['profile'] == cal.PROFILE, 'gameplay step identity')
    for phase in phases(value):
        games.validate_inputs(value[phase])
    games.validate_gameplay_note(value)
    if role:
        lan = {r + '_' + k: None for r in ROLES for k in ('args', 'executable', 'input')}
        lan.update({role + '_args': value['args'], role + '_executable': value['executable'], role + '_input': value['enter']})
        games.validate_lan(lan)
        cal.require(value['args'] is not None and value['executable'] is not None, 'IPX launch args/executable required')
    region = value['region']
    cal.require(isinstance(region, list) and len(region) == 4 and all(type(v) is int and 0 <= v <= 2048 for v in region)
                and min(region[2:]) > 0, 'gameplay checkpoint region')
    games.validate_checkpoint_input(value, region)
    cal.require(type(value['verified']) is bool, 'gameplay verified boolean')
    return value


def phases(value):
    """Optional input phases exist only when carried by the step file or title."""
    return (tuple(p for p in ('start',) if p in value) + ('enter',)
            + tuple(p for p in ('begin',) if p in value) + ('play',)
            + tuple(p for p in ('idle',) if p in value) + ('quit',))


def with_inputs(title, value):
    """The title with the step file's input phases; a `start` the step file does not have is dropped."""
    title = {k: v for k, v in title.items() if k not in ('start', 'begin', 'idle', 'gameplay_note')}
    title = {**title, **{p: value[p] for p in phases(value)}}
    if 'gameplay_note' in value:
        title['gameplay_note'] = value['gameplay_note']
    if 'role' in value:
        role = value['role']
        title['lan'] = {**title['lan'], role + '_args': value['args'], role + '_executable': value['executable'], role + '_input': value['enter']}
        # During exploration the step file takes precedence over an older role record.
        title['calibration'] = None
    return title


def step_path(identity, role=None):
    return PLANS + '/' + ('ipx/' + identity + '-' + role if role else identity) + '.json'


def output_path(identity, role=None):
    return OUTPUT + '/' + ('ipx/' + identity + '/' + role if role else identity)


def load_steps(identity, root=games.ROOT, role=None):
    title, _ = games.title_for(identity, root)
    value = validate_steps(json.loads(cal.local(root, step_path(identity, role)).read_text()), title)
    cal.require(value.get('role') == role, 'gameplay step file role')
    return value


def steps_identity(value):
    return hashlib.sha256(cal.canonical({k: v for k, v in value.items() if k != 'verified'}).encode()).hexdigest()


def recipe(value, replace=False, root=games.ROOT):
    title, _ = games.title_for(value['title'], root)
    validate_steps(value, title)
    title = with_inputs(title, value)
    role = value.get('role', 'single')
    case = games.acceptance_case(title, role)
    del case['dos_game']
    case.update(id='explore-gameplay-' + title['id'] + ('-' + role if role != 'single' else ''),
                title=title['name'] + ' gameplay exploration' + (' ' + role if role != 'single' else ''), blocking=False)
    case['_dos_gameplay'] = {'title': title['id'], 'steps': value, 'replace': replace}
    return case


def validate_case(case, root=games.ROOT):
    spec = case.get('_dos_gameplay')
    cal.require(isinstance(spec, dict) and set(spec) == {'title', 'steps', 'replace'} and type(spec['replace']) is bool,
                'gameplay exploration spec')
    cal.require(spec['title'] == spec['steps']['title'], 'gameplay exploration title')
    cal.require({k: v for k, v in case.items() if k not in ('_run_id', '_prune_keep', '_lan')} == recipe(spec['steps'], spec['replace'], root),
                'gameplay exploration requires the complete acceptance recipe')
    if '_lan' in case:
        import lan_runner
        cal.require(spec['steps'].get('role') in ROLES, 'LAN exploration requires a role')
        lan_runner.validate_network(case['_lan'])
    return acceptance.validate_case({k: v for k, v in case.items() if k not in ('_dos_gameplay', '_lan')}, root)


def exploration_title(value, root=games.ROOT):
    """Payload and launch checks, before either member of a pair starts."""
    title, pin = games.title_for(value['title'], root)
    validate_steps(value, title)
    files = games.payload(title, pin, root)
    if 'role' in value:
        cal.require(value['executable'] in files, 'installed LAN driver absent')
        games.network_setup(title, value['role'], files)
    return with_inputs(title, value)


def pair_recipe(values, replace=False, root=games.ROOT):
    cal.require(len(values) == 2 and [v.get('role') for v in values] == list(ROLES)
                and len({v['title'] for v in values}) == 1, 'IPX pair requires host/join of one title')
    title, _ = games.title_for(values[0]['title'], root)
    return {'id': 'explore-ipx-' + title['id'], 'kind': 'acceptance', 'probe': 'acceptance',
            'profile': cal.PROFILE, 'item': 3, 'timeout': 2400, 'blocking': False,
            'title': title['name'] + ' IPX exploration', 'expected': {'evidence_kind': 'acceptance'},
            'guests': [recipe(v, replace, root) for v in values]}


def validate_provenance(c):
    cal.check_reviewer(c['reviewer'])
    cal.require(isinstance(c['run_id'], str) and re.fullmatch('[0-9a-f]{8}', c['run_id'])
                and isinstance(c['when'], str) and re.fullmatch(r'\d{4}-\d\d-\d\dT\d\d:\d\d:\d\dZ', c['when'])
                and isinstance(c['steps_identity'], str) and dos_titles.SHA.fullmatch(c['steps_identity']), 'gameplay run provenance')
    cal.require(isinstance(c['captures'], dict) and set(c['captures']) == ARTIFACTS
                and all(isinstance(s, str) and dos_titles.SHA.fullmatch(s) for s in c['captures'].values()), 'gameplay capture hashes')


def validate_role_record(record, role):
    cal.require(isinstance(record, dict) and set(record) == {'reviewer', 'when', 'run_id', 'steps_identity', 'captures', 'steps', 'pair_sha256'},
                'IPX role provenance fields')
    validate_provenance(record)
    value = record['steps']
    cal.require(isinstance(value, dict) and value.get('role') == role and value.get('verified') is True, 'reviewed IPX role steps')
    validate_steps(value, {'id': value.get('title'), 'lan': {}})
    cal.require(steps_identity(value) == record['steps_identity'] and isinstance(record['pair_sha256'], str)
                and dos_titles.SHA.fullmatch(record['pair_sha256']), 'IPX role provenance identity')


def save_pair(result, root=games.ROOT):
    """Called only after lan_runner has checked both guests and cross-peer serials."""
    reports = [c['evidence']['dos_gameplay_calibration'] for c in result['guests']]
    identity = reports[0]['title']
    cal.require(len(reports) == 2 and {r.get('role') for r in reports} == set(ROLES)
                and all(r['complete'] and r['title'] == identity and r['image_sha256'] == result['image']['sha256'] for r in reports),
                'IPX pair reports incomplete')
    folder = cal.local(root, OUTPUT + '/ipx/' + identity)
    value = {'kind': 'dos-ipx-exploration', 'title': identity, 'run_id': result['run_id'],
             'image_sha256': result['image']['sha256'], 'cross_peer': result['cross_peer'],
             'reports': {r['role']: dos_fixtures.sha(folder / r['role'] / 'run.json') for r in reports}}
    cal.write_json(folder / 'pair.json', value)
    return value


def load_pair(identity, root=games.ROOT):
    path = cal.local(root, OUTPUT + '/ipx/' + identity + '/pair.json')
    value = json.loads(path.read_text())
    cal.require(set(value) == {'kind', 'title', 'run_id', 'image_sha256', 'cross_peer', 'reports'}
                and value['kind'] == 'dos-ipx-exploration' and value['title'] == identity
                and isinstance(value['image_sha256'], str) and dos_titles.SHA.fullmatch(value['image_sha256'])
                and re.fullmatch('[0-9a-f]{8}', value['run_id']) and set(value['reports']) == set(ROLES), 'IPX pair identity')
    peers = value['cross_peer']
    cal.require(isinstance(peers, dict) and set(peers) == set(ROLES), 'IPX cross-peer evidence')
    for role in ROLES:
        row = peers[role]
        cal.require(isinstance(row, dict) and set(row) == {'tx', 'rx'} and
                    all(isinstance(row[k], list) and row[k] and all(isinstance(s, str) and re.fullmatch('[0-9a-f]{12}', s) for s in row[k]) for k in row),
                    'IPX peer node records')
        output, report = load_report(identity, root, role)
        cal.require(report['complete'] and report['runner']['outcome'] == 'pass' and report['runner']['clean']
                    and report['image_sha256'] == value['image_sha256'] and set(report['captures']) == ARTIFACTS
                    and value['reports'][role] == dos_fixtures.sha(output / 'run.json'), 'IPX pair report changed or incomplete')
    cal.require(len(peers['host']['tx']) == len(peers['join']['tx']) == 1 and peers['host']['tx'] != peers['join']['tx']
                and set(peers['host']['tx']) <= set(peers['join']['rx']) and set(peers['join']['tx']) <= set(peers['host']['rx']),
                'IPX cross-peer traffic required')
    return value


class Session(acceptance.Session):
    def __init__(self, case, run_id, directory, root=games.ROOT, host=None, image=None, cancel_event=None, **kwargs):
        self.spec = case['_dos_gameplay']
        super().__init__({k: v for k, v in case.items() if k != '_dos_gameplay'}, run_id, directory, root, **kwargs)
        self.host, self.image = host, Path(image)
        self.cancel_event = cancel_event
        self.role = self.spec['steps'].get('role')
        self.output = cal.local(root, output_path(self.spec['title'], self.role))
        self.checkpoint = None
        self.prepared = False
        self.installed = None
        self.input_screens = {}

    def precheck(self):
        title = exploration_title(self.spec['steps'], self.root)
        self.installed = copy.deepcopy(title['installed']['files'])
        super().precheck()
        if self.output.exists():
            cal.require(self.spec['replace'], str(self.output) + ' exists: review it or explore with --replace')
            shutil.rmtree(self.output)
        self.output.mkdir(parents=True)
        self.prepared = True

    def stage(self, overlay):
        identity = bytes.fromhex(self.case['_lan']['identity']) if '_lan' in self.case else None
        return games.stage(self.host, {'title': self.spec['title'], 'role': self.role or 'single'}, self.image, overlay,
                           self.directory, self.root, identity, self.cancel_event,
                           calibrating=True, calibration_steps=self.spec['steps'])

    def _perform(self, item, qmp, now):
        """Exploration only (fx-gamecal): before each key or timed wait of an input phase, a PNG
        of the screen as that input meets it, so the lead reviews every screen of the route.
        The recipe, its pacing and the acceptance case are unchanged; acceptance never dumps."""
        step = self.steps[self.index]['name']
        if step in INPUT_STEPS and ('chord' in item or 'sleep' in item
                                    or ('wait_screen' in item and 'deadline' not in item)):
            ctx = self.input_screens.setdefault(step, [0])
            ctx[0] += 1
            what = ('+'.join(item['chord']) if 'chord' in item else
                    'w%g' % item['sleep'] if 'sleep' in item else 'wait-screen')
            name = 'input-%02d-%s-%02d-%s.png' % (self.index, step, ctx[0], re.sub('[^a-z0-9.+-]', '-', what.lower()))
            qmp.command('screendump', {'filename': str(self.directory / name), 'format': 'png'})
            if self.role:
                shutil.copyfile(self.directory / name, self.output / name)
            if name not in self.screens:
                self.screens.append(name)   # kept with the run (run.py keeps the session's screens)
        return super()._perform(item, qmp, now)

    def _check_screen(self, step, qmp):
        super()._check_screen(step, qmp)
        if self.steps[self.index]['name'] != 'gameplay':
            return
        path = self.directory / self.state[self.index]['screen_file']
        width, height, pixels = self.read_ppm(path)
        x, y, w, h = self.spec['steps']['region']
        if x + w > width or y + h > height:
            raise acceptance.StepFailure('gameplay region outside screen', 'screen')
        shutil.copyfile(path, self.output / 'checkpoint.ppm')
        (self.output / 'checkpoint.png').write_bytes(checkpoint_png(width, height, pixels))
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
        if self.role:
            report['role'] = self.role
            report['input_screens'] = {name: dos_fixtures.sha(self.output / name)
                                      for name in self.screens if name.startswith('input-')}
        if self.prepared:
            cal.write_json(self.output / 'run.json', report)
        result['dos_gameplay_calibration'] = report
        if result['outcome'] == 'pass':
            result.update(outcome='not_run', reason='gameplay exploration requires lead review and promotion')
        return report


def load_report(identity, root=games.ROOT, role=None):
    output = cal.local(root, output_path(identity, role))
    report = json.loads((output / 'run.json').read_text())
    cal.require(report['kind'] == 'dos-gameplay-exploration' and report['title'] == identity and report['profile'] == cal.PROFILE
                and report.get('role') == role,
                'gameplay report identity')
    for name, digest in report['captures'].items():
        cal.require(name in ARTIFACTS, 'gameplay capture name')
        path = output / name
        cal.require(path.is_file() and not path.is_symlink() and path.stat().st_size <= 16 * 1024**2
                    and dos_fixtures.sha(path) == digest, 'gameplay capture changed: ' + name)
    if role:
        for name, digest in report['input_screens'].items():
            cal.require(re.fullmatch(r'input-[0-9]+-[a-z-]+-[0-9]+-[a-z0-9.+-]+\.png', name), 'IPX input screen name')
            path = cal.local(root, output_path(identity, role) + '/' + name)
            cal.require(path.is_file() and path.stat().st_size <= 16 * 1024**2 and dos_fixtures.sha(path) == digest,
                        'IPX input screen changed: ' + name)
    return output, report


def promote(identity, reviewer, root=games.ROOT, role=None):
    import run as runner
    cal.check_reviewer(reviewer)
    value = load_steps(identity, root, role)
    output, report = load_report(identity, root, role)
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
    existing = title['calibration']
    cal.require(existing is None or existing[role or 'single'] is None,
                'gameplay calibration already present: never overwritten')
    if existing is not None:
        cal.require(existing['image_sha256'] == report['image_sha256'], 'IPX promotion image differs from existing calibration')
    games.payload(title, pin, root)
    cal.require(title['installed']['files'] == report['installed'], 'installed pin changed since gameplay exploration')
    if role:
        pair = load_pair(identity, root)
        cal.require(pair['image_sha256'] == report['image_sha256'] and pair['reports'][role] == dos_fixtures.sha(output / 'run.json'),
                    'IPX role report differs from completed pair')
        c = copy.deepcopy(existing) if existing else {'image_sha256': report['image_sha256'], 'profile': cal.PROFILE,
                        'reviewer': reviewer, 'single': None, 'host': None, 'join': None}
        c[role] = checkpoint
        c.setdefault('roles', {})[role] = {'reviewer': reviewer, 'when': cal.utc_now(), 'run_id': report['run_id'],
            'steps_identity': report['steps_identity'], 'captures': report['captures'], 'steps': value,
            'pair_sha256': dos_fixtures.sha(output.parent / 'pair.json')}
        lan = {**title['lan'], role + '_args': value['args'], role + '_executable': value['executable'], role + '_input': value['enter']}
        title = {**title, 'lan': lan, 'calibration': c}
    else:
        c = {**(existing or {}), 'image_sha256': report['image_sha256'], 'profile': cal.PROFILE, 'reviewer': reviewer,
         'when': cal.utc_now(), 'run_id': report['run_id'], 'steps_identity': report['steps_identity'], 'captures': report['captures'],
         'single': checkpoint, 'host': existing['host'] if existing else None, 'join': existing['join'] if existing else None}
        title = {**with_inputs(title, value), 'calibration': c}
    marker = games.checkpoint_input(title) if role is None else None
    cal.require(marker is None or {k: marker[k] for k in ('region', 'sha256')} == checkpoint,
                'captured marker differs from the reviewed gameplay checkpoint')
    games.validate_calibration(c)
    path = cal.local(root, games.CATALOG)
    data = json.loads(path.read_text())
    data['titles'] = [title if t['id'] == identity else t for t in data['titles']]
    cal.write_json(path, data)
    return path


def dispatch(args, root=games.ROOT):
    """CLI counterpart of the installer generate/explore/review/promote loop."""
    root = Path(root)
    if args.ipx:
        return dispatch_ipx(args, root)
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
                                  **({'gameplay_note': title['gameplay_note']} if 'gameplay_note' in title else {}),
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


def role_draft(title, role):
    """Launch proposals from the pinned publisher docs; every route needs review."""
    ident = title['id']
    executable = ('IPXSETUP.EXE' if ident in ('doom', 'heretic', 'hexen') else
                  'COMMIT.EXE' if ident in ('duke3d', 'shadowwarrior', 'terminal') else
                  'ROTTIPX.EXE' if ident == 'rott' else title['executable'])
    args = '-nodes 2' if ident in ('doom', 'heretic', 'hexen') else '-listen 2 +map start' if ident == 'quake' and role == 'host' else ''
    lan = title['lan']
    return {'schema_version': 1, 'title': ident, 'profile': cal.PROFILE, 'role': role,
            'args': lan[role + '_args'] if lan[role + '_args'] is not None else args,
            'executable': lan[role + '_executable'] or executable,
            **{p: title[p] for p in phases(title) if p not in ('begin', 'idle')},
            'enter': lan[role + '_input'] or title['enter'], 'region': [0, 32, 640, 336], 'verified': False}


def dispatch_ipx(args, root):
    if args.action == 'validate':
        paths = sorted((root / PLANS / 'ipx').glob('*.json'))
        for path in paths:
            identity, role = path.stem.rsplit('-', 1)
            cal.require(role in ROLES and dos_titles.ID.fullmatch(identity), 'IPX step filename')
            load_steps(identity, root, role)
        print('PASS: %d IPX role step files' % len(paths))
        return 0
    cal.require(args.title is not None and dos_titles.ID.fullmatch(args.title), 'IPX needs explicit --title')
    title, _ = games.title_for(args.title, root)
    cal.require(title['lan'] is not None, 'IPX title required')
    if args.action == 'generate':
        for role in ROLES:
            path = cal.local(root, step_path(args.title, role))
            if not path.exists():
                value = role_draft(title, role)
                validate_steps(value, title)
                path.parent.mkdir(parents=True, exist_ok=True)
                cal.write_json(path, value)
            print('IPX role step file (never overwritten):', path)
        return 0
    if args.action == 'explore':
        cal.require(not args.archive_dir and not args.text_records, 'IPX uses the pinned installed tree, no installer/text-record options')
        values = [load_steps(args.title, root, role) for role in ROLES]
        return cal.run_exploration(pair_recipe(values, args.replace, root), root, args.image)
    if args.action == 'review':
        for role in (args.role,) if args.role else ROLES:
            output, report = load_report(args.title, root, role)
            path = output / 'review.html'
            screens = ''.join('<figure><figcaption>' + html.escape(name) + '</figcaption><img src="' + html.escape(name) +
                              '" alt="Input screen"></figure>' for name in report['input_screens'])
            pair_path = output.parent / 'pair.json'
            pair_text = pair_path.read_text() if pair_path.is_file() else 'No completed pair evidence: promotion is blocked.'
            path.write_text('<!doctype html><html lang="en"><meta charset="utf-8"><title>IPX role review</title><style>' + cal.STYLE +
                           '</style><h1>' + html.escape(title['name'] + ' IPX ' + role) + '</h1><p>Review shared gameplay, input, '
                           'play, natural return, cleanup and cross-peer evidence. Mark only this role verified, then promote with --role ' + role +
                           '.</p><img src="checkpoint.png" alt="IPX gameplay checkpoint">' + screens + '<pre>' +
                           html.escape(pair_text) + '</pre><pre>' + html.escape(json.dumps(report, indent=2)) + '</pre></html>')
            print(path)
        return 0
    cal.require(args.reviewer is not None and args.role in ROLES, 'IPX promote needs --reviewer and --role host|join')
    print('Promoted to', promote(args.title, args.reviewer, root, args.role))
    print('Regenerate the cases: python3 -B scripts/test/dos_games.py write-cases')
    return 0
