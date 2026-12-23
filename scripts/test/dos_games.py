#!/usr/bin/env python3
"""fx-games20: pinned DOS acceptance media, temporary Games links and lead tools.

No download or pin update is implicit. No game bytes enter canonical builds.
See docs/validation/fx-games20.md for sources and the qualification boundary.
"""
import argparse
import hashlib
import json
import math
import os
from pathlib import Path
import re
import shutil
import struct
import sys
import urllib.request

import dos_titles
import dos_fixtures
import dos_game_extract
import dos_output
from evidence import EvidenceNotRun, EvidenceError

ROOT = Path(__file__).resolve().parents[2]
CATALOG = 'tests/dos-titles/games20.json'
PINS = 'config/dos-titles.json'
INSTALL_PLANS = 'tests/dos-titles/install20.json'
CACHE = 'build/downloads/dos-titles'
MAX_BYTES = 96 * 1024**2
MAX_FILES = 2048
TITLE_KEYS = {'id', 'name', 'target', 'executable', 'genre', 'coverage_targets', 'audio', 'enter', 'play', 'quit', 'lan', 'calibration', 'installed', 'terms_reviewed', 'music'}
# Optional: input sent while the game still waits in text mode, before it switches to graphics
# (Hexen demo's DOS/4GW "Press any key to continue", the Keen engine's "Ready - Press a Key").
# Optional: input from the main menu into the game, sent after the menu music is proven
# (Terminal Velocity mixes its music into the digital stream: the check must hear it at the
# menu before any action can trigger an effect; lead 2026-10-30).
OPTIONAL_TITLE_KEYS = {'start', 'begin', 'music_note', 'idle', 'gameplay_note'}
# Music played from red-book CD tracks (Quake): the edition in the catalog may carry no tracks, so
# no music check applies and `music_note` says why (lead 2026-10-30); the effects checks stay.
MUSIC_SOURCES = ('digital', 'opl', 'general-midi', 'cd-audio')


def require(ok, message):
    if not ok:
        raise ValueError('DOS games: ' + message)


def load(root=ROOT):
    root = Path(root)
    data = json.loads((root / CATALOG).read_text())
    pins = json.loads((root / PINS).read_text())
    require(isinstance(data, dict) and isinstance(pins, dict) and set(data) == set(pins) == {'schema_version', 'titles'}, 'manifest fields')
    require(type(data['schema_version']) is int and data['schema_version'] == pins['schema_version'] == 1, 'schema version')
    require(isinstance(data['titles'], list) and isinstance(pins['titles'], list), 'title lists')
    require(all(isinstance(t, dict) and TITLE_KEYS <= set(t) <= TITLE_KEYS | OPTIONAL_TITLE_KEYS for t in data['titles']), 'title fields')
    require(len(data['titles']) == len(pins['titles']) == 20, 'exactly twenty titles')
    ids = [t['id'] for t in data['titles']]
    require(len(set(ids)) == 20 and set(ids) == {p['id'] for p in pins['titles']}, 'title/pin census')
    require(len({p['archive'] for p in pins['titles']}) == 20, 'unique archive names')
    for title in data['titles']:
        require(isinstance(title['id'], str) and dos_titles.ID.fullmatch(title['id']), 'title ID')
        require(isinstance(title['name'], str) and 1 <= len(title['name']) <= 25 and title['name'].isascii(), 'DOS Box title fits 31 bytes')
        dos_titles.dos_path(title['target']); dos_titles.dos_path(title['executable'])
        require('/' not in title['target'] and '.' not in title['target'] and '/' not in title['executable'], 'direct executable')
        require(title['audio'] in ('digital', 'opl', 'both'), 'audible title required')
        require(title['music'] in MUSIC_SOURCES, 'music source')
        require(('music_note' in title) == (title['music'] == 'cd-audio'), 'a music_note exactly for CD-audio music')
        if 'music_note' in title:
            require(isinstance(title['music_note'], str) and 20 <= len(title['music_note']) <= 400
                    and title['music_note'].isascii(), 'music_note text')
        for phase in ('enter', 'play', 'quit'):
            validate_inputs(title[phase])
        for phase in ('start', 'begin', 'idle'):
            if phase in title:
                validate_inputs(title[phase])
        validate_gameplay_note(title)
        validate_checkpoint_input(title)
        coverage = title['coverage_targets']
        require(isinstance(coverage, dict) and set(coverage) == {'video', 'extender', 'extender_version', 'extender_evidence', 'music', 'mouse', 'joystick'}, 'coverage fields')
        require(type(coverage['mouse']) is bool and type(coverage['joystick']) is bool, 'input coverage boolean')
        require(isinstance(coverage['video'], list) and coverage['video'] and set(coverage['video']) <= {'ega', 'mode13h', 'modex', 'vesa'}, 'video coverage')
        require(coverage['extender'] in ('dos4gw', 'none', 'djgpp', 'borland-rtm'), 'explicit extender identity')
        validate_extender(title)
        installed = title['installed']
        require(isinstance(installed, dict) and set(installed) == {'directory', 'files'}, 'installed fields')
        require(installed['directory'] == CACHE + '/' + title['id'] + '-installed', 'installed directory')
        validate_files(installed['files'])
        require(type(title['terms_reviewed']) is bool, 'terms review boolean')
        pin = next(p for p in pins['titles'] if p['id'] == title['id'])
        require(pin['licence']['class'] in ('bundled', 'test-media'), 'redistributable editions only')
        require(re.fullmatch(r'[a-zA-Z0-9_.-]{1,64}', pin['archive']) is not None, 'archive basename')
        require(pin['url'].startswith('https://') and pin['url'].endswith('/' + pin['archive']), 'pinned HTTPS download URL')
        if pin['status'] == 'lead-pins':
            require(pin['sha256'] == 'lead-pins' and pin['size'] is None and pin['licence']['class'] == 'test-media', 'explicit pending pin')
        else:
            require(pin['status'] == 'pinned' and isinstance(pin['sha256'], str) and dos_titles.SHA.fullmatch(pin['sha256']) and type(pin['size']) is int and 0 < pin['size'] <= MAX_BYTES, 'archive SHA-256 and size')
        # A provenance record is required for every new candidate, but existing
        # battery entries with inline licence member citations retain that form.
        source = pin.get('provenance', pin['licence']['source'])
        # Older battery rows cite the licence inside the archive. Where an
        # installed package provenance record exists, it remains authoritative
        # for the archive name and digest too (not just licence classification).
        if not source.startswith('third_party/'):
            installed_source = root / 'third_party/games' / (title['id'] + '-shareware') / 'UPSTREAM.json'
            if installed_source.is_file():
                upstream = json.loads(installed_source.read_text())
                require(upstream['archive'] == pin['archive'] and upstream['sha256'] == pin['sha256'] and upstream['size'] == pin['size'], 'installed package pin mismatch')
        if source.startswith('third_party/'):
            upstream = json.loads((root / source).read_text())
            require(upstream['archive'] == pin['archive'] and upstream['sha256'] == pin['sha256'] and upstream['size'] == pin['size'], 'upstream pin mismatch')
            if 'provenance' in pin:
                require(upstream.get('licence') == pin['licence'], 'upstream licence mismatch')
        calibration = title['calibration']
        if calibration is not None:
            validate_calibration(calibration)
            checkpoint = checkpoint_input(title)
            if checkpoint and calibration['single'] is not None:
                require({k: checkpoint[k] for k in ('region', 'sha256')} == calibration['single'],
                        'captured marker must equal the reviewed gameplay checkpoint')
            for role, record in calibration.get('roles', {}).items():
                steps = record['steps']
                require(steps['title'] == title['id'] and title['lan'] is not None and
                        all(title['lan'][role + '_' + k] == steps[s] for k, s in
                            (('args', 'args'), ('executable', 'executable'), ('input', 'enter'))), 'IPX role/title inputs differ')
        if title['lan'] is not None:
            validate_lan(title['lan'])
    require(sum(t['lan'] is not None for t in data['titles']) >= 6, 'six IPX titles')
    installation_plans(root, data['titles'])
    return data['titles'], pins


def validate_lan(lan):
    require(isinstance(lan, dict) and set(lan) == {r + '_' + k for r in ('host', 'join')
            for k in ('args', 'input', 'executable')}, 'LAN fields')
    for role in ('host', 'join'):
        executable = lan[role + '_executable']
        if executable is not None:
            dos_titles.dos_path(executable)
            require('/' not in executable and executable.endswith(('.EXE', '.COM', '.BAT')), 'LAN driver executable')
        args = lan[role + '_args']
        require(args is None or isinstance(args, str) and len(args) <= 70 and args.isascii()
                and all(ord(c) >= 32 for c in args) and not any(c in args for c in '\r\n"&|<>%'), 'bounded LAN arguments')
        if lan[role + '_input'] is not None:
            validate_inputs(lan[role + '_input'])

def validate_extender(title):
    """Edition-specific identity; offsets identify versions in the pinned files."""
    coverage = title['coverage_targets']
    versions = {'dos4gw': ('DOS/4GW Professional 1.95', 'DOS/4GW Professional 1.97'),
                'none': ('none (real-mode DOS)',),
                'djgpp': ('go32stub 2.00T / CWSDPMI V0.90+ (r1)',),
                'borland-rtm': ('Borland RTM loader 1.1',)}
    require(coverage['extender_version'] in versions[coverage['extender']], 'extender version')
    evidence = coverage['extender_evidence']
    require(isinstance(evidence, dict) and set(evidence) == {'archive', 'archive_sha256', 'files'}, 'extender provenance')
    require(isinstance(evidence['archive'], str) and re.fullmatch(r'[a-zA-Z0-9_.-]{1,64}', evidence['archive']) is not None
            and isinstance(evidence['archive_sha256'], str) and dos_titles.SHA.fullmatch(evidence['archive_sha256']), 'extender archive pin')
    files = evidence['files']
    require(isinstance(files, list) and 1 <= len(files) <= 4, 'extender file census')
    require(all(isinstance(f, dict) and set(f) == {'path', 'size', 'sha256', 'identifiers'} for f in files), 'extender file fields')
    validate_files([{k:f[k] for k in ('path', 'size', 'sha256')} for f in files])
    require(title['executable'] in {f['path'] for f in files}, 'extender executable identity')
    for file in files:
        require(isinstance(file['identifiers'], list) and len(file['identifiers']) <= 4, 'extender identifiers')
        for ident in file['identifiers']:
            require(isinstance(ident, dict) and set(ident) == {'offset', 'text'} and type(ident['offset']) is int
                    and ident['offset'] >= 0 and isinstance(ident['text'], str) and ident['text'].isascii()
                    and 1 <= len(ident['text']) <= 256 and ident['offset'] + len(ident['text']) <= file['size'], 'extender identifier bounds')
    require(coverage['extender'] == 'none' or any(f['identifiers'] for f in files), 'extender version evidence')


