#!/usr/bin/env python3
"""fx-calibrate-tool: scripted exploration of the twenty original DOS installers.

One unattended QEMU run plus a review replaces each interactive calibration
session of docs/validation/fx-games20.md (steps 3-5):

  generate  draft tests/dos-titles/calibrate/<id>.json from the playbooks
            docs/validation/fx-games20-playbook-{A,B}.md, every step
            "verified": false (host only; never overwrites a step file)
  validate  check the step files and tests/dos-titles/install20.json
  explore   the lead's QEMU run: the acceptance runner (run.py) on the
            canonical image, qemu-t23, a qcow2 overlay under build/test-runs/
            and the runner's capped scope; the pinned archive members staged
            at D:\\SYSTEM\\MEDIA\\<DIR>; a desktop DOS Box opened through Run; per step
            the keys/text through QMP, a settle (text match, quiet period or
            timeout; an unmatched settle is recorded, never fatal) and
            build/calibration/<id>/<nn>-<step>.{txt,png,log}; after the
            teardown C:\\GAME\\<DIR> is copied out of the overlay with the
            runner's FAT reader to build/downloads/dos-titles/<id>-installed
            and the pin-installed/compare-installed commands are printed
            (nothing is pinned)
  review    build/calibration/<id>/review.html, the screens in order
  promote   copy the confirmed keys of the reviewed run into install20.json
            (status calibrated, reviewer, date); never overwrites a step
            that is already calibrated

Captures are proposals for the lead's review, never acceptance evidence. Only
the pinned shareware/demo/freeware archives are staged; captures and installed
trees stay under build/. See docs/validation/fx-calibrate-tool.md.
"""
import argparse
from contextlib import ExitStack
import hashlib
import html
import json
import math
from pathlib import Path
import re
import shlex
import shutil
import subprocess
import runner_lifetime as lifetime
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
import acceptance  # noqa: E402
import dos_fixtures  # noqa: E402
import dos_game_extract as extract  # noqa: E402
import dos_keys  # noqa: E402
import dos_games as games  # noqa: E402
import dos_titles  # noqa: E402
import resources as res  # noqa: E402
from win32_inventory import FatVolume  # noqa: E402

ROOT = games.ROOT
PLANS = 'tests/dos-titles/calibrate'
OUTPUT = 'build/calibration'
SUITE = 'dos-calibration'
PROFILE = 'qemu-t23'
PLAYBOOKS = ('docs/validation/fx-games20-playbook-A.md', 'docs/validation/fx-games20-playbook-B.md')
NAME = re.compile(r'[a-z0-9-]{1,48}')
STEP_KEYS = {'name', 'group', 'screen', 'instruction', 'source_line', 'actions', 'settle', 'expectation', 'verified'}
SETTLE_KEYS = {'kind', 'seconds', 'timeout', 'changed'}
SETTLE_KINDS = ('text', 'quiet', 'timeout', 'idle')
ACTION_KEYS = {'keys', 'text', 'pause', 'hold'}
PASSING = ('matched', 'quiet', 'elapsed', 'idle')   # an `unmatched` or `not_run` step is never promoted
IDLE_RECORDS = 2        # consecutive perf records of a guest waiting for input (an `idle` settle)
MAX_STEPS = 160
MAX_ACTIONS = 32
MAX_SETTLE = 1800
# The case deadline (acceptance.validate_case maximum). The boot budget covers
# loader, kernel and desktop under TCG plus the Run dialog and the DOS Box.
CASE_TIMEOUT = 7200
BOOT_BUDGET = 1500
SAMPLE_PERIOD = 1.0     # one quiet-check sample per second (a 1024x768 PPM is 2.3 MB)
# fx-bioquiet: a VGA text screen runs two phase clocks, the cursor blink and the
# attribute blink (Attribute Mode Control bit 3), so a screen whose content does
# not change shows up to 2 x 2 states. Their period is guest time
# (src/kernel/vm/dosvm_internal.h DOSVM_CURSOR_TICKS/DOSVM_BLINK_TICKS: 1 s for
# both), the samples are host time, and under -icount the guest clock runs at a
# varying fraction of the host's (0.43-0.66 measured), so 1 Hz samples alias the
# cycle into any order. See docs/validation/fx-bioquiet.md.
TEXT_PHASES = 4
# The DOS window's mode records stop after this many per VM (src/kernel/vm/dosvm_vga.c
# DOSVM_WINDOW_VIDEO_RECORDS); after the last one the mode is no longer known.
VIDEO_RECORDS_MAX = 32
WINDOW = 'Calibration'  # the DOS Box title: a plain session, no game catalog command
BOOT_SETTLE = 15        # after the desktop's display record, as the DOS game cases
VM_SETTLE = 5           # after the DOS VM's first window record (CiukiDOS start)
EDIT_CLEAR = 40         # backspaces that clear an installer's default path
LOG_LINES = 4000        # serial lines kept per step excerpt
TEXT_MISSING = ('[DOS text buffer not captured: this image emits no [dos-calibrate] text records '
                '(see docs/validation/fx-calibrate-tool.md); review the PNG frame.]')
# Optional text records (not produced by the current image; see the validation
# document): "[user N] [dos-calibrate] vm=V gen=G frame=F begin columns=C rows=R",
# "... at=OFFSET hex=CELLS", "... end", "... unavailable" (graphics mode).
TEXT_RECORD = re.compile(r'^(?:\[user \d+\] )?\[dos-calibrate\] vm=(\d+) gen=(\d+) frame=(\d+) (.*)$')
# Existing kernel records (src/kernel/vm/dosvm_vga.c, dosvm.c).
VIDEO_RECORD = re.compile(r'^\[dosvm-window\] video vm=(\d+) gen=(\d+) vbe=([0-9a-f]+) width=(\d+) height=(\d+) text=([01])$')
FULLSCREEN_RECORD = re.compile(r'^\[dosvm\] fullscreen=([01]) vm=(\d+) generation=(\d+) ')
# The VM's periodic counters (src/kernel/vm/dosvm_perf.inc perf_periodic, every DOSVM_SERIAL_INTERVAL):
# idle_2f/idle_28 count the DOS idle interrupts of a prompt waiting for a line, idle_16 the
# INT 16h keyboard waits and no-key polls, idle_hlt a HLT with interrupts enabled (dosvm.c idle_wait).
PERF_RECORD = re.compile(r'^\[dosvm\] perf vm=(\d+) gen=(\d+) .* idle_2f=(\d+) idle_28=(\d+) idle_16=(\d+) idle_hlt=(\d+)$')
LIFECYCLE = re.compile(r'^\[dosvm\] lifecycle stage=(stop|cleanup) vm=(\d+) generation=(\d+) ')
STOP_RECORD = re.compile(r'^\[dosvm\] lifecycle stage=stop vm=(\d+) generation=(\d+) reason=(\d+) ')
CLEANUP_RECORD = re.compile(r'^\[dosvm\] lifecycle stage=cleanup vm=(\d+) generation=(\d+) result=(-?\d+) data_loss=(\d+) ')
DOSVM_EXIT = 0          # enum dosvm_reason (src/kernel/include/ciuki/dosvm.h): the guest left COMMAND.COM
# The orderly close (lead 2026-10-29): a final step that types EXIT closes the
# DOS Box; dosvm_disk_close seals the desktop C: journal between the stop and
# the cleanup record (src/kernel/vm/dosvm.c), so the step waits for both.
CLOSE_ACTIONS = ({'text': 'EXIT'}, {'keys': ['ret']})
# CP437 0x01-0x1F and 0x7F are glyphs on a VGA text screen, not controls.
# fx-upd12xfails round 2 (lead decision 1): the host holds a key 0.2 s, and
# under TCG the guest can read its make after the release (the make and
# break reach the VM in one batch); a game that samples a key-state table then
# never sees it (acc-install-wolf3d 1ca73a63 `y`, 6c526b60 `down`). The
# harness presses again only the key of a single-key step whose exposure
# record proves that (dos_keys.NEVER_SEEN) and whose screen has not left the
# previous step's final states; the product's key delivery is unchanged
# (docs/validation/fx-dukekeys.md). Each re-press is recorded with its record.
REPRESS_MAX = 2         # re-presses per step
# The VM prints a key's record at its next report, one DOSVM_SERIAL_INTERVAL
# (2 s of guest time) at most after the release: 3.1-6.3 s of host time at the
# measured guest/host rates 0.32-0.65. A passing settle waits for it this long.
REPRESS_RECORD_WAIT = 15.0
# A key the game saw changes the screen within this much host time (two samples).
REPRESS_LOOK = 2 * SAMPLE_PERIOD
CP437_LOW = ' ☺☻♥♦♣♠•◘○◙♂♀♪♫☼►◄↕‼¶§▬↨↑↓→←∟↔▲▼'


def require(ok, message):
    if not ok:
        raise ValueError('DOS calibration: ' + message)


def local(root, relative):
    """A path below the checkout; a symlink escape is refused."""
    root = Path(root).resolve()
    path = root / relative
    require(path.resolve().is_relative_to(root) and not any(p.is_symlink() for p in [path, *path.parents] if p.is_relative_to(root) and p != root),
            'output path escapes the checkout: ' + str(relative))
    return path


def canonical(value):
    return json.dumps(value, sort_keys=True, separators=(',', ':'))


def write_json(path, value):
    """Replace a JSON file atomically (indent 2, the format of install20.json)."""
    path = Path(path)
    temporary = path.with_name('.' + path.name + '.tmp')
    temporary.write_text(json.dumps(value, indent=2) + '\n')
    temporary.replace(path)


def utc_now():
    # Owner rule: the date comes from the system clock, never from memory.
    return lifetime.check_output(['date', '-u', '+%Y-%m-%dT%H:%M:%SZ'], text=True).strip()


# ---- step files ------------------------------------------------------------------

