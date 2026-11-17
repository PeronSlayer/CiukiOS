#!/usr/bin/env python3
"""fx-accresize: acceptance case `acc-disk-resize` (Disk Management Resize/Move).

Drives fx-diskresize part B (docs/validation/fx-diskresize.md) as a user would:
a 4 GiB disk whose second partition D: (FAT32) starts right after C:; D: is
moved right by 512 MiB online, C: is then extended into the freed space (a
request scheduled for the next start), and the machine is restarted through
the Start menu. Evidence: the kernel's `[resize]` records, and, after the
shutdown, an independent look at the run's overlay (partition table, BPBs,
`fsck.fat -n` on both partitions, SHA-256 of the files planted before the run).

Staging, run time only and without copying the canonical image: the run's
qcow2 overlay is grown to 4 GiB with `qemu-img resize` (the backing file is
untouched; qcow2 reads zeroes beyond it), partition 2 is written into the
overlay's MBR, and the D: file system is created and filled through the
runner's offline FUSE slice of the overlay (`Host.export_writable`), like every
other fixture. Files with known hashes are planted on C: (a layout-aware path
under C:\\TESTS\\RESIZE) and on D: (\\RESIZE).

Run (lead only, one QEMU, see docs/validation/fx-accresize.md):
    scripts/test/acceptance.sh --suite acc-disk-resize
Regenerate the suite file after changing the recipe:
    python3 scripts/test/disk_resize.py write-suite
"""
import hashlib
import json
import struct
import subprocess
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import acceptance  # noqa: E402
import dos_fixtures  # noqa: E402
import dos_games  # noqa: E402
import resources as res  # noqa: E402
from evidence import EvidenceError  # noqa: E402

ROOT = Path(__file__).resolve().parents[2]
SUITE = 'tests/suites/acc-disk-resize.json'
CASE_ID = 'acc-disk-resize'
CHECK = 'resize-disk'
# fx-ldrresize: any fatal loader code (src/boot/README.md) after the resize.
LOADER_FATAL = r'^L:(?:A20|E820|DISK|FAT32|NO_VMM|ELF\w*|LAYOUT_RECOVERY)$'

SECTOR = 512
MIB = 2048                                  # sectors per MiB
DISK_SECTORS = 4 * 1024 * MIB               # 4 GiB virtual disk
C_START = 2048                              # build_image.py PART_LBA
C_SECTORS = 1048576 - C_START               # the canonical 512 MiB image
D_START = 1048576                           # D: right after C:, covering the rest
D_SECTORS = DISK_SECTORS - D_START          # 3584 MiB
MOVE_SECTORS = 512 * MIB                    # move D:'s start right by 512 MiB
D_NEW_START = D_START + MOVE_SECTORS        # 2097152
D_NEW_SECTORS = D_SECTORS - MOVE_SECTORS    # 3072 MiB
C_NEW_SECTORS = D_NEW_START - C_START       # C: grows to the moved D: (1023 MiB)
D_LABEL = 'RESIZEDATA'
D_VOLUME_ID = '43494b49'                    # mkfs.fat -i: reproducible fixture
D_CLUSTER_SECTORS = 8                       # 4 KiB clusters: 917504 clusters (FAT32 >= 65525)

# (name, size, seed): sizes exercise a sub-cluster file, a multi-cluster file and a long chain.
C_FILES = (('RESZC1.BIN', 4097, 'c1'), ('RESZC2.BIN', 1048589, 'c2'), ('RESZC3.BIN', 12582919, 'c3'))
D_FILES = (('RESZD1.BIN', 1, 'd1'), ('RESZD2.BIN', 3145739, 'd2'), ('RESZD3.BIN', 33554467, 'd3'))
C_DIR = '/TESTS/RESIZE'
D_DIR = '/RESIZE'


def content(seed, size):
    """Deterministic non-trivial bytes (SHA-256 counter stream)."""
    out = bytearray()
    counter = 0
    while len(out) < size:
        out += hashlib.sha256(('%s:%d' % (seed, counter)).encode()).digest()
        counter += 1
    return bytes(out[:size])