def verify_extender(title, pin, files):
    """Check identity against the already verified archive/installed payload."""
    evidence = title['coverage_targets']['extender_evidence']
    require((evidence['archive'], evidence['archive_sha256']) == (pin['archive'], pin['sha256']), 'extender archive mismatch')
    runtime_bytes = {}
    for record in evidence['files']:
        require(record['path'] in files, 'extender runtime missing: ' + record['path'])
        source = files[record['path']]
        data = source if isinstance(source, bytes) else Path(source).read_bytes()
        require(len(data) == record['size'] and hashlib.sha256(data).hexdigest() == record['sha256'], 'extender file pin mismatch')
        runtime_bytes[record['path']] = data
        for ident in record['identifiers']:
            start = ident['offset']; text = ident['text'].encode('ascii')
            require(data[start:start+len(text)] == text, 'extender version identifier mismatch')
    family = title['coverage_targets']['extender']
    version = title['coverage_targets']['extender_version']
    if family == 'dos4gw':
        banners = [m[1].decode('ascii') for data in runtime_bytes.values() for m in
                   re.finditer(rb'DOS/4GW Professional Protected Mode Run-time\x00+Copyright[^\x00]+\x00+[^\x00]+\x00+(1\.\d+)\x00', data)]
        require(banners and set(banners) == {version.removeprefix('DOS/4GW Professional ')}, 'extender version does not match runtime')
    elif family == 'djgpp':
        require(b'go32stub, v 2.00T' in runtime_bytes.get(title['executable'], b'')
                and b'V0.90+ (r1)' in runtime_bytes.get('CWSDPMI.EXE', b''), 'DJGPP/stub version')
    elif family == 'borland-rtm':
        require(b'RTM loader version 1.1' in runtime_bytes.get('RTM.000', b'')
                and b'Borland DPMI (286) version $' in runtime_bytes.get('DPMI.000', b''), 'Borland runtime version')


# fx-acc28: installer media on a generated CD, the DOS session's E: (the
# first CD when no removable medium is present, src/kernel/vm/dos_file_vm.c).
# Installers that rename their own archive in the source directory (the
# Apogee/3D Realms zip-sfx INSTALL.EXE) still copy it to C:\\MEDIA first, but
# the media no longer occupy the host system volume (/SYSTEM/MEDIA).
OPTICAL_MEDIA = 'E:\\'
INSTALL_MEDIA_ISO = 'install-media.iso'


def media_optical(plan):
    return plan['media'].startswith(OPTICAL_MEDIA)


def installation_plans(root=ROOT, titles=None):
    """Cited proposals; unresolved screens cannot silently become runnable keys."""
    data = json.loads((Path(root) / INSTALL_PLANS).read_text())
    if titles is None:
        titles = json.loads((Path(root) / CATALOG).read_text())['titles']
    return check_installation_plans(data, titles)


def check_installation_plans(data, titles):
    """Validate an install20 document in memory (dos_calibrate.py promote
    checks its edited copy here before replacing the tracked file)."""
    require(isinstance(data, dict) and set(data) == {'schema_version', 'titles'} and type(data['schema_version']) is int and data['schema_version'] == 1, 'install plan schema')
    require(isinstance(data['titles'], list) and len(data['titles']) == len(titles), 'install plan census')
    plans = {}
    for plan in data['titles']:
        require(isinstance(plan, dict) and set(plan) == {'id', 'target', 'media', 'extract', 'sources', 'steps', 'comparison'}, 'install plan fields')
        require(plan['id'] not in plans, 'duplicate install plan')
        title = next((t for t in titles if t['id'] == plan['id']), None)
        require(title is not None and plan['target'] == 'C:\\GAME\\' + title['target'] and
                plan['media'] in ('D:\\SYSTEM\\MEDIA\\' + title['target'], OPTICAL_MEDIA + title['target']), 'install destination/media')
        require(not media_optical(plan) or (plan['extract'] or {}).get('format') != 'zip', 'a direct ZIP edition stays on D:')
        recipe = plan['extract']
        if recipe is None:
            require(plan['id'] in ('descent', 'descent2'), 'only SOW titles lack extraction')
        else:
            require(plan['id'] not in ('descent', 'descent2') and isinstance(recipe, dict), 'SOW exclusion')
            kind = recipe.get('format')
            fields = {'zip': {'format'}, 'zip-split': {'format', 'parts'},
                      'apogee-shr': {'format', 'member'}, 'zip-sfx': {'format', 'member'},
                      'lha-sfx': {'format', 'member', 'offset'}}
            require(kind in fields and set(recipe) == fields[kind], 'extraction recipe fields')
            if kind == 'zip-split':
                require(isinstance(recipe['parts'], list) and 1 < len(recipe['parts']) <= 8 and len(set(recipe['parts'])) == len(recipe['parts']), 'ordered split parts')
            for name in recipe.get('parts', []) + ([recipe['member']] if 'member' in recipe else []):
                dos_titles.dos_path(name)
                require('/' not in name, 'container basename')
            if kind == 'lha-sfx':
                require(type(recipe['offset']) is int and 0 <= recipe['offset'] < MAX_BYTES, 'LHA prefix offset')
        sources = plan['sources']
        require(isinstance(sources, list) and 1 <= len(sources) <= 8, 'per-title manual/readme citations')
        for source in sources:
            require(isinstance(source, dict) and set(source) == {'member', 'sha256', 'kind'}, 'source fields')
            require(isinstance(source['member'], str) and 1 <= len(source['member']) <= 128 and source['member'].isascii(), 'source member')
            require(isinstance(source['sha256'], str) and dos_titles.SHA.fullmatch(source['sha256']), 'source hash')
            require(source['kind'] in ('package-document', 'executable-help-needs-lead-inspection', 'installer-command-only'), 'source kind')
        steps = plan['steps']
        require(isinstance(steps, list) and [s.get('name') for s in steps] == ['desktop-dosvm', 'direct-zip' if plan['id'] in ('hexen', 'jazz') else 'original-installer', 'sound-setup', 'installed-return'], 'original installer/sound/return steps')
        for step in steps:
            # fx-calibrate-tool: dos_calibrate.py promote adds the lead-reviewed
            # keys of one exploration run; nothing else may mark a step calibrated.
            require(isinstance(step, dict) and step.get('status') in ('needs-lead-calibration', 'calibrated'), 'install step status')
            calibrated = step['status'] == 'calibrated'
            require(set(step) == {'name', 'command', 'status', 'screen', 'goal'} | ({'calibration'} if calibrated else set()), 'install step fields')
            require(all(isinstance(step[k], str) and step[k].strip() for k in ('screen', 'goal')), 'calibration screen/goal')
            if step['command'] is not None:
                require(isinstance(step['command'], str) and step['command'].startswith((plan['media'] + '\\', plan['target'] + '\\')), 'install command directory')
                dos_titles.dos_path(step['command'][3:].replace('\\', '/'))
            if calibrated:
                validate_install_calibration(step['calibration'])
        policy = plan['comparison']
        require(isinstance(policy, dict) and set(policy) == {'reference_only', 'installer_only', 'config'}, 'comparison fields')
        used = set()
        for names in policy.values():
            require(isinstance(names, list) and len(names) <= MAX_FILES, 'comparison names')
            for name in names:
                dos_titles.dos_path(name)
                require(name not in used and name != title['executable'], 'duplicate/game-executable comparison exception')
                used.add(name)
        plans[plan['id']] = plan
    return plans


def validate_install_calibration(calibration):
    """A promoted calibration (schema owned by dos_calibrate.py); keys only.
    It records reviewed installer input, independently of gameplay."""
    import dos_calibrate
    dos_calibrate.validate_promoted(calibration)


def validate_keys(keys):
    # Reuse the production acceptance qcode/chord grammar, not a second list.
    import acceptance
    require(isinstance(keys, list) and 1 <= len(keys) <= 64, '1..64 key chords')
    for key in keys:
        acceptance.chord(key)


def validate_inputs(inputs):
    """One game input phase: 1..64 key chords, optionally using
    {"key": chord, "hold": seconds} for an explicit physical hold, or separated
    by timed pauses {"wait": seconds} or bounded {"wait_screen": spec} visual
    barriers. Both wait without pressing keys. A screen
    fade or load is a timing fact, not a key event (Wolf3D drops keys pressed
    while it fades: IN_StartAck clears them), so the 64 limit counts keys only."""
    require(isinstance(inputs, list), 'game input list')
    import acceptance
    keys, waits = [], []
    for item in inputs:
        if not isinstance(item, dict):
            keys.append(item)
        elif set(item) == {'key', 'hold'}:
            require(type(item['hold']) in (int, float) and .01 <= item['hold'] <= 2,
                    'key hold is 0.01..2 seconds')
            keys.append(item['key'])
        elif set(item) == {'wait_screen'}:
            acceptance.validate_screen_wait(item['wait_screen'], 'DOS game input')
            waits.append(item['wait_screen']['timeout'])
        else:
            require(set(item) == {'wait'} and type(item['wait']) in (int, float) and 0 < item['wait'] <= MAX_WAIT,
                    'wait is {"wait": seconds}, 0..%d s with no key' % MAX_WAIT)
            waits.append(item['wait'])
    validate_keys(keys)
    require(sum(waits) <= MAX_WAITS, 'waits of one input phase at most %d s' % MAX_WAITS)


def validate_gameplay_note(value):
    if 'gameplay_note' in value:
        note = value['gameplay_note']
        require(isinstance(note, str) and note.isascii() and 20 <= len(note) <= 1000,
                'gameplay_note: 20..1000 ASCII characters')
    require('idle' not in value or 'gameplay_note' in value, 'safe idle requires gameplay_note')
    if 'idle' in value:
        require(value['idle'] == value['quit'][:len(value['idle'])]
                and len(value['idle']) < len(value['quit']),
                'safe idle must be a strict prefix of quit inputs')


def checkpoint_input(value):
    phase = value.get('begin') or value.get('enter', [])
    last = phase[-1] if phase else None
    return last.get('wait_screen') if isinstance(last, dict) and last.get('wait_screen', {}).get('checkpoint') else None


def validate_checkpoint_input(value, region=None):
    """A retained gameplay frame precedes live play and follows all entry input."""
    markers = [item['wait_screen'] for phase in ('start', 'enter', 'begin', 'play', 'idle', 'quit')
               for item in value.get(phase, []) if isinstance(item, dict)
               and item.get('wait_screen', {}).get('checkpoint')]
    if not markers:
        return
    checkpoint = checkpoint_input(value)
    require(len(markers) == 1 and checkpoint is markers[0],
            'checkpoint marker must be the final enter/begin input, exactly once')
    if region is not None:
        require(checkpoint['region'] == region, 'checkpoint marker must cover the complete gameplay region')


def start_step(title):
    """The optional `start` phase (lead 2026-10-30): some games wait for a key in text mode before
    they switch to graphics (Hexen demo: DOS/4GW "4 Level Demo Version. Press any key to
    continue."; Keen 4 and Bio Menace: the detection screen's "Ready - Press a Key"). Its input
    goes to the DOS Box window right after the VM is created and before the graphics wait;
    a title without `start` keeps its case unchanged."""
    if not title.get('start'):
        return []
    return [{'name': 'start-game', 'check': 'gameplay', 'actions': input_actions(title['start'])}]


MENU_MUSIC_BLOCKS = 20   # DMA blocks in one ~2 s cadence window: a continuing transfer, not a one-off effect