def check_actions(actions, where):
    """Keys and typed text only, in the acceptance runner's own grammar."""
    require(isinstance(actions, list) and len(actions) <= MAX_ACTIONS, where + ': at most %d actions' % MAX_ACTIONS)
    for action in actions:
        require(isinstance(action, dict) and set(action) <= ACTION_KEYS and ('keys' in action) != ('text' in action),
                where + ': an action is {"keys": [...]} or {"text": "..."} (pause, hold)')
        try:
            acceptance.validate_action(action, where)
        except res.Refusal as error:
            raise ValueError('DOS calibration: ' + str(error)) from error


def check_settle(settle, expectation, where):
    require(isinstance(settle, dict) and set(settle) == SETTLE_KEYS, where + ': settle kind, seconds, timeout, changed')
    require(settle['kind'] in SETTLE_KINDS, where + ': settle kind text|quiet|timeout')
    for key in ('seconds', 'timeout'):
        value = settle[key]
        require(type(value) in (int, float) and math.isfinite(value) and 0 < value <= MAX_SETTLE,
                '%s: settle %s 0..%d s' % (where, key, MAX_SETTLE))
    require(settle['seconds'] <= settle['timeout'], where + ': settle seconds <= timeout')
    require(type(settle['changed']) is bool, where + ': settle changed is a boolean')
    require(expectation is None or (isinstance(expectation, str) and 1 <= len(expectation) <= 80 and expectation.isascii()
                                    and expectation.isprintable()), where + ': expectation is null or 1..80 printable ASCII')
    require(settle['kind'] != 'text' or expectation is not None, where + ': a text settle needs an expectation')


def action_seconds(actions):
    total = 0.0
    for action in actions:
        if 'keys' in action:
            keys = action['keys'] if isinstance(action['keys'], list) else [action['keys']]
            total += len(keys) * (action.get('pause', acceptance.DEFAULT_PAUSE) + action.get('hold', acceptance.KEY_HOLD))
        else:
            total += len(action['text']) * (action.get('pause', acceptance.TEXT_PAUSE) + action.get('hold', acceptance.KEY_HOLD))
    return total


def validate(value, plan):
    """The step-file schema; the plan is the title's install20.json entry."""
    require(isinstance(value, dict) and set(value) == {'schema_version', 'title', 'profile', 'source', 'source_sha256', 'steps'},
            'step file fields: schema_version, title, profile, source, source_sha256, steps')
    require(type(value['schema_version']) is int and value['schema_version'] == 1, 'step file schema_version 1')
    require(value['title'] == plan['id'] and value['profile'] == PROFILE, 'step file title/profile ' + PROFILE)
    require(value['source'] in PLAYBOOKS and isinstance(value['source_sha256'], str) and dos_titles.SHA.fullmatch(value['source_sha256']),
            'step file source playbook and SHA-256')
    steps = value['steps']
    require(isinstance(steps, list) and 1 <= len(steps) <= MAX_STEPS, '1..%d steps' % MAX_STEPS)
    groups = [s['name'] for s in plan['steps']]
    seen, order, budget = set(), 0, BOOT_BUDGET
    for index, step in enumerate(steps):
        where = 'step %d' % (index + 1)
        require(isinstance(step, dict) and set(step) == STEP_KEYS, where + ': fields ' + ', '.join(sorted(STEP_KEYS)))
        require(isinstance(step['name'], str) and NAME.fullmatch(step['name']) and step['name'] not in seen, where + ': unique name [a-z0-9-]{1,48}')
        seen.add(step['name']); where = 'step ' + step['name']
        require(step['group'] in groups, where + ': group is an install20 phase: ' + ', '.join(groups))
        require(groups.index(step['group']) >= order, where + ': phases in install20 order')
        order = groups.index(step['group'])
        require(isinstance(step['screen'], str) and 1 <= len(step['screen']) <= 200, where + ': screen label 1..200 characters')
        require(isinstance(step['instruction'], str) and 1 <= len(step['instruction']) <= 1000, where + ': instruction 1..1000 characters')
        require(type(step['source_line']) is int and step['source_line'] >= 1, where + ': playbook source_line')
        require(type(step['verified']) is bool, where + ': verified is a boolean')
        check_actions(step['actions'], where)
        check_settle(step['settle'], step['expectation'], where)
        budget += step['settle']['timeout'] + action_seconds(step['actions'])
    require({s['group'] for s in steps} == set(groups), 'every install20 phase needs a step: ' + ', '.join(groups))
    require(budget <= CASE_TIMEOUT, 'settle timeouts, input and the %d s boot exceed the %d s session' % (BOOT_BUDGET, CASE_TIMEOUT))
    return value


def closes(steps, index):
    """The final step that types EXIT: an orderly DOS Box close, whose VM stop
    is expected (any other stop ends the exploration as before)."""
    if index != len(steps) - 1:
        return False
    actions = [{**a, 'keys': [a['keys']] if isinstance(a.get('keys'), str) else a['keys']} if 'keys' in a else a
               for a in steps[index]['actions']]
    return actions == list(CLOSE_ACTIONS)


def steps_identity(value):
    """What a run executes (prose, source lines and verified flags excluded):
    marking a step verified after the review keeps the run's identity."""
    return hashlib.sha256(canonical({'title': value['title'], 'profile': value['profile'],
                                     'steps': [{k: s[k] for k in ('name', 'group', 'actions', 'settle', 'expectation')}
                                               for s in value['steps']]}).encode()).hexdigest()


def load_steps(identity, root=ROOT):
    require(isinstance(identity, str) and dos_titles.ID.fullmatch(identity), 'title ID')
    path = local(root, PLANS + '/' + identity + '.json')
    require(path.is_file(), 'no step file ' + str(path.relative_to(Path(root).resolve())) + ' (dos_calibrate.py generate)')
    return validate(json.loads(path.read_text()), games.installation_plans(root)[identity])


# ---- draft generation from the playbooks -------------------------------------------

KEY_ALIASES = {'enter': 'ret', 'return': 'ret', 'escape': 'esc', 'space': 'spc', 'spacebar': 'spc'}
PRESS = re.compile(r'\b(?:press(?:es)?|keys:(?!\s*press\b))\s+(?:the\s+)?(?:`([^`]{1,24})`|\[([A-Za-z0-9 ]{1,24})\]|([A-Za-z][A-Za-z0-9]{0,11}))'
                   r'(?:\s+(once|twice|three times))?', re.I)
EDIT = re.compile(r'\b(?:type|edit\w*|backspace\w*|enter)\b[^`]*`?C:\\GAME\\', re.I)
INSTRUCTION = re.compile(r'^(?:keys|action(?: / keys)?|press|select|highlight|navigate|toggle|choose|edit|backspace|type|enter)\b', re.I)
HEADER = re.compile(r'^(?:- \*\*Step \d+|\d+\. )')
AUTOSTART = re.compile(r'\b(?:automatic\w*|launch\w*|invokes)\b[^.;]*?`([A-Za-z0-9_]{1,8}\.(?:EXE|BAT|COM))`', re.I)


def draft_settle(kind):
    """Generous drafts (TCG is slow); the lead tightens them after a run."""
    return {'command': {'kind': 'quiet', 'seconds': 6, 'timeout': 300, 'changed': True},
            'keys': {'kind': 'quiet', 'seconds': 4, 'timeout': 120, 'changed': True},
            'look': {'kind': 'quiet', 'seconds': 4, 'timeout': 60, 'changed': False}}[kind]


def actions_for(instruction, target):
    """Explicit keys only. A destination edit types the install20 target; a
    quoted menu label never becomes navigation keys (no index is invented)."""
    if EDIT.search(instruction):
        return [{'keys': ['end']}, {'keys': ['backspace'] * EDIT_CLEAR, 'pause': 0.05}, {'text': target}, {'keys': ['ret']}]
    # Quoted screen text (`... press [Enter].`) is what the guest shows, not input.
    instruction = re.sub(r'`([^`]*)`', lambda m: '""' if re.search(r'\s', m[1]) else m[0], instruction)
    result = []
    for match in PRESS.finditer(instruction):
        token = (match[1] or match[2] or match[3]).strip().lower()
        if token in ('any', 'any key'):
            token = 'ret'
        token = KEY_ALIASES.get(token, token)
        try:
            acceptance.chord(token)
        except ValueError:
            continue
        result.append({'keys': [token] * {'twice': 2, 'three times': 3}.get((match[4] or '').lower(), 1)})
    return result


def label(line):
    text = re.sub(r'^(?:- |\d+\. )', '', line.strip()).replace('**', '')
    return (text[:197] + '...') if len(text) > 200 else text


def playbook_sections(content):
    """(title id, heading line number, lines) of each '## N. Name (`id`)' section."""
    lines = content.splitlines()
    heads = [i for i, line in enumerate(lines) if line.startswith('## ')]
    for n, at in enumerate(heads):
        match = re.match(r'^## \d+\. .*\(`([a-z0-9-]+)`\)\s*$', lines[at])
        if match:
            end = heads[n + 1] if n + 1 < len(heads) else len(lines)
            yield match[1], at + 1, [(i + 1, lines[i]) for i in range(at + 1, end)]


