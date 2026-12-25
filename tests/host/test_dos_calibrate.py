"""fx-calibrate-tool: the installer explorer (scripts/test/dos_calibrate.py).

Host evidence only: no QEMU (tests/host/fake_qemu.py and acceptance FakeQMP
stand in), no image build, no game bytes (synthetic ZIP and FAT fixtures,
throwaway files under build/host/dos-calibrate).
"""
from contextlib import contextmanager
import copy
import hashlib
import io
import json
import os
import re
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
import zipfile
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'scripts/test'))
sys.path.insert(0, str(Path(__file__).resolve().parent))
import acceptance  # noqa: E402
import dos_calibrate as cal  # noqa: E402
import dos_fixtures  # noqa: E402
import dos_games as games  # noqa: E402
import dos_gameplay as gameplay  # noqa: E402
import resources as res  # noqa: E402
import run as runner  # noqa: E402
from test_acceptance import FakeQMP, boot_lines, drive, ppm  # noqa: E402
from test_dos_games20 import catalog_root, ready_title, save_title  # noqa: E402
from test_normal_boot import frame as desktop_frame  # noqa: E402
from test_runner import FakeHost  # noqa: E402

SCRATCH = ROOT / 'build/host/dos-calibrate'
SCRATCH.mkdir(parents=True, exist_ok=True)
HAVE_FAT_TOOLS = all(shutil.which(t) for t in ('mkfs.fat', 'mcopy', 'mmd', 'mdir', 'mtype', 'fsck.fat'))
VM_LINES = ['[launch-stage] name=dosbox pid=12 stage=vm-create window=Calibration',
            '[user 7] [desktop] focus pid=12 window=4 titled=1 internal=0 app=dosbox',
            '[dosvm-window] video vm=1 gen=7 vbe=0 width=720 height=400 text=1']
PNG = b'\x89PNG\r\n\x1a\n'


def sha(data):
    return hashlib.sha256(data).hexdigest()


def text_frame(text, vm=1, gen=7, frame=1, columns=None):
    """[dos-calibrate] records of one CP437 text frame (one row)."""
    cells = text if isinstance(text, bytes) else text.encode('cp437')
    columns = columns or len(cells)
    prefix = '[user 9] [dos-calibrate] vm=%d gen=%d frame=%d ' % (vm, gen, frame)
    rows = [prefix + 'begin columns=%d rows=1' % columns]
    rows += [prefix + 'at=%d hex=%s' % (at, cells[at:at + 48].hex()) for at in range(0, len(cells), 48)]
    return rows + [prefix + 'end']


def short_steps(identity='doom', settle=None, root=ROOT):
    """A small valid step file: the first step of every install20 phase."""
    value = copy.deepcopy(cal.generate(root)[identity])
    steps, seen = [], set()
    for step in value['steps']:
        if step['group'] not in seen:
            seen.add(step['group']); steps.append(step)
    for step in steps:
        step['settle'] = dict(settle or {'kind': 'quiet', 'seconds': 1, 'timeout': 3, 'changed': False})
        step['actions'] = [{'keys': ['ret'], 'pause': 0.05}]
    value['steps'] = steps
    return value


def write_steps(root, value):
    path = Path(root) / cal.PLANS / (value['title'] + '.json'); path.parent.mkdir(parents=True, exist_ok=True)
    cal.write_json(path, value)
    return path


def pin_archive(root, identity, members):
    """A synthetic outer ZIP pinned in a scratch catalog (never game bytes)."""
    buffer = io.BytesIO()
    with zipfile.ZipFile(buffer, 'w') as archive:
        for name, data in members.items():
            archive.writestr(name, data)
    data = buffer.getvalue()
    title, pin = games.title_for(identity, root)
    cache = Path(root) / games.CACHE; cache.mkdir(parents=True, exist_ok=True)
    (cache / pin['archive']).write_bytes(data)
    pin.update(status='pinned', sha256=sha(data), size=len(data))
    pins = json.loads((Path(root) / games.PINS).read_text())
    pins['titles'] = [pin if p['id'] == identity else p for p in pins['titles']]
    (Path(root) / games.PINS).write_text(json.dumps(pins, indent=2) + '\n')
    for source in {pin.get('provenance', pin['licence']['source']), 'third_party/games/%s-shareware/UPSTREAM.json' % identity}:
        path = Path(root) / source
        if source.startswith('third_party/') and path.is_file():
            upstream = json.loads(path.read_text()); upstream.update(status='pinned', sha256=pin['sha256'], size=pin['size'])
            path.write_text(json.dumps(upstream))
    return games.title_for(identity, root)


def mtools(*args):
    return dos_fixtures.run(list(args))


def fat(path, megabytes, files=(), directories=()):
    """A FAT16 volume built with dosfstools/mtools (sector-per-cluster 1)."""
    with Path(path).open('wb') as stream:
        stream.truncate(megabytes * 1024 ** 2)
    dos_fixtures.run(['mkfs.fat', '--invariant', '-F', '16', '-s', '1', '-S', '512', path])
    for folder in directories:
        dos_fixtures.run(['mmd', '-i', path, '::' + folder])
    if files:
        games.copy_files(path, dict(files), Path(path).parent)
    return Path(path)