def menu_music_steps(title, role):
    """The optional `begin` phase (lead 2026-10-30): `enter` stops at the main menu; the menu's
    digital music must start (play_dma) and keep transferring through two cadence windows of at
    least MENU_MUSIC_BLOCKS blocks each, before any action that could trigger an effect; then
    `begin` goes from the menu into the game. Single-player only: the IPX roles replace `enter`
    with their own input. A title without `begin` keeps its case unchanged."""
    if role != 'single' or not title.get('begin'):
        return []
    music = (r'^\[vm-audio\] vm=<<game_vm>> cadence blocks=(?:[2-9]\d|[1-9]\d{2,}) late_acks=\d+ merged=\d+ .*$')
    return [{'name': 'menu-digital', 'check': 'sound', 'since': 'boot', 'timeout': 120,
             'wait': r'^\[vm-audio\] vm=<<game_vm>> play_dma=[15] hz=[1-9]\d* units=[1-9]\d*$'},
            {'name': 'menu-music-1', 'check': 'sound', 'timeout': 60, 'wait': music},
            {'name': 'menu-music-2', 'check': 'sound', 'timeout': 60, 'wait': music},
            {'name': 'begin-game', 'check': 'gameplay', 'settle': 5, 'actions': input_actions(title['begin'])}]


def input_actions(inputs):
    """Keep explicit holds local to their key; plain keys retain GAME_HOLD.

    Holds are host time, not a guarantee of an application sample. A wait
    presses no key and adds to the normal GAME_PAUSE after a key release.
    Visual barriers retain their specification and position in the sequence.
    """
    actions = []
    for item in inputs:
        if isinstance(item, dict) and 'key' in item:
            actions.append({'keys': [item['key']], 'pause': GAME_PAUSE, 'hold': item['hold']})
        elif isinstance(item, dict):
            actions.append({'sleep': item['wait']} if 'wait' in item else dict(item))
        elif actions and 'keys' in actions[-1] and actions[-1]['hold'] == GAME_HOLD:
            actions[-1]['keys'].append(item)
        else:
            actions.append({'keys': [item], 'pause': GAME_PAUSE, 'hold': GAME_HOLD})
    return actions


def validate_files(files):
    require(isinstance(files, list) and len(files) <= MAX_FILES, 'installed file count')
    seen = set(); total = 0
    for row in files:
        require(isinstance(row, dict) and set(row) == {'path', 'size', 'sha256'}, 'installed file fields')
        dos_titles.dos_path(row['path'])
        require(row['path'] not in seen and isinstance(row['sha256'], str) and dos_titles.SHA.fullmatch(row['sha256']), 'unique installed file/hash')
        require(type(row['size']) is int and 0 <= row['size'] <= MAX_BYTES, 'installed file size')
        seen.add(row['path']); total += row['size']
    require(total <= MAX_BYTES, 'installed bytes budget')


def validate_calibration(c):
    fields = {'image_sha256', 'profile', 'reviewer', 'single', 'host', 'join'}
    provenance = {'run_id', 'when', 'steps_identity', 'captures'}
    require(isinstance(c, dict) and set(c) - {'svga'} in (fields, fields | provenance, fields | {'roles'}, fields | provenance | {'roles'}), 'calibration fields')
    if 'run_id' in c:
        import dos_gameplay
        dos_gameplay.validate_provenance(c)
    require(isinstance(c['image_sha256'], str) and dos_titles.SHA.fullmatch(c['image_sha256']) and c['profile'] == 'qemu-t23' and isinstance(c['reviewer'], str) and c['reviewer'].strip(), 'calibration identity/reviewer')
    for role in ('single', 'host', 'join'):
        if c[role] is None:
            continue
        screen = c[role]
        require(set(screen) == {'region', 'sha256'}, 'gameplay region/hash')
        region = screen['region']
        require(isinstance(region, list) and len(region) == 4 and all(type(v) is int and 0 <= v <= 2048 for v in region) and min(region[2:]) > 0, 'nonempty gameplay region')
        require(isinstance(screen['sha256'], str) and dos_titles.SHA.fullmatch(screen['sha256']), 'gameplay hash')
    if 'svga' in c:
        # Lead-reviewed SVGA checkpoints (fx-dosvesa qualification, 2026-12-23): the
        # mode 13h region of 'single' lies on the 3D view in SVGA frames, so each
        # VESA recipe carries its own region/hash, keyed by mode, from a reviewed run.
        modes = {'%dx%d' % m for m in SVGA_MODES}
        require(isinstance(c['svga'], dict) and c['svga'] and set(c['svga']) <= modes, 'SVGA checkpoint modes')
        for key, screen in c['svga'].items():
            width, height = (int(n) for n in key.split('x'))
            require(isinstance(screen, dict) and set(screen) == {'region', 'sha256', 'run_id'}, 'SVGA checkpoint fields')
            region = screen['region']
            require(isinstance(region, list) and len(region) == 4 and all(type(v) is int and v >= 0 for v in region) and min(region[2:]) > 0
                    and region[0] + region[2] <= width and region[1] + region[3] <= height, 'SVGA checkpoint region inside ' + key)
            require(isinstance(screen['sha256'], str) and dos_titles.SHA.fullmatch(screen['sha256']), 'SVGA checkpoint hash')
            require(isinstance(screen['run_id'], str) and re.fullmatch(r'[0-9a-f]{8}', screen['run_id']), 'SVGA checkpoint run')
    if 'roles' in c:
        import dos_gameplay
        require(isinstance(c['roles'], dict) and c['roles'] and set(c['roles']) <= {'host', 'join'}, 'role calibrations')
        for role, record in c['roles'].items():
            dos_gameplay.validate_role_record(record, role)
            require(c[role] is not None, 'role provenance requires a checkpoint')


def title_for(identity, root=ROOT):
    titles, pins = load(root)
    title = next((t for t in titles if t['id'] == identity), None)
    require(title is not None, 'unknown title ' + str(identity))
    return title, next(p for p in pins['titles'] if p['id'] == identity)


def payload(title, pin, root=ROOT):
    """Only the lead's measured installed tree; never infer installer contents."""
    root = Path(root)
    if pin['status'] != 'pinned':
        raise EvidenceNotRun('archive_pin_pending: ' + title['id'])
    source = root / CACHE / pin['archive']
    # The old vendored pins need not be copied to the new cache.
    if not source.exists() and pin.get('package'):
        source = root / 'third_party/games' / pin['package'] / pin['archive']
    if not source.is_file():
        raise EvidenceNotRun('archive_absent: ' + title['id'])
    require(not source.is_symlink() and source.stat().st_size == pin['size'] and dos_fixtures.sha(source) == pin['sha256'], 'archive pin mismatch')
    if not title['terms_reviewed']:
        raise EvidenceNotRun('package_terms_review_pending: ' + title['id'])
    if not title['installed']['files']:
        raise EvidenceNotRun('installed_tree_pending: ' + title['id'])
    directory = root / title['installed']['directory']
    require(not (root / CACHE).is_symlink() and (root / CACHE).resolve().is_relative_to(root.resolve()), 'cache escape')
    require(directory.resolve().is_relative_to((root / CACHE).resolve()) and not directory.is_symlink(), 'installed tree escape')
    result = {}
    for row in title['installed']['files']:
        path = directory / row['path']
        require(path.resolve().is_relative_to(directory.resolve()) and not path.is_symlink(), 'installed file escape')
        if not path.is_file():
            raise EvidenceNotRun('installed_file_absent: ' + row['path'])
        require(path.stat().st_size == row['size'] and dos_fixtures.sha(path) == row['sha256'], 'installed pin mismatch: ' + row['path'])
        result[row['path']] = path
    require(title['executable'] in result, 'installed executable absent')
    return result


SVGA_MODES = ((640, 480), (800, 600), (1024, 768))


def gameplay_checkpoint(title, spec):
    """The reviewed region/hash for a case: per SVGA mode, else per role."""
    mode = spec.get('video_mode')
    if mode is not None:
        screen = title['calibration']['svga']['%dx%d' % tuple(mode)]
        return {'region': screen['region'], 'sha256': screen['sha256']}
    return title['calibration'][spec['role']]


def video_mode(spec):
    require(isinstance(spec, dict) and set(spec) in ({'title', 'role'}, {'title', 'role', 'video_mode'}), 'fixture title/role/video_mode')
    mode = spec.get('video_mode')
    if mode is not None:
        require(spec['title'] == 'duke3d' and spec['role'] == 'single' and
                isinstance(mode, list) and len(mode) == 2 and all(type(n) is int for n in mode) and
                tuple(mode) in SVGA_MODES, 'Duke3D SVGA mode')
    return mode


def svga_config(source, mode):
    """Change only the original game's screen keys in the private fixture.

    3D Realms CONFIG.C reads these three Screen Setup numeric keys.
    Preserve sound, input and all other installed settings byte for byte.
    """
    text = source if isinstance(source, bytes) else source.read_bytes()
    section = re.search(rb'(?im)^\[Screen Setup\][^\r\n]*\r?\n(.*?)(?=^\[|\Z)', text, re.S)
    require(section is not None, 'Duke3D Screen Setup section absent')
    block = section.group(1)
    for key, value in ((b'ScreenMode', 1), (b'ScreenWidth', mode[0]), (b'ScreenHeight', mode[1])):
        block, count = re.subn(rb'(?im)^(' + key + rb'[ \t]*=[ \t]*)[0-9]+',
                               lambda m: m[1] + str(value).encode('ascii'), block)
        require(count == 1, 'Duke3D missing/duplicate screen key: ' + key.decode())
    return text[:section.start(1)] + block + text[section.end(1):]


# fx-irq5fix: the installed trees were measured (fx-games20) while the DOS VM's Sound
# Blaster 16 was on IRQ 7 (BLASTER=A220 I7 ...), so every SETUP that stores the IRQ
# saved 7. Since fx-sbirq5 the card is on its factory IRQ 5; a game still configured
# for 7 opens IR7, the card's request waits masked on IR5 and the sound test fails,
# exactly as on an SB16 at 5 (upd12y acc-dos-duke3d: irq_wait irq=5 imr=ff78, DPMI
# exit 4c01). The private staged copy gets the value the same SETUP writes on the
# current image, in that SETUP's own field only; the measured pins stay as they are
# and an already re-measured tree (value 5) passes unchanged.
# docs/validation/fx-irq5fix.md lists the sources of each field.
def sb_factory_irq():
    """DOSVM_SB_IRQ of the VM model (this source tree, whatever data root a caller
    stages from), the IRQ CiukiDOS's BLASTER names."""
    text = (ROOT / 'src/kernel/vm/dosvm_audio_state.h').read_text()
    found = re.findall(r'(?m)^#define DOSVM_SB_IRQ (\d+)u\b', text)
    require(len(found) == 1, 'DOSVM_SB_IRQ not found once in dosvm_audio_state.h')
    return int(found[0])


def _text_irq(key, separator, count, sections=None):
    return {'kind': 'text', 'count': count, 'sections': sections,
            'pattern': rb'(?m)^(' + key + separator + rb')([0-9]+)(?=[ \t]*\r?$)'}