def draft(identity, plan, source, content, heading, body):
    target = plan['target']
    phases = {s['name']: s for s in plan['steps']}
    grouped = {name: [] for name in phases}

    def add(group, screen, instruction, line, actions, kind):
        grouped[group].append({'name': '%s-%d' % (group, len(grouped[group]) + 1), 'group': group, 'screen': screen[:200],
                               'instruction': instruction[:1000], 'source_line': line, 'actions': actions,
                               'settle': draft_settle(kind), 'expectation': None, 'verified': False})

    add('desktop-dosvm', 'Plain desktop DOS Box (Run: dosbox), C:\\> prompt, BLASTER for this VM',
        'install20 desktop-dosvm goal: ' + phases['desktop-dosvm']['goal'], heading,
        [{'text': 'SET BLASTER=A220 I5 D1 H5 P330 T6'}, {'keys': ['ret']}], 'keys')
    install = plan['steps'][1]['name']
    group = command = None; fenced = False; started = {}
    for number, line in body:
        stripped = line.strip()
        if stripped.startswith('```'):
            fenced = not fenced; continue
        if fenced:
            continue
        if line.startswith('### '):
            group = install if re.search(r'Installer', line) else 'sound-setup' if 'Sound Setup' in line else None
            if group is not None:
                command = phases[group]['command']
                program = command.rsplit('\\', 1)[1] if command else None
                if program in started:
                    # The installer itself starts the setup program (playbook).
                    add(group, program + ' started by the installer', 'Playbook line %d: %s' % started[program], number, [], 'look')
                elif command:
                    folder = command.rsplit('\\', 1)[0]
                    add(group, 'Start ' + program, 'Run from its own directory: ' + command, number,
                        [{'text': folder[:2]}, {'keys': ['ret']}, {'text': 'CD ' + folder},
                         {'keys': ['ret']}, {'text': program}, {'keys': ['ret']}], 'command')
            continue
        if group is None or not stripped:
            continue
        if group == install:
            for program in AUTOSTART.findall(stripped):
                started.setdefault(program.upper(), (number, stripped))
        actions = actions_for(stripped, target)
        bullet = re.sub(r'^- ', '', stripped)
        if actions:
            add(group, label(stripped), stripped, number, actions, 'keys')
        elif HEADER.match(stripped) or INSTRUCTION.match(bullet):
            add(group, label(stripped), stripped, number, [], 'look')
    if not grouped[install]:
        add(install, phases[install]['screen'], 'install20 %s goal: %s' % (install, phases[install]['goal']), heading,
            [{'text': plan['media'] + '\\CALCOPY.BAT'}, {'keys': ['ret']},
             {'text': 'DIR /W ' + target}, {'keys': ['ret']}], 'keys')
    if not grouped['sound-setup']:
        add('sound-setup', phases['sound-setup']['screen'], 'install20 sound-setup goal: ' + phases['sound-setup']['goal'], heading, [], 'look')
    add('installed-return', 'Natural return to the DOS prompt; the installed tree listed',
        'install20 installed-return goal: ' + phases['installed-return']['goal'], heading,
        [{'text': 'DIR /W ' + target}, {'keys': ['ret']}], 'keys')
    return {'schema_version': 1, 'title': identity, 'profile': PROFILE, 'source': source,
            'source_sha256': hashlib.sha256(content.encode()).hexdigest(),
            'steps': [step for phase in plan['steps'] for step in grouped[phase['name']]]}


def generate(root=ROOT):
    """Deterministic unverified drafts for all twenty titles (not written)."""
    root = Path(root)
    plans = games.installation_plans(root)
    result = {}
    for source in PLAYBOOKS:
        content = (root / source).read_text()
        for identity, heading, body in playbook_sections(content):
            require(identity in plans and identity not in result, 'playbook section for an unknown or repeated title: ' + identity)
            result[identity] = validate(draft(identity, plans[identity], source, content, heading, body), plans[identity])
    require(set(result) == set(plans), 'the playbooks cover the twenty install20 titles')
    return result


# ---- screen observation --------------------------------------------------------------

class TextFrames:
    """Complete, ordered text frames of one VM; a damaged frame is dropped
    (counted), never repaired, and never matches an expectation."""
    def __init__(self):
        self.pending = None; self.latest = None; self.frames = 0; self.damaged = 0; self.skip = None

    def drop(self, frame):
        self.damaged += 1; self.pending = None; self.skip = frame

    def feed(self, line, identity):
        match = TEXT_RECORD.match(line)
        if not match or identity is None or (int(match[1]), int(match[2])) != tuple(identity):
            return
        frame, body = int(match[3]), match[4]
        if body.startswith(('disk ', 'mode ')):
            return
        if body == 'unavailable':          # a graphics mode: no text buffer
            self.latest = self.pending = None
            return
        begin = re.fullmatch(r'begin columns=(\d+) rows=(\d+)', body)
        if begin:
            if self.pending is not None:
                self.drop(self.pending['frame'])
            columns, rows = int(begin[1]), int(begin[2])
            self.skip = None
            if 0 < columns <= 160 and 0 < rows <= 100:
                self.pending = {'frame': frame, 'columns': columns, 'rows': rows, 'data': bytearray()}
            else:
                self.drop(frame)
            return
        if frame == self.skip:             # the rest of a dropped frame
            return
        pending, self.pending = self.pending, None
        if pending is None or pending['frame'] != frame:
            self.drop(frame)
            return
        chunk = re.fullmatch(r'at=(\d+) hex=((?:[0-9a-f]{2}){1,48})', body)
        size = pending['columns'] * pending['rows']
        if chunk and int(chunk[1]) == len(pending['data']) and len(pending['data']) + len(chunk[2]) // 2 <= size:
            pending['data'].extend(bytes.fromhex(chunk[2]))
            self.pending = pending
        elif body == 'end' and len(pending['data']) == size:
            self.latest = decode_text(pending['data'], pending['columns'])
            self.frames += 1
        else:
            self.drop(frame)


def decode_text(cells, columns):
    rows = []
    for at in range(0, len(cells), columns):
        row = ''.join(' ' if b == 0 else CP437_LOW[b] if b < 32 else '⌂' if b == 127 else bytes((b,)).decode('cp437')
                      for b in cells[at:at + columns])
        rows.append(row.rstrip())
    return '\n'.join(rows) + '\n'


class VideoWatch:
    """The VM's bounded window mode records and unbounded full-screen transitions."""
    def __init__(self):
        self.latest = None; self.records = 0; self.fullscreen = False

    def feed(self, line, identity):
        match = VIDEO_RECORD.match(line)
        if match and identity is not None and (int(match[1]), int(match[2])) == tuple(identity):
            self.records += 1
            self.latest = {'vbe': match[3], 'width': int(match[4]), 'height': int(match[5]), 'text': match[6] == '1'}
        fullscreen = FULLSCREEN_RECORD.match(line)
        if fullscreen and identity is not None and (int(fullscreen[2]), int(fullscreen[3])) == tuple(identity):
            self.fullscreen = fullscreen[1] == '1'

    def text_phases(self):
        """True while the window is known to show a text mode, whose cursor and
        attribute blink make a static screen cycle through up to four states."""
        return bool(self.latest and self.latest['text'] and self.records < VIDEO_RECORDS_MAX)


class IdleWatch:
    """Whether the guest waited for input in each perf record of this VM: a
    blocked copy or extraction has none, a prompt or an installer menu has some."""
    def __init__(self):
        self.records = []

    def feed(self, line, identity):
        match = PERF_RECORD.match(line)
        if match and identity is not None and (int(match[1]), int(match[2])) == tuple(identity):
            self.records.append(any(int(match[i]) for i in range(3, 7)))


def phase_lookback(seconds):
    """How far before a quiet window a text screen's states must already have
    been seen. If the aliased samples walk the four phase states, each state
    lasting less than a window (otherwise one state fills the window), one
    walk takes less than TEXT_PHASES windows plus a sample each."""
    return TEXT_PHASES * (seconds + SAMPLE_PERIOD)


def quiet(samples, now, seconds, phases=False):
    """Quiet: for `seconds` the screen stayed one state, or toggled between two
    states with at least two transitions (a blinking cursor or attribute).
    A single change A..A B..B is not quiet until A left the window.
    With `phases` (a VGA text mode, VideoWatch.text_phases) the window may also
    hold up to TEXT_PHASES states, the cursor x attribute blink cycle, when
    every one of them was already seen in the phase_lookback before the
    window: no new state appeared for `seconds`, the screen only revisits
    states it showed before."""
    start = now - seconds
    upto = [v for t, v in samples if t <= start]     # the state at the window's start
    if not upto:
        return False
    sequence = upto[-1:] + [v for t, v in samples if t > start]
    states = set(sequence)
    if len(states) == 1:
        return True
    if len(states) == 2 and sum(a != b for a, b in zip(sequence, sequence[1:])) >= 2:
        return True
    if not phases or len(states) > TEXT_PHASES:
        return False
    earlier = {v for t, v in samples if start - phase_lookback(seconds) <= t <= start}
    return states <= earlier


class Settle:
    """One step's settle. `changed` waits first for a state outside the
    previous step's final states (blink-tolerant), then for the condition."""
    def __init__(self, step, now, baseline=(), idle_from=0):
        self.spec = step['settle']; self.expectation = step['expectation']; self.start = now
        self.baseline = set(baseline) if self.spec['changed'] else set()
        self.changed = not self.baseline; self.samples = []
        self.idle_from = idle_from      # perf records before the settle started are not evidence

    def poll(self, now, text, sample=None, idle=None, phases=False):
        """`phases`: the window shows a VGA text mode (VideoWatch.text_phases)."""
        if sample is not None:
            self.samples.append((now, sample))
            if sample not in self.baseline:
                self.changed = True
            horizon = (now - max(self.spec['seconds'], 3 * SAMPLE_PERIOD) - SAMPLE_PERIOD
                       - phase_lookback(self.spec['seconds']))
            while len(self.samples) > 2 and self.samples[1][0] < horizon:
                self.samples.pop(0)
        kind = self.spec['kind']
        if kind == 'text' and text is not None and self.expectation in text:
            return 'matched'
        if kind == 'quiet' and self.changed and quiet(self.samples, now, self.spec['seconds'], phases):
            return 'quiet'
        if kind == 'timeout' and now - self.start >= self.spec['seconds']:
            return 'elapsed'
        if kind == 'idle' and self.changed and idle is not None:
            # The guest waits for input again (the last records since the settle
            # began) and the screen stayed quiet: a copy or extraction ended.
            fresh = idle.records[self.idle_from:]
            if len(fresh) >= IDLE_RECORDS and all(fresh[-IDLE_RECORDS:]) and quiet(self.samples, now, self.spec['seconds'], phases):
                return 'idle'
        if now - self.start >= self.spec['timeout']:
            return 'unmatched'
        return None

    def final_states(self, now):
        """The states of the last few seconds: the next step's baseline."""
        recent = [v for t, v in self.samples if t >= now - max(self.spec['seconds'], 2 * SAMPLE_PERIOD)]
        return set(recent or [v for _, v in self.samples[-1:]])