def digest(seed, size):
    data = content(seed, size)
    return hashlib.sha256(data).hexdigest()


def expected_files():
    """{drive: [(logical path, size, sha256)]}"""
    return {'C': [(C_DIR + '/' + n, s, digest(seed, s)) for n, s, seed in C_FILES],
            'D': [(D_DIR + '/' + n, s, digest(seed, s)) for n, s, seed in D_FILES]}


# ---- the case ---------------------------------------------------------------

def _open_diskmgmt(tag):
    """Win+R, `diskmgmt`, the launch and focus records, then the first disk read."""
    return [
        {'name': tag + '-run', 'check': 'ui', 'actions': [{'keys': 'meta_l+r', 'pause': 1}],
         'screen_settle': {'changed': True, 'stable': 1.5, 'timeout': 30}, 'note': 'Win+R opens Run'},
        {'name': tag + '-type', 'check': 'ui', 'actions': [{'text': 'diskmgmt'}, {'keys': 'ret'}]},
        {'name': tag + '-window', 'check': 'ui', 'timeout': 120, 'settle': 20,
         'wait': [r'^\[user \d+\] \[desktop\] launch name=diskmgmt pid=(?P<%s_pid>[1-9]\d*) error=0 ' % tag,
                  r'^\[user \d+\] \[desktop\] focus pid=<<%s_pid>> window=\d+ titled=\d internal=0 app=diskmgmt$' % tag],
         'fail': [r'^\[user \d+\] \[desktop\] launch name=diskmgmt pid=0 '],
         'note': 'Disk Management; the window reads the disks (about 20 s under TCG)'},
    ]


def _select_row(tag, down, screen):
    """Tab order follows the layout (y, then x): New, Format, Delete and Resize are
    disabled with nothing selected, so Tab 1 is Refresh and Tab 2 the list; Home
    selects the first row (C:), Down the next (D:). Shift+Tab twice from the list
    reaches Resize/Move (Refresh sits right of it)."""
    keys = ['tab', 'tab', 'home'] + ['down'] * down
    return [
        {'name': tag + '-select', 'check': 'ui', 'actions': [{'keys': keys, 'pause': 0.5}, {'sleep': 1},
                                                              {'screendump': screen}],
         'note': 'list: row %d is %s:' % (down, 'D' if down else 'C')},
        {'name': tag + '-resize-button', 'check': 'ui',
         'actions': [{'keys': ['shift+tab', 'shift+tab'], 'pause': 0.5}, {'keys': 'ret'}, {'sleep': 15},
                     {'screendump': screen + '-fields'}],
         'note': 'Resize/Move... asks the kernel for the limits and opens the fields'},
    ]


def _fill_and_confirm(tag, before, size, screen):
    """With the fields open the focus stays on the (now disabled) Resize button:
    the next Tab stops are the extent bar (a focusable canvas), then Free space
    before (disabled for the system volume), then New size, then Apply. The
    confirmation's default is Cancel: Shift+Tab selects Resize, Enter applies."""
    actions = [{'keys': ['tab', 'tab'], 'pause': 0.4}]
    if before is not None:
        actions += [{'text': before}, {'keys': 'tab', 'pause': 0.4}]
    actions += [{'keys': ['backspace'] * 6, 'pause': 0.2}, {'text': size}, {'sleep': 1}, {'screendump': screen + '-typed'},
                {'keys': 'tab', 'pause': 0.4}, {'keys': 'ret', 'pause': 2},
                {'screendump': screen + '-confirm'}, {'keys': 'shift+tab', 'pause': 0.5}, {'keys': 'ret'}]
    return {'name': tag + '-apply', 'check': 'ui', 'actions': actions}