SAVED_SB_IRQ = {
    # Build CONFIG.C/config.c: SCRIPT_GetNumber("Sound Setup", "BlasterInterrupt").
    'duke3d': {'DUKE3D.CFG': _text_irq(rb'BlasterInterrupt', rb'[ \t]*=[ \t]*', 1, (b'Sound Setup',))},
    'shadowwarrior': {'SW.CFG': _text_irq(rb'BlasterInterrupt', rb'[ \t]*=[ \t]*', 1, (b'Sound Setup',))},
    # DMX defaults table (Heretic/Hexen M_MISC.C {"snd_sbirq", &snd_SBirq}); DOOM's is the same.
    'doom': {'DEFAULT.CFG': _text_irq(rb'snd_sbirq', rb'[ \t]+', 1)},
    'heretic': {'HERETIC.CFG': _text_irq(rb'snd_sbirq', rb'[ \t]+', 1)},
    'hexen': {'HEXEN.CFG': _text_irq(rb'snd_sbirq', rb'[ \t]+', 1)},
    # RT_CFG.C ReadUnsigned("SBIrq", &SBSettings.Interrupt) from SOUND.ROT.
    'rott': {'SOUND.ROT': _text_irq(rb'SBIrq', rb'[ \t]+', 1)},
    # MAIN/CONFIG.C "DigiIrq" (decimal) from descent.cfg -> HMI SOS wIRQ.
    'descent': {'DESCENT.CFG': _text_irq(rb'DigiIrq', rb'=', 1)},
    'descent2': {'DESCENT.CFG': _text_irq(rb'DigiIrq', rb'=', 1)},
    # SETUP.INI: the [Music] and [SoundFX] cards share the SB16 line.
    'raptor': {'SETUP.INI': _text_irq(rb'Irq', rb'=', 2, (b'Music', b'SoundFX'))},
    # DIGPAK (DIGPKAPI.DOC): file offset 108h is the IRQ word a setup program pokes;
    # SETUP copies SB16.COM (FFFFh there) to SOUNDRV.COM and writes the detected IRQ.
    'terminal': {'SOUNDRV.COM': {'kind': 'word', 'offset': 0x108, 'pristine': 'SB16.COM'}},
}


def _section_of(text, offset):
    heads = list(re.finditer(rb'(?m)^\[([^\]\r\n]+)\]', text[:offset]))
    return heads[-1].group(1) if heads else None


def factory_sb_irq(title_id, files):
    """{path: bytes} for the staged files whose saved Sound Blaster IRQ must follow the
    VM's factory line; {} when the title or its tree stores none (no saved file: the
    game asks BLASTER or its defaults) or the tree already says so. The old VM line
    (7) is the only value rewritten; any other value refuses."""
    spec = SAVED_SB_IRQ.get(title_id)
    if not spec:
        return {}
    want, old = sb_factory_irq(), 7
    changed = {}
    for path, rule in spec.items():
        if path not in files:
            continue
        source = files[path]
        data = source if isinstance(source, bytes) else Path(source).read_bytes()
        if rule['kind'] == 'word':
            off = rule['offset']
            require(len(data) >= off + 2, title_id + ': ' + path + ' too short for its IRQ word')
            pristine = files.get(rule['pristine'])
            if pristine is not None:
                base = pristine if isinstance(pristine, bytes) else Path(pristine).read_bytes()
                require(len(base) == len(data) and base[:off] == data[:off] and base[off + 2:] == data[off + 2:],
                        title_id + ': ' + path + ' differs from ' + rule['pristine'] + ' outside the IRQ word')
            value = struct.unpack_from('<H', data, off)[0]
            require(value in (old, want), title_id + ': ' + path + ' IRQ word %04Xh' % value)
            if value == old:
                changed[path] = data[:off] + struct.pack('<H', want) + data[off + 2:]
            continue
        matches = list(re.finditer(rule['pattern'], data))
        require(len(matches) == rule['count'], title_id + ': ' + path + ' IRQ entries: %d' % len(matches))
        if rule['sections'] is not None:
            require(sorted(_section_of(data, m.start()) or b'' for m in matches) == sorted(rule['sections']),
                    title_id + ': ' + path + ' IRQ entries outside their sections')
        values = {int(m.group(2)) for m in matches}
        require(values <= {old, want} and len(values) == 1, title_id + ': ' + path + ' IRQ values %s' % sorted(values))
        if values == {old}:
            out, last = [], 0
            for m in matches:
                out += [data[last:m.start(2)], str(want).encode('ascii')]
                last = m.end(2)
            changed[path] = b''.join(out) + data[last:]
    return changed


def precheck(spec, root=ROOT, image_sha256=None):
    video_mode(spec)
    require(spec['role'] in ('single', 'host', 'join'), 'fixture role')
    title, pin = title_for(spec['title'], root)
    files = payload(title, pin, root)
    c = title['calibration']
    if c is None or c[spec['role']] is None:
        raise EvidenceNotRun('gameplay_calibration_pending: ' + title['id'] + '/' + spec['role'])
    mode = spec.get('video_mode')
    if mode is not None and '%dx%d' % tuple(mode) not in c.get('svga', {}):
        raise EvidenceNotRun('gameplay_calibration_pending: %s/svga-%dx%d' % (title['id'], *mode))
    # Lead decision 2026-11-08 (owner: calibrate once, not per image): a reviewed calibration is the
    # recipe plus its checkpoint; the gameplay step compares the live frame with that checkpoint on
    # every image, so the calibration is no longer bound to the image it was recorded on. Recalibrate
    # only when a recipe changes or its gameplay step fails. `image_sha256` stays for callers' records.
    del image_sha256
    if spec['role'] != 'single':
        lan = title['lan']
        if lan is None or lan[spec['role'] + '_args'] is None or lan[spec['role'] + '_input'] is None or lan[spec['role'] + '_executable'] is None:
            raise EvidenceNotRun('ipx_host_join_calibration_pending: ' + title['id'])
        require(lan[spec['role'] + '_executable'] in files, 'installed LAN driver absent')
        network_setup(title, spec['role'], files)
    return title, pin, files


# Gameplay staging (lead decision 2026-10-30, option A of fx-acccases follow-up): the
# pinned installed tree lies read-only on D: (the system view, as fx-calstage stages
# installer media); G20RUN.BAT copies it to the user's C:\\GAME\\<DIR> through DOS, so the
# kernel writes the desktop C: journal over the untouched (possibly cut) base, then runs
# the game. See docs/validation/fx-calibrate-tool.md "Gameplay staging".
MEDIA = '/SYSTEM/MEDIA/'


def media_dos(title):
    return 'D:' + (MEDIA + title['target']).replace('/', '\\')


def shortcut(title, role):
    # CiukiOS CIUKLNK3 (apps/desktop/shell_link.h), not MS-SHLLINK.
    # Each private overlay has one "Trial" entry, with a unique mnemonic.
    # apps/dosbox/autorun.h types a drive-qualified program as "D:", "CD <dir>", "<file>".
    args = '"--name=' + title['name'] + '" ' + ('--network=ipx ' if role != 'single' else '')
    args += '"' + media_dos(title) + '\\G20RUN.BAT"'
    fields = ['Trial ' + title['name'], '/Programs/dosbox', args, '', '']
    parts = [f.encode('utf-8') for f in fields]
    return b'CIUKLNK3' + struct.pack('<7Ii', 1, 0, *(len(p) for p in parts), 0) + b''.join(parts)


def ownership_batch(title, target, files):
    """Publish an exact DOS ownership record after a successful installation.

    The caller supplies the actual destination, including a user-selected root.
    Unlisted/shared files are retained. Temporary metadata is renamed last.
    """
    return ('\r\n'.join(['@ECHO OFF'] + ownership_lines(title, target, files)) + '\r\n').encode('ascii')


def ownership_lines(title, target, files):
    """The commands of ownership_batch without its @ECHO OFF, for embedding in a
    batch that already turned echo off (G20RUN.BAT, CALCOPY.BAT)."""
    target = target.upper()
    component = r'[A-Z0-9_~-]{1,8}(?:\.[A-Z0-9_~-]{1,3})?'
    require(re.fullmatch(r'C:\\(?:' + component + r'(?:\\' + component + r')*)?', target),
            'ownership target must be a canonical C: DOS path')
    identity = title['target'].upper()
    require(re.fullmatch(r'[A-Z0-9_~-]{1,8}', identity), 'ownership record id')
    paths = sorted({(target.rstrip('\\') + '\\' + name.replace('/', '\\')).upper() for name in files})
    require(paths and len(paths) <= 1024 and len(paths) == len(files), 'ownership file count/duplicates')
    for owned in paths:
        require(re.fullmatch(r'C:\\' + component + r'(?:\\' + component + r')*', owned), 'ownership DOS filename')
        require(not any(owned == base or owned.startswith(base + '\\') for base in
                        (r'C:\SYSTEM', r'C:\WINDOWS', r'C:\DOS', r'C:\CIUKOWN', r'C:\COMMAND.COM', r'C:\CONFIG.SYS', r'C:\AUTOEXEC.BAT')),
                'ownership system path')
    record = 'C:\\CIUKOWN\\' + identity
    lines = ['IF NOT EXIST C:\\CIUKOWN\\NUL MD C:\\CIUKOWN',
             'IF EXIST ' + record + '.OWN GOTO OWNEND']
    lines += ['IF NOT EXIST ' + owned + ' GOTO OWNFAIL' for owned in paths]
    # A refused truncate must never publish a stale record from an earlier
    # attempt. DEL's status is shell-specific; verify the namespace itself.
    lines += ['IF EXIST ' + record + '.TMP DEL ' + record + '.TMP',
              'IF EXIST ' + record + '.TMP GOTO OWNFAIL']
    # FreeCOM deliberately preserves ERRORLEVEL for ECHO. A successful
    # redirect must not inherit a previous installer's nonzero exit status.
    # REN does set its own status; check it and publication independently.
    lines += ['ECHO CIUKDOS1>' + record + '.TMP',
              'IF NOT EXIST ' + record + '.TMP GOTO OWNFAIL',
              'ECHO ' + target + '>>' + record + '.TMP']
    for owned in paths:
        lines += ['ECHO O\t' + owned + '>>' + record + '.TMP']
    lines += ['REN ' + record + '.TMP ' + identity + '.OWN', 'IF ERRORLEVEL 1 GOTO OWNFAIL',
              'IF NOT EXIST ' + record + '.OWN GOTO OWNFAIL',
              'ECHO CiukiOS ownership registered', 'GOTO OWNEND', ':OWNFAIL',
              'ECHO CiukiOS ownership registration failed', ':OWNEND']
    require(all(len(line) <= 120 for line in lines), 'ownership command tail')
    return lines