def repress_code(step):
    """The set-1 code of a step made of one plain key (no modifier, no text),
    the only kind of step whose key can be pressed again without reordering
    its input; None for every other step."""
    actions = step['actions']
    if len(actions) != 1 or set(actions[0]) - {'keys', 'pause', 'hold'}:
        return None
    keys = actions[0]['keys']
    keys = keys if isinstance(keys, list) else [keys]
    if len(keys) != 1:
        return None
    try:
        chord = acceptance.chord(keys[0])
    except ValueError:
        return None
    return dos_keys.SET1.get(chord[0]) if len(chord) == 1 else None


class KeyWatch:
    """The exposure record of one press of a single-key step: the first
    record of the calibration VM with the key's code printed after the press.
    Records are consumed in serial order, so a record already attributed to an
    earlier press (`after_seq`) is never taken again."""
    def __init__(self, code, line, now, after_seq=-1):
        self.code = code; self.scanned = line; self.start = now; self.after_seq = after_seq
        self.record = None; self.line = None

    def scan(self, lines, vm):
        for row in lines[self.scanned:]:
            self.scanned += 1
            found = dos_keys.exposure(row['text'])
            if (found and (found['vm'], found['gen']) == vm and found['code'] == self.code
                    and found['seq'] > self.after_seq):
                self.record = found; self.line = row['i'] + 1
                return

    def expired(self, now):
        return self.record is None and now - self.start >= REPRESS_RECORD_WAIT

    def never_seen(self):
        return self.record is not None and self.record['why'] in dos_keys.NEVER_SEEN


# ---- the runner session -----------------------------------------------------------------

def bootstrap(identity, text_records=False, optical=False):
    """The acceptance part of an exploration: a normal boot, then a plain
    desktop DOS Box through Run (Win+R) and its VM identity. optical: the
    plan stages its installer media on a CD (fx-acc28, dos_games.media_optical)."""
    command = 'dosbox --name=' + WINDOW + (' --calibrate-text' if text_records else '')
    return {'id': 'explore-' + identity, **({'devices': {'optical': 'install-media'}} if optical else {}), 'kind': 'acceptance', 'probe': 'acceptance', 'profile': PROFILE, 'item': 3,
            'title': 'Installer exploration ' + identity, 'timeout': CASE_TIMEOUT, 'blocking': False,
            'expected': {'evidence_kind': 'acceptance'},
            'forbid': [r'^\[dosvm\] create refused ', r'^\[launch\] name=dosbox pid=\d+ error='],
            'steps': [
                {'template': 'boot', 'prefix': 'b1', 'check': 'boot', 'settle': BOOT_SETTLE},
                {'name': 'run-open', 'check': 'session', 'actions': [{'keys': 'meta_l+r'}],
                 'screen_settle': {'changed': True, 'stable': 1.5, 'timeout': 30}, 'note': 'Win+R opens Run'},
                {'name': 'run-dosbox', 'check': 'session', 'actions': [{'text': command}, {'keys': 'ret'}],
                 'note': 'a plain desktop DOS Box (/Programs/dosbox), no game catalog command'},
                {'name': 'dos-vm', 'check': 'session', 'timeout': 240,
                 'wait': [r'^\[launch-stage\] name=dosbox pid=(?P<cal_pid>\d+) stage=vm-create window=' + WINDOW + '$',
                          r'^\[dosvm-window\] video vm=(?P<cal_vm>\d+) gen=(?P<cal_gen>\d+) vbe=[0-9a-f]+ width=\d+ height=\d+ text=[01]$']},
                # The keys go to the DOS Box: its window holds the keyboard focus.
                {'name': 'dos-focus', 'check': 'session', 'since': 'boot', 'timeout': 60, 'settle': VM_SETTLE,
                 'wait': r'^\[user \d+\] \[desktop\] focus pid=<<cal_pid>> window=\d+ '},
            ]}


def validate_case(case, root=ROOT):
    """run.py case_kind hook: the generated bootstrap and a valid step file only."""
    spec = case.get('_dos_calibrate')
    require(isinstance(spec, dict) and set(spec) == {'title', 'steps', 'archive_dir', 'text_records', 'replace'},
            'exploration spec: title, steps, archive_dir, text_records, replace')
    require(type(spec['text_records']) is bool and type(spec['replace']) is bool, 'exploration flags are booleans')
    require(spec['archive_dir'] is None or (isinstance(spec['archive_dir'], str) and Path(spec['archive_dir']).is_absolute()),
            'archive_dir is null or an absolute path')
    plans = games.installation_plans(root)
    require(spec['title'] in plans, 'unknown title')
    validate(spec['steps'], plans[spec['title']])
    base = {k: v for k, v in case.items() if k not in ('_dos_calibrate', '_run_id', '_prune_keep')}
    require(base == bootstrap(spec['title'], spec['text_records'], games.media_optical(plans[spec['title']])),
            'an exploration uses exactly the generated bootstrap')
    return acceptance.validate_case({k: v for k, v in case.items() if k != '_dos_calibrate'}, root)