def case_recipe():
    steps = [{'template': 'boot', 'prefix': 'b1', 'check': 'boot', 'settle': 10}]
    steps.append({'name': 'b1-quiet', 'check': 'boot', 'settle': 20})
    steps.append({'name': 'b1-census', 'check': 'ui', 'since': 'boot', 'timeout': 300, 'required': False,
                  'wait': r'^\[storage\] free_count clusters=\d+ free=\d+ elapsed_ms=\d+ source=background$',
                  'note': 'a data volume whose free-space census is running is scheduled, not resized online: wait for a census to end'})
    steps.append({'name': 'b1-census-settle', 'check': 'ui', 'settle': 60})
    # -- D: online move, start right by 512 MiB
    steps += _open_diskmgmt('d1')
    steps += _select_row('d1', 1, 'resize-d')
    steps.append(_fill_and_confirm('d1', str(MOVE_SECTORS // MIB), str(D_NEW_SECTORS // MIB), 'resize-d'))
    steps.append({'name': 'd1-online', 'check': 'ui', 'timeout': 1800,
                  'wait': r'^\[resize\] online disk=0 result=0 ',
                  'fail': [r'^\[resize\] online disk=\d+ result=-\d+ ', r'^\[resize\] scheduled disk=0 ',
                           r'^\[resize\] republish drive=D result=-?\d+'],
                  'note': 'D: detached, resized by the libparted FAT resizer, published again'})
    steps.append({'name': 'd1-done', 'check': 'ui', 'actions': [{'sleep': 5}, {'screendump': 'resize-d-done'},
                                                                 {'keys': 'ret', 'pause': 1}, {'keys': 'alt+f4'}, {'sleep': 4}],
                  'note': 'the completion box, then Disk Management is closed'})
    # -- C: extend into the freed space, scheduled for the next start
    steps += _open_diskmgmt('c1')
    steps += _select_row('c1', 0, 'resize-c')
    steps.append(_fill_and_confirm('c1', None, str(C_NEW_SECTORS // MIB), 'resize-c'))
    steps.append({'name': 'c1-scheduled', 'check': 'ui', 'timeout': 300,
                  'wait': r'^\[resize\] scheduled disk=0 %d\+%d -> %d\+%d result=0$' % (C_START, C_SECTORS, C_START, C_NEW_SECTORS),
                  'fail': r'^\[resize\] scheduled disk=\d+ \d+\+\d+ -> \d+\+\d+ result=-\d+$'})
    steps.append({'name': 'c1-restart', 'check': 'restart', 'arm': 'reset', 'settle': 5,
                  'actions': [{'sleep': 3}, {'screendump': 'resize-c-scheduled'}, {'keys': 'ret', 'pause': 1},
                              {'keys': 'alt+f4'}, {'sleep': 3},
                              {'keys': ['esc', 'esc', 'ctrl+esc', 'u'], 'pause': 1.0}, {'sleep': 2},
                              {'keys': 'r', 'pause': 1.0}, {'keys': 'ret'}],
                  'note': 'Start > Shut Down... > Restart (R) > Enter'})
    steps.append({'name': 'c1-power', 'check': 'restart', 'timeout': 240,
                  'wait': [r'^\[power\] reboot requested by pid \d+ attempt=\d+ progress=\d+ storage=\w+$',
                           r'^\[storage\] completion drive=C kind=durable result=0 ',
                           r'^\[power\] stage=reset fallback=8042-triple-fault$'],
                  'fail': [r'^\[power\] native quiesce failed']})
    steps.append({'name': 'c1-reset', 'check': 'restart', 'wait_event': 'RESET', 'timeout': 120})
    # -- second boot: the scheduled resize runs before C: is mounted
    steps.append({'template': 'boot', 'prefix': 'b2', 'check': 'boot', 'settle': 10, 'timeout': 3600})
    steps.append({'name': 'b2-startup', 'check': 'resize-start', 'since': 'boot', 'timeout': 120,
                  'wait': [r'^\[resize\] start-up disk=0 state=\d+: running the scheduled resize$',
                           r'^\[resize\] start-up disk=0 result=0 '],
                  'fail': r'^\[resize\] start-up disk=\d+ result=-\d+ '})
    steps.append({'name': 'b2-screen', 'check': 'boot',
                  'screen': {'geometry': [1024, 768], 'desktop': True}})
    steps.append({'name': 'b2-quiet', 'check': 'boot', 'settle': 20})
    # -- Disk Management after the restart (review screendump), then Shut Down
    steps += [dict(step, required=False, check='after-ui') for step in _open_diskmgmt('v1')]
    steps.append({'name': 'v1-shot', 'check': 'after-ui', 'required': False,
                  'actions': [{'screendump': 'resize-final'}, {'keys': 'alt+f4'}, {'sleep': 3}],
                  'note': 'Disk Management lists C: at about 1023 MiB and D: at 3072 MiB (reviewed by eye)'})
    # -- fx-ldrresize: restart, so the loader itself mounts the resized C: (a
    # third start). The second start's loader still read the old layout: the
    # resize runs in the kernel. The trial machine refused the grown C: here
    # with L:FAT32 while every earlier QEMU start passed.
    steps.append({'name': 'b2-restart', 'check': 'restart', 'arm': 'reset', 'settle': 5,
                  'actions': [{'keys': ['esc', 'esc', 'ctrl+esc', 'u'], 'pause': 1.0}, {'sleep': 2},
                              {'keys': 'r', 'pause': 1.0}, {'keys': 'ret'}],
                  'note': 'Start > Shut Down... > Restart (R) > Enter'})
    steps.append({'name': 'b2-power', 'check': 'restart', 'timeout': 240,
                  'wait': [r'^\[power\] reboot requested by pid \d+ attempt=\d+ progress=\d+ storage=\w+$',
                           r'^\[storage\] completion drive=C kind=durable result=0 ',
                           r'^\[power\] stage=reset fallback=8042-triple-fault$'],
                  'fail': [r'^\[power\] native quiesce failed']})
    steps.append({'name': 'b2-reset', 'check': 'restart', 'wait_event': 'RESET', 'timeout': 120})
    # -- third boot: the loader reads the resized C: (BPB, SYSTEM, VMM.ELF)
    steps.append({'template': 'boot', 'prefix': 'b3', 'check': 'resized-boot', 'settle': 10, 'timeout': 1800})
    steps.append({'name': 'b3-volume', 'check': 'resized-boot', 'since': 'boot', 'timeout': 300,
                  'wait': r'^\[storage\] free_count clusters=(?P<b3_clusters>\d+) free=\d+ elapsed_ms=\d+ source=background$',
                  'fail': r'^\[resize\] start-up disk=\d+ state=\d+: running the scheduled resize$',
                  'note': 'C: mounted at its new size; nothing left to resize'})
    steps.append({'name': 'b3-quiet', 'check': 'resized-boot', 'settle': 20})
    steps.append({'name': 'b3-shutdown', 'check': 'shutdown', 'arm': 'shutdown', 'settle': 3,
                  'actions': [{'keys': ['esc', 'esc', 'ctrl+esc', 'u'], 'pause': 1.0}, {'sleep': 2},
                              {'keys': 's', 'pause': 1.0}, {'keys': 'ret'}],
                  'note': 'Start > Shut Down... > Shut down (S) > Enter'})
    steps.append({'name': 'b3-power', 'check': 'shutdown', 'timeout': 240,
                  'wait': [r'^\[power\] power off requested by pid \d+ attempt=\d+ progress=\d+ storage=\w+$',
                           r'^\[storage\] completion drive=C kind=durable result=0 ',
                           r'^\[power\] stage=(?:(?:acpi|apm)-off state=quiescent$|acpi-s5-off )'],
                  'fail': [r'^\[power\] no qualified soft-off provider', r'^\[power\] native quiesce failed']})
    steps.append({'name': 'b3-off', 'check': 'shutdown', 'wait_event': 'SHUTDOWN', 'timeout': 120})
    resize_error = r'^\[resize\] (?:online|start-up) disk=\d+ result=-\d+ '
    return {
        'id': CASE_ID, 'kind': 'acceptance', 'probe': 'acceptance', 'profile': 'qemu-t23',
        'timeout': 7200, 'item': 18, 'resets': 2, 'disk_resize': True,
        'title': 'Disk Management Resize/Move: D: (FAT32) moved right by 512 MiB online, C: extended into the freed space '
                 'at the next start, a third start whose loader mounts the grown C:, partitions and files checked on '
                 'the overlay after shutdown',
        'expected': {'evidence_kind': 'acceptance'},
        'items': {'18': ['ui', 'resize-start', 'restart', 'resized-boot', 'shutdown', CHECK]},
        'forbid': [r'^\[resize\] (?:online|start-up) disk=\d+ result=-\d+ ', r'^\[resize\] republish drive=\w result=-?\d+',
                   LOADER_FATAL],
        'steps': steps,
        'assertions': [
            {'name': 'online-d', 'check': 'ui', 'from': 'd1-apply', 'to': 'd1-online', 'min': 1,
             'pattern': r'^\[resize\] online disk=0 result=0 '},
            {'name': 'precheck-d', 'check': 'ui', 'from': 'd1-apply', 'to': 'd1-online', 'min': 1,
             'pattern': r'^\[resize\] precheck start=%d result=0 ' % D_START},
            {'name': 'scheduled-c', 'check': 'ui', 'from': 'c1-apply', 'to': 'c1-scheduled', 'min': 1, 'max': 1,
             'pattern': r'^\[resize\] scheduled disk=0 '},
            {'name': 'startup-c', 'check': 'resize-start', 'from': 'b2-loader', 'to': 'b2-startup', 'min': 1, 'max': 1,
             'pattern': r'^\[resize\] start-up disk=0 result=0 '},
            {'name': 'no-resize-error', 'check': 'resize-start', 'from': 'start', 'to': 'end', 'max': 0,
             'pattern': resize_error},
            {'name': 'third-start-loader', 'check': 'resized-boot', 'from': 'b2-reset', 'to': 'b3-quiet', 'min': 1, 'max': 1,
             'pattern': r'^\[loader\] stage=handoff completed=1 stalled=0 failed=0$'},
            {'name': 'third-start-no-resize', 'check': 'resized-boot', 'from': 'b2-reset', 'to': 'b3-quiet', 'max': 0,
             'pattern': r'^\[resize\] start-up disk=\d+ '},
        ],
    }


def validate(case):
    actual = {k: v for k, v in case.items() if k not in ('_run_id', '_prune_keep')}
    acceptance.refuse(actual == case_recipe(), 'disk_resize requires the complete pinned recipe (disk_resize.py write-suite)')
    acceptance.refuse('disk' not in case, 'disk_resize replaces the disk evidence block')


def write_suite(root=ROOT):
    suite = {'schema_version': 1, 'image': 'full', 'acceptance': True, 'cases': [case_recipe()]}
    path = Path(root) / SUITE
    path.write_text(json.dumps(suite, indent=2) + '\n')
    return path


# ---- the partition table ---------------------------------------------------------

def parse_table(mbr):
    """Four MBR entries: (boot flag, type, start, sectors)."""
    if len(mbr) != SECTOR or mbr[510:] != b'\x55\xaa':
        raise res.Refusal('invalid MBR')
    return [(mbr[446 + 16 * i], mbr[450 + 16 * i], *struct.unpack_from('<II', mbr, 454 + 16 * i)) for i in range(4)]


def entry(start, sectors, ptype=0x0c):
    """CHS fields are the "use LBA" marker FE FF FF, as scripts/build_image.py writes."""
    return bytes([0x00, 0xfe, 0xff, 0xff, ptype, 0xfe, 0xff, 0xff]) + struct.pack('<II', start, sectors)


def with_partition_two(mbr):
    table = parse_table(mbr)
    first = table[0]
    if first[1] not in (0x0b, 0x0c) or (first[2], first[3]) != (C_START, C_SECTORS):
        raise res.Refusal('canonical C: is not %d+%d: %r' % (C_START, C_SECTORS, first))
    if any(t[1] or t[2] or t[3] for t in table[1:]):
        raise res.Refusal('the canonical MBR already has more than one partition')
    out = bytearray(mbr)
    out[446 + 16:446 + 32] = entry(D_START, D_SECTORS)
    return bytes(out)


# ---- staging --------------------------------------------------------------------

def _write_sources(directory, rows):
    folder = Path(directory) / 'resize-src'
    folder.mkdir(exist_ok=True)
    paths = {}
    for name, size, seed in rows:
        path = folder / name
        path.write_bytes(content(seed, size))
        paths[name] = path
    return paths


def stage(host, case, image, overlay, directory, root, cancel_event=None):
    """Overlay grown to 4 GiB, partition 2 (D:) created and filled, C: files planted."""
    validate(case)
    directory = dos_fixtures.check_output(directory, root)
    overlay = Path(overlay)
    if overlay.resolve() != (directory / 'run.qcow2').resolve() or overlay.is_symlink():
        raise res.Refusal('disk resize staging requires the private run overlay')
    start, size = dos_games.partition(image)
    if (start // SECTOR, size // SECTOR) != (C_START, C_SECTORS):
        raise res.Refusal('canonical C: geometry changed: %d+%d' % (start // SECTOR, size // SECTOR))
    subprocess.run(['qemu-img', 'resize', '-f', 'qcow2', str(overlay), str(DISK_SECTORS * SECTOR)],
                   check=True, stdout=subprocess.DEVNULL, timeout=60)
    # C: files (layout-aware paths, every byte read back by copy_files).
    c_sources = {C_DIR + '/' + name: content(seed, size_) for name, size_, seed in C_FILES}
    with host.export_writable(overlay, directory, start, size) as volume:
        copied = dos_games.copy_files(volume, c_sources, directory, cancel_event)
        dos_fixtures.run(['fsck.fat', '-n', volume])
    # D: file system and files.
    sources = _write_sources(directory, D_FILES)
    with host.export_writable(overlay, directory, D_START * SECTOR, D_SECTORS * SECTOR) as volume:
        dos_fixtures.run(['mkfs.fat', '-F', '32', '-s', str(D_CLUSTER_SECTORS), '-n', D_LABEL, '-i', D_VOLUME_ID,
                          '-h', str(D_START), volume])
        dos_fixtures.run(['mmd', '-i', volume, '::' + D_DIR])
        for name, path in sorted(sources.items()):
            if cancel_event is not None and cancel_event.is_set():
                raise EvidenceError('peer failed during fixture staging')
            dos_fixtures.run(['mcopy', '-i', volume, str(path), '::' + D_DIR + '/' + name])
        dos_fixtures.run(['fsck.fat', '-n', volume])
    for path in sources.values():
        path.unlink()
    (directory / 'resize-src').rmdir()
    # Partition 2 last: nothing reads the table before QEMU starts.
    mbr = with_partition_two(host.overlay_read(overlay, 0, SECTOR))
    payload = directory / 'resize-mbr.bin'
    payload.write_bytes(mbr)
    try:
        host.overlay_write(overlay, 0, payload, SECTOR)
        if host.overlay_read(overlay, 0, SECTOR) != mbr:
            raise res.Refusal('MBR readback mismatch')
    finally:
        payload.unlink(missing_ok=True)
    return {'disk_sectors': DISK_SECTORS, 'c': {'start': C_START, 'sectors': C_SECTORS},
            'd': {'start': D_START, 'sectors': D_SECTORS, 'label': D_LABEL, 'cluster_sectors': D_CLUSTER_SECTORS},
            'expected_after': {'c': {'start': C_START, 'sectors': C_NEW_SECTORS},
                               'd': {'start': D_NEW_START, 'sectors': D_NEW_SECTORS}},
            'files': expected_files(), 'c_copy': copied}


# ---- evidence after shutdown ------------------------------------------------------

def bpb(boot):
    """(bytes per sector, sectors per cluster, hidden sectors, total sectors, FAT32 flag) of a boot sector."""
    if len(boot) < 512 or boot[510:512] != b'\x55\xaa':
        raise ValueError('no boot sector signature')
    per, spc = struct.unpack_from('<HB', boot, 11)
    hidden = struct.unpack_from('<I', boot, 28)[0]
    total = struct.unpack_from('<H', boot, 19)[0] or struct.unpack_from('<I', boot, 32)[0]
    fat32 = struct.unpack_from('<H', boot, 22)[0] == 0 and boot[82:87] == b'FAT32'
    return per, spc, hidden, total, fat32


def verify(host, case, overlay, directory, fixture):
    """Partition table, BPBs, fsck.fat -n and the planted files, from the overlay
    after QEMU stopped. Returns a disk-evidence row (acceptance.describe prints it)."""
    import native_paths
    rows, problems, detail = [], [], {}
    after = fixture['expected_after']

    def want(label, ok, text):
        if not ok:
            problems.append(label + ': ' + text)
        return ok

    table = parse_table(host.overlay_read(overlay, 0, SECTOR))
    detail['table'] = [{'type': t[1], 'start': t[2], 'sectors': t[3]} for t in table[:3]]
    for index, key in ((0, 'c'), (1, 'd')):
        _, ptype, start, sectors = table[index]
        wanted = after[key]
        want(key + '-extent', (start, sectors) == (wanted['start'], wanted['sectors']),
             'table has %d+%d, expected %d+%d' % (start, sectors, wanted['start'], wanted['sectors']))
        want(key + '-type', ptype in (0x0b, 0x0c), 'type 0x%02x' % ptype)
    want('table-extra', not any(t[1] or t[2] or t[3] for t in table[2:]), 'unexpected partition entries')
    for index, drive in ((0, 'C'), (1, 'D')):
        _, _, start, sectors = table[index]
        if not (start and sectors):
            continue
        with host.export_readonly(overlay, directory, start * SECTOR, sectors * SECTOR) as volume:
            checked = host.checker(['fsck.fat', '-n', str(volume)], directory)
            ok = checked['returncode'] == 0
            rows.append({'path': drive + ': fsck.fat -n', 'present': True, 'size': None, 'match': ok})
            want(drive + '-fsck', ok, 'fsck.fat -n returned %d: %s' % (checked['returncode'], checked['output'][-300:]))
            try:
                with Path(volume).open('rb') as stream:
                    boot = stream.read(512)
                per, spc, hidden, total, fat32 = bpb(boot)
                detail[drive] = {'bytes_per_sector': per, 'cluster_sectors': spc, 'hidden': hidden,
                                 'total_sectors': total, 'size_mib': total // MIB, 'fat32': fat32}
                rows.append({'path': '%s: BPB total=%d sectors (%d MiB)' % (drive, total, total // MIB), 'present': True,
                             'size': total * per, 'match': total <= sectors and sectors - total < 4096 and hidden == start and fat32})
                want(drive + '-bpb', rows[-1]['match'], 'BPB total %d hidden %d in a %d+%d partition' % (total, hidden, start, sectors))
            except (OSError, ValueError) as error:
                rows.append({'path': drive + ': BPB', 'present': False, 'size': None, 'match': False})
                problems.append(drive + '-bpb: ' + str(error))
            layout = native_paths.detect(volume) if drive == 'C' else None
            for logical, size_, sha in fixture['files'][drive]:
                physical = layout.physical(logical) if layout else logical
                try:
                    got = host.file_digest(volume, directory, physical)
                    ok = got['size'] == size_ and got['sha256'] == sha
                    present = True
                except (OSError, ValueError, subprocess.SubprocessError, res.Refusal):
                    got, ok, present = None, False, False
                rows.append({'path': drive + ':' + logical.replace('/', '\\'), 'present': present,
                             'size': got and got['size'], 'match': ok})
                want(drive + ' ' + logical, ok, 'missing' if not present else 'size/hash differs')
    return {'check': CHECK, 'required': True, 'status': 'fail' if problems else 'pass', 'files': rows,
            'menu_links': [], 'link_targets': [], 'menu_link_ok': True, 'resize': detail,
            **({'error': '; '.join(problems)[:400]} if problems else {})}


def failed(error):
    return {'check': CHECK, 'required': True, 'status': 'fail', 'error': str(error)[:400], 'files': [],
            'menu_links': [], 'link_targets': [], 'menu_link_ok': False}


if __name__ == '__main__':
    if sys.argv[1:] == ['write-suite']:
        print(write_suite())
    elif sys.argv[1:] == ['check-suite']:
        suite = json.loads((ROOT / SUITE).read_text())
        assert suite['cases'] == [case_recipe()], 'suite file differs from the recipe'
        print('ok')
    else:
        sys.exit('usage: disk_resize.py write-suite | check-suite')