def batch(title, role, files=()):
    """G20RUN.BAT on D:: create C:\\GAME\\<DIR> (and its subdirectories), copy every pinned
    file from the read-only media to it, then start the game from C:. Exact names from
    the pins, one COPY per file (no wildcards, no XCOPY in the DOS base)."""
    args = '' if role == 'single' else title['lan'][role + '_args']
    executable = title['executable'] if role == 'single' else title['lan'][role + '_executable']
    target = 'C:\\GAME\\' + title['target']
    folders = {'C:\\GAME', target}
    for name in files:
        parent = Path(name).parent
        while str(parent) != '.':
            folders.add(target + '\\' + str(parent).replace('/', '\\')); parent = parent.parent
    lines = ['@ECHO OFF', 'C:']
    lines += ['IF NOT EXIST ' + f + '\\NUL MD ' + f for f in sorted(folders, key=lambda f: (f.count('\\'), f))]
    source = media_dos(title)
    for name in sorted(files):
        dos = name.replace('/', '\\')
        line = 'COPY /B ' + source + '\\' + dos + ' ' + target + '\\' + dos + ' > NUL'
        require(len(line) <= 120, 'copy line exceeds the DOS command tail: ' + name)
        lines.append(line)
    if files:
        lines += ownership_lines(title, target, files)
    lines += ['CD \\GAME\\' + title['target'], executable + (' ' + args if args else '')]
    return ('\r\n'.join(lines) + '\r\n').encode('ascii')


def network_setup(title, role, files):
    """COMMIT's script format (pinned SETMAIN's WriteCommitFile and BUILD notes).
    These bytes exist only in the private staged media and the guest's copy.
    ~ selects a free interrupt vector; SETMAIN's default socket is 0x8849.
    """
    launch = {'duke3d': 'DUKE3D.EXE', 'shadowwarrior': 'SW.EXE', 'terminal': 'TV.EXE'}
    if role == 'single' or title['id'] not in launch or 'COMMIT.DAT' in files:
        return {}
    require(role in ('host', 'join'), 'network setup role')
    require('COMMIT.EXE' in files and launch[title['id']] in files, 'COMMIT driver/game missing from pins')
    ident = title['id']
    # Keep the full SETUP record, including the unused serial/modem fields;
    # values are the pinned CFG defaults, never host connection settings.
    lines = ['[Commit]', 'COMMTYPE = 3', 'NUMPLAYERS = 2', 'PAUSE = 0', 'VECTOR = ~',
             'SOCKETNUMBER = 34889', 'INITSTRING = "ATZ"',
             'HANGUPSTRING = "' + ('ATH0' if ident == 'terminal' else 'ATH0=0') + '"',
             'PHONENUMBER = ""', 'LAUNCHNAME = "' + launch[ident] + '"',
             'CONNECTTYPE = 0', 'USETONE = 1', 'COMPORT = 2', 'IRQNUMBER = ~',
             'UARTADDRESS = ~', 'PORTSPEED = ' + ('19200' if ident == 'shadowwarrior' else '9600'), 'SHOWSTATS = 0']
    if ident != 'terminal':
        lines.append('SETUPFILE = "' + ('SW.CFG' if ident == 'shadowwarrior' else 'DUKE3D.CFG') + '"')
    return {'COMMIT.DAT': ('\r\n'.join(lines) + '\r\n').encode('ascii')}


def partition(image):
    with Path(image).open('rb') as stream:
        mbr = stream.read(512)
    require(len(mbr) == 512 and mbr[510:] == b'\x55\xaa' and mbr[450] in (0x0b, 0x0c), 'canonical FAT32 partition')
    start, sectors = struct.unpack_from('<II', mbr, 454)
    require(start >= 1 and sectors > 0 and (start + sectors) * 512 <= Path(image).stat().st_size, 'partition bounds')
    return start * 512, sectors * 512


def nested_extent(volume):
    """Find the nested DOS base by following FAT entries, never fixed LBAs."""
    from win32_inventory import FatVolume
    with Path(volume).open('rb') as stream:
        fat = FatVolume(stream)
        first = 0
        for part in ('SYSTEM', 'DOS', 'UNIFIED.IMG'):
            rows = [e for e in fat.entries(first) if e[0].upper() == part]
            require(len(rows) == 1, 'nested DOS base path')
            name, attr, first, size, _ = rows[0]
            require(bool(attr & 16) == (part != 'UNIFIED.IMG'), 'nested path type')
        chain = fat.chain(first)
        require(chain == list(range(first, first + len(chain))) and size <= len(chain) * fat.cluster_bytes, 'nested DOS base must be contiguous')
        offset = fat.cluster_offset(first)
        boot = fat.read(offset, 512)
        require(boot[510:] == b'\x55\xaa' and boot[450] in (4, 6, 14), 'nested primary FAT16 partition')
        start, sectors = struct.unpack_from('<II', boot, 454)
        require(start and sectors and (start + sectors) * 512 <= size, 'nested partition bounds')
        return offset + start * 512, sectors * 512


# fx-dosc: a desktop DOS Box (a window without a Games title) keeps its C: in
# a sector journal in the user's profile, namespace 0 of src/kernel/vm/dos_save.c:
# C:\Windows\Profiles\<root>\Settings\DOS\G0K2<UNIFIED.SHA>.COW. The guest's
# FAT16 is UNIFIED.IMG with every committed record applied; writes never reach
# UNIFIED.IMG itself. Formats: docs/validation/f3-64-persistent-dos-saves.md.
JOURNAL_SECTORS = 262144                     # DOS_SAVE_SECTORS = DOSVM_SECTORS
JOURNAL_QUOTA = JOURNAL_SECTORS * 1024       # DOS_SAVE_DESKTOP_QUOTA


def journal_name(base_sha, game=0, kernel=2):
    require(re.fullmatch(r'[0-9a-f]{64}', base_sha or '') is not None, 'journal base SHA-256')
    return 'G%dK%d%s.COW' % (game, kernel, base_sha)


def replay_journal(data, base_sha, game=0, kernel=2):
    """The committed sectors of a dos_save journal, validated as dos_save_open
    does: the exact header identity, every record checksum and sector hash, and
    the chain digest of each commit. A tail after the last valid commit (a
    forced session end) is ignored. Returns ({lba: 512 bytes}, facts)."""
    sha = lambda b: hashlib.sha256(b).digest()
    header = bytearray(512)
    header[0:8] = b'CSAVE01\0'
    struct.pack_into('<IIII', header, 8, 1, game, kernel, JOURNAL_SECTORS)
    header[24:36] = b'DFV2-FAT16-1'
    header[64:129] = base_sha.encode('ascii') + b'\0'
    header[480:512] = sha(bytes(header[:480]))
    require(len(data) >= 1024 and data[:512] == bytes(header), 'journal header: another base, kernel or namespace')
    chain = hashlib.sha256(bytes(header))
    committed, sealed, at, size = 0, False, 512, len(data)
    while at <= size - 512:
        block = data[at:at + 512]
        if sha(block[:480]) != block[480:] or struct.unpack_from('<I', block, 8)[0] != at:
            break
        if block[:8] == b'CSDAT01\0':
            if size - at < 1024 or struct.unpack_from('<I', block, 12)[0] >= JOURNAL_SECTORS:
                break
            sector = data[at + 512:at + 1024]
            if sha(sector) != block[32:64]:
                break
            chain.update(block); chain.update(sector); at += 1024
        elif block[:8] == b'CSCOM01\0':
            if (struct.unpack_from('<I', block, 12)[0] != committed or struct.unpack_from('<I', block, 16)[0] > 1
                    or chain.copy().digest() != block[32:64]):
                break
            chain.update(block); at += 512
            committed, sealed = at, struct.unpack_from('<I', block, 16)[0] != 0
        else:
            break
    require(committed, 'journal without a valid commit')
    sectors, at = {}, 512
    while at < committed:
        if data[at:at + 8] == b'CSDAT01\0':
            sectors[struct.unpack_from('<I', data, at + 12)[0]] = bytes(data[at + 512:at + 1024]); at += 1024
        else:
            at += 512
    return sectors, {'committed': committed, 'sealed': sealed, 'tail': size - committed, 'rows': len(sectors)}


class MergedDisk:
    """Read-only stream of the desktop DOS Box's private disk: the base image
    region of an outer stream, the replayed sectors over it, zeros past a cut
    base (dosvm_disk.c read_sector_uncached)."""

    def __init__(self, stream, offset, size, sectors):
        self.stream, self.offset, self.size, self.sectors, self.pos = stream, offset, size, sectors, 0

    def seek(self, at, whence=0):
        self.pos = at if whence == 0 else self.pos + at if whence == 1 else JOURNAL_SECTORS * 512 + at
        return self.pos

    def tell(self):
        return self.pos

    def read(self, length=-1):
        end = JOURNAL_SECTORS * 512 if length < 0 else min(self.pos + length, JOURNAL_SECTORS * 512)
        out = bytearray()
        while self.pos < end:
            lba, skip = divmod(self.pos, 512)
            sector = self.sectors.get(lba)
            if sector is None:
                sector = bytes(512)
                if lba * 512 < self.size:
                    self.stream.seek(self.offset + lba * 512)
                    needed = min(512, self.size - lba * 512)
                    sector = self.stream.read(needed)
                    require(len(sector) == needed, 'short nested DOS base read')
                    sector += bytes(512 - needed)
            take = sector[skip:skip + end - self.pos]
            out += take; self.pos += len(take)
        return bytes(out)


def desktop_c(stream, base_sha=None, profile=None):
    """The C: a desktop DOS Box left in the outer system volume (a FAT stream:
    the run overlay's read-only partition slice): (MergedDisk, partition byte
    offset, facts) for win32_inventory.FatVolume, or None when no profile holds
    a journal for this base. base_sha asserts the verified base digest;
    profile ('U000003E8') selects one user when several have one."""
    from win32_inventory import FatVolume
    fat = FatVolume(stream)
    entries = fat.walk()
    image = entries.get('C:\\SYSTEM\\DOS\\UNIFIED.IMG')
    require(image is not None and not image['directory'], 'nested DOS base path')
    chain = fat.chain(image['first'])
    require(chain and chain == list(range(chain[0], chain[0] + len(chain)))
            and 0 < image['size'] <= min(len(chain) * fat.cluster_bytes, JOURNAL_SECTORS * 512),
            'nested DOS base must be contiguous')
    sidecar = entries.get('C:\\SYSTEM\\DOS\\UNIFIED.SHA')
    require(sidecar is not None and not sidecar['directory'] and sidecar['size'] == 65, 'UNIFIED.SHA format')
    sidecar_bytes = fat.content(sidecar)
    require(re.fullmatch(rb'[0-9a-f]{64}\n', sidecar_bytes) is not None, 'UNIFIED.SHA format')
    digest = hashlib.sha256()
    stream.seek(fat.cluster_offset(image['first']))
    remaining = image['size']
    while remaining:
        needed = min(65536, remaining)
        data = stream.read(needed)
        require(len(data) == needed, 'short nested DOS base read')
        digest.update(data)
        remaining -= needed
    actual_sha = digest.hexdigest()
    require(actual_sha == sidecar_bytes[:64].decode('ascii'), 'UNIFIED.SHA does not match base bytes')
    require(base_sha is None or base_sha == actual_sha, 'explicit base_sha does not match base bytes')
    base_sha = actual_sha
    name = journal_name(base_sha).upper()
    # Layout 0 roots are C:\WINDOWS\Profiles\U<uid>; layout 1 roots are
    # C:\CiukiOS\Users\<login> (img53L, native_paths).
    import native_paths
    layout = native_paths.from_fat(fat, entries)
    roots = ('C:\\WINDOWS\\PROFILES\\',) if not layout.layout else ('C:\\CIUKIOS\\USERS\\',)
    folders = None if profile is None else layout.profile_folders(profile)
    found = sorted(path for path in entries if path.startswith(roots)
                   and path.endswith('\\SETTINGS\\DOS\\' + name) and path.count('\\') == 6
                   and (folders is None or path.split('\\')[3] in folders))
    if not found:
        return None
    require(len(found) == 1, 'several profiles hold a desktop C: for this base: ' + ', '.join(found))
    record = entries[found[0]]
    require(record['size'] <= JOURNAL_QUOTA, 'journal larger than the desktop quota')
    sectors, facts = replay_journal(fat.content(record), base_sha)
    disk = MergedDisk(stream, fat.cluster_offset(image['first']), image['size'], sectors)
    disk.seek(0)
    mbr = disk.read(512)
    start = 0
    if mbr[510:] == b'\x55\xaa' and mbr[450] in (4, 6, 14):  # partition_dos_primary, as dosvm_disk/fx-4
        start, count = struct.unpack_from('<II', mbr, 454)
        require(start and count and start + count <= JOURNAL_SECTORS, 'nested partition bounds')
    facts.update(journal=record['path'], base_sha256=base_sha, journal_bytes=record['size'])
    return disk, start * 512, facts