class Session:
    """run.py acceptance adapter: the strict acceptance bootstrap (a failed
    boot, a forbidden line, an unexpected reset or a QEMU exit stays fatal),
    then the steps, whose settles are recorded and never fail the run."""
    def __init__(self, case, run_id, directory, root=ROOT, read_ppm=None, observe_screen=None, host=None, image=None):
        self.case = case; self.spec = case['_dos_calibrate']; self.value = self.spec['steps']
        self.identity = self.spec['title']; self.run_id = run_id
        self.root = Path(root); self.directory = Path(directory); self.host = host
        self.image = Path(image) if image is not None else None
        self.boot = acceptance.Session({k: v for k, v in case.items() if k != '_dos_calibrate'}, run_id, directory, root,
                                       read_ppm=read_ppm, observe_screen=observe_screen)
        self.parser = self.boot.parser
        self.screens = []; self.failed = None; self.done = False; self.abandoned = None
        self.phase = 'boot'; self.index = 0; self.ctx = {}; self.rows = []; self.baseline = set()
        self.frames = TextFrames(); self.video = VideoWatch(); self.vm = None; self.vm_stopped = None; self.scanned = 0
        self.vm_stop = None; self.vm_cleanup = None; self.closed = None   # the orderly close of the final EXIT step
        self.idle = IdleWatch()
        self.key_seq = -1       # the last exposure record attributed to a press (KeyWatch)
        self.key_records = 0    # exposure records of the calibration VM so far
        self.pid = None; self.focus = None
        self.overlay = None; self.staged = None; self.prepared = False
        self.output = local(self.root, OUTPUT + '/' + self.identity)

    # -- run.py hooks --
    def precheck(self):
        title, pin = games.title_for(self.identity, self.root)
        validate(self.value, games.installation_plans(self.root)[self.identity])
        extract.archive_path(title, pin, self.root, self.spec['archive_dir'])   # pinned archive present and intact
        installed = local(self.root, title['installed']['directory'])
        require(not installed.exists(), str(installed) + ' exists: review, pin or move it before exploring again')
        self.boot.precheck()
        if self.output.exists():
            require(self.spec['replace'], str(self.output) + ' exists: review it, then explore again with --replace')
            shutil.rmtree(self.output)
        self.output.mkdir(parents=True)
        self.prepared = True

    def prepare(self):
        return self.boot.prepare()

    def stage(self, overlay):
        self.overlay = Path(overlay)
        self.staged = stage(self.host, self.spec, self.image, overlay, self.directory, self.root)
        return self.staged

    def pending(self):
        if self.phase == 'boot':
            return {'bootstrap': self.boot.pending()}
        step = self.value['steps'][min(self.index, len(self.value['steps']) - 1)]
        return {'step': step['name'], 'phase': self.phase, 'captured': len(self.rows)}

    def abandon(self, reason):
        self.abandoned = reason
        if self.phase == 'boot':
            self.boot.abandon(reason)

    def tick(self, now, qmp):
        if self.done or self.failed:
            return
        if self.phase == 'boot':
            self.boot.tick(now, qmp)
            if self.boot.failed:
                self.failed = 'bootstrap: ' + self.boot.failed
                return
            if not self.boot.done:
                return
            self.vm = (int(self.boot.vars['cal_vm']), int(self.boot.vars['cal_gen'])); self.pid = int(self.boot.vars['cal_pid'])
            self.phase = 'start'
        try:
            self.boot.events(qmp.events)   # an unexpected reset or power-off stays fatal
        except acceptance.StepFailure as failure:
            self.failed = str(failure)
            return
        self._observe()
        step = self.value['steps'][self.index]
        closing = closes(self.value['steps'], self.index)
        if self.vm_stopped and self.phase != 'settle':
            # Only the final EXIT step may stop the VM, once all its keys were sent.
            if not (closing and self.phase == 'actions' and not self.ctx['queue']):
                self.done = True
                return
        if self.phase == 'start':
            self.boot.state.append({'name': step['name'], 'check': 'calibrate', 'status': 'pending', 'required': False})
            self.boot.index = len(self.boot.state) - 1
            self.ctx = {'started': now, 'serial_from': len(self.parser.lines), 'queue': self.boot._expand(step['actions']), 'due': now,
                        'code': None if closing else repress_code(step), 'watch': None, 'represses': []}
            self.phase = 'actions'
        ctx = self.ctx
        if self.phase == 'actions':
            if now < ctx['due']:
                return
            if ctx['queue']:
                line = len(self.parser.lines)
                ctx['due'] = now + self.boot._perform(ctx['queue'].pop(0), qmp, now)
                # Only a VM that prints exposure records can prove a key unseen (an
                # image before fx-dosreg, or a scripted fake, never holds a settle).
                if ctx['code'] is not None and not ctx['queue'] and self.key_records:
                    ctx['watch'] = KeyWatch(ctx['code'], line, now, self.key_seq)
                return
            ctx['settle'] = Settle(step, now, self.baseline, len(self.idle.records)); ctx['next_sample'] = now
            self.phase = 'settle'
        text = self.frames.latest
        if closing:
            status = self._close_status(now)
        else:
            sample = None
            if now >= ctx['next_sample']:
                ctx['next_sample'] = now + SAMPLE_PERIOD
                sample = ('text', text) if text is not None else self._frame(qmp)
            status = ctx['settle'].poll(now, text, sample, self.idle, self.video.text_phases())
            if status is None and self.vm_stopped:
                status = 'unmatched'
            if self._repress(step, status, now):
                return
            if ctx['watch'] is not None and ctx['watch'].record is None and not ctx['watch'].expired(now) and status != 'unmatched':
                status = None       # a passing settle waits for the key's record
        if status is None:
            return
        self._capture(step, status, now, qmp)
        if closing:
            self.rows[-1]['close'] = {'stop': (self.vm_stop or {}).get('line'), 'cleanup': (self.vm_cleanup or {}).get('line')}
        self.baseline = ctx['settle'].final_states(now)
        self.index += 1; self.phase = 'start'
        if self.index == len(self.value['steps']):
            self.done = True

    def _repress(self, step, status, now):
        """fx-upd12xfails round 2: press a single-key step's key again when its
        record proves the game never saw it and the screen did not move.
        Returns True when the key was queued again (the step's settle restarts)."""
        ctx = self.ctx; watch = ctx['watch']
        if watch is None or self.vm_stopped:
            return False
        if watch.record is None:
            watch.scan(self.parser.lines, self.vm)
            if watch.record is not None:
                self.key_seq = watch.record['seq']
        if watch.record is None or now - ctx['settle'].start < REPRESS_LOOK and status is None:
            return False
        ctx['watch'] = None
        if not watch.never_seen() or ctx['settle'].changed or len(ctx['represses']) >= REPRESS_MAX:
            return False
        record = watch.record
        ctx['represses'].append({'t': self.boot._rel(now), 'key': step['actions'][0]['keys'] if isinstance(step['actions'][0]['keys'], str)
                                 else step['actions'][0]['keys'][0], 'line': watch.line, 'seq': record['seq'],
                                 'why': record['why'], 'us': record['us']})
        self.boot.state[self.boot.index]['represses'] = ctx['represses']
        ctx['queue'] = self.boot._expand(step['actions']); ctx['due'] = now
        self.phase = 'actions'
        return True

    def _observe(self):
        lines = self.parser.lines
        for row in lines[self.scanned:]:
            self.frames.feed(row['text'], self.vm)
            self.video.feed(row['text'], self.vm)
            self.idle.feed(row['text'], self.vm)
            if row['text'].startswith('[dosvm] key '):
                found = dos_keys.exposure(row['text'])
                if found and (found['vm'], found['gen']) == self.vm:
                    self.key_records += 1
            focus = acceptance.FOCUS_RECORD.match(row['text'])
            if focus:
                self.focus = {'dos_box': int(focus['pid']) == self.pid, 'record': row['text'][:160]}
            match = LIFECYCLE.match(row['text'])
            if match and (int(match[2]), int(match[3])) == self.vm and self.vm_stopped is None:
                self.vm_stopped = row['text'][:200]
            stop = STOP_RECORD.match(row['text'])
            if stop and (int(stop[1]), int(stop[2])) == self.vm and self.vm_stop is None:
                self.vm_stop = {'reason': int(stop[3]), 'line': row['text'][:200]}
            cleanup = CLEANUP_RECORD.match(row['text'])
            if cleanup and (int(cleanup[1]), int(cleanup[2])) == self.vm and self.vm_cleanup is None:
                self.vm_cleanup = {'result': int(cleanup[3]), 'data_loss': int(cleanup[4]), 'line': row['text'][:200]}
        self.scanned = len(lines)

    def _close_status(self, now):
        """The final EXIT step: matched once the VM stopped by its own exit and
        its cleanup reports no error and no data loss (the journal sealed);
        unmatched on another stop reason, a failed cleanup, or the timeout."""
        stop, cleanup = self.vm_stop, self.vm_cleanup
        if stop is not None and stop['reason'] != DOSVM_EXIT:
            return 'unmatched'
        if cleanup is not None:
            if stop is not None and cleanup['result'] == 0 and cleanup['data_loss'] == 0:
                self.closed = {'stop': stop['line'], 'cleanup': cleanup['line']}
                return 'matched'
            return 'unmatched'
        if now - self.ctx['settle'].start >= self.value['steps'][self.index]['settle']['timeout']:
            return 'unmatched'
        return None

    def _frame(self, qmp):
        frame = self.boot._pace_frame(qmp)
        if frame is None:
            return None
        state, width, height, pixels = frame
        if self.video.fullscreen:
            # The default pacing crop removes the desktop's top/bottom bars.
            # On a DOS full screen those pixels contain the first/last prompt
            # rows: dropping them makes a real command look unchanged.
            state = acceptance.frame_hash(width, height, pixels, (0, 0, width, height))
        return ('frame', width, height, state)

    def _capture(self, step, status, now, qmp):
        number = self.index + 1
        base = '%02d-%s' % (number, step['name'])
        text = self.frames.latest
        (self.output / (base + '.txt')).write_text(text if text is not None else TEXT_MISSING + '\n')
        lines = self.parser.lines[self.ctx['serial_from']:]
        excerpt = [r['text'] for r in lines[-LOG_LINES:]]
        if len(lines) > LOG_LINES:
            excerpt.insert(0, '[%d earlier serial lines of this step omitted]' % (len(lines) - LOG_LINES))
        (self.output / (base + '.log')).write_text('\n'.join(excerpt) + '\n')
        png = self.output / (base + '.png')
        row = {'name': step['name'], 'group': step['group'], 'base': base, 'result': status,
               'elapsed': round(now - self.ctx['started'], 3), 'actions': step['actions'], 'settle': step['settle'],
               'expectation': step['expectation'], 'text_source': 'records' if text is not None else 'unavailable',
               'video': self.video.latest, 'focus': self.focus, 'stimuli': self.boot.state[self.boot.index].get('stimuli', [])}
        if self.ctx.get('represses'):
            row['represses'] = self.ctx['represses']
        try:
            # QAPI screendump `format` (since QEMU 7.1); a .png name alone writes PPM.
            qmp.command('screendump', {'filename': str(png), 'format': 'png'})
        except RuntimeError as error:
            row['png_error'] = str(error)[:200]
        row['artifacts'] = {ext: dos_fixtures.sha(self.output / (base + '.' + ext))
                            for ext in ('txt', 'png', 'log') if (self.output / (base + '.' + ext)).is_file()}
        self.boot.state[self.boot.index].update(status='pass' if status in PASSING else 'fail')
        self.rows.append(row)

    def finish(self, result, disk=None, selftest=None):
        """After the verified teardown: the installed tree, run.json, and an
        outcome that can never pass a gate (not_run, as a calibration)."""
        title, _ = games.title_for(self.identity, self.root)
        plan = games.installation_plans(self.root)[self.identity]
        captured = {r['name'] for r in self.rows}
        rows = self.rows + [{'name': s['name'], 'group': s['group'], 'result': 'not_run',
                             'reason': ('DOS VM stopped: ' + self.vm_stopped) if self.vm_stopped else (self.failed or self.abandoned or result['reason'])}
                            for s in self.value['steps'] if s['name'] not in captured]
        clean = bool(result.get('cleanup', {}).get('clean'))
        # An orderly close of the final EXIT step is the expected end, not a stop.
        stopped = None if self.closed else self.vm_stopped
        report = {'schema_version': 1, 'kind': 'dos-installer-exploration', 'title': self.identity, 'profile': PROFILE,
                  'run_id': result['run_id'], 'run_directory': str(self.directory), 'image_sha256': result['image']['sha256'],
                  'steps_identity': steps_identity(self.value), 'text_records': self.spec['text_records'],
                  'vm': list(self.vm) if self.vm else None, 'vm_stopped': stopped, 'vm_closed': self.closed,
                  'text_frames': self.frames.frames, 'text_frames_damaged': self.frames.damaged,
                  'steps': rows, 'complete': len(self.rows) == len(self.value['steps']) and not stopped,
                  'runner': {'outcome': result['outcome'], 'reason': result['reason'], 'clean': clean},
                  'error': self.failed or self.abandoned,
                  'staged': {k: v for k, v in (self.staged or {}).items() if k != 'files'} or None,
                  'extraction': None, 'installed': None, 'next_commands': []}
        if result['outcome'] == 'pass' and clean and self.staged is not None:
            try:
                require(dos_fixtures.sha(self.image) == result['image']['sha256'], 'the canonical image changed during the exploration')
                extraction = extract_installed(self.host, self.image, self.overlay, self.directory, title, plan, self.root, self.staged)
                report['installed'] = extraction.pop('files')
                report['extraction'] = extraction
                report['next_commands'] = next_commands(self.identity, self.spec['archive_dir'])
                # The evidence left the overlay: free it (a failed copy keeps it).
                self.overlay.unlink(missing_ok=True)
            except (OSError, ValueError, RuntimeError, subprocess.SubprocessError) as error:
                report['extraction'] = {'error': str(error)}
        else:
            report['extraction'] = {'error': 'not attempted: ' + (self.failed or self.abandoned or result['reason'])}
        if self.prepared:     # never into the captures of an earlier run
            write_json(self.output / 'run.json', report)
        result['dos_calibration'] = report
        if result['outcome'] == 'pass':
            unmatched = sum(r['result'] == 'unmatched' for r in rows)
            result['outcome'] = 'not_run'
            result['reason'] = ('installer exploration for the lead review: %d/%d steps captured, %d unmatched; installed tree %s'
                                % (len(self.rows), len(rows), unmatched,
                                   'copied' if report['installed'] else 'not copied (%s)' % report['extraction']['error']))
        return report