def nested_image(work, files=(), directories=(), real_cut=False):
    """UNIFIED.IMG: an MBR (type 6, LBA 1) and a 4 MiB FAT16 partition."""
    if real_cut:
        # Production geometry: 128 MiB logical disk, FAT16 at LBA 63.
        part = work / 'nested.part'
        with part.open('wb') as stream:
            stream.truncate(262081 * 512)
        mtools('mkfs.fat', '--invariant', '-F', '16', '-s', '4', part)
        with part.open('rb') as stream:
            end = part.stat().st_size
            while end:
                start = max(0, end - 65536)
                stream.seek(start); block = stream.read(end - start).rstrip(b'\0')
                if block:
                    end = ((start + len(block) + 511) // 512) * 512
                    break
                end = start
            stream.seek(0); data = stream.read(end)
        part.unlink()
        mbr = bytearray(63 * 512); mbr[450] = 14
        struct.pack_into('<II', mbr, 454, 63, 262081); mbr[510:512] = b'\x55\xaa'
        return bytes(mbr) + data
    part = fat(work / 'nested.part', 4, files, directories)
    data = part.read_bytes(); part.unlink()
    mbr = bytearray(512); mbr[450] = 6; struct.pack_into('<II', mbr, 454, 1, len(data) // 512); mbr[510:] = b'\x55\xaa'
    return bytes(mbr) + data


def disk_image(work, nested, extra=()):
    """A canonical-image stand-in: MBR (type 0x0c, LBA 1) and the system
    volume with SYSTEM/DOS/UNIFIED.IMG (contiguous on a fresh volume)."""
    outer = fat(work / 'outer.part', 16, {'/SYSTEM/DOS/UNIFIED.IMG': nested, '/SYSTEM/DOS/UNIFIED.SHA': sha(nested).encode() + b'\n', **dict(extra)})
    data = outer.read_bytes(); outer.unlink()
    mbr = bytearray(512); mbr[450] = 0x0c; struct.pack_into('<II', mbr, 454, 1, len(data) // 512); mbr[510:] = b'\x55\xaa'
    image = work / 'image.raw'; image.write_bytes(bytes(mbr) + data)
    return image


def write_nested(disk, files, scratch, directories=()):
    """Simulate guest writes as a production journal; never edit base/sidecar."""
    from win32_inventory import FatVolume
    offset, size = games.partition(disk)
    outer = Path(scratch) / 'outer-view.raw'
    with Path(disk).open('rb') as stream:
        stream.seek(offset); outer.write_bytes(stream.read(size))
    after = Path(scratch) / 'guest-after.raw'
    with outer.open('rb') as stream:
        fatvol = FatVolume(stream)
        base = fatvol.content(fatvol.walk()['C:\\SYSTEM\\DOS\\UNIFIED.IMG'])
        start, count = struct.unpack_from('<II', base, 454)
        after.write_bytes(base)
        with after.open('r+b') as output:
            output.truncate((start + count) * 512)
            current = games.desktop_c(stream)
            if current:
                for lba, data in current[0].sectors.items():
                    output.seek(lba * 512); output.write(data)
    volume = str(after) + '@@' + str(start * 512)
    for directory in directories:
        mtools('mmd', '-i', volume, '::' + directory)
    games.copy_files(volume, files, scratch)
    journal = desktop_journal(scratch, base, after)
    after.unlink()
    profile = '/Windows/Profiles/u000003e8/Settings/DOS/' + games.journal_name(sha(base))
    games.copy_files(outer, {profile: journal}, scratch)
    with Path(disk).open('r+b') as stream:
        stream.seek(offset); stream.write(outer.read_bytes())
    outer.unlink()


def desktop_journal(work, base, after):
    """fx-dosc: the desktop DOS Box C: journal of the guest writes between two
    images of the private disk, written by the production dos_save.c
    (tests/host/dos/journal_writer.c)."""
    writer = SCRATCH / 'journal_writer'
    if not writer.exists():
        subprocess.run(['clang', '-DFS_HOST', '-D_POSIX_C_SOURCE=200809L', '-std=c17', '-O1', '-pthread',
                        '-I', str(ROOT / 'src/kernel/include'), '-I', str(ROOT / 'src/kernel/fs'),
                        str(ROOT / 'src/kernel/fs/fs_port.c'), str(ROOT / 'src/kernel/fs/blkreq.c'),
                        str(ROOT / 'src/kernel/lib/sha256.c'),
                        str(ROOT / 'src/kernel/vm/dos_save.c'), str(ROOT / 'tests/host/dos/journal_writer.c'),
                        '-o', str(writer)], check=True)
    paths = [Path(work) / name for name in ('journal-base.raw', 'journal-after.raw', 'journal.cow')]
    paths[0].write_bytes(base)
    if not isinstance(after, Path):
        paths[1].write_bytes(after)
    subprocess.run([str(writer), str(paths[0]), str(after if isinstance(after, Path) else paths[1]), sha(base), str(paths[2])], check=True, capture_output=True)
    data = paths[2].read_bytes()
    for path in paths:
        path.unlink(missing_ok=True)
    return data


class SliceHost:
    """run.Host's export boundary over a disk file standing in for the
    overlay: a writable slice is copied back, a read-only one is not."""
    def __init__(self, disk, before_readonly=None):
        self.disk = Path(disk); self.before_readonly = before_readonly; self.exports = []

    @contextmanager
    def _slice(self, directory, offset, size, writable):
        path = Path(directory) / ('slice-%d.raw' % len(self.exports)); self.exports.append((offset, size, writable))
        with self.disk.open('rb') as stream:
            stream.seek(offset); path.write_bytes(stream.read(size))
        try:
            yield path
            if writable:
                with self.disk.open('r+b') as stream:
                    stream.seek(offset); stream.write(path.read_bytes())
        finally:
            path.unlink(missing_ok=True)

    @contextmanager
    def export_writable(self, overlay, directory, offset, size):
        with self._slice(directory, offset, size, True) as path:
            yield path

    @contextmanager
    def export_readonly(self, overlay, directory, offset, size):
        if self.before_readonly:
            self.before_readonly(self.disk); self.before_readonly = None
        with self._slice(directory, offset, size, False) as path:
            yield path


class RunnerHost(FakeHost):
    """test_runner's scripted QEMU boundary plus SliceHost's exports."""
    def __init__(self, cgroup, disk, before_readonly=None):
        super().__init__(cgroup); self.slices = SliceHost(disk, before_readonly)

    def export_writable(self, *args):
        return self.slices.export_writable(*args)

    def export_readonly(self, *args):
        return self.slices.export_readonly(*args)


class Base(unittest.TestCase):
    FAST = True   # acceptance key holds without real sleeps (virtual-clock tests)

    def setUp(self):
        self.temp = tempfile.TemporaryDirectory(dir=SCRATCH); self.root = Path(self.temp.name)
        self.sleep = patch.object(acceptance.time, 'sleep', lambda s: None) if self.FAST else None
        if self.sleep:
            self.sleep.start()

    def tearDown(self):
        if self.sleep:
            self.sleep.stop()
        self.temp.cleanup()


# ---- step files ---------------------------------------------------------------------

class StepFileTests(Base):
    def test_drafts_are_deterministic_unverified_and_the_tracked_files_validate(self):
        first, second = cal.generate(), cal.generate()
        self.assertEqual(first, second)
        plans = games.installation_plans()
        self.assertEqual(set(first), set(plans))
        for identity, value in first.items():
            with self.subTest(title=identity):
                self.assertTrue(all(s['verified'] is False and s['expectation'] is None for s in value['steps']))
                self.assertEqual([s['group'] for s in value['steps']][0], 'desktop-dosvm')
                self.assertEqual(value['steps'][-1]['group'], 'installed-return')
                tracked = cal.load_steps(identity)
                # A tracked draft equals the generator's output until the lead edits it:
                # a calibration marks steps verified or restructures them (copy to C:,
                # one command per step, the orderly EXIT close).
                edited = (any(s['verified'] for s in tracked['steps'])
                          or [s['name'] for s in tracked['steps']] != [s['name'] for s in value['steps']])
                if not edited and tracked['source_sha256'] == value['source_sha256']:
                    self.assertEqual(tracked, value)
                # Every tracked step file ends with the orderly close (the journal seal).
                self.assertTrue(cal.closes(tracked['steps'], len(tracked['steps']) - 1), identity)

    def test_every_step_cites_its_playbook_line(self):
        for identity, value in cal.generate().items():
            lines = (ROOT / value['source']).read_text().splitlines()
            for step in value['steps']:
                with self.subTest(title=identity, step=step['name']):
                    line = lines[step['source_line'] - 1]
                    if step['instruction'].startswith(('install20 ', 'Run from', 'Playbook line')):
                        self.assertTrue(line.startswith(('## ', '### ')), line)
                    else:
                        self.assertEqual(step['instruction'], line.strip())

    def test_drafts_type_only_explicit_keys_and_the_install20_destination(self):
        cases = {
            'Select `Sound Blaster 16 or AWE32`: choose `IRQ 5`.': [],
            'Text: `Please select a drive and directory to install this game to, and press [Enter].`': [],
            'Prompt: `[Press any key to continue.]`': [],
            'Keys: Automatic transition into `SETUP.EXE`.': [],
            'Press `down` twice to highlight `Sound Blaster`, press `ret`.': [{'keys': ['down', 'down']}, {'keys': ['ret']}],
            'Keys: Press `ret` (or any key) -> launches `SETUP.EXE`.': [{'keys': ['ret']}],
            'Main Menu: Highlight `Sound` (or `Sound Menu`), press `ret`.': [{'keys': ['ret']}],
            'Action / Keys: Press any key to exit to DOS.': [{'keys': ['ret']}],
            'Press `F10` (`Accept` / save) or select `Save parameters`. Press `ret`.': [{'keys': ['f10']}, {'keys': ['ret']}],
        }
        for line, expected in cases.items():
            with self.subTest(line=line):
                self.assertEqual(cal.actions_for(line, 'C:\\GAME\\X'), expected)
        for line in ('Keys: Enter `C:\\GAME\\OTHER`, press `ret`.', 'Keys: Edit destination to `C:\\GAME\\OTHER`, press `ret`.',
                     'Action / Keys: Backspace default, type `C:\\GAME\\OTHER`, press `Enter`.'):
            actions = cal.actions_for(line, 'C:\\GAME\\X')
            self.assertEqual(actions[2:], [{'text': 'C:\\GAME\\X'}, {'keys': ['ret']}])
            self.assertEqual(actions[1]['keys'], ['backspace'] * cal.EDIT_CLEAR)

    def test_a_setup_the_installer_starts_is_observed_not_typed(self):
        doom = cal.generate()['doom']
        first = next(s for s in doom['steps'] if s['group'] == 'sound-setup')
        self.assertEqual((first['actions'], first['screen']), ([], 'SETUP.EXE started by the installer'))
        hexen = cal.generate()['hexen']
        self.assertEqual(next(s for s in hexen['steps'] if s['group'] == 'direct-zip')['actions'][0], {'text': 'D:\\SYSTEM\\MEDIA\\HEXEN\\CALCOPY.BAT'})

    def test_schema_refuses_unsafe_unbounded_and_ambiguous_steps(self):
        value = cal.generate()['doom']; plan = games.installation_plans()['doom']
        def step(**fields):
            return lambda v: v['steps'][1].update(fields)
        mutations = {
            'extra field': step(note='x'), 'name': step(name='../x'), 'duplicate name': step(name=value['steps'][0]['name']),
            'group': step(group='gameplay'), 'unknown key': step(actions=[{'keys': ['made-up']}]),
            'mouse': step(actions=[{'mouse': {'dx': 1}}]), 'power cut': step(actions=[{'power_cut': True}]),
            'keys and text': step(actions=[{'keys': ['ret'], 'text': 'x'}]), 'newline': step(actions=[{'text': 'A\nB'}]),
            'kind': step(settle={'kind': 'forever', 'seconds': 1, 'timeout': 2, 'changed': False}),
            'nan': step(settle={'kind': 'quiet', 'seconds': float('nan'), 'timeout': 2, 'changed': False}),
            'infinite': step(settle={'kind': 'quiet', 'seconds': 1, 'timeout': float('inf'), 'changed': False}),
            'boolean seconds': step(settle={'kind': 'quiet', 'seconds': True, 'timeout': 2, 'changed': False}),
            'seconds above timeout': step(settle={'kind': 'quiet', 'seconds': 5, 'timeout': 2, 'changed': False}),
            'changed': step(settle={'kind': 'quiet', 'seconds': 1, 'timeout': 2, 'changed': 'yes'}),
            'text without expectation': step(settle={'kind': 'text', 'seconds': 1, 'timeout': 2, 'changed': False}),
            'control expectation': step(expectation='C:\\\x07'), 'verified': step(verified='yes'), 'source line': step(source_line=0),
            'order': lambda v: v['steps'].insert(1, copy.deepcopy(v['steps'][-1]) | {'name': 'installed-return-9'}),
            'missing phase': lambda v: v.update(steps=[s for s in v['steps'] if s['group'] != 'sound-setup']),
            'budget': lambda v: [s.update(settle={'kind': 'quiet', 'seconds': 1, 'timeout': 1800, 'changed': False}) for s in v['steps']],
            'profile': lambda v: v.update(profile='qemu-e500'), 'title': lambda v: v.update(title='quake'),
            'source': lambda v: v.update(source='README.md'),
        }
        for name, mutate in mutations.items():
            changed = copy.deepcopy(value); mutate(changed)
            with self.subTest(mutation=name), self.assertRaises(ValueError):
                cal.validate(changed, plan)

    def test_identity_ignores_prose_and_review_marks_only(self):
        value = cal.generate()['doom']; identity = cal.steps_identity(value)
        changed = copy.deepcopy(value)
        changed['steps'][0].update(verified=True, screen='edited', instruction='edited', source_line=99)
        self.assertEqual(cal.steps_identity(changed), identity)
        changed['steps'][0]['actions'] = [{'keys': ['esc']}]
        self.assertNotEqual(cal.steps_identity(changed), identity)

    def test_generate_never_overwrites_a_step_file(self):
        root = catalog_root(self.root)
        for name in cal.PLAYBOOKS:
            (root / name).parent.mkdir(parents=True, exist_ok=True); shutil.copyfile(ROOT / name, root / name)
        with patch('sys.stdout', io.StringIO()):
            self.assertEqual(cal.main(['generate', '--title', 'doom'], root), 0)
            path = root / cal.PLANS / 'doom.json'; edited = json.loads(path.read_text())
            edited['steps'][0]['verified'] = True; cal.write_json(path, edited)
            self.assertEqual(cal.main(['generate'], root), 0)
        self.assertTrue(json.loads(path.read_text())['steps'][0]['verified'])
        self.assertEqual(len(list((root / cal.PLANS).glob('*.json'))), 20)


# ---- input, settles and the session --------------------------------------------------------

class SettleTests(unittest.TestCase):
    def test_quiet_tolerates_a_blink_but_not_a_single_change(self):
        constant = [(t, 'A') for t in range(6)]
        self.assertFalse(cal.quiet(constant[:3], 2.5, 4))
        self.assertTrue(cal.quiet(constant, 5, 4))
        change = [(t, 'A' if t < 3 else 'B') for t in range(6)]
        self.assertFalse(cal.quiet(change, 5, 4))           # A..A B..B: one transition
        self.assertTrue(cal.quiet(change + [(t, 'B') for t in range(6, 9)], 8, 4))
        blink = [(t, 'AB'[t % 2]) for t in range(6)]
        self.assertTrue(cal.quiet(blink, 5, 4))              # a blinking cursor
        busy = [(t, 'ABC'[t % 3]) for t in range(6)]
        self.assertFalse(cal.quiet(busy, 5, 4))

    def test_changed_waits_for_a_state_outside_the_previous_screen(self):
        step = {'settle': {'kind': 'quiet', 'seconds': 2, 'timeout': 10, 'changed': True}, 'expectation': None}
        settle = cal.Settle(step, 0, {'A1', 'A2'})
        for t in range(6):
            self.assertIsNone(settle.poll(t, None, 'A1' if t % 2 else 'A2'))
        self.assertIsNone(settle.poll(6, None, 'B'))
        self.assertIsNone(settle.poll(7, None, 'B'))
        self.assertEqual(settle.poll(8, None, 'B'), 'quiet')
        self.assertEqual(settle.final_states(8), {'B'})
        stuck = cal.Settle(step, 0, {'A1'})
        self.assertEqual([stuck.poll(t, None, 'A1') for t in range(11)][-1], 'unmatched')

    def test_text_match_timeout_and_deadline(self):
        text = {'settle': {'kind': 'text', 'seconds': 1, 'timeout': 5, 'changed': False}, 'expectation': 'Install'}
        settle = cal.Settle(text, 0)
        self.assertIsNone(settle.poll(1, None, 'frame'))
        self.assertIsNone(settle.poll(2, 'C:\\>\n', ('text', 'C:\\>\n')))
        self.assertEqual(settle.poll(3, 'Install Shadow Warrior\n', None), 'matched')
        self.assertEqual(cal.Settle(text, 0).poll(5, None, None), 'unmatched')
        wait = {'settle': {'kind': 'timeout', 'seconds': 3, 'timeout': 3, 'changed': False}, 'expectation': None}
        settle = cal.Settle(wait, 0)
        self.assertIsNone(settle.poll(2, None, 'x')); self.assertEqual(settle.poll(3, None, 'x'), 'elapsed')

    def test_idle_waits_for_input_records_since_the_settle_and_a_quiet_screen(self):
        perf = '[dosvm] perf vm=1 gen=7 exits=0 gp=0 pf=0 db=0 timer=0 other=0 pm=0 busy_pm=%d idle_2f=0 idle_28=%d idle_16=%d idle_hlt=0'
        watch = cal.IdleWatch()
        for line in (perf % (6, 34, 0), perf % (6, 34, 0)):     # the prompt before the command
            watch.feed(line, (1, 7))
        step = {'settle': {'kind': 'idle', 'seconds': 2, 'timeout': 60, 'changed': False}, 'expectation': None}
        settle = cal.Settle(step, 0, idle_from=len(watch.records))
        self.assertIsNone(settle.poll(0, None, 'A', watch))
        self.assertIsNone(settle.poll(5, None, 'A', watch))      # earlier idle records are not evidence
        for t in range(6, 30):                                   # a long copy: busy, no input waits, a static screen
            watch.feed(perf % (500, 0, 0), (1, 7))
            self.assertIsNone(settle.poll(t, None, 'A', watch))
        watch.feed('[dosvm] perf vm=2 gen=9 exits=5 busy_pm=1 idle_2f=0 idle_28=9 idle_16=0 idle_hlt=0', (1, 7))
        watch.feed(perf % (20, 34, 0), (1, 7))
        self.assertIsNone(settle.poll(31, None, 'B', watch))     # one record only, and the screen just changed
        watch.feed(perf % (5, 0, 12), (1, 7))                    # an installer menu: INT 16h waits
        self.assertIsNone(settle.poll(32, None, 'B', watch))
        self.assertEqual(settle.poll(34, None, 'B', watch), 'idle')
        self.assertEqual(cal.Settle(step, 0, idle_from=len(watch.records)).poll(60, None, 'B', watch), 'unmatched')
        self.assertIn('idle', cal.PASSING)

    def test_text_frames_bind_the_vm_decode_cp437_and_drop_damaged_frames(self):
        frames = cal.TextFrames()
        for line in text_frame(b'other', vm=2) + text_frame(b'C:\\>\x01\xc9\xcd'):
            frames.feed(line, (1, 7))
        self.assertEqual(frames.latest, 'C:\\>☺╔═\n')
        frames.feed('[user 9] [dos-calibrate] vm=1 gen=7 frame=2 unavailable', (1, 7))
        self.assertIsNone(frames.latest)
        damaged = text_frame(b'A' * 60, frame=3); damaged[2] = damaged[2].replace('at=48', 'at=47')
        for line in damaged:
            frames.feed(line, (1, 7))
        self.assertIsNone(frames.latest); self.assertEqual(frames.damaged, 1)
        for line in text_frame(b'x' * 60, frame=4)[:2] + text_frame(b'ok', frame=5):
            frames.feed(line, (1, 7))
        self.assertEqual((frames.latest, frames.damaged), ('ok\n', 2))
        wide = cal.TextFrames()
        for line in text_frame(b'x', columns=161):
            wide.feed(line, (1, 7))
        self.assertIsNone(wide.latest)


class SessionTests(Base):
    """The explorer over acceptance's FakeQMP on a virtual clock."""
    def session(self, value, text_records=False, frames=None, on_key=None):
        case = cal.bootstrap(value['title'], text_records)
        case['_dos_calibrate'] = {'title': value['title'], 'steps': value, 'archive_dir': None, 'text_records': text_records, 'replace': False}
        cal.validate_case(case)
        session = cal.Session(case, 'abcd1234', self.root, self.catalog, read_ppm=runner.read_ppm, observe_screen=None)
        session.output.mkdir(parents=True); session.prepared = True
        keys = {'n#1': boot_lines(), 'ret#1': VM_LINES, **(on_key or {})}
        qmp = FakeQMP(frames=frames or [ppm((0, 0, 0)), ppm((40, 40, 40))], on_key=keys, parser=session.parser)
        return session, qmp

    def run_session(self, session, qmp, until=600.0):
        drive(session, qmp, until=until, step=0.05, lines=[(0, 'L:CPU signature=1'), (0.1, 'SELECT_READY')])

    def setUp(self):
        super().setUp()
        self.catalog = catalog_root(self.root / 'catalog')
        self.settles = [patch.object(cal, 'BOOT_SETTLE', 0), patch.object(cal, 'VM_SETTLE', 0)]
        for p in self.settles:
            p.start()

    def tearDown(self):
        for p in self.settles:
            p.stop()
        super().tearDown()

    def test_runs_every_step_continues_after_unmatched_and_saves_three_captures(self):
        value = short_steps()
        value['steps'][1]['settle'] = {'kind': 'quiet', 'seconds': 1, 'timeout': 3, 'changed': True}   # never changes: unmatched
        session, qmp = self.session(value)
        self.run_session(session, qmp)
        self.assertTrue(session.done, session.failed or session.pending())
        self.assertEqual(session.vm, (1, 7))
        self.assertEqual([r['result'] for r in session.rows], ['quiet', 'unmatched', 'quiet', 'quiet'])
        for row in session.rows:
            for ext in ('txt', 'png', 'log'):
                path = session.output / ('%s.%s' % (row['base'], ext))
                self.assertTrue(path.is_file()); self.assertEqual(sha(path.read_bytes()), row['artifacts'][ext])
            self.assertEqual(row['text_source'], 'unavailable')
            self.assertEqual(row['video'], {'vbe': '0', 'width': 720, 'height': 400, 'text': True})
        self.assertEqual(session.rows[0]['base'], '01-desktop-dosvm-1')
        self.assertIn(cal.TEXT_MISSING, (session.output / '01-desktop-dosvm-1.txt').read_text())
        self.assertTrue(set(VM_LINES) <= {r['text'] for r in session.parser.lines})
        self.assertTrue(all(r['focus']['dos_box'] for r in session.rows))
        png = [a for name, a in qmp.commands if name == 'screendump' and a.get('format') == 'png']
        self.assertEqual(len(png), 4)

    def test_qmp_input_is_the_runners_balanced_us_layout_encoding(self):
        value = short_steps()
        value['steps'][0]['actions'] = [{'text': 'SET BLASTER=A220'}, {'keys': ['ret']}]
        value['steps'][1]['actions'] = cal.actions_for('Keys: Edit string to `C:\\GAME\\DOOM`, press `ret`.', 'C:\\GAME\\DOOM')
        session, qmp = self.session(value)
        self.run_session(session, qmp)
        self.assertTrue(session.done)
        batches = [b for b in qmp.inputs if b[0]['type'] == 'key']
        down = [b for b in batches if b[0]['data']['down']]
        self.assertEqual(len(down) * 2, len(batches))
        for press, release in zip(batches[0::2], batches[1::2]):
            self.assertEqual([e['data']['key'] for e in release], [e['data']['key'] for e in reversed(press)])
            self.assertTrue(all(e['data']['down'] for e in press) and not any(e['data']['down'] for e in release))
        typed = [[e['data']['key']['data'] for e in b] for b in down]
        blaster = [c for c in acceptance.text_chords('SET BLASTER=A220')]
        start = typed.index(['meta_l', 'r'])
        self.assertIn(blaster, [typed[i:i + len(blaster)] for i in range(start, len(typed))])
        edit = [['end']] + [['backspace']] * cal.EDIT_CLEAR + acceptance.text_chords('C:\\GAME\\DOOM') + [['ret']]
        self.assertIn(edit, [typed[i:i + len(edit)] for i in range(len(typed))])
        self.assertIn(['shift', 'semicolon'], typed); self.assertIn(['backslash'], typed)
        stimuli = session.rows[1]['stimuli']
        self.assertEqual(stimuli[0]['keys'], 'end'); self.assertEqual(sum(1 for s in stimuli if s.get('keys') == 'backspace'), cal.EDIT_CLEAR)

    def test_text_records_drive_text_settles_and_the_text_capture(self):
        value = short_steps()
        value['steps'][1].update(expectation='Install DOOM', settle={'kind': 'text', 'seconds': 1, 'timeout': 30, 'changed': False})
        value['steps'][1]['actions'] = [{'keys': ['f1']}]
        screen = text_frame('C:\\>  Install DOOM v1.9', frame=2)
        session, qmp = self.session(value, text_records=True, on_key={'f1': text_frame('other VM', vm=2) + screen})
        self.run_session(session, qmp)
        self.assertTrue(session.done)
        row = session.rows[1]
        self.assertEqual((row['result'], row['text_source']), ('matched', 'records'))
        self.assertEqual((session.output / (row['base'] + '.txt')).read_text(), 'C:\\>  Install DOOM v1.9\n')
        self.assertEqual(session.case['steps'][2]['actions'][0]['text'], 'dosbox --name=Calibration --calibrate-text')
        self.assertEqual(row['focus'], {'dos_box': True, 'record': VM_LINES[1]})
        self.assertIn('[dos-calibrate] vm=1 gen=7 frame=2 end', (session.output / (row['base'] + '.log')).read_text())

    def test_fullscreen_prompt_changes_at_both_edges_settle_in_replay_and_exploration(self):
        # fx-cxdosinst: C: at the first/last DOS prompt row changes only
        # pixels the desktop pacing crop removes. Replay the real action
        # shape with fresh idle records, no optional text records.
        for replay in (False, True):
            for y in (3, 387):
                with self.subTest(replay=replay, y=y):
                    value = short_steps()
                    step = value['steps'][1]
                    step.update(actions=[{'text': 'C:'}, {'keys': ['ret']}],
                                settle={'kind': 'idle', 'seconds': 3, 'timeout': 12, 'changed': True})
                    session, qmp = self.session(value, on_key={
                        'ret#1': VM_LINES + ['[dosvm] fullscreen=1 vm=1 generation=7 mode=3']})
                    if replay:
                        shutil.rmtree(session.output)
                        case = cal.bootstrap(value['title'])
                        case['dos_install'] = {'title': value['title'], 'steps_identity': cal.steps_identity(value),
                                               'steps': value['steps']}
                        session = cal.InstallSession(case, 'abcd1234', self.root, self.catalog,
                                                     read_ppm=runner.read_ppm)
                        session.output.mkdir(exist_ok=True); session.prepared = True
                        qmp.parser = session.parser
                    before = ppm((0, 0, 0), 640, 400)
                    pixels = bytearray(640 * 400 * 3)
                    offset = (y * 640 + 10) * 3
                    pixels[offset:offset + 3] = b'\xff\xff\xff'
                    after = b'P6\n640 400\n255\n' + pixels
                    original = qmp.command

                    def command(name, arguments=None):
                        if name == 'screendump' and session.phase != 'boot':
                            qmp.frames = [after if session.index >= 1 else before]; qmp.shots = 0
                        return original(name, arguments)

                    qmp.command = command
                    perf = '[dosvm] perf vm=1 gen=7 exits=6 busy_pm=1 idle_2f=0 idle_28=48 idle_16=0 idle_hlt=0'
                    lines = [(0, 'L:CPU signature=1'), (0.1, 'SELECT_READY')]
                    lines += [(t, perf) for t in range(1, 120)]
                    drive(session, qmp, until=120, lines=lines)
                    try:
                        self.assertTrue(session.done, session.failed or session.pending())
                        self.assertEqual(session.rows[1]['result'], 'idle')
                        self.assertEqual(session.rows[1]['text_source'], 'unavailable')
                        self.assertLess(session.rows[1]['elapsed'], 12)
                    finally:
                        shutil.rmtree(session.output)

    def test_frame_crop_follows_only_our_vm_and_generation_and_returns_to_window(self):
        session, qmp = self.session(short_steps())
        session.vm = (1, 7)
        before = ppm((0, 0, 0), 640, 400)
        pixels = bytearray(640 * 400 * 3); pixels[0:3] = b'\xff\xff\xff'
        after = b'P6\n640 400\n255\n' + pixels

        def frames_differ():
            qmp.frames = [before, after]; qmp.shots = 0
            return session._frame(qmp) != session._frame(qmp)

        self.assertFalse(frames_differ())  # desktop bars excluded in a window
        for line in ('[dosvm] fullscreen=1 vm=2 generation=7 mode=3',
                     '[dosvm] fullscreen=1 vm=1 generation=8 mode=3'):
            session.parser.feed(line.encode() + b'\n')
        session._observe()
        self.assertFalse(frames_differ())
        session.parser.feed(b'[dosvm] fullscreen=1 vm=1 generation=7 mode=3\n')
        session._observe()
        self.assertTrue(frames_differ())
        session.parser.feed(b'[dosvm] fullscreen=0 vm=1 generation=7 result=0 suspended=0\n')
        session._observe()
        self.assertFalse(frames_differ())
        # Same number of black cropped pixels, different display geometry.
        qmp.frames = [before, ppm((0, 0, 0), 320, 736)]; qmp.shots = 0
        self.assertNotEqual(session._frame(qmp), session._frame(qmp))  # geometry is part of a state
        with patch.object(session.boot, '_pace_frame', return_value=None):
            self.assertIsNone(session._frame(qmp))  # an unreadable picture never proves a change

    def test_a_stopped_dos_vm_ends_the_exploration_and_leaves_steps_not_run(self):
        value = short_steps()
        stop = ['[dosvm] lifecycle stage=stop vm=1 generation=7 reason=3 vector=13 eip=00001234']
        session, qmp = self.session(value, on_key={'ret#3': stop})
        self.run_session(session, qmp)
        self.assertTrue(session.done)
        self.assertIn('stage=stop vm=1', session.vm_stopped)
        self.assertLess(len(session.rows), len(value['steps']))
        result = {'run_id': 'abcd1234', 'outcome': 'pass', 'reason': 'ok', 'cleanup': {'clean': True}, 'image': {'sha256': 'a' * 64}}
        report = session.finish(result)
        self.assertFalse(report['complete'])
        self.assertIn('not_run', [r['result'] for r in report['steps']])
        self.assertEqual(result['outcome'], 'not_run')
        self.assertTrue(report['extraction']['error'].startswith('not attempted'))

    STOP = '[dosvm] lifecycle stage=stop vm=1 generation=7 reason=%d vector=0 eip=00000000'
    CLEANUP = '[dosvm] lifecycle stage=cleanup vm=1 generation=7 result=%d data_loss=%d retained=0'
    RESULT = {'run_id': 'abcd1234', 'outcome': 'pass', 'reason': 'ok', 'cleanup': {'clean': True}, 'image': {'sha256': 'a' * 64}}

    def closing_steps(self):
        value = short_steps()
        value['steps'][-1]['actions'] = [{'text': 'EXIT'}, {'keys': ['ret']}]
        return value

    def test_an_orderly_exit_close_completes_the_exploration(self):
        value = self.closing_steps()
        # bootstrap Run (ret#1), three steps (ret#2..4), then EXIT's Enter (ret#5)
        close = [self.STOP % 0, '[user 7] [desktop] window closed pid=12', self.CLEANUP % (0, 0)]
        session, qmp = self.session(value, on_key={'ret#5': close})
        self.run_session(session, qmp)
        self.assertTrue(session.done, session.failed or session.pending())
        self.assertIsNone(session.failed)
        self.assertEqual([r['result'] for r in session.rows], ['quiet', 'quiet', 'quiet', 'matched'])
        self.assertEqual(session.rows[-1]['close'], {'stop': close[0], 'cleanup': close[2]})
        self.assertTrue((session.output / (session.rows[-1]['base'] + '.png')).is_file())
        report = session.finish(dict(self.RESULT))
        self.assertTrue(report['complete'])
        self.assertIsNone(report['vm_stopped'])
        self.assertEqual(report['vm_closed'], {'stop': close[0], 'cleanup': close[2]})
        self.assertNotIn('not_run', [r['result'] for r in report['steps']])

    def test_a_stop_before_the_final_exit_step_still_fails(self):
        value = self.closing_steps()
        stop = [self.STOP % 0, self.CLEANUP % (0, 0)]   # an orderly exit, but at step 2 (ret#3)
        session, qmp = self.session(value, on_key={'ret#3': stop})
        self.run_session(session, qmp)
        self.assertTrue(session.done)
        self.assertLess(len(session.rows), len(value['steps']))
        report = session.finish(dict(self.RESULT))
        self.assertFalse(report['complete'])
        self.assertIn('stage=stop vm=1', report['vm_stopped'])
        self.assertIsNone(report['vm_closed'])
        self.assertIn('not_run', [r['result'] for r in report['steps']])

    def test_an_exit_close_without_a_clean_seal_is_unmatched_and_incomplete(self):
        cases = {'data loss': [self.STOP % 0, self.CLEANUP % (0, 1)],
                 'cleanup error': [self.STOP % 0, self.CLEANUP % (-5, 0)],
                 'fault stop': [self.STOP % 2, self.CLEANUP % (0, 0)],
                 'no cleanup record': [self.STOP % 0]}
        for label, lines in cases.items():
            with self.subTest(label):
                shutil.rmtree(self.catalog / cal.OUTPUT, ignore_errors=True)
                session, qmp = self.session(self.closing_steps(), on_key={'ret#5': lines})
                self.run_session(session, qmp)
                self.assertTrue(session.done)
                self.assertEqual(session.rows[-1]['result'], 'unmatched')
                report = session.finish(dict(self.RESULT))
                self.assertFalse(report['complete'])
                self.assertIsNone(report['vm_closed'])
                self.assertIn('stage=stop vm=1', report['vm_stopped'])

    def test_an_idle_step_waits_until_the_guest_waits_for_input_again(self):
        value = short_steps()
        value['steps'][1]['settle'] = {'kind': 'idle', 'seconds': 2, 'timeout': 600, 'changed': False}
        perf = '[dosvm] perf vm=1 gen=7 exits=0 gp=0 pf=0 db=0 timer=0 other=0 pm=0 busy_pm=%d idle_2f=0 idle_28=%d idle_16=0 idle_hlt=0'
        session, qmp = self.session(value)
        # A copy keeps the guest busy until t=200 s, then the prompt waits again.
        lines = [(0, 'L:CPU signature=1'), (0.1, 'SELECT_READY')]
        lines += [(float(t), perf % (500, 0)) for t in range(10, 200, 2)] + [(float(t), perf % (6, 34)) for t in range(200, 260, 2)]
        drive(session, qmp, until=600.0, step=0.05, lines=lines)
        self.assertTrue(session.done, session.failed or session.pending())
        row = session.rows[1]
        self.assertEqual(row['result'], 'idle')
        self.assertGreater(row['elapsed'], 150)      # never before the busy period ended

    def test_exit_is_a_close_only_as_the_final_step(self):
        value = self.closing_steps()
        self.assertTrue(cal.closes(value['steps'], 3))
        self.assertFalse(cal.closes(value['steps'], 2))
        value['steps'][-1]['actions'] = [{'text': 'EXIT'}, {'keys': 'ret'}]
        self.assertTrue(cal.closes(value['steps'], 3))
        value['steps'][-1]['actions'] = [{'text': 'DIR'}, {'keys': ['ret']}]
        self.assertFalse(cal.closes(value['steps'], 3))

    def test_an_unexpected_reset_stays_fatal(self):
        value = short_steps(settle={'kind': 'quiet', 'seconds': 1, 'timeout': 30, 'changed': True})
        session, qmp = self.session(value)
        qmp.on_key['ret#2'] = [{'event': 'RESET', 'data': {'guest': True, 'reason': 'guest-reset'}}]
        self.run_session(session, qmp)
        self.assertIn('unexpected guest reset', session.failed)

    def test_the_case_is_only_the_generated_bootstrap(self):
        value = short_steps()
        case = cal.bootstrap('doom'); case['_dos_calibrate'] = {'title': 'doom', 'steps': value, 'archive_dir': None, 'text_records': False, 'replace': False}
        self.assertEqual(runner.case_kind(case), acceptance.KIND)
        bad = copy.deepcopy(case); bad['steps'].append({'name': 'extra', 'actions': [{'keys': 'ret'}]})
        with self.assertRaises(ValueError):
            cal.validate_case(bad)
        bad = copy.deepcopy(case); bad['_dos_calibrate']['steps']['steps'][0]['actions'] = [{'power_cut': True}]
        with self.assertRaises(ValueError):
            runner.case_kind(bad)


class ParallelRunTests(Base):
    """Parallel calibrations (owner 2026-10-29): runs in other slots create and
    delete files while this run walks build/test-runs (2026-10-30: biomenace
    dad21c9a failed on 0a94c57c/pace.ppm, a live run started in the same second)."""
    def setUp(self):
        super().setUp()
        self.catalog = catalog_root(self.root / 'catalog')
        self.settles = [patch.object(cal, 'BOOT_SETTLE', 0), patch.object(cal, 'VM_SETTLE', 0)]
        for p in self.settles:
            p.start()

    def tearDown(self):
        for p in self.settles:
            p.stop()
        super().tearDown()

    def vanishing(self, victim):
        """os.lstat as seen while another slot deletes `victim` right after
        the directory listing named it (a pace.ppm, a pruned run)."""
        real, fired = os.lstat, []

        def lstat(path, *args, **kwargs):
            if not fired and not kwargs and isinstance(path, (str, Path)) and Path(path) == victim:
                fired.append(path)      # once: rmtree's own lstat calls pass through
                shutil.rmtree(victim) if victim.is_dir() else victim.unlink()
            return real(path, *args, **kwargs)
        return patch.object(res.os, 'lstat', side_effect=lstat)

    def test_the_budget_walk_skips_another_runs_vanished_pace_file(self):
        runs = self.root / 'build/test-runs'; live = runs / 'dos-calibration/0a94c57c'; own = runs / 'dos-calibration/dad21c9a'
        live.mkdir(parents=True); own.mkdir(parents=True)
        (live / acceptance.PACE_FILE).write_bytes(b'P6 frame'); (live / 'serial.log').write_bytes(b'x' * 10)
        (own / 'serial.log').write_bytes(b'y' * 7)
        with self.vanishing(live / acceptance.PACE_FILE):
            sizes = res.check_budget(runs)
        self.assertEqual(sizes['logical'], 17)
        # Another slot's FUSE export answers ENOTCONN while it unmounts (wolf3d 1d18b5d5
        # on 08e033cf/check-volume.raw): not countable, never an error of this run.
        export = live / 'check-volume.raw'; export.write_bytes(b'z' * 99)
        real = os.lstat

        def unmounting(path, *args, **kwargs):
            if Path(path) == export:
                raise OSError(107, 'Transport endpoint is not connected', str(path))
            return real(path, *args, **kwargs)
        with patch.object(res.os, 'lstat', side_effect=unmounting):
            self.assertEqual(res.check_budget(runs)['logical'], 17)
        export.unlink()
        # The walk still refuses a symlink.
        (own / 'link').symlink_to(own / 'serial.log')
        with self.assertRaisesRegex(res.Refusal, 'symlink'):
            res.usage(runs)

    def test_prune_tolerates_runs_that_vanish_or_another_slot_removes(self):
        runs = self.root / 'runs'; runs.mkdir()
        for i in range(8):
            d = runs / str(i); d.mkdir(); (d / 'serial.log').write_text('x')
            os.utime(d / 'serial.log', (100 + i, 100 + i)); os.utime(d, (100 + i, 100 + i))
        with self.vanishing(runs / '1'):            # another slot pruned it after our listing
            res.prune(runs)
        self.assertEqual(sorted(p.name for p in runs.iterdir()), ['3', '4', '5', '6', '7'])
        for i in range(2):
            d = runs / ('old%d' % i); d.mkdir(); os.utime(d, (10 + i, 10 + i))
        real = shutil.rmtree

        def raced(path, *args, **kwargs):           # the other slot removes the same run first
            real(path); return real(path, *args, **kwargs)
        with patch.object(res.shutil, 'rmtree', side_effect=raced):
            res.prune(runs)
        self.assertEqual(sorted(p.name for p in runs.iterdir()), ['3', '4', '5', '6', '7'])

    def test_two_sessions_created_together_keep_their_own_directories_and_qmp(self):
        sessions = []
        for identity, run_id in (('doom', 'aaaa1111'), ('heretic', 'bbbb2222')):
            value = short_steps(identity)
            case = cal.bootstrap(identity)
            case['_dos_calibrate'] = {'title': identity, 'steps': value, 'archive_dir': None, 'text_records': False, 'replace': False}
            cal.validate_case(case)
            directory = self.root / 'build/test-runs/dos-calibration' / run_id; directory.mkdir(parents=True)
            session = cal.Session(case, run_id, directory, self.catalog, read_ppm=runner.read_ppm, observe_screen=None)
            session.output.mkdir(parents=True); session.prepared = True
            qmp = FakeQMP(frames=[ppm((0, 0, 0)), ppm((40, 40, 40))], on_key={'n#1': boot_lines(), 'ret#1': VM_LINES},
                          parser=session.parser)
            sessions.append((session, qmp, directory, [(0, 'L:CPU signature=1'), (0.1, 'SELECT_READY')]))
        now = 0.0
        while now < 600 and not all(s.done or s.failed for s, *_ in sessions):
            for session, qmp, _, lines in sessions:          # lockstep: both runs tick in the same instants
                if session.done or session.failed:
                    continue
                while lines and lines[0][0] <= now:
                    session.parser.feed(lines.pop(0)[1].encode() + b'\n')
                session.tick(now, qmp)
            now += 0.05
        (a, qa, da, _), (b, qb, db, _) = sessions
        self.assertTrue(a.done and b.done, (a.failed, b.failed))
        self.assertNotEqual(a.boot.directory, b.boot.directory)
        self.assertIsNot(a.parser, b.parser)
        for session, qmp, directory in ((a, qa, da), (b, qb, db)):
            self.assertEqual(session.boot.directory, directory)
            dumps = [Path(args['filename']) for name, args in qmp.commands if name == 'screendump']
            self.assertTrue(dumps)
            for path in dumps:
                self.assertTrue(path.parent in (directory, session.output), path)
            self.assertIn(directory / acceptance.PACE_FILE, dumps)
            self.assertEqual(len(session.rows), 4)


# ---- staging and the installed tree -----------------------------------------------------------

@unittest.skipUnless(HAVE_FAT_TOOLS, 'dosfstools/mtools required')
class ExtractionTests(Base):
    def setUp(self):
        super().setUp()
        self.title, _ = games.title_for('doom'); self.plan = games.installation_plans()['doom']
        self.work = self.root / 'build/test-runs/dos-calibration/abcd1234'; self.work.mkdir(parents=True)

    def disk(self, game=None, cow=True):
        files = {'/GAME/DOOM/' + n: d for n, d in (game or {}).items()}
        directories = ['/GAME', '/GAME/DOOM', '/GAME/DOOM/EMPTY'] if game is not None else []
        extra = {'/USERS/S1/SCRATCH/VM00000007.COW': b'\0' * 2048} if cow else {}
        image = disk_image(self.work, nested_image(self.work), extra)
        if game is not None:
            write_nested(image, files, self.work, directories)
        return image

    def extract(self, image, staged=()):
        return cal.extract_installed(SliceHost(image), image, self.work / 'run.qcow2', self.work, self.title, self.plan, self.root,
                                     {'files': list(staged)})

    def test_copies_the_dos_tree_with_uppercase_paths_and_empty_folders(self):
        game = {'DOOM.EXE': b'MZ fixture', 'DEFAULT.CFG': b'snd_sbirq 5\n', 'SUB/DATA.BIN': b'\x01\x02'}
        report = self.extract(self.disk(game))
        destination = self.root / self.title['installed']['directory']
        self.assertEqual(report['destination'], str(destination))
        self.assertEqual({r['path'] for r in report['files']}, set(game))
        for name, data in game.items():
            self.assertEqual((destination / name).read_bytes(), data)
        self.assertTrue((destination / 'EMPTY').is_dir())
        self.assertEqual(report['guest_written'], sorted(game)); self.assertEqual(report['transient_overlays'], 1)
        self.assertEqual(sorted(p.name for p in destination.parent.iterdir()), ['doom-installed'])
        with self.assertRaisesRegex(ValueError, 'exists'):
            self.extract(self.disk(game))

    def test_reads_the_tree_from_the_desktop_c_journal(self):
        """fx-dosc: the guest's writes are in the user's profile, not in
        UNIFIED.IMG; the tree is UNIFIED.IMG plus the committed records."""
        staged = {'/GAME/DOOM/G20RUN.BAT': b'@ECHO OFF\r\n'}
        base = nested_image(self.work, staged, ['/GAME', '/GAME/DOOM'])
        part = self.work / 'after.part'; part.write_bytes(base[512:])
        game = {'DOOM.EXE': b'MZ installed', 'DEFAULT.CFG': b'snd_sbirq 7\n', 'SUB/DATA.BIN': bytes(range(256)) * 600}
        dos_fixtures.run(['mmd', '-i', part, '::/GAME/DOOM/EMPTY'])
        games.copy_files(part, {'/GAME/DOOM/' + n: d for n, d in game.items()}, self.work)
        after = base[:512] + part.read_bytes(); part.unlink()
        journal = desktop_journal(self.work, base, after)
        profile = '/Windows/Profiles/u000003e8/Settings/DOS/' + games.journal_name(sha(base))
        image = disk_image(self.work, base, {profile: journal, '/USERS/S1/SCRATCH/VM00000007.COW': b'\0' * 2048})
        report = self.extract(image, [{'path': '/GAME/DOOM/G20RUN.BAT', 'size': 11, 'sha256': sha(staged['/GAME/DOOM/G20RUN.BAT'])}])
        destination = self.root / self.title['installed']['directory']
        for name, data in game.items():
            self.assertEqual((destination / name).read_bytes(), data)
        self.assertTrue((destination / 'EMPTY').is_dir())
        self.assertEqual(report['guest_written'], sorted(game)); self.assertEqual(report['staged_unchanged'], ['G20RUN.BAT'])
        self.assertEqual(report['transient_overlays'], 1)
        self.assertTrue(report['desktop_c']['sealed'] and report['desktop_c']['journal'].endswith(games.journal_name(sha(base))))

    def test_an_absent_tree_names_the_transient_overlay(self):
        with self.assertRaisesRegex(ValueError, r'no desktop C: journal.*1 transient DOS overlay'):
            self.extract(self.disk(None))
        self.assertFalse((self.root / self.title['installed']['directory']).exists())

    def test_a_tree_in_the_base_does_not_replace_a_missing_journal(self):
        image = disk_image(self.work, nested_image(self.work, {'/GAME/DOOM/DOOM.EXE': b'MZ base'}))
        with self.assertRaisesRegex(ValueError, 'no desktop C: journal'):
            self.extract(image)
        self.assertFalse((self.root / self.title['installed']['directory']).exists())

    def test_only_staged_bytes_or_a_missing_executable_are_refused(self):
        game = {'DOOM.EXE': b'MZ staged'}
        staged = [{'path': '/GAME/DOOM/DOOM.EXE', 'size': 9, 'sha256': sha(b'MZ staged')}]
        with self.assertRaisesRegex(ValueError, 'no guest write'):
            self.extract(self.disk(game), staged)
        with self.assertRaisesRegex(ValueError, 'executable'):
            self.extract(self.disk({'README.TXT': b'x'}))
        self.assertFalse((self.root / self.title['installed']['directory']).exists())

    def test_a_long_or_lowercase_name_is_never_guessed_into_8_3(self):
        image = self.disk({'DOOM.EXE': b'MZ'})
        write_nested(image, {'/GAME/DOOM/Long Name.txt': b'x'}, self.work)
        with self.assertRaisesRegex(ValueError, '8.3'):
            self.extract(image)

    def test_staging_preserves_base_and_sidecar_and_writes_outer_media_only(self):
        root = catalog_root(self.root)
        pin_archive(root, 'doom', {'INSTALL.BAT': b'@ECHO OFF\r\n', 'DOOMS_19.1': b'part one'})
        image = self.disk(None, cow=False); before = sha(image.read_bytes())
        overlay = self.work / 'disk-copy.raw'; shutil.copyfile(image, overlay)
        host = SliceHost(overlay)
        staged = cal.stage(host, {'title': 'doom', 'archive_dir': None}, image, self.work / 'run.qcow2', self.work, root)
        self.assertEqual(sha(image.read_bytes()), before)
        self.assertEqual((staged['members'], staged['direct_zip'], staged['media']), (2, False, 'D:\\SYSTEM\\MEDIA\\DOOM'))
        # fx-calimg17: the first exploration of an installer runs before pin-installed,
        # so no exact list exists and no OWNREG.BAT is staged (inferred C:\\GAME discovery).
        self.assertEqual({r['path'] for r in staged['files']}, {'/SYSTEM/MEDIA/DOOM/INSTALL.BAT', '/SYSTEM/MEDIA/DOOM/DOOMS_19.1'})
        offset, size = games.partition(overlay)
        view = self.work / 'view.raw'
        with overlay.open('rb') as stream:
            stream.seek(offset); view.write_bytes(stream.read(size))
        nested = mtools('mtype', '-i', view, '::/SYSTEM/DOS/UNIFIED.IMG').stdout
        self.assertEqual(mtools('mtype', '-i', view, '::/SYSTEM/DOS/UNIFIED.SHA').stdout, sha(nested).encode() + b'\n')
        self.assertEqual(staged['base_sha256'], sha(nested))
        inner = self.work / 'inner.raw'; inner_offset, inner_size = games.nested_extent(view)
        with overlay.open('rb') as stream:
            stream.seek(offset + inner_offset); inner.write_bytes(stream.read(inner_size))
        self.assertEqual(mtools('mtype', '-i', view, '::/SYSTEM/MEDIA/DOOM/DOOMS_19.1').stdout, b'part one')
        self.assertEqual(nested, nested_image(self.work))
        with self.assertRaises(ValueError):
            mtools('mdir', '-i', inner, '::/GAME')
        with self.assertRaisesRegex(ValueError, 'already exists'):
            cal.stage(host, {'title': 'doom', 'archive_dir': None}, image, self.work / 'run.qcow2', self.work, root)

    def test_direct_zip_editions_copy_to_c_through_a_guest_batch(self):
        root = catalog_root(self.root)
        pin_archive(root, 'hexen', {'HEXEN.EXE': b'MZ demo', 'SETUP.EXE': b'MZ setup', 'DATA/LEVEL.DAT': b'level'})
        image = self.disk(None, cow=False); overlay = self.work / 'disk-copy.raw'; shutil.copyfile(image, overlay)
        staged = cal.stage(SliceHost(overlay), {'title': 'hexen', 'archive_dir': None}, image, self.work / 'run.qcow2', self.work, root)
        paths = {r['path'] for r in staged['files']}
        self.assertEqual(paths, {'/SYSTEM/MEDIA/HEXEN/HEXEN.EXE', '/SYSTEM/MEDIA/HEXEN/SETUP.EXE',
                                 '/SYSTEM/MEDIA/HEXEN/DATA/LEVEL.DAT', '/SYSTEM/MEDIA/HEXEN/CALCOPY.BAT'})
        offset, size = games.partition(overlay)
        with SliceHost(overlay).export_readonly(overlay, self.work, offset, size) as view:
            batch = mtools('mtype', '-i', view, '::/SYSTEM/MEDIA/HEXEN/CALCOPY.BAT').stdout
            self.assertIn(b'COPY /B D:\\SYSTEM\\MEDIA\\HEXEN\\HEXEN.EXE C:\\GAME\\HEXEN\\HEXEN.EXE\r\n', batch)
            self.assertLess(batch.index(b'MD C:\\GAME\r\n'), batch.index(b'MD C:\\GAME\\HEXEN\\DATA\r\n'))
            self.assertIn(b'COPY /B D:\\SYSTEM\\MEDIA\\HEXEN\\DATA\\LEVEL.DAT C:\\GAME\\HEXEN\\DATA\\LEVEL.DAT\r\n', batch)
            # fx-calimg17: a direct ZIP registers exactly its copied members in CALCOPY.BAT
            # (no OWNREG.BAT on its media), after the copies, with echo off once.
            lines = batch.decode('ascii').split('\r\n')
            self.assertEqual(lines.count('@ECHO OFF'), 1)
            self.assertEqual([line for line in lines if line.startswith('ECHO O\t')],
                             ['ECHO O\tC:\\GAME\\HEXEN\\' + name + '>>C:\\CIUKOWN\\HEXEN.TMP'
                              for name in ('DATA\\LEVEL.DAT', 'HEXEN.EXE', 'SETUP.EXE')])
            self.assertLess(max(i for i, line in enumerate(lines) if line.startswith('COPY /B ')),
                            lines.index('IF NOT EXIST C:\\CIUKOWN\\NUL MD C:\\CIUKOWN'))
            self.assertEqual(lines[-3:], ['ECHO CiukiOS ownership registration failed', ':OWNEND', ''])
            self.assertEqual(mtools('mtype', '-i', view, '::/SYSTEM/DOS/UNIFIED.IMG').stdout, nested_image(self.work))
        self.assertTrue(staged['direct_zip'])

    def test_a_pinned_installer_title_carries_ownreg_for_its_plan_target(self):
        """fx-calimg17: once the install is pinned, original-installer media carry
        OWNREG.BAT for exactly the pinned files at the plan's target."""
        root = catalog_root(self.root)
        title, _ = games.title_for('doom', root)
        title['installed']['files'] = [{'path': name, 'size': 2, 'sha256': sha(b'MZ')} for name in ('DOOM.EXE', 'SUB/DATA.BIN')]
        save_title(root, title)
        pin_archive(root, 'doom', {'INSTALL.BAT': b'@ECHO OFF\r\n'})
        image = self.disk(None, cow=False); overlay = self.work / 'disk-copy.raw'; shutil.copyfile(image, overlay)
        staged = cal.stage(SliceHost(overlay), {'title': 'doom', 'archive_dir': None}, image, self.work / 'run.qcow2', self.work, root)
        self.assertEqual({r['path'] for r in staged['files']}, {'/SYSTEM/MEDIA/DOOM/INSTALL.BAT', '/SYSTEM/MEDIA/DOOM/OWNREG.BAT'})
        offset, size = games.partition(overlay)
        with SliceHost(overlay).export_readonly(overlay, self.work, offset, size) as view:
            batch = mtools('mtype', '-i', view, '::/SYSTEM/MEDIA/DOOM/OWNREG.BAT').stdout
        self.assertEqual(batch, games.ownership_batch(title, games.installation_plans(root)['doom']['target'], ['DOOM.EXE', 'SUB/DATA.BIN']))
        text = batch.decode('ascii')
        self.assertTrue(text.startswith('@ECHO OFF\r\n'))
        self.assertIn('ECHO C:\\GAME\\DOOM>>C:\\CIUKOWN\\DOOM.TMP\r\n', text)
        self.assertEqual([line for line in text.split('\r\n') if line.startswith('ECHO O\t')],
                         ['ECHO O\tC:\\GAME\\DOOM\\DOOM.EXE>>C:\\CIUKOWN\\DOOM.TMP',
                          'ECHO O\tC:\\GAME\\DOOM\\SUB\\DATA.BIN>>C:\\CIUKOWN\\DOOM.TMP'])

    def test_staging_rejects_a_false_base_sidecar(self):
        root = catalog_root(self.root)
        pin_archive(root, 'doom', {'INSTALL.BAT': b'@ECHO OFF\r\n'})
        image = disk_image(self.work, nested_image(self.work), {'/SYSTEM/DOS/UNIFIED.SHA': b'0' * 64 + b'\n'})
        before = sha(image.read_bytes())
        with self.assertRaisesRegex(ValueError, 'UNIFIED.SHA does not match base bytes'):
            cal.stage(SliceHost(image), {'title': 'doom', 'archive_dir': None}, image,
                      self.work / 'run.qcow2', self.work, root)
        self.assertEqual(sha(image.read_bytes()), before)

    def test_staging_refuses_paths_outside_the_run(self):
        with self.assertRaises(ValueError):
            cal.stage(SliceHost(self.work / 'x'), {'title': 'doom', 'archive_dir': None}, self.work / 'x', ROOT / 'build/f0/run.qcow2', ROOT / 'build/f0', ROOT)

    def test_cut_base_stages_and_extracts_journal_writes_past_the_cut(self):
        root = catalog_root(self.root)
        pin_archive(root, 'doom', {'INSTALL.BAT': b'@ECHO OFF\r\n', 'DOOMS_19.1': b'part one'})
        base = nested_image(self.work, real_cut=True)
        self.assertEqual(struct.unpack_from('<II', base, 454), (63, 262081))
        self.assertLess(len(base), games.JOURNAL_SECTORS * 512)
        image = disk_image(self.work, base)
        overlay = self.work / 'overlay.raw'; shutil.copyfile(image, overlay)
        staged = cal.stage(SliceHost(overlay), {'title': 'doom', 'archive_dir': None}, image,
                           self.work / 'run.qcow2', self.work, root)
        program = bytes(range(256)) * 1536
        write_nested(overlay, {'/GAME/DOOM/DOOM.EXE': program}, self.work)
        report = cal.extract_installed(SliceHost(overlay), image, self.work / 'run.qcow2', self.work,
                                       self.title, self.plan, self.root, staged)
        self.assertEqual((self.root / self.title['installed']['directory'] / 'DOOM.EXE').read_bytes(), program)
        self.assertEqual(report['guest_written'], ['DOOM.EXE'])
        offset, size = games.partition(overlay)
        with SliceHost(overlay).export_readonly(overlay, self.work, offset, size) as view:
            self.assertEqual(mtools('mtype', '-i', view, '::/SYSTEM/DOS/UNIFIED.IMG').stdout, base)
            with view.open('rb') as stream:
                merged, _, facts = games.desktop_c(stream)
                self.assertTrue(any(lba * 512 >= len(base) for lba in merged.sectors))
                self.assertTrue(facts['sealed'])


@unittest.skipUnless(HAVE_FAT_TOOLS, 'dosfstools/mtools required')
class CutBaseGameplayStagingTests(Base):
    """Gameplay staging (option A, lead 2026-10-30) on the production cut geometry
    of image 67674443: UNIFIED.IMG is 54,607,872 bytes while its MBR declares a FAT16
    partition at LBA 63 of 262,081 sectors (134,217,728 bytes with the MBR)."""
    CUT = 54607872

    def setUp(self):
        super().setUp()
        self.catalog = catalog_root(self.root)
        self.title, _ = ready_title(self.catalog, 'wolf3d')
        directory = self.catalog / self.title['installed']['directory']
        self.config = b'wolf3d config before the game'
        (directory / 'CONFIG.WL1').write_bytes(self.config)
        self.title['installed']['files'].append({'path': 'CONFIG.WL1', 'size': len(self.config), 'sha256': sha(self.config)})
        save_title(self.catalog, self.title)
        self.exe = (directory / self.title['executable']).read_bytes()
        self.work = self.root / 'build/test-runs/dos-calibration/cafe0001'; self.work.mkdir(parents=True)
        # The production layout: an MBR at LBA 0, FAT16 at LBA 63 for 262,081 sectors, and
        # a base cut at 54,607,872 bytes. A filler file allocates every cluster below
        # the cut (as the shipped base's content does), so the guest's new clusters
        # lie past the cut, where the VM reads zeros under the journal.
        part = self.work / 'nested.part'
        with part.open('wb') as stream:
            stream.truncate(262081 * 512)
        mtools('mkfs.fat', '--invariant', '-F', '16', '-s', '4', part)
        boot = part.read_bytes()[:512]
        sectors = struct.unpack_from('<H', boot, 14)[0] + boot[16] * struct.unpack_from('<H', boot, 22)[0] + \
            struct.unpack_from('<H', boot, 17)[0] * 32 // 512
        filler = (self.CUT - 63 * 512 - sectors * 512) // 2048 * 2048
        games.copy_files(str(part), {'/FILLER.BIN': b'\x01' * filler}, self.work)
        mbr = bytearray(63 * 512); mbr[450] = 14
        struct.pack_into('<II', mbr, 454, 63, 262081); mbr[510:512] = b'\x55\xaa'
        with part.open('rb') as stream:
            self.base = bytes(mbr) + stream.read(self.CUT - len(mbr))
        part.unlink()
        self.assertEqual((len(self.base), struct.unpack_from('<II', self.base, 454)), (self.CUT, (63, 262081)))
        self.assertEqual((63 + 262081) * 512, 134217728)
        outer = self.work / 'outer.part'
        with outer.open('wb') as stream:
            stream.truncate(72 * 1024 ** 2)
        # FAT32 by cluster count (Microsoft FAT specification): 512-byte clusters.
        mtools('mkfs.fat', '--invariant', '-F', '32', '-s', '1', '-S', '512', outer)
        mtools('mmd', '-i', outer, '::/Windows')
        mtools('mmd', '-i', outer, '::/Windows/Profiles')
        games.copy_files(outer, {'/SYSTEM/DOS/UNIFIED.IMG': self.base, '/SYSTEM/DOS/UNIFIED.SHA': sha(self.base).encode() + b'\n'}, self.work)
        data = outer.read_bytes(); outer.unlink()
        mbr = bytearray(512); mbr[450] = 0x0c; struct.pack_into('<II', mbr, 454, 1, len(data) // 512); mbr[510:] = b'\x55\xaa'
        self.image = self.work / 'image.raw'; self.image.write_bytes(bytes(mbr) + data)
        self.backing = self.work / 'overlay-content.raw'; shutil.copyfile(self.image, self.backing)
        self.spec = {'title': 'wolf3d', 'role': 'single'}

    def stage(self):
        return games.stage(SliceHost(self.backing), self.spec, self.image, self.work / 'run.qcow2', self.work, self.catalog,
                           calibrating=True)

    def test_the_cut_base_is_refused_by_the_nested_route_and_staged_on_d(self):
        offset, size = games.partition(self.image)
        with SliceHost(self.image).export_readonly(self.image, self.work, offset, size) as view:
            # What the nested-FAT16 route did on 67674443 (wolf3d 3483eeca).
            with self.assertRaisesRegex(ValueError, 'nested partition bounds'):
                games.nested_extent(view)
        staged = self.stage()
        self.assertEqual(staged['media'], 'D:\\SYSTEM\\MEDIA\\WOLF3D')
        self.assertEqual(staged['base_sha256'], sha(self.base))
        with SliceHost(self.backing).export_readonly(self.backing, self.work, offset, size) as view:
            self.assertEqual(mtools('mtype', '-i', view, '::/SYSTEM/DOS/UNIFIED.IMG').stdout, self.base)   # base untouched
            self.assertEqual(mtools('mtype', '-i', view, '::/SYSTEM/DOS/UNIFIED.SHA').stdout, sha(self.base).encode() + b'\n')
            self.assertEqual(mtools('mtype', '-i', view, '::/SYSTEM/MEDIA/WOLF3D/WOLF3D.EXE').stdout, self.exe)
            self.assertEqual(mtools('mtype', '-i', view, '::/SYSTEM/MEDIA/WOLF3D/CONFIG.WL1').stdout, self.config)
            script = mtools('mtype', '-i', view, '::/SYSTEM/MEDIA/WOLF3D/G20RUN.BAT').stdout.decode('ascii').split('\r\n')
            link = mtools('mtype', '-i', view, '::/Windows/Start Menu/Programs/Games/Trial.lnk').stdout
            with view.open('rb') as stream:
                self.assertIsNone(games.desktop_c(stream))        # nothing pre-staged in a profile (first-boot provisioning)
        self.assertEqual(script[:5], ['@ECHO OFF', 'C:', 'IF NOT EXIST C:\\GAME\\NUL MD C:\\GAME',
                                      'IF NOT EXIST C:\\GAME\\WOLF3D\\NUL MD C:\\GAME\\WOLF3D',
                                      'COPY /B D:\\SYSTEM\\MEDIA\\WOLF3D\\CONFIG.WL1 C:\\GAME\\WOLF3D\\CONFIG.WL1 > NUL'])
        # fx-beta-uninstall: the copied pins are registered as C:\\CIUKOWN\\WOLF3D.OWN
        # (docs/design/program-ownership.md) after the copies and before the game,
        # in the batch's single echo-off context.
        record = 'C:\\CIUKOWN\\WOLF3D'
        owned = ['C:\\GAME\\WOLF3D\\CONFIG.WL1', 'C:\\GAME\\WOLF3D\\WOLF3D.EXE']
        self.assertEqual(script[5:], ['COPY /B D:\\SYSTEM\\MEDIA\\WOLF3D\\WOLF3D.EXE C:\\GAME\\WOLF3D\\WOLF3D.EXE > NUL',
                                      'IF NOT EXIST C:\\CIUKOWN\\NUL MD C:\\CIUKOWN', 'IF EXIST ' + record + '.OWN GOTO OWNEND']
                         + ['IF NOT EXIST ' + path + ' GOTO OWNFAIL' for path in owned]
                         + ['IF EXIST ' + record + '.TMP DEL ' + record + '.TMP', 'IF EXIST ' + record + '.TMP GOTO OWNFAIL']
                         + ['ECHO CIUKDOS1>' + record + '.TMP', 'IF NOT EXIST ' + record + '.TMP GOTO OWNFAIL',
                            'ECHO C:\\GAME\\WOLF3D>>' + record + '.TMP']
                         + ['ECHO O\t' + path + '>>' + record + '.TMP' for path in owned]
                         + ['REN ' + record + '.TMP WOLF3D.OWN', 'IF ERRORLEVEL 1 GOTO OWNFAIL',
                            'IF NOT EXIST ' + record + '.OWN GOTO OWNFAIL',
                            'ECHO CiukiOS ownership registered', 'GOTO OWNEND', ':OWNFAIL',
                            'ECHO CiukiOS ownership registration failed', ':OWNEND',
                            'CD \\GAME\\WOLF3D', 'WOLF3D.EXE', ''])
        self.assertEqual(link, games.shortcut(self.title, 'single'))
        command = re.search(rb'"(D:\\[^"]+)"', link)[1].decode()
        self.assertEqual(command, 'D:\\SYSTEM\\MEDIA\\WOLF3D\\G20RUN.BAT')
        self.assertLessEqual(len(command), 96); self.assertFalse(set(command) & set(';|><&'))   # apps/dosbox/autorun.h
        with self.assertRaisesRegex(ValueError, 'already exists'):
            self.stage()

    def test_the_copy_is_verified_in_the_desktop_c_journal(self):
        self.stage()
        with self.assertRaisesRegex(ValueError, 'no desktop C: journal'):
            games.verify_copied(SliceHost(self.backing), self.image, self.work / 'run.qcow2', self.work, self.spec, self.catalog)
        # What the guest's G20RUN.BAT and the game leave, written by the production dos_save.c
        # (past the cut: the copied clusters lie beyond the base's 54,607,872 bytes).
        played = b'wolf3d config after the game'
        write_nested(self.backing, {'/GAME/WOLF3D/WOLF3D.EXE': self.exe, '/GAME/WOLF3D/CONFIG.WL1': played,
                                    '/GAME/WOLF3D/SAVEGAM0.WL1': b'a save'}, self.work, directories=['/GAME', '/GAME/WOLF3D'])
        report = games.verify_copied(SliceHost(self.backing), self.image, self.work / 'run.qcow2', self.work, self.spec, self.catalog)
        self.assertEqual((report['files'], report['rewritten_config'], report['added']), (2, ['CONFIG.WL1'], ['SAVEGAM0.WL1']))
        self.assertTrue(report['sealed'])
        offset, size = games.partition(self.backing)
        with SliceHost(self.backing).export_readonly(self.backing, self.work, offset, size) as view:
            with view.open('rb') as stream:
                merged, _, _ = games.desktop_c(stream)
                self.assertTrue(any(lba * 512 >= self.CUT for lba in merged.sectors))
            self.assertEqual(mtools('mtype', '-i', view, '::/SYSTEM/DOS/UNIFIED.IMG').stdout, self.base)

    def test_a_missing_or_changed_pinned_file_fails_the_check(self):
        self.stage()
        write_nested(self.backing, {'/GAME/WOLF3D/WOLF3D.EXE': self.exe[:-1] + b'X'}, self.work, directories=['/GAME', '/GAME/WOLF3D'])
        with self.assertRaisesRegex(ValueError, r"missing \['CONFIG.WL1'\], changed \['WOLF3D.EXE'\]"):
            games.verify_copied(SliceHost(self.backing), self.image, self.work / 'run.qcow2', self.work, self.spec, self.catalog)


# ---- the exploration through run.py and the fake QEMU ------------------------------------------------

@unittest.skipUnless(HAVE_FAT_TOOLS, 'dosfstools/mtools required')
class RunnerExplorationTests(Base):
    FAST = False   # the runner's real loop and the scripted QEMU process

    def setUp(self):
        super().setUp()
        self.root = catalog_root(self.root)
        pin_archive(self.root, 'doom', {'INSTALL.BAT': b'@ECHO OFF\r\nDEICE\r\n', 'DOOMS_19.1': b'one'})
        self.value = short_steps()
        write_steps(self.root, self.value)
        work = self.root / 'fixture'; work.mkdir()
        self.image = disk_image(work, nested_image(work))
        self.disk = work / 'overlay-content.raw'; shutil.copyfile(self.image, self.disk)
        self.firmware = work / 'bios.bin'; self.firmware.write_bytes(b'firmware fixture')
        self.cgroup = work / 'cgroup'; self.cgroup.mkdir(); (self.cgroup / 'memory.events').write_text('oom 0\noom_kill 0\n')
        self.img = work / 'fake-img'
        self.img.write_text('#!/usr/bin/env python3\nimport pathlib,sys\nassert sys.argv[1:4]==["create","-f","qcow2"]\n'
                            'pathlib.Path(sys.argv[-1]).write_bytes(b"fixture overlay")\n')
        self.img.chmod(0o755)
        self.script = work / 'scenario.json'
        frames = [work / 'a.ppm', work / 'b.ppm']
        frames[0].write_bytes(ppm((0, 0, 0))); frames[1].write_bytes(ppm((50, 60, 70)))
        # fx-quiesce: the installed tree is read from the overlay after the
        # quit, so the fake guest's storage writer reports its drained cache.
        self.scenario = {'normal_boot': True, 'records': ['L:CPU signature=00000673', 'SELECT_READY'], 'writer': True,
                         'screens': [str(f) for f in frames], 'on_key': {'n#1': boot_lines(), 'ret#1': VM_LINES}}
        self.patches = [patch.object(runner, 'git_identity', return_value={'revision': 'fixture', 'dirty': False}),
                        patch.dict(os.environ, {'CIUKI_FAKE_SCRIPT': str(self.script)}),
                        patch.object(cal, 'BOOT_SETTLE', 0), patch.object(cal, 'VM_SETTLE', 0)]
        for p in self.patches:
            p.start()

    def tearDown(self):
        for p in reversed(self.patches):
            p.stop()
        super().tearDown()

    def explore(self, guest_files):
        self.script.write_text(json.dumps(self.scenario))
        host = RunnerHost(self.cgroup, self.disk, lambda disk: write_nested(disk, guest_files, self.root / 'fixture') if guest_files else None)
        case = cal.bootstrap('doom')
        case['_dos_calibrate'] = {'title': 'doom', 'steps': self.value, 'archive_dir': None, 'text_records': False, 'replace': False}
        profile = runner.load(ROOT / 'tests/profiles/qemu-t23.json')
        with res.ExclusiveLock(self.root / 'shared.lock'):
            result, directory = runner.run_case(self.root, cal.SUITE, case, profile, self.image,
                                                str(ROOT / 'tests/host/fake_qemu.py'), self.firmware, host=host, qemu_img=str(self.img))
        if getattr(host, 'tx', None) is not None:
            os.close(host.tx); os.close(host.rx)
        return result, directory

    def test_explore_review_and_promote_one_title_end_to_end(self):
        guest = {'/GAME/DOOM/DOOM.EXE': b'MZ installed', '/GAME/DOOM/DEFAULT.CFG': b'snd_sbirq 5\n'}
        result, directory = self.explore(guest)
        report = result['dos_calibration']
        self.assertEqual(result['outcome'], 'not_run', (result['reason'], report))
        self.assertIn('installer exploration for the lead review: 4/4 steps captured', result['reason'])
        self.assertTrue(report['complete']); self.assertTrue(report['runner']['clean'])
        self.assertEqual(sorted(r['path'] for r in report['installed']), ['DEFAULT.CFG', 'DOOM.EXE'])
        self.assertEqual(report['next_commands'][0], 'python3 -B scripts/test/dos_games.py pin-installed --title doom')
        self.assertFalse((directory / 'run.qcow2').exists())       # copied out: the overlay is freed
        self.assertEqual(sha(self.image.read_bytes()), report['image_sha256'])
        output = self.root / cal.OUTPUT / 'doom'
        self.assertEqual(json.loads((output / 'run.json').read_text()), report)
        self.assertEqual(sorted(p.name for p in output.glob('01-*')), ['01-desktop-dosvm-1.log', '01-desktop-dosvm-1.png', '01-desktop-dosvm-1.txt'])
        self.assertTrue((output / '04-installed-return-1.png').read_bytes().startswith(PNG))
        # staged media reached the overlay before the guest started
        self.assertEqual(report['staged']['media'], 'D:\\SYSTEM\\MEDIA\\DOOM')
        page = cal.review('doom', self.root).read_text()
        self.assertIn('<img src="01-desktop-dosvm-1.png"', page)
        self.assertLess(page.index('01 desktop-dosvm-1'), page.index('04 installed-return-1'))
        # promote needs every step confirmed in the step file
        with self.assertRaisesRegex(ValueError, 'not confirmed'):
            cal.promote('doom', 'Lead', self.root)
        for step in self.value['steps']:
            step['verified'] = True
        write_steps(self.root, self.value)
        with patch.object(cal, 'utc_now', return_value='2026-10-29T16:00:00Z'):
            path = cal.promote('doom', 'Lead', self.root)
        plan = games.installation_plans(self.root)['doom']
        self.assertTrue(all(s['status'] == 'calibrated' and s['calibration']['reviewer'] == 'Lead'
                            and s['calibration']['when'] == '2026-10-29T16:00:00Z' and s['calibration']['run_id'] == report['run_id']
                            for s in plan['steps']))
        self.assertEqual(plan['steps'][0]['calibration']['steps'][0]['actions'], self.value['steps'][0]['actions'])
        promoted_case = games.installation_case(games.title_for('doom', self.root)[0], plan)
        self.assertNotIn('pending', promoted_case)
        self.assertEqual(promoted_case['dos_install']['image_sha256'], report['image_sha256'])
        once = path.read_bytes()
        with self.assertRaisesRegex(ValueError, 'never overwritten'):
            cal.promote('doom', 'Lead', self.root)
        self.assertEqual(path.read_bytes(), once)

    def test_an_orderly_exit_close_is_complete_and_promotable(self):
        self.value['steps'][-1]['actions'] = [{'text': 'EXIT'}, {'keys': ['ret']}]
        write_steps(self.root, self.value)
        close = ['[dosvm] lifecycle stage=stop vm=1 generation=7 reason=0 vector=0 eip=00000000',
                 '[dosvm] lifecycle stage=cleanup vm=1 generation=7 result=0 data_loss=0 retained=0']
        self.scenario['on_key']['ret#5'] = close     # Run (ret#1), three steps, then EXIT's Enter
        result, _ = self.explore({'/GAME/DOOM/DOOM.EXE': b'MZ installed'})
        report = result['dos_calibration']
        self.assertEqual(result['outcome'], 'not_run', (result['reason'], report))
        self.assertIn('4/4 steps captured, 0 unmatched; installed tree copied', result['reason'])
        self.assertTrue(report['complete']); self.assertIsNone(report['vm_stopped'])
        self.assertEqual(report['vm_closed'], {'stop': close[0], 'cleanup': close[1]})
        self.assertEqual(report['steps'][-1]['result'], 'matched')
        self.assertIn('DOS Box close', cal.review('doom', self.root).read_text())
        for step in self.value['steps']:
            step['verified'] = True
        write_steps(self.root, self.value)
        with patch.object(cal, 'utc_now', return_value='2026-10-29T23:30:00Z'):
            cal.promote('doom', 'Lead', self.root)
        last = games.installation_plans(self.root)['doom']['steps'][-1]['calibration']['steps'][-1]
        self.assertEqual((last['actions'], last['result']), (self.value['steps'][-1]['actions'], 'matched'))

    def test_promoted_installer_replays_on_a_new_image_and_compares_journal_to_pin(self):
        self.value['steps'][-1]['actions'] = [{'text': 'EXIT'}, {'keys': ['ret']}]
        write_steps(self.root, self.value)
        self.scenario['on_key']['ret#5'] = [
            '[dosvm] lifecycle stage=stop vm=1 generation=7 reason=0 vector=0 eip=00000000',
            '[dosvm] lifecycle stage=cleanup vm=1 generation=7 result=0 data_loss=0 retained=0']
        guest = {'/GAME/DOOM/DOOM.EXE': b'MZ installed', '/GAME/DOOM/DEFAULT.CFG': b'sound settings'}
        first, _ = self.explore(guest)
        for step in self.value['steps']:
            step['verified'] = True
        write_steps(self.root, self.value)
        cal.promote('doom', 'Host fixture', self.root)
        title, _ = games.title_for('doom', self.root)
        title['installed']['files'] = first['dos_calibration']['installed']
        save_title(self.root, title)
        plans = json.loads((self.root / games.INSTALL_PLANS).read_text())
        next(p for p in plans['titles'] if p['id'] == 'doom')['comparison']['config'] = ['DEFAULT.CFG']
        cal.write_json(self.root / games.INSTALL_PLANS, plans)
        original = (self.root / title['installed']['directory'] / 'DEFAULT.CFG').read_bytes()
        case = games.installation_case(title, games.installation_plans(self.root)['doom'])
        # A later image must run, not be refused for differing from provenance.
        with self.image.open('ab') as stream:
            stream.write(b'new image')
        self.assertNotEqual(sha(self.image.read_bytes()), case['dos_install']['image_sha256'])
        for changed_executable in (False, True):
            shutil.copyfile(self.image, self.disk)   # a fresh synthetic overlay for each run
            observed = dict(guest)
            observed['/GAME/DOOM/DEFAULT.CFG'] = b'new runtime config'
            if changed_executable:
                observed['/GAME/DOOM/DOOM.EXE'] = b'corrupt executable'
            host = RunnerHost(self.cgroup, self.disk, lambda disk: write_nested(disk, observed, self.root / 'fixture'))
            profile = runner.load(ROOT / 'tests/profiles/qemu-t23.json')
            with patch.object(runner, 'case_kind', side_effect=lambda c: acceptance.validate_case(c, self.root)), res.ExclusiveLock(self.root / 'shared.lock'):
                result, _ = runner.run_case(self.root, 'acc-t23', case, profile, self.image,
                                           str(ROOT / 'tests/host/fake_qemu.py'), self.firmware, host=host, qemu_img=str(self.img))
            if getattr(host, 'tx', None) is not None:
                os.close(host.tx); os.close(host.rx)
            with self.subTest(changed_executable=changed_executable):
                self.assertEqual(result['outcome'], 'fail' if changed_executable else 'pass', result['reason'])
                comparison = result['dos_installation']['comparison']
                self.assertEqual(comparison['errors']['changed'], ['DOOM.EXE'] if changed_executable else [])
                self.assertIn('G0K2', result['dos_installation']['extraction']['desktop_c']['journal'])
                self.assertEqual((self.root / title['installed']['directory'] / 'DEFAULT.CFG').read_bytes(), original)

    def test_a_session_whose_writes_never_reach_the_overlay_keeps_it_for_diagnosis(self):
        result, directory = self.explore({})
        report = result['dos_calibration']
        self.assertEqual(result['outcome'], 'not_run')
        self.assertIn('no desktop C: journal', report['extraction']['error'])
        self.assertIsNone(report['installed']); self.assertEqual(report['next_commands'], [])
        self.assertTrue((directory / 'run.qcow2').exists())
        self.assertFalse((self.root / 'build/downloads/dos-titles/doom-installed').exists())

    def test_existing_captures_or_installed_tree_refuse_before_any_guest(self):
        (self.root / cal.OUTPUT / 'doom').mkdir(parents=True)
        result, _ = self.explore({})
        self.assertEqual(result['outcome'], 'fail'); self.assertIn('--replace', result['reason'])
        self.assertFalse((self.root / cal.OUTPUT / 'doom' / 'run.json').exists())   # an earlier run's captures stay untouched
        installed = self.root / 'build/downloads/dos-titles/doom-installed'; installed.mkdir()
        shutil.rmtree(self.root / cal.OUTPUT / 'doom')
        result, _ = self.explore({})
        self.assertIn('doom-installed exists', result['reason'])


@unittest.skipUnless(HAVE_FAT_TOOLS, 'dosfstools/mtools required')
class GameplayRunnerTreeTests(Base):
    """A gameplay exploration through run.run_case and the scripted QEMU: the
    pinned tree is staged on D:, the guest's G20RUN.BAT copy is simulated as a
    production desktop C: journal at teardown, and run.py's verify_copied hook
    decides (option A, lead 2026-10-30)."""
    FAST = False

    def setUp(self):
        super().setUp()
        self.root = catalog_root(self.root)
        self.title, _ = ready_title(self.root)          # heretic, pinned synthetic tree
        self.title['calibration'] = None
        save_title(self.root, self.title)
        self.exe = (self.root / self.title['installed']['directory'] / self.title['executable']).read_bytes()
        cal.main(['generate', '--gameplay', '--title', 'heretic'], self.root)
        self.value = gameplay.load_steps('heretic', self.root)
        self.value['region'] = [0, 0, 4, 4]
        cal.write_json(self.root / gameplay.PLANS / 'heretic.json', self.value)
        work = self.root / 'fixture'; work.mkdir()
        self.work = work
        self.image = disk_image(work, nested_image(work))
        self.disk = work / 'overlay-content.raw'; shutil.copyfile(self.image, self.disk)
        self.firmware = work / 'bios.bin'; self.firmware.write_bytes(b'firmware fixture')
        self.cgroup = work / 'cgroup'; self.cgroup.mkdir(); (self.cgroup / 'memory.events').write_text('oom 0\noom_kill 0\n')
        self.img = work / 'fake-img'
        self.img.write_text('#!/usr/bin/env python3\nimport pathlib,sys\nassert sys.argv[1:4]==["create","-f","qcow2"]\n'
                            'pathlib.Path(sys.argv[-1]).write_bytes(b"fixture overlay")\n')
        self.img.chmod(0o755)
        self.script = work / 'scenario.json'
        frame = work / 'frame.ppm'; frame.write_bytes(desktop_frame())   # the final desktop check needs the shell layout
        records = ['[launch-stage] name=dosbox pid=12 stage=vm-create window=' + self.title['name'],
                   '[dosvm] fullscreen_request vm=1 generation=7 mode=19',
                   '[dosvm] fullscreen=1 vm=1 generation=7 mode=19',
                   '[vm-audio] vm=1 play_dma=1 hz=22050 units=1024',
                   '[vm-audio] vm=1 gen=7 opl_writes=2 key_writes=1']
        returned = ['[console] dosbox: program returned vm=1 generation=7 early=0',
                    '[dosvm] lifecycle stage=cleanup vm=1 generation=7 result=0 data_loss=0 retained=0']
        self.scenario = {'normal_boot': True, 'records': ['L:CPU signature=00000673', 'SELECT_READY'], 'writer': True, 'screens': [str(frame)],
                         'on_key': {'n#1': boot_lines(), 'ret#2': records, 'y#1': returned}}
        self.patches = [patch.object(runner, 'git_identity', return_value={'revision': 'fixture', 'dirty': False}),
                        patch.dict(os.environ, {'CIUKI_FAKE_SCRIPT': str(self.script)})]
        for p in self.patches:
            p.start()

    def tearDown(self):
        for p in reversed(self.patches):
            p.stop()
        super().tearDown()

    def explore(self, guest_files):
        self.script.write_text(json.dumps(self.scenario))
        directories = ['/GAME', '/GAME/HERETIC']
        host = RunnerHost(self.cgroup, self.disk,
                          (lambda disk: write_nested(disk, guest_files, self.work, directories)) if guest_files is not None else None)
        case = gameplay.recipe(self.value, False, self.root)
        profile = runner.load(ROOT / 'tests/profiles/qemu-t23.json')
        with res.ExclusiveLock(self.root / 'shared.lock'):
            result, directory = runner.run_case(self.root, cal.SUITE, case, profile, self.image,
                                                str(ROOT / 'tests/host/fake_qemu.py'), self.firmware, host=host, qemu_img=str(self.img))
        if getattr(host, 'tx', None) is not None:
            os.close(host.tx); os.close(host.rx)
        return result, directory

    def test_a_verified_copy_keeps_the_exploration_complete(self):
        result, _ = self.explore({'/GAME/HERETIC/HERETIC.EXE': self.exe, '/GAME/HERETIC/HERETIC.CFG': b'written by the game'})
        report = result['dos_gameplay_calibration']
        self.assertEqual(result['outcome'], 'not_run', (result['reason'], result.get('dos_game_tree')))
        self.assertTrue(report['complete'])
        staged = {r['path'] for r in result['dos_calibration_fixture']['files']}
        self.assertTrue({'/SYSTEM/MEDIA/HERETIC/HERETIC.EXE', '/SYSTEM/MEDIA/HERETIC/G20RUN.BAT'} <= staged)
        self.assertEqual((report['tree']['files'], report['tree']['added']), (1, ['HERETIC.CFG']))
        self.assertEqual(result['dos_game_tree'], report['tree'])

    def test_a_missing_or_changed_copy_fails_the_run(self):
        # (No journal at all: CutBaseGameplayStagingTests; each scripted run here takes about 90 s.)
        for label, files, reason in (('missing', {'/GAME/HERETIC/OTHER.BIN': b'x'}, r"missing \['HERETIC.EXE'\]"),
                                     ('changed', {'/GAME/HERETIC/HERETIC.EXE': self.exe + b'!'}, r"changed \['HERETIC.EXE'\]")):
            with self.subTest(label):
                shutil.copyfile(self.image, self.disk)
                shutil.rmtree(self.root / gameplay.OUTPUT / 'heretic', ignore_errors=True)
                result, _ = self.explore(files)
                self.assertEqual(result['outcome'], 'fail', result['reason'])
                self.assertIn('installed tree on C: not verified', result['reason'])
                self.assertRegex(result['reason'], reason)
                self.assertFalse(result['dos_gameplay_calibration']['complete'])
                self.assertIn('error', result['dos_game_tree'])


# ---- review and promote refusals ------------------------------------------------------------------

class PromoteTests(Base):
    """A recorded exploration, synthesized: run.json, captures, tree."""
    def setUp(self):
        super().setUp()
        self.root = catalog_root(self.root)
        self.value = short_steps()
        for step in self.value['steps']:
            step['verified'] = True
        write_steps(self.root, self.value)
        self.output = self.root / cal.OUTPUT / 'doom'; self.output.mkdir(parents=True)
        rows = []
        for number, step in enumerate(self.value['steps'], 1):
            base = '%02d-%s' % (number, step['name']); artifacts = {}
            for ext, data in (('txt', b'C:\\> <script>alert(1)</script>\n'), ('png', PNG + bytes([number])), ('log', b'[serial] line\n')):
                (self.output / (base + '.' + ext)).write_bytes(data); artifacts[ext] = sha(data)
            rows.append({'name': step['name'], 'group': step['group'], 'base': base, 'result': 'quiet', 'elapsed': 1.0,
                         'actions': step['actions'], 'settle': step['settle'], 'expectation': step['expectation'],
                         'text_source': 'unavailable', 'video': None, 'stimuli': [], 'artifacts': artifacts})
        title, _ = games.title_for('doom', self.root)
        installed = self.root / title['installed']['directory']; installed.mkdir(parents=True)
        (installed / 'DOOM.EXE').write_bytes(b'MZ installed')
        files = [{'path': 'DOOM.EXE', 'size': 12, 'sha256': sha(b'MZ installed')}]
        self.report = {'schema_version': 1, 'kind': 'dos-installer-exploration', 'title': 'doom', 'profile': 'qemu-t23',
                       'run_id': 'abcd1234', 'run_directory': 'build/test-runs/dos-calibration/abcd1234', 'image_sha256': 'a' * 64,
                       'steps_identity': cal.steps_identity(self.value), 'text_records': False, 'vm': [1, 7], 'vm_stopped': None,
                       'text_frames': 0, 'text_frames_damaged': 0, 'steps': rows, 'complete': True,
                       'runner': {'outcome': 'pass', 'reason': 'ok', 'clean': True}, 'error': None, 'staged': None,
                       'extraction': {'destination': str(installed), 'directories': [], 'guest_written': ['DOOM.EXE'],
                                      'staged_unchanged': [], 'transient_overlays': 0},
                       'installed': files, 'next_commands': cal.next_commands('doom')}
        self.save(self.report)
        self.plans = (self.root / games.INSTALL_PLANS).read_bytes(); self.catalog = (self.root / games.CATALOG).read_bytes()
        self.date = patch.object(cal, 'utc_now', return_value='2026-10-29T16:00:00Z'); self.date.start()

    def tearDown(self):
        self.date.stop(); super().tearDown()

    def save(self, report):
        cal.write_json(self.output / 'run.json', report)

    def refused(self, pattern):
        with self.assertRaisesRegex(ValueError, pattern):
            cal.promote('doom', 'Lead', self.root)
        self.assertEqual((self.root / games.INSTALL_PLANS).read_bytes(), self.plans)

    def test_review_page_escapes_prose_and_keeps_the_order(self):
        self.value['steps'][0]['instruction'] = 'Press <b>now</b>'; write_steps(self.root, self.value)
        report = copy.deepcopy(self.report); report['steps'][2] = {'name': report['steps'][2]['name'], 'group': 'sound-setup',
                                                                  'result': 'not_run', 'reason': 'DOS VM stopped: <x>'}
        report['steps'][1]['png_error'] = 'QMP command failed'
        report['steps'][0]['focus'] = {'dos_box': False, 'record': '[user 7] [desktop] focus pid=3 window=1 titled=1 internal=1 app=Run'}
        (self.output / (report['steps'][1]['base'] + '.png')).write_bytes(b'P6 not png')
        report['steps'][1]['artifacts']['png'] = sha(b'P6 not png')
        self.save(report)
        page = cal.review('doom', self.root).read_text()
        self.assertNotIn('<script>', page); self.assertIn('&lt;script&gt;', page); self.assertIn('Press &lt;b&gt;now&lt;/b&gt;', page)
        names = [s['name'] for s in self.value['steps']]
        self.assertEqual([page.index('<section id="%s"' % n) for n in names], sorted(page.index('<section id="%s"' % n) for n in names))
        self.assertIn('DOS VM stopped: &lt;x&gt;', page); self.assertIn('The keyboard focus left the DOS Box', page); self.assertIn('No PNG frame: QMP command failed', page)
        self.assertIn('unchanged since the run', page)
        self.value['steps'][0]['actions'] = [{'keys': ['esc']}]; write_steps(self.root, self.value)
        self.assertIn('CHANGED since the run', cal.review('doom', self.root).read_text())

    def test_promote_records_reviewer_date_run_and_keys(self):
        cal.promote('doom', 'Lead', self.root)
        plan = games.installation_plans(self.root)['doom']
        for phase, step, row in zip(plan['steps'], self.value['steps'], self.report['steps']):
            self.assertEqual(phase['status'], 'calibrated')
            c = phase['calibration']
            self.assertEqual((c['reviewer'], c['when'], c['run_id'], c['image_sha256'], c['profile']),
                             ('Lead', '2026-10-29T16:00:00Z', 'abcd1234', 'a' * 64, 'qemu-t23'))
            self.assertEqual(c['steps'], [{'name': step['name'], 'actions': step['actions'], 'settle': step['settle'],
                                           'expectation': None, 'result': 'quiet', 'captures': row['artifacts']}])
        self.assertEqual((self.root / games.CATALOG).read_bytes(), self.catalog)   # promote never pins

    def test_measured_session_bounds_the_promoted_replay(self):
        # Lead 2026-10-30: each step starts at its first stimulus (runner-relative t) or where the
        # previous step ended, and lasts its elapsed; the acc-install timeout follows it.
        rows = [{'stimuli': [], 'elapsed': 6.0}, {'stimuli': [{'t': 120.5, 'keys': 'ret'}], 'elapsed': 30.25},
                {'stimuli': [], 'elapsed': 9.0}, {'stimuli': [{'t': 400.0, 'typed': 4}, {'t': 401.0, 'keys': 'ret'}], 'elapsed': 0.9}]
        self.assertEqual(cal.measured_seconds(rows), 401)
        self.assertEqual(cal.measured_seconds(rows[:3]), 160)
        self.assertEqual(cal.measured_seconds([{'stimuli': [], 'elapsed': 2.5}]), 3)
        report = copy.deepcopy(self.report)
        for n, row in enumerate(report['steps']):
            row['stimuli'] = [{'t': 100.0 + 50 * n, 'keys': 'ret'}]
        self.save(report)
        cal.promote('doom', 'Lead', self.root)
        plan = games.installation_plans(self.root)['doom']
        measured = cal.measured_seconds(report['steps'])
        self.assertTrue(all(p['calibration']['measured_seconds'] == measured for p in plan['steps']))
        title, _ = games.title_for('doom', self.root)
        case = games.installation_case(title, plan)
        self.assertEqual((case['timeout'], case['dos_install']['measured_seconds']), (2400, measured))
        self.assertEqual([games.install_timeout(m) for m in (1, 1600, 1601, 2000, 4800, 4801, 7200)],
                         [2400, 2400, 2402, 3000, 7200, 7200, 7200])
        for bad in (None, 0, 7201, 400.0, True, '400'):
            broken = copy.deepcopy(plan['steps'][0]['calibration']); broken['measured_seconds'] = bad
            with self.subTest(measured=bad), self.assertRaisesRegex(ValueError, 'measured_seconds'):
                cal.validate_promoted(broken)
        broken = copy.deepcopy(plan['steps'][0]['calibration']); del broken['measured_seconds']
        with self.assertRaisesRegex(ValueError, 'calibration fields'):
            cal.validate_promoted(broken)

    def test_promote_refusals(self):
        for reviewer in ('', ' Lead', 'L\x00', 'x' * 97):
            with self.subTest(reviewer=reviewer), self.assertRaisesRegex(ValueError, 'reviewer'):
                cal.promote('doom', reviewer, self.root)
        mutations = {
            'incomplete': (lambda r: r.update(complete=False), 'incomplete'),
            'error': (lambda r: r.update(error='bootstrap: timeout'), 'incomplete'),
            'stopped': (lambda r: r.update(vm_stopped='[dosvm] lifecycle stage=stop vm=1'), 'incomplete'),
            'unclean': (lambda r: r['runner'].update(clean=False), 'incomplete'),
            'unmatched': (lambda r: r['steps'][1].update(result='unmatched'), 'settle unmatched'),
            'identity': (lambda r: r.update(steps_identity='b' * 64), 'changed since the run'),
            'profile': (lambda r: r.update(profile='qemu-e500'), 'identity'),
            'no tree': (lambda r: r.update(installed=None), 'no installed tree'),
            'staged only': (lambda r: r['extraction'].update(guest_written=[]), 'no installed tree'),
        }
        for name, (mutate, pattern) in mutations.items():
            report = copy.deepcopy(self.report); mutate(report); self.save(report)
            with self.subTest(mutation=name):
                self.refused(pattern)
        self.save(self.report)
        capture = self.output / (self.report['steps'][0]['base'] + '.png'); original = capture.read_bytes()
        capture.write_bytes(b'changed'); self.refused('capture changed')
        capture.write_bytes(original)
        report = copy.deepcopy(self.report); capture.write_bytes(b'P6 ppm'); report['steps'][0]['artifacts']['png'] = sha(b'P6 ppm')
        self.save(report); self.refused('not a PNG')
        capture.write_bytes(original); self.save(self.report)
        executable = self.root / 'build/downloads/dos-titles/doom-installed/DOOM.EXE'
        executable.write_bytes(b'MZ edited'); self.refused('installed tree changed')
        executable.write_bytes(b'MZ installed')
        self.value['steps'][1]['verified'] = False; write_steps(self.root, self.value); self.refused('not confirmed')
        self.value['steps'][1]['verified'] = True
        self.value['steps'][1]['expectation'] = 'C:\\>'; self.value['steps'][1]['settle'] = dict(self.value['steps'][1]['settle'], kind='text')
        write_steps(self.root, self.value)
        report = copy.deepcopy(self.report); report['steps_identity'] = cal.steps_identity(self.value); self.save(report)
        self.refused('expectation never matched')

    def test_a_calibrated_phase_is_never_overwritten(self):
        cal.promote('doom', 'Lead', self.root)
        self.plans = (self.root / games.INSTALL_PLANS).read_bytes()
        self.refused('already calibrated')


class GameplayTests(Base):
    def setUp(self):
        super().setUp()
        catalog_root(self.root)
        title, _ = ready_title(self.root)
        title['calibration'] = None
        save_title(self.root, title)
        cal.main(['generate', '--gameplay', '--title', 'heretic'], self.root)
        self.value = gameplay.load_steps('heretic', self.root)
        self.value['region'] = [0, 0, 4, 4]
        self.path = self.root / gameplay.PLANS / 'heretic.json'
        cal.write_json(self.path, self.value)

    def test_checkpoint_review_uses_measured_ppm_without_a_second_guest_capture(self):
        candidate = gameplay.recipe(self.value, root=self.root)
        session = gameplay.Session(candidate, 'abcd1234', self.root, self.root,
                                   image=self.root / 'unused.raw', read_ppm=runner.read_ppm)
        session.index = next(i for i, s in enumerate(session.steps) if s['name'] == 'gameplay')
        session.output.mkdir(parents=True)
        wanted = ppm((10, 20, 30), 256, 300)
        qmp = FakeQMP([wanted, ppm((40, 50, 60), 256, 300)])
        session._check_screen(session.steps[session.index], qmp)
        self.assertEqual(qmp.shots, 1)
        self.assertEqual((session.output / 'checkpoint.ppm').read_bytes(), wanted)
        self.assertEqual((session.output / 'checkpoint.png').read_bytes(),
                         gameplay.checkpoint_png(256, 300, bytes((10, 20, 30)) * (256 * 300)))
        self.assertEqual(session.checkpoint['sha256'], sha(bytes((10, 20, 30)) * 16))

    def test_safe_observation_is_bound_to_recipe_and_promotion(self):
        self.value.update(idle=self.value['quit'][:2],
                          gameplay_note='Capture movement and attack, then observe audio in the quit dialog.')
        cal.write_json(self.path, self.value)
        case = gameplay.recipe(self.value, root=self.root)
        gameplay.validate_case(case, self.root)
        original_identity = gameplay.steps_identity(self.value)
        changed = copy.deepcopy(self.value)
        changed['idle'] = ['f10']
        self.assertNotEqual(gameplay.steps_identity(changed), original_identity)
        changed_case = copy.deepcopy(case)
        play = next(s for s in changed_case['steps'] if s.get('name') == 'play')
        play['actions'].pop(-2)  # removing the dialog settle changes the recipe
        with self.assertRaisesRegex(ValueError, 'complete acceptance recipe'):
            gameplay.validate_case(changed_case, self.root)
        result, report = self.exploration()
        self.assertTrue(report['complete'])
        self.assertEqual(result['outcome'], 'not_run')
        with self.assertRaisesRegex(ValueError, 'not confirmed'):
            gameplay.promote('heretic', 'Lead', self.root)
        self.value['verified'] = True
        cal.write_json(self.path, self.value)
        with patch.object(cal, 'utc_now', return_value='2026-10-30T00:00:00Z'):
            gameplay.promote('heretic', 'Lead', self.root)
        title, _ = games.title_for('heretic', self.root)
        self.assertEqual(title['idle'], self.value['idle'])
        self.assertEqual(title['gameplay_note'], self.value['gameplay_note'])
        self.assertEqual(title['calibration']['steps_identity'], original_identity)
        self.assertEqual(games.acceptance_case(title)['steps'], case['steps'])

    def test_safe_observation_drafts_are_unverified_and_old_routes_do_not_inherit_it(self):
        title, _ = games.title_for('heretic', self.root)
        title.update(idle=title['quit'][:2], gameplay_note='Observe audio safely in the quit confirmation after live input.')
        save_title(self.root, title)
        self.path.unlink()
        cal.main(['generate', '--gameplay', '--title', 'heretic'], self.root)
        value = gameplay.load_steps('heretic', self.root)
        self.assertFalse(value['verified'])
        self.assertEqual(value['idle'], title['idle'])
        self.assertEqual(value['gameplay_note'], title['gameplay_note'])
        role = gameplay.role_draft(title, 'host')
        gameplay.validate_steps(role, title)
        self.assertNotIn('idle', role)
        self.assertNotIn('gameplay_note', role)
        self.assertEqual(role['quit'], title['quit'])
        # Exploring an older draft restores its complete original route.
        restored = gameplay.with_inputs(title, self.value)
        self.assertNotIn('idle', restored)
        self.assertNotIn('gameplay_note', restored)
        self.assertEqual(restored['quit'], self.value['quit'])

    def test_three_revised_drafts_keep_gameplay_proof_before_safe_observation(self):
        controls = {'shadowwarrior': 'up', 'wacky': 'alt', 'wolf3d': 'up'}
        for ident, movement in controls.items():
            with self.subTest(title=ident):
                value = gameplay.load_steps(ident)
                self.assertIn(movement, value['play'])
                self.assertIn('ctrl', value['play'])
                case = gameplay.recipe(value)
                gameplay.validate_case(case)
                actions = next(s for s in case['steps'] if s.get('name') == 'play')['actions']
                capture = actions.index({'screendump': 'active-gameplay'})
                self.assertEqual(actions[capture + 1:], games.input_actions(value['idle']) + [{'sleep': 30}])
        sw = gameplay.load_steps('shadowwarrior')
        self.assertEqual(sw['play'], ['esc', 'up', 'ctrl'])
        self.assertEqual(sw['quit'][len(sw['idle'])], 'q')
        wacky = gameplay.load_steps('wacky')
        self.assertIn('wait_screen', wacky['enter'][-1])
        self.assertEqual(wacky['quit'][len(wacky['idle']):][:2], ['down', {'wait': 2}])
        gates = [v for v in wacky['quit'] if isinstance(v, dict) and 'wait_screen' in v]
        self.assertEqual(len(gates), 3)  # paused race, track selection, main menu
        changed = copy.deepcopy(wacky)
        changed['enter'][-1]['wait_screen']['timeout'] -= 1
        self.assertNotEqual(gameplay.steps_identity(changed), gameplay.steps_identity(wacky))
        wolf = gameplay.load_steps('wolf3d')
        self.assertEqual(wolf['idle'], ['f10', {'wait': 2}])
        self.assertEqual(wolf['quit'][len(wolf['idle']):], ['y'])

    def test_other_twelve_drafts_preserve_catalog_inputs_and_calibration_identity(self):
        # fx-accdos53L revises only the five failing gameplay candidates;
        # fx-dosreg adds Duke Nukem II's intro wait (pinned below).
        raptor = gameplay.load_steps('raptor')
        self.assertFalse(raptor['verified'])
        title, _ = games.title_for('raptor')
        self.assertNotEqual(gameplay.steps_identity(raptor), title['calibration']['steps_identity'])
        unchanged = [t for t in games.load()[0] if t['id'] not in
                     ('shadowwarrior', 'wacky', 'wolf3d', 'raptor', 'hocus', 'blakestone', 'terminal', 'duke2')]
        self.assertEqual(len(unchanged), 12)
        for title in unchanged:
            with self.subTest(title=title['id']):
                value = gameplay.load_steps(title['id'])
                self.assertNotIn('idle', value)
                gameplay.validate_case(gameplay.recipe(value))
                calibration = title['calibration']
                if calibration and calibration['single'] is not None:
                    expected = copy.deepcopy(games.acceptance_case(title)['steps'])
                    self.assertEqual(gameplay.recipe(value)['steps'], expected)
                    self.assertEqual(gameplay.steps_identity(value), calibration['steps_identity'])
                else:
                    # Descent II was already an unpromoted, different draft.
                    self.assertEqual(title['id'], 'descent2')
                    self.assertFalse(value['verified'])
                    self.assertEqual(gameplay.steps_identity(value),
                                     'dca7ad0e2ab84db06550757c265a27f7859044b8937c7bdcd41599525902ecc8')

    def test_duke2_promoted_recipe_is_the_catalog_with_the_30_second_first_skip(self):
        # fx-dosreg candidate, promoted by the lead on image e7c7f2c2 (84bb7396c): the 30 s wait before
        # the first intro skip is now the catalogue's own, and the regenerated catalogue carries the reviewed
        # quit unchanged (no appended menu quit routes any more).
        value = gameplay.load_steps('duke2')
        title, _ = games.title_for('duke2')
        self.assertTrue(value['verified'])
        self.assertEqual(gameplay.steps_identity(value), title['calibration']['steps_identity'])
        expected = copy.deepcopy(games.acceptance_case(title)['steps'])
        enter = next(s for s in expected if s.get('name') == 'enter-game')
        self.assertEqual(enter['actions'][0], {'sleep': 30})
        self.assertEqual(value['enter'][0], {'wait': 30})
        quit_step = next(s for s in expected if s.get('name') == 'quit')
        self.assertEqual(quit_step['actions'], games.input_actions(value['quit']))
        self.assertEqual(gameplay.recipe(value)['steps'], expected)

    def test_accdos_recipes_keep_review_state_and_the_full_acceptance_checks(self):
        # Round 3 of fx-upd12xfails: Duke II, Hocus Pocus and Blake Stone were promoted by the lead
        # (84bb7396c): verified, bound to the reviewed identity. Wacky, Terminal Velocity and Raptor are
        # still candidates. Every recipe keeps the catalogue's full acceptance checks.
        promoted = ('blakestone', 'hocus', 'duke2')
        for identity in ('wacky', 'terminal', 'raptor') + promoted:
            with self.subTest(title=identity):
                value = gameplay.load_steps(identity)
                title, _ = games.title_for(identity)
                if identity in promoted:
                    self.assertTrue(value['verified'])
                    self.assertEqual(gameplay.steps_identity(value), title['calibration']['steps_identity'])
                    self.assertEqual(title['calibration']['reviewer'], 'Lead')
                else:
                    self.assertFalse(value['verified'])
                    self.assertNotEqual(gameplay.steps_identity(value), title['calibration']['steps_identity'])
                candidate = gameplay.recipe(value)
                gameplay.validate_case(candidate)
                before = games.acceptance_case(title)
                original = {s.get('name'): s for s in before['steps']}
                revised = {s.get('name'): s for s in candidate['steps']}
                for name in ('digital', 'opl', 'midi', 'menu-digital', 'menu-music-1', 'menu-music-2',
                             'returned', 'cleanup', 'desktop', 'gameplay'):
                    self.assertEqual(original.get(name), revised.get(name))
                self.assertEqual(candidate['forbid'], before['forbid'])
        self.assertEqual(gameplay.load_steps('blakestone')['quit'][0], 'f10')

    def exploration(self):
        case = gameplay.recipe(self.value, root=self.root)
        gameplay.validate_case(case, self.root)
        session = gameplay.Session(case, 'abcd1234', self.root, self.root, image=self.root / 'unused.raw', read_ppm=runner.read_ppm)
        session.precheck()

        class GameQMP(FakeQMP):
            def input_events(self, events):
                if all(e['type'] == 'key' for e in events):
                    return super().input_events(events)
                self.inputs.append(events)

            def command(self, name, arguments=None):
                if name == 'screendump' and arguments.get('format') == 'png':
                    self.commands.append((name, arguments))
                    Path(arguments['filename']).write_bytes(PNG + b'synthetic frame')
                    return {}
                return super().command(name, arguments)

        records = ['[launch-stage] name=dosbox pid=12 stage=vm-create window=Heretic shareware',
                   '[dosvm] fullscreen_request vm=1 generation=7 mode=19',
                   '[dosvm] fullscreen=1 vm=1 generation=7 mode=19',
                   '[vm-audio] vm=1 play_dma=1 hz=22050 units=1024',
                   '[vm-audio] vm=1 gen=7 opl_writes=2 key_writes=1']
        # Use the exact configured window title in the launch record.
        title, _ = games.title_for('heretic', self.root)
        records[0] = '[launch-stage] name=dosbox pid=12 stage=vm-create window=' + title['name']
        returned = ['[console] dosbox: program returned vm=1 generation=7 early=0',
                    '[dosvm] lifecycle stage=cleanup vm=1 generation=7 result=0 data_loss=0 retained=0']
        qmp = GameQMP([ppm((10, 20, 30), 1024, 768)], {'n#1': boot_lines(), 'ret#2': records, 'y#1': returned}, session.parser)
        drive(session, qmp, until=600, lines=[(0, 'L:CPU signature=1'), (0.1, 'SELECT_READY')])
        self.assertTrue(session.done, session.failed or session.pending())
        self.assertIsNone(session.failed)
        result = {'outcome': 'pass', 'reason': 'complete', 'image': {'sha256': 'a' * 64}, 'cleanup': {'clean': True}}
        report = session.finish(result)
        return result, report

    def test_explore_review_promote_unblocks_single_gameplay_and_preserves_strict_checks(self):
        result, report = self.exploration()
        self.assertEqual(result['outcome'], 'not_run')
        self.assertTrue(report['complete'])
        self.assertEqual(set(report['captures']), gameplay.ARTIFACTS)
        with self.assertRaisesRegex(ValueError, 'not confirmed'):
            gameplay.promote('heretic', 'Lead', self.root)
        self.value['verified'] = True
        cal.write_json(self.path, self.value)
        with patch.object(cal, 'utc_now', return_value='2026-10-30T00:00:00Z'):
            gameplay.promote('heretic', 'Lead', self.root)
        title, _, _ = games.precheck({'title': 'heretic', 'role': 'single'}, self.root, 'a' * 64)
        self.assertEqual(title['calibration']['single'], report['checkpoint'])
        self.assertEqual(title['calibration']['run_id'], 'abcd1234')
        self.assertIsNone(title['calibration']['host'])
        with self.assertRaisesRegex(ValueError, 'never overwritten'):
            gameplay.promote('heretic', 'Lead', self.root)
        checks = {s.get('check') for s in games.acceptance_case(title)['steps']}
        self.assertTrue({'fullscreen', 'sound', 'gameplay', 'exit', 'cleanup'} <= checks)
        self.assertEqual(cal.main(['review', '--gameplay', '--title', 'heretic'], self.root), 0)
        self.assertTrue((self.root / gameplay.OUTPUT / 'heretic/review.html').is_file())

    def test_waits_are_timed_pauses_and_the_key_limit_counts_keys_only(self):
        # Lead 2026-10-30 09:35: a fade or load is a timed pause with no key, never padding keys.
        wait = lambda seconds: {'wait': seconds}
        title, _ = games.title_for('heretic', self.root)
        held = {'pause': games.GAME_PAUSE, 'hold': games.GAME_HOLD}
        self.value['enter'] = [wait(5), 'esc', wait(2.5), 'ret', 'ret', wait(8), 'ret']
        self.value['quit'] = ['y', wait(2), 'y']
        case = gameplay.recipe(self.value, root=self.root)
        gameplay.validate_case(case, self.root)
        steps = {s.get('name'): s for s in case['steps']}
        self.assertEqual(steps['enter-game']['actions'], [
            {'sleep': 5}, {'keys': ['esc'], **held}, {'sleep': 2.5}, {'keys': ['ret', 'ret'], **held},
            {'sleep': 8}, {'keys': ['ret'], **held}])
        self.assertEqual(steps['quit']['actions'], [{'keys': ['y'], **held}, {'sleep': 2}, {'keys': ['y'], **held}])
        identity = gameplay.steps_identity(self.value)
        self.assertNotEqual(identity, gameplay.steps_identity({**self.value, 'enter': [wait(6), *self.value['enter'][1:]]}))
        # 64 keys with waits between them are valid; a 65th key is refused whatever the waits.
        gameplay.validate_steps({**self.value, 'enter': ['up'] * 32 + [wait(1)] + ['down'] * 32}, title)
        gameplay.validate_steps({**self.value, 'enter': [wait(120)] * 5 + ['ret']}, title)
        refused = [['up'] * 33 + [wait(1)] + ['down'] * 32,          # 65 keys
                   [wait(5)],                                      # no key at all
                   [wait(0), 'ret'], [wait(-1), 'ret'], [wait(121), 'ret'],
                   [wait(True), 'ret'], [wait('5'), 'ret'], [wait(float('nan')), 'ret'], [wait(float('inf')), 'ret'],
                   [{'wait': 5, 'keys': 'x'}, 'ret'], [{'sleep': 5}, 'ret'], [{}, 'ret'],
                   [wait(120)] * 5 + [wait(1), 'ret'],              # 601 s of waits in one phase
                   ['ret', wait(1), 'no-such-key']]
        for enter in refused:
            with self.subTest(enter=enter), self.assertRaises(ValueError):
                gameplay.validate_steps({**self.value, 'enter': enter}, title)
        with self.assertRaises(ValueError):
            gameplay.validate_steps({**self.value, 'play': [wait(3)]}, title)

    def test_start_phase_grammar_identity_and_order(self):
        title, _ = games.title_for('heretic', self.root)
        base = gameplay.steps_identity(self.value)
        self.assertNotIn('start', self.value)
        self.assertEqual(gameplay.steps_identity({**self.value}), base)          # absent start: identity unchanged
        started = {**self.value, 'start': [{'wait': 6}, 'ret']}
        gameplay.validate_steps(started, title)
        self.assertNotEqual(gameplay.steps_identity(started), base)              # start counts in the identity
        self.assertNotEqual(gameplay.steps_identity({**started, 'start': [{'wait': 7}, 'ret']}),
                            gameplay.steps_identity(started))
        for bad in ([], [{'wait': 6}], ['ret'] * 65, [{'wait': 0}, 'ret'], ['nope']):
            with self.subTest(start=bad), self.assertRaises(ValueError):
                gameplay.validate_steps({**self.value, 'start': bad}, title)
        with self.assertRaises(ValueError):
            gameplay.validate_steps({**self.value, 'launch': ['ret']}, title)
        case = gameplay.recipe(started, root=self.root)
        gameplay.validate_case(case, self.root)
        names = [st.get('name') for st in case['steps']]
        self.assertEqual(names[names.index('vm'):names.index('vm') + 3], ['vm', 'start-game', 'graphics'])
        plain = gameplay.recipe(self.value, root=self.root)
        self.assertNotIn('start-game', [st.get('name') for st in plain['steps']])
        # A start the catalog carries but the step file does not is dropped from the exploration.
        data = json.loads((self.root / games.CATALOG).read_text())
        for t in data['titles']:
            if t['id'] == 'heretic':
                t['start'] = ['ret']
        (self.root / games.CATALOG).write_text(json.dumps(data))
        self.assertEqual(gameplay.recipe(self.value, root=self.root)['steps'], plain['steps'])

    def test_begin_phase_counts_in_identity_and_follows_the_menu_music(self):
        title, _ = games.title_for('heretic', self.root)
        base = gameplay.steps_identity(self.value)
        begun = {**self.value, 'begin': ['ret', {'wait': 4}]}
        gameplay.validate_steps(begun, title)
        self.assertNotEqual(gameplay.steps_identity(begun), base)
        for bad in ([], [{'wait': 4}], ['x'] * 65):
            with self.subTest(begin=bad), self.assertRaises(ValueError):
                gameplay.validate_steps({**self.value, 'begin': bad}, title)
        case = gameplay.recipe(begun, root=self.root)
        gameplay.validate_case(case, self.root)
        names = [st.get('name') for st in case['steps']]
        at = names.index('enter-game')
        self.assertEqual(names[at:at + 5], ['enter-game', 'menu-digital', 'menu-music-1', 'menu-music-2', 'begin-game'])
        self.assertNotIn('begin-game', [st.get('name') for st in gameplay.recipe(self.value, root=self.root)['steps']])

    def test_exploration_with_waits_sleeps_without_pressing_keys(self):
        self.value['enter'] = [{'wait': 3}, 'esc', {'wait': 2.5}, 'ret', 'ret', 'ret']
        cal.write_json(self.path, self.value)
        _, report = self.exploration()
        self.assertTrue(report['complete'])
        enter = next(s for s in report['acceptance']['steps'] if s['name'] == 'enter-game')
        self.assertEqual([x['sleep'] for x in enter['stimuli'] if 'sleep' in x], [3, 2.5])
        self.assertEqual([x['keys'] for x in enter['stimuli'] if 'keys' in x], ['esc', 'ret', 'ret', 'ret'])

    def test_exploration_dumps_a_png_before_every_key_and_wait_of_the_input_phases(self):
        # fx-gamecal: the route is reviewed screen by screen; the recipe and acceptance stay unchanged.
        self.value['enter'] = [{'wait': 3}, 'esc', 'ret', 'ret', 'ret']
        self.value['quit'] = ['y', {'wait': 2}]
        cal.write_json(self.path, self.value)
        plain = gameplay.recipe(self.value, root=self.root)
        self.assertNotIn('screendump', json.dumps(plain))
        _, report = self.exploration()
        self.assertTrue(report['complete'])
        directory = self.root
        names = sorted(p.name for p in directory.glob('input-*.png'))
        enter = [n for n in names if '-enter-game-' in n]
        self.assertEqual([n.split('-', 4)[-1] for n in enter], ['01-w3.png', '02-esc.png', '03-ret.png', '04-ret.png', '05-ret.png'])
        self.assertEqual([n.split('-', 3)[-1] for n in names if '-quit-' in n], ['01-y.png', '02-w2.png'])
        self.assertTrue(any('-play-' in n for n in names))
        self.assertFalse(any('-gameplay-' in n or '-launch-' in n for n in names))
        for name in names:
            self.assertTrue((directory / name).read_bytes().startswith(PNG))
        self.assertEqual(report['steps_identity'], gameplay.steps_identity(self.value))

    def test_refuses_changed_steps_changed_captures_and_incomplete_exploration(self):
        _, report = self.exploration()
        self.value.update(verified=True)
        cal.write_json(self.path, self.value)
        output = self.root / gameplay.OUTPUT / 'heretic'
        changed = copy.deepcopy(self.value)
        changed['enter'] = ['esc']
        cal.write_json(self.path, changed)
        with self.assertRaisesRegex(ValueError, 'steps changed'):
            gameplay.promote('heretic', 'Lead', self.root)
        cal.write_json(self.path, self.value)
        modified = copy.deepcopy(report); modified['complete'] = False
        cal.write_json(output / 'run.json', modified)
        with self.assertRaisesRegex(ValueError, 'incomplete or unclean'):
            gameplay.promote('heretic', 'Lead', self.root)
        cal.write_json(output / 'run.json', report)
        (output / 'checkpoint.ppm').write_bytes(b'changed')
        with self.assertRaisesRegex(ValueError, 'capture changed'):
            gameplay.promote('heretic', 'Lead', self.root)

    def test_gameplay_cannot_drop_acceptance_predicates_or_stage_without_pins(self):
        case = gameplay.recipe(self.value, root=self.root)
        case['steps'] = [s for s in case['steps'] if s.get('check') != 'sound']
        with self.assertRaisesRegex(ValueError, 'complete acceptance recipe'):
            gameplay.validate_case(case, self.root)
        title, _ = games.title_for('heretic', self.root)
        (self.root / title['installed']['directory'] / title['executable']).write_bytes(b'changed')
        session = gameplay.Session(gameplay.recipe(self.value, root=self.root), 'abcd1234', self.root, self.root,
                                   image=self.root / 'unused.raw', read_ppm=runner.read_ppm)
        with self.assertRaisesRegex(ValueError, 'installed pin mismatch'):
            session.precheck()

    @unittest.skipUnless(HAVE_FAT_TOOLS, 'dosfstools/mtools required')
    def test_gameplay_stages_pinned_tree_and_games_link_without_a_checkpoint(self):
        work = self.root / 'build/host/gameplay-stage'; work.mkdir(parents=True)
        image = disk_image(work, nested_image(work))
        before = sha(image.read_bytes())
        backing = work / 'overlay-content.raw'; shutil.copyfile(image, backing)
        host = SliceHost(backing)
        session = gameplay.Session(gameplay.recipe(self.value, root=self.root), 'abcd1234', work, self.root,
                                   image=image, host=host, read_ppm=runner.read_ppm)
        session.precheck()
        staged = session.stage(work / 'run.qcow2')
        paths = {r['path'] for r in staged['files']}
        title, _ = games.title_for('heretic', self.root)
        self.assertIsNone(title['calibration'])
        # Option A: the pinned tree and G20RUN.BAT on D:\\SYSTEM\\MEDIA\\<DIR>, nothing in the base.
        self.assertIn('/SYSTEM/MEDIA/' + title['target'] + '/' + title['executable'], paths)
        self.assertIn('/SYSTEM/MEDIA/' + title['target'] + '/G20RUN.BAT', paths)
        self.assertIn('/Windows/Start Menu/Programs/Games/Trial.lnk', paths)
        self.assertFalse(any(p.startswith('/GAME/') or p.startswith('/SYSTEM/DOS/') for p in paths))
        self.assertEqual(before, sha(image.read_bytes()))


class InstallPlanTests(unittest.TestCase):
    """dos_games.py accepts exactly the promoted record and nothing looser."""
    def calibrated(self):
        data = json.loads((ROOT / games.INSTALL_PLANS).read_text())
        step = data['titles'][0]['steps'][0]
        step['status'] = 'calibrated'
        step['calibration'] = {'reviewer': 'Lead', 'when': '2026-10-29T16:00:00Z', 'profile': 'qemu-t23', 'image_sha256': 'a' * 64,
                               'run_id': 'abcd1234', 'steps_identity': 'b' * 64, 'measured_seconds': 400,
                               'steps': [{'name': 'desktop-dosvm-1', 'actions': [{'keys': ['ret']}],
                                          'settle': {'kind': 'quiet', 'seconds': 1, 'timeout': 2, 'changed': False},
                                          'expectation': None, 'result': 'quiet', 'captures': {'txt': 'c' * 64, 'png': 'c' * 64, 'log': 'c' * 64}}]}
        return data

    def test_calibrated_records_validate_and_malformed_ones_fail_closed(self):
        titles = json.loads((ROOT / games.CATALOG).read_text())['titles']
        games.check_installation_plans(self.calibrated(), titles)
        def calibration(data):
            return data['titles'][0]['steps'][0]['calibration']
        mutations = {
            'no record': lambda d: d['titles'][0]['steps'][0].pop('calibration'),
            'pending with record': lambda d: d['titles'][0]['steps'][0].update(status='needs-lead-calibration'),
            'other status': lambda d: d['titles'][0]['steps'][0].update(status='approved'),
            'unmatched': lambda d: calibration(d)['steps'][0].update(result='unmatched'),
            'expectation not matched': lambda d: calibration(d)['steps'][0].update(expectation='C:\\>'),
            'bad action': lambda d: calibration(d)['steps'][0].update(actions=[{'mouse': {'dx': 1}}]),
            'bad time': lambda d: calibration(d).update(when='yesterday'),
            'no reviewer': lambda d: calibration(d).update(reviewer=''),
            'extra field': lambda d: calibration(d).update(note='x'),
            'capture': lambda d: calibration(d)['steps'][0]['captures'].pop('png'),
            'profile': lambda d: calibration(d).update(profile='qemu-e500'),
        }
        for name, mutate in mutations.items():
            data = self.calibrated(); mutate(data)
            with self.subTest(mutation=name), self.assertRaises(ValueError):
                games.check_installation_plans(data, titles)


if __name__ == '__main__':
    unittest.main()