def copy_files(volume, files, scratch, cancel_event=None):
    """mtools on an offline overlay slice. Verify every resulting byte.

    files are keyed by logical path; on a layout-1 image each lands at the
    physical path the kernel's views resolve it to (img53L, native_paths),
    never in a physical /Windows tree. Records keep the logical path."""
    import native_paths
    layout = native_paths.detect(volume)
    physical = {path: layout.physical(path) for path in files}
    require(len({p.casefold() for p in physical.values()}) == len(physical), 'fixture paths collide on this layout')
    dirs = set()
    for path in physical.values():
        parent = str(Path(path).parent)
        while parent not in ('/', '.'):
            dirs.add(parent); parent = str(Path(parent).parent)
    for folder in sorted(dirs, key=lambda d: (d.count('/'), d)):
        # mdir distinguishes an existing directory from a failed mkdir.
        try:
            dos_fixtures.run(['mdir', '-i', volume, '::' + folder + '/'])
        except ValueError:
            dos_fixtures.run(['mmd', '-i', volume, '::' + folder])
    records = []
    for path, source in sorted(files.items()):
        if cancel_event is not None and cancel_event.is_set():
            raise EvidenceError('LAN peer failed during fixture staging')
        data = source if isinstance(source, bytes) else source.read_bytes()
        temporary = Path(scratch) / 'stage-file.bin'
        try:
            temporary.write_bytes(data)
            dos_fixtures.run(['mcopy', '-o', '-i', volume, temporary, '::' + physical[path]])
            require(dos_fixtures.run(['mtype', '-i', volume, '::' + physical[path]]).stdout == data, 'fixture readback: ' + path)
        finally:
            temporary.unlink(missing_ok=True)
        records.append({'path': path, 'size': len(data), 'sha256': hashlib.sha256(data).hexdigest()})
    return records


def stage_install_media(host, title, pin, plan, members, image, overlay, directory, root=ROOT):
    """Original installer media in read-only DOS D:, never in the DOS base.

    See docs/validation/fx-calstage.md for drive and credential-policy evidence.
    Both the archive members and the existing base identity are read back.
    """
    from win32_inventory import FatVolume
    directory = dos_fixtures.check_output(directory, root)
    require(Path(overlay).resolve().is_relative_to(directory) and Path(overlay).suffix == '.qcow2',
            'stage into the run overlay only')
    optical = media_optical(plan)
    direct = plan['steps'][1]['name'] == 'direct-zip'
    require(not direct or plan['extract'] == {'format': 'zip'}, 'direct ZIP exception only for direct ZIP editions')
    folder = '/SYSTEM/MEDIA/' + title['target']
    files = {folder + '/' + name: data for name, data in members.items()}
    require('OWNREG.BAT' not in members, 'reserved ownership registration batch')
    pinned = [f['path'] for f in title['installed']['files']]
    if not direct and pinned:
        # Original-installer media only: the exact list is the measured install pin,
        # which does not exist yet while the installer is explored for the first
        # time (calibration runs before pin-installed); such a run publishes no
        # record and the C:\GAME\<DIR> inferred discovery applies. A direct ZIP
        # edition registers its members in CALCOPY.BAT below instead.
        files[folder + '/OWNREG.BAT'] = ownership_batch(title, plan['target'], pinned)
    if direct:
        require('CALCOPY.BAT' not in members, 'reserved direct ZIP copy batch name')
        target = plan['target']
        parents = {'C:\\GAME', target}
        for name in members:
            path = Path(name).parent
            while str(path) != '.':
                parents.add(target + '\\' + str(path).replace('/', '\\'))
                path = path.parent
        commands = ['@ECHO OFF']
        commands += ['IF NOT EXIST ' + path + '\\NUL MD ' + path
                     for path in sorted(parents, key=lambda p: (p.count('\\'), p))]
        commands += ['COPY /B ' + plan['media'] + '\\' + name.replace('/', '\\') + ' ' +
                     target + '\\' + name.replace('/', '\\') for name in sorted(members)]
        commands += ownership_lines(title, target, members)
        files[folder + '/CALCOPY.BAT'] = ('\r\n'.join(commands) + '\r\n').encode('ascii')
    offset, size = partition(image)
    with host.export_writable(overlay, directory, offset, size) as volume:
        import native_paths
        layout = native_paths.detect(volume)
        with open(volume, 'rb') as stream:
            existing = FatVolume(stream).walk()
        require(('C:' + layout.physical(folder).replace('/', '\\')).upper() not in existing,
                'D:\\SYSTEM\\MEDIA\\' + title['target'] + ' already exists in the system volume of the canonical image')
        base_sha = dos_fixtures.stream_sha(['mtype', '-i', volume, '::' + layout.physical('/SYSTEM/DOS/UNIFIED.IMG')])
        require(dos_fixtures.run(['mtype', '-i', volume, '::' + layout.physical('/SYSTEM/DOS/UNIFIED.SHA')]).stdout ==
                (base_sha + '\n').encode(), 'UNIFIED.SHA does not match base bytes')
        if not optical:
            records = copy_files(volume, files, directory)
        dos_fixtures.run(['fsck.fat', '-n', volume])
    record = {'title': title['id'], 'archive': pin['archive'], 'archive_sha256': pin['sha256'], 'members': len(members),
              'media': plan['media'], 'direct_zip': direct, 'base_sha256': base_sha,
              'redistribution': 'private-test-only'}
    if optical:
        cd = {'/' + title['target'] + path[len(folder):]: data for path, data in files.items()}
        record['optical'] = install_media_iso(directory, title['target'], cd)
        records = record['optical']['files']
    record['files'] = records
    return record


def install_media_iso(directory, label, files):
    """fx-acc28: the installer media as a level-1 ISO 9660 CD (8.3 names, no
    Rock Ridge or Joliet) in the run directory, attached by acceptance.qemu_args
    as ciuki-optical. Independently extracted again by xorriso and compared."""
    import iso_fixtures
    directory = Path(directory)
    image = directory / INSTALL_MEDIA_ISO
    source, extracted = directory / 'install-media-source', directory / 'install-media-extracted'
    require(not image.exists() and not source.exists() and not extracted.exists(), 'install media already staged')
    try:
        records = []
        for path, data in sorted(files.items()):
            name = path.lstrip('/')
            dos_titles.dos_path(name)
            target = source / name
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes(data)
            records.append({'path': 'E:/' + name, 'size': len(data), 'sha256': hashlib.sha256(data).hexdigest()})
        for p in [*source.rglob('*'), source]:
            os.utime(p, (iso_fixtures.EPOCH, iso_fixtures.EPOCH))
        dos_fixtures.run(['xorriso', '-as', 'mkisofs', '-iso-level', '1', '--norock', '-V', label[:32],
                          '--modification-date=' + iso_fixtures.DATE, '--set_all_file_dates', iso_fixtures.DATE,
                          '-uid', '0', '-gid', '0', '-o', str(image), str(source)])
        extracted.mkdir()
        dos_fixtures.run(['xorriso', '-osirrox', 'on', '-indev', str(image), '-extract', '/', str(extracted)])
        for path, data in files.items():
            require((extracted / path.lstrip('/')).read_bytes() == data, 'install media readback: ' + path)
    finally:
        shutil.rmtree(source, ignore_errors=True)
        # xorriso extracts with the CD's read-only modes.
        for p in [extracted, *extracted.rglob('*')] if extracted.exists() else []:
            os.chmod(p, 0o700 if p.is_dir() else 0o600)
        shutil.rmtree(extracted, ignore_errors=True)
    return {'image': INSTALL_MEDIA_ISO, 'size': image.stat().st_size, 'sha256': hashlib.sha256(image.read_bytes()).hexdigest(),
            'files': records}


def stage(host, spec, image, overlay, directory, root=ROOT, identity=None, cancel_event=None, *, calibrating=False, calibration_steps=None):
    """Lead runtime only: no whole-image copy, no rebuild, no canonical write."""
    if calibrating:
        require(set(spec) == {'title', 'role'} and spec['role'] in ('single', 'host', 'join'), 'gameplay exploration role')
        title, pin = title_for(spec['title'], root)
        files = payload(title, pin, root)
        if spec['role'] != 'single':
            import dos_gameplay
            require(calibration_steps is not None and calibration_steps.get('role') == spec['role'], 'IPX exploration steps required')
            dos_gameplay.validate_steps(calibration_steps, title)
            require(calibration_steps['executable'] in files, 'installed LAN driver absent')
            title = dos_gameplay.with_inputs(title, calibration_steps)
    else:
        title, pin, files = precheck(spec, root, dos_fixtures.sha(image))
    verify_extender(title, pin, files)
    directory = dos_fixtures.check_output(directory, root)
    require(Path(overlay).resolve().is_relative_to(directory) and Path(overlay).suffix == '.qcow2', 'run overlay only')
    require('G20RUN.BAT' not in files, 'reserved fixture batch name')
    folder = MEDIA + title['target']
    files = {**files, **network_setup(title, spec['role'], files)}
    files.update(factory_sb_irq(title['id'], files))   # fx-irq5fix
    mode = video_mode(spec)
    if mode is not None:
        require('DUKE3D.CFG' in files, 'Duke3D installed configuration absent')
        files['DUKE3D.CFG'] = svga_config(files['DUKE3D.CFG'], mode)
    staged = {folder + '/' + path: source for path, source in files.items()}
    staged[folder + '/G20RUN.BAT'] = batch(title, spec['role'], files)
    staged['/Windows/Start Menu/Programs/Games/Trial.lnk'] = shortcut(title, spec['role'])
    if identity is not None:
        require(isinstance(identity, bytes) and len(identity) == 16 and any(identity), 'LAN host identity')
        staged['/System/NETID.BIN'] = identity
    offset, size = partition(image)
    from win32_inventory import FatVolume
    with host.export_writable(overlay, directory, offset, size) as volume:
        import native_paths
        layout = native_paths.detect(volume)
        with open(volume, 'rb') as stream:
            require(('C:' + layout.physical(folder).replace('/', '\\')).upper() not in FatVolume(stream).walk(),
                    media_dos(title) + ' already exists in the system volume of the canonical image')
        # The base and its sidecar are only read: the DOS Box's C: writes go to the
        # desktop journal (fx-dosc); a cut base (fx-calstage) stays as shipped.
        base_sha = dos_fixtures.stream_sha(['mtype', '-i', volume, '::' + layout.physical('/SYSTEM/DOS/UNIFIED.IMG')])
        require(dos_fixtures.run(['mtype', '-i', volume, '::' + layout.physical('/SYSTEM/DOS/UNIFIED.SHA')]).stdout ==
                (base_sha + '\n').encode(), 'UNIFIED.SHA does not match base bytes')
        records = copy_files(volume, staged, directory, cancel_event)
        dos_fixtures.run(['fsck.fat', '-n', volume])
    from dos_extender_matrix import MANIFEST, digest
    return {'title': title['id'], 'role': spec['role'], 'archive_sha256': pin['sha256'], 'media': media_dos(title),
            'matrix_sha256': digest((root / MANIFEST).read_bytes()),
            'base_sha256': base_sha, 'redistribution': 'private-test-only', 'files': records}