def next_commands(identity, archive_dir=None):
    suffix = ' --archive-dir ' + shlex.quote(archive_dir) if archive_dir else ''
    return ['python3 -B scripts/test/dos_games.py pin-installed --title ' + identity,
            'python3 -B scripts/test/dos_games.py compare-installed --title ' + identity + suffix]


# ---- staging and the installed tree ---------------------------------------------------------

def stage(host, spec, image, overlay, directory, root=ROOT):
    """Stage the original archive through the shared read-only D: route."""
    title, pin = games.title_for(spec['title'], root)
    plan = games.installation_plans(root)[title['id']]
    members = extract.zip_members(extract.archive_path(title, pin, root, spec['archive_dir']))
    return games.stage_install_media(host, title, pin, plan, members, image, overlay, directory, root)


def read_tree(volume, target):
    """C:\\GAME\\<DIR> of the nested DOS volume: uppercase 8.3 names only."""
    entries = volume.walk()
    root = entries.get(target.upper())
    require(root is not None and root['directory'], target + ' is absent from the DOS volume of the overlay')
    prefix = target.upper() + '\\'
    files, directories = {}, []
    for key in sorted(entries):
        if not key.startswith(prefix):
            continue
        record = entries[key]
        name = record['path'][len(prefix):].replace('\\', '/')
        try:
            dos_titles.dos_path(name)
        except ValueError as error:
            raise ValueError('DOS calibration: not an uppercase DOS 8.3 path: ' + name) from error
        if record['directory']:
            directories.append(name)
            continue
        require(len(files) < games.MAX_FILES, 'installed tree has more than %d files' % games.MAX_FILES)
        files[name] = volume.content(record)
        require(sum(map(len, files.values())) <= games.MAX_BYTES, 'installed tree exceeds %d bytes' % games.MAX_BYTES)
    return files, directories


def write_tree(files, directories, destination):
    """The whole tree or nothing: built beside the destination, then renamed."""
    destination = Path(destination)
    require(not destination.exists() and not destination.is_symlink(), str(destination) + ' exists')
    destination.parent.mkdir(parents=True, exist_ok=True)
    partial = destination.with_name('.' + destination.name + '.partial')
    shutil.rmtree(partial, ignore_errors=True)
    try:
        partial.mkdir()
        for name in directories:
            (partial / name).mkdir(parents=True, exist_ok=True)
        for name, data in files.items():
            path = partial / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(data)
        partial.rename(destination)
    finally:
        shutil.rmtree(partial, ignore_errors=True)


def extract_installed(host, image, overlay, directory, title, plan, root, staged, destination=None):
    """After the teardown: copy C:\\GAME\\<DIR> out of the overlay with the
    runner's FAT reader (read-only FUSE slice, win32_inventory.FatVolume).
    fx-dosc: the desktop DOS Box's C: is UNIFIED.IMG plus the committed
    records of its journal in the user's profile (dos_games.desktop_c).
    A missing journal fails explicitly; there is no base-only fallback.
    A tree the guest never wrote (only staged bytes) is refused."""
    destination = local(root, title['installed']['directory']) if destination is None else local(root, str(Path(destination).relative_to(root)))
    require(not destination.exists(), str(destination) + ' exists')
    offset, size = games.partition(image)
    desktop = None
    with host.export_readonly(overlay, directory, offset, size) as view:
        with open(view, 'rb') as stream:
            found = games.desktop_c(stream, staged.get('base_sha256'))
            journal = found[2]['journal'].upper() if found else None
            try:     # diagnosis only: other private copy-on-write files (transient windows)
                transient = sorted(r['size'] for path, r in FatVolume(stream).walk().items()
                                   if path.endswith('.COW') and not r['directory'] and path != journal)
            except ValueError:
                transient = []
            try:
                if found:
                    disk, part_offset, desktop = found
                    files, directories = read_tree(FatVolume(disk, part_offset), plan['target'])
                else:
                    raise ValueError('no desktop C: journal for the verified base; no DOS Box persisted C: writes')
            except ValueError as error:
                where = ('; the desktop C: journal %s (%d committed bytes) does not hold it' % (desktop['journal'], desktop['committed'])
                         if desktop else '; no desktop C: journal in a profile (an image before fx-dosc, or no DOS Box wrote C:)')
                if transient:
                    where += '; %d transient DOS overlay file(s) (.COW, %d bytes) hold writes of a concurrent window' % (len(transient), sum(transient))
                raise ValueError(str(error) + where) from error
    prefix = '/GAME/' + title['target'] + '/'
    before = {r['path'][len(prefix):]: r['sha256'] for r in staged['files'] if r['path'].startswith(prefix)}
    written = sorted(name for name, data in files.items() if before.get(name) != hashlib.sha256(data).hexdigest())
    require(written, 'no guest write reached ' + plan['target'] + ' in the overlay: it holds only the staged files')
    require(title['executable'] in files, 'the game executable ' + title['executable'] + ' is absent from ' + plan['target'])
    write_tree(files, directories, destination)
    return {'destination': str(destination), 'files': extract.records(files), 'directories': sorted(directories),
            'guest_written': written, 'staged_unchanged': sorted(set(before) - set(written)),
            'transient_overlays': len(transient), 'desktop_c': desktop}


def installation_steps(spec):
    """Adapt immutable promoted input to the explorer's shared step engine."""
    return {'schema_version': 1, 'title': spec['title'], 'profile': PROFILE,
            'source': PLAYBOOKS[0], 'source_sha256': spec['steps_identity'],
            'steps': [{**s, 'screen': s['name'], 'instruction': 'Reviewed installer input',
                       'source_line': i + 1, 'verified': True} for i, s in enumerate(spec['steps'])]}


class InstallSession(Session):
    """Strict acceptance replay of a promoted installer; no cache-tree writes."""
    def __init__(self, case, run_id, directory, root=ROOT, **kwargs):
        spec = case['dos_install']
        adapted = {k: v for k, v in case.items() if k != 'dos_install'}
        adapted['_dos_calibrate'] = {'title': spec['title'], 'steps': installation_steps(spec),
                                     'archive_dir': None, 'text_records': any(s['expectation'] for s in spec['steps']), 'replace': False}
        super().__init__(adapted, run_id, directory, root, **kwargs)
        self.promotion = {k: v for k, v in spec.items() if k != 'steps'}
        self.output = self.directory / 'installer'

    def precheck(self):
        title, pin = games.title_for(self.identity, self.root)
        validate(self.value, games.installation_plans(self.root)[self.identity])
        require(title['terms_reviewed'] and title['installed']['files'], 'installer terms and installed pin required')
        extract.archive_path(title, pin, self.root, None)
        self.boot.precheck()
        self.output.mkdir()
        self.prepared = True

    def finish(self, result, disk=None, selftest=None):
        title, _ = games.title_for(self.identity, self.root)
        plan = games.installation_plans(self.root)[self.identity]
        report = {'promotion': self.promotion, 'image_sha256': result['image']['sha256'],
                  'steps': self.rows, 'vm_closed': self.closed, 'extraction': None, 'comparison': None}
        captured = {r['name'] for r in self.rows}
        for state in self.boot.state:
            if state['name'] in captured:
                state.update(required=True, check=next(r['group'] for r in self.rows if r['name'] == state['name']))
        for step in self.value['steps']:
            if step['name'] not in captured:
                self.boot.state.append({'name': step['name'], 'check': step['group'], 'status': 'not_run', 'required': True})
        if result['outcome'] == 'pass':
            try:
                require(self.done and len(self.rows) == len(self.value['steps']) and not self.failed and not self.abandoned,
                        'installer replay did not complete')
                require(all(r['result'] in PASSING for r in self.rows), 'installer step settle or expectation unmatched')
                require(self.closed is not None, 'installer DOS Box did not close cleanly via EXIT')
                require(result.get('cleanup', {}).get('clean'), 'QEMU must stop cleanly before extracting the tree')
                require(dos_fixtures.sha(self.image) == result['image']['sha256'], 'canonical image changed during installer replay')
                report['extraction'] = extract_installed(self.host, self.image, self.overlay, self.directory, title, plan,
                                                        self.root, self.staged, self.directory / 'installed-tree')
                report['comparison'] = games.compare_pinned(title, plan, report['extraction']['files'])
                require(report['comparison']['status'] == 'PASS', 'installed tree differs from the pin: ' + canonical(report['comparison']['errors']))
            except (OSError, ValueError, RuntimeError, subprocess.SubprocessError) as error:
                result.update(outcome='fail', reason=str(error))
        self.boot.failed = self.failed or self.abandoned
        self.boot.finish(result, disk, selftest)
        result['dos_installation'] = report
        return report


# ---- review and promote -----------------------------------------------------------------------

def load_report(identity, root=ROOT):
    """run.json of the title's last exploration, with every capture rehashed."""
    output = local(root, OUTPUT + '/' + identity)
    path = output / 'run.json'
    require(path.is_file(), 'no exploration of ' + identity + ' (run.json absent)')
    report = json.loads(path.read_text())
    require(isinstance(report, dict) and report.get('kind') == 'dos-installer-exploration' and report.get('title') == identity
            and report.get('profile') == PROFILE, 'run.json identity')
    require(isinstance(report.get('image_sha256'), str) and dos_titles.SHA.fullmatch(report['image_sha256'])
            and isinstance(report.get('run_id'), str) and re.fullmatch('[0-9a-f]{8}', report['run_id']), 'run.json image and run ID')
    for row in report['steps']:
        if row['result'] == 'not_run':
            continue
        require(re.fullmatch(r'\d{2,3}-[a-z0-9-]{1,48}', row['base']), 'capture name')
        for ext, digest in row['artifacts'].items():
            capture = output / (row['base'] + '.' + ext)
            require(capture.is_file() and not capture.is_symlink() and capture.stat().st_size <= 16 * 1024 ** 2
                    and dos_fixtures.sha(capture) == digest, 'capture changed or missing: ' + capture.name)
    return output, report