def verify_copied(host, image, overlay, directory, spec, root=ROOT):
    """After the verified teardown: the pinned tree that G20RUN.BAT copied must be
    in the desktop C: journal (desktop_c over the base, as dos_calibrate's
    extract_installed reads it). Byte-identical except the files the plan's
    comparison names as configuration or installer output (the game may rewrite
    them); files the game added are reported. Raises ValueError on a missing or
    changed file, or without a journal."""
    from win32_inventory import FatVolume
    title, _ = title_for(spec['title'], root)
    plan = installation_plans(root)[title['id']]
    mutable = set(plan['comparison']['config']) | set(plan['comparison']['installer_only'])
    offset, size = partition(image)
    with host.export_readonly(overlay, directory, offset, size) as view:
        with open(view, 'rb') as stream:
            found = desktop_c(stream)
            require(found is not None, 'no desktop C: journal: G20RUN.BAT never wrote C:')
            disk, part_offset, facts = found
            volume = FatVolume(disk, part_offset)
            entries = volume.walk()
            prefix = 'C:\\GAME\\' + title['target'] + '\\'
            present = {key[len(prefix):].replace('\\', '/'): record for key, record in entries.items()
                       if key.startswith(prefix) and not record['directory']}
            missing, changed, rewritten = [], [], []
            for row in title['installed']['files']:
                record = present.get(row['path'].upper())
                if record is None:
                    missing.append(row['path']); continue
                if hashlib.sha256(volume.content(record)).hexdigest() != row['sha256']:
                    (rewritten if row['path'] in mutable else changed).append(row['path'])
            for name, content in network_setup(title, spec['role'], {r['path'] for r in title['installed']['files']}).items():
                record = present.get(name)
                if record is None:
                    missing.append(name)
                elif volume.content(record) != content:
                    changed.append(name)
    pinned = {row['path'].upper() for row in title['installed']['files']}
    added = sorted(path for path in present if path not in pinned)
    require(not missing and not changed, 'installed tree on C: differs from the pins: missing %s, changed %s' % (missing, changed))
    return {'title': title['id'], 'files': len(pinned), 'rewritten_config': sorted(rewritten), 'added': added,
            'journal': facts['journal'], 'committed': facts['committed'], 'sealed': facts['sealed']}


def fetch(title, pin, root=ROOT, lead_pin=False):
    """Fetch explicitly; the normal path requires a pre-existing digest."""
    root = Path(root); cache = root / CACHE; cache.mkdir(parents=True, exist_ok=True)
    require(not cache.is_symlink() and cache.resolve().is_relative_to(root.resolve()), 'cache escape')
    if pin['status'] != 'pinned' and not lead_pin:
        raise EvidenceNotRun('lead-pins: use --lead-pin after checking the publisher URL')
    target = cache / pin['archive']; temp = cache / (pin['archive'] + '.download')
    require(not target.is_symlink() and not temp.exists(), 'unsafe/existing download temporary')
    try:
        # gamers.org answers 403 to the default Python-urllib agent.
        request = urllib.request.Request(pin['url'], headers={'User-Agent': 'CiukiOS-dos-games/1'})
        with urllib.request.urlopen(request, timeout=30) as source, temp.open('xb') as out:
            total = 0
            while block := source.read(65536):
                total += len(block); require(total <= MAX_BYTES, 'download budget'); out.write(block)
        digest = dos_fixtures.sha(temp)
        if pin['status'] == 'pinned':
            require(total == pin['size'] and digest == pin['sha256'], 'download pin mismatch')
        else:
            require(lead_pin and total > 0, 'empty download')
            pin.update(size=total, sha256=digest, status='pinned')
            data = json.loads((root / PINS).read_text())
            data['titles'] = [pin if p['id'] == pin['id'] else p for p in data['titles']]
            (root / PINS).write_text(json.dumps(data, indent=2) + '\n')
            source = root / pin.get('provenance', pin['licence']['source'])
            upstream = json.loads(source.read_text()); upstream.update(size=total, sha256=digest, status='pinned')
            source.write_text(json.dumps(upstream, indent=2) + '\n')
        temp.replace(target)
    finally:
        temp.unlink(missing_ok=True)
    return {'id': title['id'], 'size': total, 'sha256': digest, 'path': str(target)}


# fx-stuckfire r2 (lead decision 1): the DOS VM's input record
# ([dosvm] input-audit, src/kernel/vm/dosvm_kbd.c, written at each focus loss,
# full-screen return and at the end) fails a game case when a mouse-button
# release was refused, a key break was dropped by a full keyboard, or a key or
# button stayed held that the device no longer holds (a lost release).
INPUT_AUDIT_FORBID = [
    r'^\[dosvm\] input-audit vm=\d+ gen=\d+ at=\w+ part=mouse .* refused=(?!0/0/0 )',
    r'^\[dosvm\] input-audit vm=\d+ gen=\d+ at=\w+ part=keyloss forced=\S+ dropped=(?!0/0/0 )',
    r'^\[dosvm\] input-audit vm=\d+ gen=\d+ at=\w+ part=(?:mouse|keyloss) .* held_end=[1-9]',
]
GAME_HOLD = 0.2   # seconds a game key stays down (acceptance KEY_HOLD is 0.06)
GAME_PAUSE = 1    # seconds after each game key
MAX_WAIT = 120    # one timed pause with no key
MAX_WAITS = 600   # all timed pauses of one input phase


def acceptance_case(title, role='single', mode=None):
    """One menu launch and natural return; no kill can substitute for quitting."""
    if role != 'single':
        import dos_gameplay
        record = (title.get('calibration') or {}).get('roles', {}).get(role)
        if record:
            title = dos_gameplay.with_inputs(title, record['steps'])
        else:
            title = {**title, 'enter': (title['lan'] or {}).get(role + '_input') or title['enter']}
        # Single-player menus do not stop network combat. Keep the full quit
        # route below, but never move its opening into the network play phase.
        title = {k: v for k, v in title.items() if k not in ('idle', 'gameplay_note')}
    ident = title['id']
    base = {'id': 'acc-dos-' + ident + ('' if role == 'single' else '-' + role),
            'kind': 'acceptance', 'probe': 'acceptance', 'profile': 'qemu-t23', 'item': 3,
            'title': title['name'] + (' IPX ' + role if role != 'single' else ' full screen, sound and gameplay'),
            'timeout': 2400, 'expected': {'evidence_kind': 'acceptance'},
            'dos_game': {'title': ident, 'role': role}}
    if role != 'single':
        base['devices'] = {'network': 'i82559er'}
    fail = [r'^\[dosvm\] create refused ', r'^\[launch\] name=dosbox pid=\d+ error=',
            r'^\[dosvm\] fullscreen_(?:refused|transport_fault) vm=\d+ ',
            r'^\[dosvm\] lifecycle stage=stop vm=\d+ generation=\d+ reason=[234] ', *INPUT_AUDIT_FORBID]
    if mode is not None:
        video_mode({'title': ident, 'role': role, 'video_mode': mode})
        base['id'] += '-svga-%dx%d' % tuple(mode)
        base['title'] += ' VESA %dx%dx8' % tuple(mode)
        base['dos_game']['video_mode'] = mode
    base['forbid'] = fail
    steps = [
        {'template': 'boot', 'prefix': 'b1', 'check': 'boot', 'settle': 15},
        {'name': 'menu-refresh', 'check': 'menu', 'actions': [{'keys': ['ctrl+esc', 'p'], 'pause': 1}, {'sleep': 5}, {'keys': ['esc', 'esc']}]},
        {'name': 'launch', 'check': 'menu', 'actions': [{'keys': ['ctrl+esc', 'p', 'g', 'ret', 't', 'ret'], 'pause': 1}],
         'note': 'Start > Programs > Games > Trial ' + title['name'] + '; the only Trial entry in this private overlay'},
        {'name': 'vm', 'check': 'menu', 'timeout': 240,
         'wait': r'^\[launch-stage\] name=dosbox pid=(?P<game_pid>\d+) stage=vm-create window=' + re.escape(title['name']) + '$'},
        *start_step(title),
        {'name': 'graphics', 'check': 'fullscreen', 'timeout': 900,
         'wait': r'^\[dosvm\] fullscreen_request vm=(?P<game_vm>\d+) generation=(?P<game_gen>\d+) mode=\d+$'},
        {'name': 'fullscreen', 'check': 'fullscreen', 'timeout': 120,
         'wait': r'^\[dosvm\] fullscreen=1 vm=<<game_vm>> generation=<<game_gen>> mode=\d+$'},
        # DOS games poll their key state once per frame (Wolf3D's menu reads Keyboard[], not a
        # key buffer): a 60 ms press is missed under TCG (wolf3d gameplay c7bd00bf, 67674443:
        # one of five ups registered). Held 0.2 s, as the installer calibrations do.
        # Screen fades and loads are timed waits in the input list, not padding keys.
        {'name': 'enter-game', 'check': 'gameplay', 'settle': 5, 'actions': input_actions(title['enter'])},
        *menu_music_steps(title, role),
    ]
    if mode is not None:
        steps.append({'name': 'svga-mode', 'check': 'fullscreen', 'since': 'boot', 'timeout': 120,
                      'wait': r'^\[dosvm\] vbe_scanout vm=<<game_vm>> generation=<<game_gen>> width=%d height=%d bpp=8 pitch=\d+ bytes=\d+ provider=firmware$' % tuple(mode)})
    if title['audio'] in ('digital', 'both'):
        steps.append({'name': 'digital', 'check': 'sound', 'since': 'boot', 'timeout': 120,
                      'wait': r'^\[vm-audio\] vm=<<game_vm>> play_dma=[15] hz=[1-9]\d* units=[1-9]\d*$'})
    if title['audio'] in ('opl', 'both'):
        steps.append({'name': 'opl', 'check': 'sound', 'since': 'boot', 'timeout': 120,
                      'wait': r'^\[vm-audio\] vm=<<game_vm>> gen=<<game_gen>> opl_writes=[1-9]\d* key_writes=[1-9]\d*$'})
    if title['music'] == 'general-midi':
        steps.append({'name': 'midi', 'check': 'sound', 'since': 'boot', 'timeout': 120,
                      'wait': r'^\[vm-audio\] vm=<<game_vm>> gen=<<game_gen>> midi_bytes=[1-9]\d* note_ons=[1-9]\d*$'})
    if role != 'single':
        for event in ('tx', 'rx'):
            steps.append({'name': 'ipx-' + event, 'check': 'lan', 'since': 'boot', 'timeout': 180,
                          'wait': r'^\[dos-ipx\] vm=<<game_vm>> gen=<<game_gen>> event=' + event + r' count=[1-4] (?:bytes=\d+ )?src=[0-9a-f]{12} dst=[0-9a-f]{12}$'})
    steps += [
        {'name': 'gameplay', 'check': 'gameplay', 'settle': 10, 'screen': {'desktop': False},
         'note': 'precheck replaces this screen with the lead-reviewed gameplay region/hash for this image and role'},
        {'name': 'play', 'check': 'gameplay', 'timeout': dos_output.PLAY_TIMEOUT,
         'actions': input_actions(title['play']) + [{'sleep': 30}]},
        {'name': 'quit', 'check': 'exit', 'actions': input_actions(title['quit'])},
        {'name': 'returned', 'check': 'exit', 'timeout': 120,
         'wait': r'^\[console\] dosbox: program returned vm=<<game_vm>> generation=<<game_gen>> early=0$'},
        {'name': 'cleanup', 'check': 'cleanup', 'timeout': 120,
         'wait': r'^\[dosvm\] lifecycle stage=cleanup vm=<<game_vm>> generation=<<game_gen>> result=0 data_loss=0 retained=0$'},
        {'name': 'desktop', 'check': 'cleanup', 'settle': 3, 'dismiss_low_resources': 'cleanup',
         'screen': {'geometry': [1024, 768], 'desktop': True}},
    ]
    if title['coverage_targets']['mouse']:
        step = next(s for s in steps if s.get('name') == 'play')
        at = len(step['actions']) - 1   # after play inputs, before observation
        step['actions'].insert(at, {'mouse': {'dx': 40, 'dy': -12, 'button': 'left'}, 'pause': 1})
        step['actions'].insert(at + 1, {'mouse': {'dx': -40, 'dy': 12}, 'pause': 1})
    if 'idle' in title:
        # fx-swcal: brief live input, then a blocking game menu while the
        # unchanged delivered-audio window completes. Capture before opening
        # the menu, after mouse input, so review still proves live gameplay.
        step = next(s for s in steps if s.get('name') == 'play')
        step['actions'][-1:-1] = ([{'screendump': 'active-gameplay'}]
                                + input_actions(title['idle']))
        step['note'] = title['gameplay_note']
        next(s for s in steps if s.get('name') == 'quit')['actions'] = input_actions(
            title['quit'][len(title['idle']):])
    base['steps'] = steps
    return base


def compare_pinned(title, plan, actual):
    """Compare a replay to the installed pin with exact-name policy exceptions."""
    validate_files(actual)
    expected = {r['path']: r for r in title['installed']['files']}
    found = {r['path']: r for r in actual}
    policy = plan['comparison']
    errors = {'missing': sorted(expected.keys() - found.keys()),
              'unexpected': sorted(found.keys() - expected.keys() - set(policy['installer_only'])),
              'changed': sorted(n for n in expected.keys() & found.keys()
                                if expected[n] != found[n] and n not in policy['config'])}
    return {'status': 'FAIL' if any(errors.values()) else 'PASS', 'errors': errors, 'policy': policy}


def svga_cases(root=ROOT):
    title, _ = title_for('duke3d', root)
    return [acceptance_case(title, mode=list(mode)) for mode in SVGA_MODES]


def installation_case(title, plan):
    """Replay promoted inputs; unresolved titles retain their blocking proposal."""
    if all(p['status'] == 'calibrated' for p in plan['steps']):
        import dos_calibrate as cal
        phases = [p['calibration'] for p in plan['steps']]
        identity = ('image_sha256', 'profile', 'run_id', 'steps_identity', 'measured_seconds')
        require(all(all(p[k] == phases[0][k] for k in identity) for p in phases), 'install promotions must belong to one run')
        reviewed = [{**{k: row[k] for k in ('name', 'actions', 'settle', 'expectation')}, 'group': phase['name']}
                    for phase in plan['steps'] for row in phase['calibration']['steps']]
        case = cal.bootstrap(title['id'], any(s['expectation'] is not None for s in reviewed), media_optical(plan))
        # The replay's bound follows its promoted run (lead 2026-10-30): one and a half times the
        # measured session, at least the 2,400 s of the other acceptance cases, at most 7,200 s.
        case.update(id='acc-install-' + title['id'], title=title['name'] + ' original installation and sound setup', blocking=True,
                    timeout=install_timeout(phases[0]['measured_seconds']))
        case['dos_install'] = {'title': title['id'], **{k: phases[0][k] for k in identity}, 'steps': reviewed}
        return case
    citations = '; '.join(s['member'] + ' SHA-256 ' + s['sha256'] for s in plan['sources'])
    steps = [{'template': 'boot', 'prefix': 'b1', 'check': 'boot', 'settle': 15}]
    for proposed in plan['steps']:
        note = proposed['status'] + ': ' + proposed['screen'] + '. ' + proposed['goal']
        if proposed['command']:
            note += ' DOS command after the prompt is calibrated: ' + proposed['command']
        steps.append({'name': proposed['name'], 'check': 'install' if proposed['name'] != 'sound-setup' else 'sound',
                      'note': note + ' Sources: ' + citations})
    return {'id': 'acc-install-' + title['id'], 'kind': 'acceptance', 'probe': 'acceptance',
            'profile': 'qemu-t23', 'item': 3, 'timeout': 2400,
            'title': title['name'] + ' original installation and sound setup',
            'expected': {'evidence_kind': 'acceptance'},
            'pending': {'directive': 'fx-games20c', 'requires': [], 'blocking': True,
                        'reason': 'needs-lead-calibration: original installer, desktop DOS path, sound setup and natural return; see ' + INSTALL_PLANS},
            'steps': steps}


def install_timeout(measured):
    return min(7200, max(2400, math.ceil(1.5 * measured)))


def acceptance_cases(titles, root=ROOT):
    cases = [acceptance_case(t) for t in titles]
    for title in titles:
        if title['lan'] is not None:
            cases.append({'id': 'acc-ipx-' + title['id'], 'kind': 'acceptance', 'probe': 'acceptance',
                          'profile': 'qemu-t23', 'item': 3, 'timeout': 2400,
                          'title': title['name'] + ' two-guest IPX host/join',
                          'expected': {'evidence_kind': 'acceptance'},
                          'guests': [acceptance_case(title, role) for role in ('host', 'join')]})
    plans = installation_plans(root)
    cases += [installation_case(t, plans[t['id']]) for t in titles]
    import dos_extender_matrix
    cases += dos_extender_matrix.cases()
    return cases


def write_cases(path, titles, root=ROOT):
    """Replace generated objects in place; preserve other cases and formatting."""
    source = Path(path).read_text()
    suite = json.loads(source)
    generated = {c['id']: c for c in acceptance_cases(titles, root)}
    decoder = json.JSONDecoder()
    match = re.search(r'"cases"\s*:\s*\[', source)
    require(match is not None, 'suite cases array')
    at, edits = match.end(), []
    for case in suite['cases']:
        while source[at].isspace() or source[at] == ',':
            at += 1
        value, end = decoder.raw_decode(source, at)
        require(value == case, 'suite case boundary')
        replacement = generated.pop(case['id'], None)
        if replacement is not None and value != replacement:
            rendered = json.dumps(replacement, indent=1).replace('\n', '\n  ')
            edits.append((at, end, rendered))
        at = end
    if generated:
        rendered = ',\n'.join('  ' + json.dumps(c, indent=1).replace('\n', '\n  ') for c in generated.values())
        edits.append((at, at, (',\n' if suite['cases'] else '\n') + rendered))
    for start, end, value in reversed(edits):
        source = source[:start] + value + source[end:]
    Path(path).write_text(source)


def main(argv=None, root=ROOT):
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('action', choices=('validate', 'fetch', 'extract', 'pin-installed', 'compare-installed', 'write-cases'))
    ap.add_argument('--title'); ap.add_argument('--lead-pin', action='store_true')
    ap.add_argument('--archive-dir', type=Path, help='read-only pinned input cache for extract/compare-installed')
    ap.add_argument('--require-pins', action='store_true')
    args = ap.parse_args(argv)
    root = Path(root)
    require(args.archive_dir is None or args.action in ('extract', 'compare-installed'), '--archive-dir is only for extract/compare-installed')
    titles, pins = load(root)
    if args.action == 'write-cases':
        path = root / 'tests/suites/acc-t23.json'
        write_cases(path, titles, root)
        promoted = sum(all(s['status'] == 'calibrated' for s in p['steps']) for p in installation_plans(root).values())
        print('Wrote twenty gameplay cases, IPX pairs and twenty original-install/sound cases (%d promoted)' % promoted); return 0
    if args.action != 'validate':
        require(args.title is not None, 'explicit --title required')
        title, pin = title_for(args.title, root)
        if args.action == 'fetch':
            print(json.dumps(fetch(title, pin, root, lead_pin=args.lead_pin), indent=2)); return 0
        if args.action in ('extract', 'compare-installed'):
            plan = installation_plans(root)[title['id']]
            action = dos_game_extract.extract if args.action == 'extract' else dos_game_extract.compare_installed
            result = action(title, pin, plan, root, args.archive_dir)
            print(json.dumps(result, indent=2))
            return 1 if result.get('status') == 'FAIL' else 0
        files = dos_game_extract.scan_installed(title, root)
        validate_files(files)
        require(any(f['path'] == title['executable'] for f in files), 'executable missing')
        title['installed']['files'] = files
        data = {'schema_version': 1, 'titles': [title if t['id'] == title['id'] else t for t in titles]}
        (root / CATALOG).write_text(json.dumps(data, indent=2) + '\n')
        print('Pinned installed tree:', title['id'], len(files)); return 0
    if args.require_pins:
        for title in titles:
            pin = next(p for p in pins['titles'] if p['id'] == title['id'])
            payload(title, pin, root)
    print('PASS: twenty title definitions; %d lead-pins, %d installed trees pending' %
          (sum(p['status'] == 'lead-pins' for p in pins['titles']), sum(not t['installed']['files'] for t in titles)))
    return 0


if __name__ == '__main__':
    try:
        raise SystemExit(main())
    except (ValueError, OSError, EvidenceNotRun) as error:
        print(str(error), file=sys.stderr); raise SystemExit(1)