def keys_text(actions):
    parts = []
    for action in actions:
        if 'keys' in action:
            keys = action['keys'] if isinstance(action['keys'], list) else [action['keys']]
            parts.append(' '.join(keys))
        else:
            parts.append('type "%s"' % action['text'])
    return ', '.join(parts) or 'no input (observe only)'


STYLE = '''
:root{--bg:#f6f5f2;--fg:#1f1f1c;--muted:#66645c;--card:#fff;--line:#d9d6cc;--ok:#1e6b3a;--bad:#a12a1f;--warn:#8a5a00;--code:#f0eee8}
@media (prefers-color-scheme:dark){:root{--bg:#171715;--fg:#e9e7e0;--muted:#a19e94;--card:#21211e;--line:#3a3934;--ok:#6fcf8f;--bad:#ff8a7a;--warn:#e7b85a;--code:#2b2a26}}
body{background:var(--bg);color:var(--fg);font:15px/1.45 system-ui,sans-serif;margin:0 auto;max-width:1100px;padding:16px}
h1{font-size:1.4em}h2{font-size:1.1em;margin:0}section{background:var(--card);border:1px solid var(--line);border-radius:6px;margin:14px 0;padding:12px}
pre{background:var(--code);overflow-x:auto;padding:8px;font:13px/1.25 ui-monospace,monospace}img{max-width:100%;border:1px solid var(--line);image-rendering:pixelated}
.matched,.quiet,.elapsed{color:var(--ok)}.unmatched,.not_run,.error{color:var(--bad)}.muted{color:var(--muted)}.warn{color:var(--warn)}
table{border-collapse:collapse}td,th{border-bottom:1px solid var(--line);padding:3px 8px;text-align:left;vertical-align:top}
'''


def review(identity, root=ROOT):
    """One page with the screens in order, for the lead to confirm."""
    output, report = load_report(identity, root)
    title, _ = games.title_for(identity, root)
    value = load_steps(identity, root)
    current = {s['name']: s for s in value['steps']}
    same = report['steps_identity'] == steps_identity(value)
    e = html.escape
    extraction = report.get('extraction') or {}
    parts = ['<!doctype html><html lang="en"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">',
             '<title>%s installer review</title><style>%s</style></head><body>' % (e(title['name']), STYLE),
             '<h1>%s: original installer exploration</h1>' % e(title['name']),
             '<p class="warn">Unverified proposal. Quiet or a timeout is not success: check every screen, the destination, '
             'the saved sound settings and the natural return to DOS.</p><table>']
    for key, shown in (('Run', '%s (%s)' % (report['run_id'], report['run_directory'])), ('Image', report['image_sha256']),
                       ('Profile', report['profile']), ('DOS VM', report['vm']),
                       ('Text screens', 'records (%d frames, %d damaged)' % (report['text_frames'], report['text_frames_damaged'])
                        if report['text_records'] else 'not captured by this image (PNG only)'),
                       ('Runner', '%s: %s' % (report['runner']['outcome'], report['runner']['reason'])),
                       ('Stopped', report.get('error') or report.get('vm_stopped') or 'no'),
                       ('Closed', (report.get('vm_closed') or {}).get('cleanup') or 'no orderly close (final EXIT step)'),
                       ('Installed tree', ('%d files, %d written by the guest: %s' % (len(report['installed']), len(extraction['guest_written']),
                                                                                        extraction['destination']))
                        if report['installed'] else 'not copied: ' + str(extraction.get('error'))),
                       ('Step file', 'unchanged since the run' if same else 'CHANGED since the run (keys, settles or expectations): explore again')):
        parts.append('<tr><th>%s</th><td>%s</td></tr>' % (e(key), e(str(shown))))
    parts.append('</table>')
    if report['next_commands']:
        parts.append('<p>After the review (nothing was pinned):</p><pre>%s</pre>' % e('\n'.join(report['next_commands'])))
    parts.append('<p class="muted">Confirm a step by setting <code>"verified": true</code> in %s/%s.json; fix wrong keys or settles '
                 'there and explore again (--replace). Then: <code>python3 -B scripts/test/dos_calibrate.py promote --title %s '
                 '--reviewer NAME</code>.</p>' % (e(PLANS), e(identity), e(identity)))
    for number, row in enumerate(report['steps'], 1):
        step = current.get(row['name'])
        parts.append('<section id="%s"><h2>%02d %s <span class="%s">%s</span></h2>' % (e(row['name']), number, e(row['name']),
                                                                                      e(row['result']), e(row['result'])))
        if step:
            parts.append('<p>%s<br><span class="muted">%s:%d, verified: %s</span></p><p>%s</p>' % (
                e(step['screen']), e(value['source']), step['source_line'], 'yes' if step['verified'] else 'no', e(step['instruction'])))
        if row['result'] == 'not_run':
            parts.append('<p class="not_run">%s</p></section>' % e(row.get('reason', '')))
            continue
        parts.append('<p>Input: <code>%s</code>; settle %s (%s s, timeout %s s%s)%s; %.1f s</p>' % (
            e(keys_text(row['actions'])), e(row['settle']['kind']), row['settle']['seconds'], row['settle']['timeout'],
            ', after a change' if row['settle']['changed'] else '',
            e(', expecting "%s"' % row['expectation']) if row['expectation'] else '', row['elapsed']))
        if row.get('close'):
            parts.append('<p class="muted">DOS Box close: %s; %s</p>' % (e(str(row['close']['stop'])), e(str(row['close']['cleanup']))))
        if row.get('focus') and not row['focus']['dos_box']:
            parts.append('<p class="error">The keyboard focus left the DOS Box: %s</p>' % e(row['focus']['record']))
        if row.get('video'):
            parts.append('<p class="muted">DOS window: %s %dx%d</p>' % ('text' if row['video']['text'] else 'graphics vbe=' + e(row['video']['vbe']),
                                                                       row['video']['width'], row['video']['height']))
        png = output / (row['base'] + '.png')
        if 'png' in row['artifacts'] and png.read_bytes()[:8] == b'\x89PNG\r\n\x1a\n':
            parts.append('<img src="%s.png" alt="screen after %s">' % (e(row['base']), e(row['name'])))
        else:
            parts.append('<p class="error">No PNG frame: %s</p>' % e(row.get('png_error', 'not a PNG file')))
        parts.append('<pre>%s</pre>' % e((output / (row['base'] + '.txt')).read_text()))
        log = (output / (row['base'] + '.log')).read_text().splitlines()
        parts.append('<details><summary>Serial excerpt (%d lines, <a href="%s.log">file</a>)</summary><pre>%s</pre></details></section>'
                     % (len(log), e(row['base']), e('\n'.join(log[-60:]))))
    parts.append('</body></html>')
    path = output / 'review.html'
    path.write_text('\n'.join(parts) + '\n')
    return path


CALIBRATION_KEYS = {'reviewer', 'when', 'profile', 'image_sha256', 'run_id', 'steps_identity', 'measured_seconds', 'steps'}


def measured_seconds(rows):
    """Seconds from the runner's start to the end of the last step of an exploration: each step
    starts at its first stimulus (runner-relative `t`), or where the previous step ended when it
    sends nothing, and lasts its `elapsed`. The acc-install replay of the promoted run sizes its
    timeout from it (lead 2026-10-30)."""
    end = 0.0
    for row in rows:
        stimuli = row.get('stimuli') or []
        start = stimuli[0]['t'] if stimuli else end
        end = max(end, start + row['elapsed'])
    return math.ceil(end)
PROMOTED_STEP_KEYS = {'name', 'actions', 'settle', 'expectation', 'result', 'captures'}


def check_reviewer(reviewer):
    require(isinstance(reviewer, str) and reviewer == reviewer.strip() and 1 <= len(reviewer) <= 96 and reviewer.isascii()
            and reviewer.isprintable(), 'reviewer: 1..96 printable ASCII characters')


def validate_promoted(c):
    """install20.json `calibration` of one phase (dos_games.py checks it)."""
    require(isinstance(c, dict) and set(c) == CALIBRATION_KEYS, 'calibration fields: ' + ', '.join(sorted(CALIBRATION_KEYS)))
    check_reviewer(c['reviewer'])
    require(isinstance(c['when'], str) and re.fullmatch(r'\d{4}-\d\d-\d\dT\d\d:\d\d:\d\dZ', c['when']), 'calibration time (UTC)')
    require(c['profile'] == PROFILE and isinstance(c['image_sha256'], str) and dos_titles.SHA.fullmatch(c['image_sha256'])
            and isinstance(c['run_id'], str) and re.fullmatch('[0-9a-f]{8}', c['run_id'])
            and isinstance(c['steps_identity'], str) and dos_titles.SHA.fullmatch(c['steps_identity']), 'calibration run identity')
    require(type(c['measured_seconds']) is int and 1 <= c['measured_seconds'] <= CASE_TIMEOUT,
            'calibration measured_seconds: the promoted run\'s session, 1..%d s' % CASE_TIMEOUT)
    require(isinstance(c['steps'], list) and 1 <= len(c['steps']) <= MAX_STEPS, 'calibration steps')
    names = set()
    for row in c['steps']:
        require(isinstance(row, dict) and set(row) == PROMOTED_STEP_KEYS, 'calibrated step fields: ' + ', '.join(sorted(PROMOTED_STEP_KEYS)))
        require(isinstance(row['name'], str) and NAME.fullmatch(row['name']) and row['name'] not in names, 'calibrated step name')
        names.add(row['name'])
        check_actions(row['actions'], 'calibrated step ' + row['name'])
        check_settle(row['settle'], row['expectation'], 'calibrated step ' + row['name'])
        require(row['result'] in PASSING and (row['expectation'] is None or row['result'] == 'matched'), 'calibrated step result')
        require(isinstance(row['captures'], dict) and set(row['captures']) == {'txt', 'png', 'log'}
                and all(isinstance(v, str) and dos_titles.SHA.fullmatch(v) for v in row['captures'].values()), 'calibrated step captures')


def promote(identity, reviewer, root=ROOT):
    """Copy the confirmed keys of the reviewed run into install20.json."""
    check_reviewer(reviewer)
    root = Path(root)
    title, _ = games.title_for(identity, root)
    value = load_steps(identity, root)
    unverified = [s['name'] for s in value['steps'] if not s['verified']]
    require(not unverified, 'steps not confirmed ("verified": false): ' + ', '.join(unverified[:12]))
    output, report = load_report(identity, root)
    require(report['steps_identity'] == steps_identity(value), 'keys, settles or expectations changed since the run: explore again')
    require(report['complete'] and not report.get('error') and not report.get('vm_stopped') and report['runner']['clean'],
            'an incomplete, stopped or unclean exploration is never promoted')
    rows = report['steps']
    require([r['name'] for r in rows] == [s['name'] for s in value['steps']], 'run steps differ from the step file')
    for step, row in zip(value['steps'], rows):
        require(row['result'] in PASSING, 'step %s settle %s' % (row['name'], row['result']))
        require(step['expectation'] is None or row['result'] == 'matched', 'step %s: its expectation never matched' % row['name'])
        require(set(row['artifacts']) == {'txt', 'png', 'log'}, 'step %s: capture missing' % row['name'])
        require((output / (row['base'] + '.png')).read_bytes()[:8] == b'\x89PNG\r\n\x1a\n', 'step %s: the frame is not a PNG' % row['name'])
    require(report['installed'] and report['extraction'].get('guest_written'), 'no installed tree was copied from the guest')
    by_path = lambda rows: sorted(rows, key=lambda r: r['path'])  # noqa: E731
    require(by_path(extract.scan_installed(title, root)) == by_path(report['installed']), 'the installed tree changed since the exploration')
    path = local(root, games.INSTALL_PLANS)
    data = json.loads(path.read_text())
    plan = next(p for p in data['titles'] if p['id'] == identity)
    for phase in plan['steps']:
        # The existing rule: a calibration never overwrites a recorded expectation.
        require(phase['status'] == 'needs-lead-calibration' and 'calibration' not in phase,
                'install20 %s/%s is already calibrated: never overwritten' % (identity, phase['name']))
    when, measured = utc_now(), measured_seconds(rows)
    for phase in plan['steps']:
        phase['status'] = 'calibrated'
        phase['calibration'] = {'reviewer': reviewer, 'when': when, 'profile': PROFILE, 'image_sha256': report['image_sha256'],
                                'run_id': report['run_id'], 'steps_identity': report['steps_identity'], 'measured_seconds': measured,
                                'steps': [{'name': r['name'], 'actions': r['actions'], 'settle': r['settle'], 'expectation': r['expectation'],
                                           'result': r['result'], 'captures': r['artifacts']} for r in rows if r['group'] == phase['name']]}
    games.check_installation_plans(data, json.loads((root / games.CATALOG).read_text())['titles'])
    write_json(path, data)
    return path


# ---- the lead's QEMU run -----------------------------------------------------------------------

def explore(identity, root=ROOT, archive_dir=None, text_records=False, replace=False, image=None):
    root = Path(root).resolve()
    value = load_steps(identity, root)
    case = bootstrap(identity, text_records, games.media_optical(games.installation_plans(root)[identity]))
    case['_dos_calibrate'] = {'title': identity, 'steps': value, 'archive_dir': str(Path(archive_dir).resolve()) if archive_dir else None,
                              'text_records': bool(text_records), 'replace': bool(replace)}
    validate_case(case, root)
    return run_exploration(case, root, image)


def run_exploration(case, root=ROOT, image=None):
    """Shared runner/resource path for installer and gameplay exploration."""
    import run as runner
    root = Path(root).resolve()
    profile = runner.load(root / 'tests/profiles' / (PROFILE + '.json'))
    toolchain = json.loads((root / 'config/toolchain.json').read_text())
    require(profile['machine'] == toolchain['qemu_machine'] and profile['accelerator'] == 'tcg', 'the pinned qemu-t23 TCG profile')
    image = Path(image or root / 'build/f0/ciukios.img').resolve()
    require(image.is_file(), 'canonical image missing: ' + str(image) + ' (make build-full; no implicit build)')
    executable = shutil.which('qemu-system-i386')
    require(executable is not None, 'qemu-system-i386 unavailable')
    firmware = runner.find_firmware(executable)
    with ExitStack() as locks:
        # Owner decision 2026-10-29: calibrations run in parallel while the
        # host has memory; each run holds one runner slot (CIUKI_RUNNER_SLOTS).
        locks.enter_context(res.SlotLock(res.common_lock(root)))
        result, directory = runner.run_case(root, SUITE, case, profile, image, executable, firmware)
    if 'guests' in case:
        print('%s: %s' % (result['outcome'].upper(), result['reason']))
        print('Run directory:', directory)
        print('Review: python3 -B scripts/test/dos_calibrate.py review --gameplay --ipx --title ' + case['guests'][0]['_dos_gameplay']['title'])
        return 0 if result.get('dos_ipx_calibration') else 1
    if '_dos_gameplay' in case:
        report = result.get('dos_gameplay_calibration', {})
        print('%s: %s' % (result['outcome'].upper(), result['reason']))
        print('Run directory:', directory)
        print('Review: python3 -B scripts/test/dos_calibrate.py review --gameplay --title ' + case['_dos_gameplay']['title'])
        return 0 if report.get('complete') else 1
    return summarize(case['_dos_calibrate']['title'], result, directory)


def summarize(identity, result, directory):
    report = result.get('dos_calibration')
    print('%s: %s' % (result['outcome'].upper(), result['reason']))
    print('Run directory:', directory)
    if report is None:
        return 1
    print('Captures: %s/%s (%d steps)' % (OUTPUT, identity, len(report['steps'])))
    print('Review:   python3 -B scripts/test/dos_calibrate.py review --title ' + identity)
    if report['installed']:
        print('Installed tree:', report['extraction']['destination'], '(%d files)' % len(report['installed']))
        print('After reviewing the screens (nothing was pinned):')
        for command in report['next_commands']:
            print('  ' + command)
    else:
        print('Installed tree not copied:', report['extraction'].get('error'))
    return 0 if report['complete'] and report['installed'] else 1


def main(argv=None, root=ROOT):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('action', choices=('generate', 'validate', 'explore', 'review', 'promote'))
    parser.add_argument('--title')
    parser.add_argument('--gameplay', action='store_true', help='input/checkpoint calibration using the complete Games acceptance path; --ipx selects a pair')
    parser.add_argument('--ipx', action='store_true', help='gameplay: explore the isolated host/join pair')
    parser.add_argument('--role', choices=('host', 'join'), help='IPX review/promote: select one role (promotion requires it)')
    parser.add_argument('--archive-dir', type=Path, help='explore: read-only pinned archive cache (default build/downloads/dos-titles)')
    parser.add_argument('--image', type=Path, help='explore: another canonical image (default build/f0/ciukios.img)')
    parser.add_argument('--text-records', action='store_true', help='explore: the image emits [dos-calibrate] text records')
    parser.add_argument('--replace', action='store_true', help='explore: replace build/calibration/<id> of an earlier run')
    parser.add_argument('--reviewer', help='promote: who reviewed the screens')
    args = parser.parse_args(argv)
    root = Path(root)
    require(args.action in ('generate', 'explore', 'review', 'promote') or args.title is None, 'validate checks every title')
    require(args.action == 'explore' or not (args.archive_dir or args.image or args.text_records or args.replace), 'explore options')
    require(args.action == 'promote' or args.reviewer is None, '--reviewer is a promote option')
    require(not args.ipx or args.gameplay, '--ipx requires --gameplay')
    require(args.role is None or args.ipx and args.action in ('review', 'promote'), '--role requires IPX review/promote')
    if args.gameplay:
        import dos_gameplay
        return dos_gameplay.dispatch(args, root)
    if args.action == 'generate':
        drafts = generate(root)
        selected = [args.title] if args.title else sorted(drafts)
        require(all(t in drafts for t in selected), 'unknown title')
        written = []
        for identity in selected:
            path = local(root, PLANS + '/' + identity + '.json')
            if path.exists():
                continue
            path.parent.mkdir(parents=True, exist_ok=True)
            write_json(path, drafts[identity]); written.append(identity)
        print('Wrote %d unverified draft step file(s)%s; existing files are never overwritten' % (len(written), ': ' + ', '.join(written) if written else ''))
        return 0
    if args.action == 'validate':
        plans = games.installation_plans(root)
        drift = []
        for identity in sorted(plans):
            value = load_steps(identity, root)
            if dos_fixtures.sha(root / value['source']) != value['source_sha256']:
                drift.append(identity)
        verified = sum(s['verified'] for i in plans for s in load_steps(i, root)['steps'])
        print('PASS: %d step files, %d verified steps; %d install20 titles calibrated' % (
            len(plans), verified, sum(all(s['status'] == 'calibrated' for s in p['steps']) for p in plans.values())))
        if drift:
            print('Note: playbook changed since the draft of: ' + ', '.join(drift))
        return 0
    require(args.title is not None and dos_titles.ID.fullmatch(args.title), 'explicit --title')
    if args.action == 'explore':
        return explore(args.title, root, args.archive_dir, args.text_records, args.replace, args.image)
    if args.action == 'review':
        print(review(args.title, root)); return 0
    require(args.reviewer is not None, 'promote needs --reviewer')
    print('Promoted to', promote(args.title, args.reviewer, root))
    print('Regenerate the cases: python3 -B scripts/test/dos_games.py write-cases')
    return 0


if __name__ == '__main__':
    try:
        raise SystemExit(main())
    except (OSError, ValueError, RuntimeError, subprocess.SubprocessError) as error:
        print(str(error), file=sys.stderr); raise SystemExit(1)
