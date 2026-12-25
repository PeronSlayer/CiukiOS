#!/usr/bin/env python3
"""fx-accresize: acceptance case `acc-disk-resize` (Disk Management Resize/Move);
fx-accextend: acceptance case `acc-disk-extend-big` (the trial machine's C:
extension, see the second half of this file and docs/validation/fx-accresize.md).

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
    scripts/test/acceptance.sh --suite acc-disk-resize                           (both cases, one after the other)
    scripts/test/acceptance.sh --suite acc-disk-resize --case acc-disk-extend-big   (fx-accextend only)
Regenerate the suite file after changing a recipe (both cases are written):
    python3 scripts/test/disk_resize.py write-suite
"""
import hashlib
import json
import os
import re
import shutil
import struct
import subprocess
import runner_lifetime as lifetime
import sys
import time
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
# fx-extendacc: since fx-t23logs D3 (upd12o, src/kernel/fs/fat.c fat_trust_clean) a FAT32 volume whose
# last session ended cleanly is mounted on its FSInfo FSI_Free_Count, as Windows 98 does (Resource Kit
# ch. 10 "File Information Sector"; fatgen103 "FAT32 FSInfo Sector Structure"): no background census
# runs and no `[storage] free_count ... source=background` record follows. The mount record says where
# the count came from: `fsinfo` (trusted) or `counting` (FSI_Free_Count 0xFFFFFFFF or out of range, a
# background census follows).
CLEAN_MOUNT = r'^\[storage\] clean_mount clusters={c} free={f} source=fsinfo$'
COUNTING_MOUNT = r'^\[storage\] clean_mount clusters=\d+ free=\d+ source=counting$'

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
                  'wait': r'^\[storage\] (?:clean_mount clusters=\d+ free=\d+ source=fsinfo|'
                          r'free_count clusters=\d+ free=\d+ elapsed_ms=\d+ source=background)$',
                  'note': 'a data volume whose free-space census is running is scheduled, not resized online: wait for '
                          'a volume trusted on FSInfo or a census that ended'})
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
                  'wait': CLEAN_MOUNT.format(c=r'(?P<b3_clusters>\d+)', f=r'\d+'),
                  'fail': [r'^\[resize\] start-up disk=\d+ state=\d+: running the scheduled resize$', COUNTING_MOUNT],
                  'note': 'C: mounted at its new size on the free count the resize wrote to FSInfo; nothing left to resize'})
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


def recipes():
    """{case id: recipe} of this module's two cases."""
    return {CASE_ID: case_recipe, EXT_CASE_ID: extend_recipe}


def validate(case):
    acceptance.refuse(case.get('id') in recipes(), 'disk_resize: unknown case id')
    actual = {k: v for k, v in case.items() if k not in ('_run_id', '_prune_keep')}
    acceptance.refuse(actual == recipes()[case['id']](), 'disk_resize requires the complete pinned recipe (disk_resize.py write-suite)')
    acceptance.refuse('disk' not in case, 'disk_resize replaces the disk evidence block')


def write_suite(root=ROOT):
    suite = {'schema_version': 1, 'image': 'full', 'acceptance': True, 'cases': [case_recipe(), extend_recipe()]}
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
    """Overlay grown to 4 GiB, partition 2 (D:) created and filled, C: files planted.
    acc-disk-extend-big: stage_extend."""
    validate(case)
    if case['id'] == EXT_CASE_ID:
        return stage_extend(host, case, image, overlay, directory, root, cancel_event)
    directory = dos_fixtures.check_output(directory, root)
    overlay = Path(overlay)
    if overlay.resolve() != (directory / 'run.qcow2').resolve() or overlay.is_symlink():
        raise res.Refusal('disk resize staging requires the private run overlay')
    start, size = dos_games.partition(image)
    if (start // SECTOR, size // SECTOR) != (C_START, C_SECTORS):
        raise res.Refusal('canonical C: geometry changed: %d+%d' % (start // SECTOR, size // SECTOR))
    lifetime.run(['qemu-img', 'resize', '-f', 'qcow2', str(overlay), str(DISK_SECTORS * SECTOR)],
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
    if case['id'] == EXT_CASE_ID:
        return verify_extend(host, case, overlay, directory, fixture)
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


# ======================================================================================
# fx-accextend: acc-disk-extend-big, the trial machine's C: extension (DISKPART EXTEND)
# ======================================================================================
# The owner's disk (DISKPART over SSH): one 59 GB SSD, C: a single primary FAT32 partition of
# 10023 MB at 1 MiB (4 KiB clusters, 2,560,860 clusters, FATSz32 20030, ~930 MB used in 5,576
# files and 507 folders) and 49 GB unallocated after it. The operation planned there is DISKPART
# `select volume C`, `extend`, restart: the scheduled libparted resize of fx-diskresize grows
# the file system to the end of the disk and renumbers every cluster. This case reproduces the
# geometry on the qemu-t23 profile (512 MB RAM) with a 64 GiB sparse disk and runs exactly that.
#
# Staging (run time only, no build variant, the canonical image is never copied): the run's
# qcow2 overlay is grown to 64 GiB, the production resizer (src/kernel/fs/fatresize.c with GNU
# parted's FAT resizer, built for the host exactly as tests/host/fs/test_fatresize.py builds it)
# extends the canonical C: from 512 MiB to 10023 MiB through the runner's whole-disk FUSE slice
# of the overlay (the machine's own C: came from that resizer: FATSz32 20030 is its signature),
# then ~600 MB in ~2,600 files and ~380 folders with known hashes are planted through the
# volume's FUSE slice, part of them in a 14-level deep folder chain and part fragmented
# (spacer files interleaved with anchor files are deleted, the free-cluster hint is reset and
# the "fragmented" files fill the holes), on top of the image's own ~370 MiB / ~2,900 files /
# ~125 folders: ~970 MB in ~5,500 files and ~500 folders in all.

EXT_CASE_ID = 'acc-disk-extend-big'
EXT_DISK_SECTORS = 64 * 1024 * MIB               # 64 GiB sparse disk: 134217728 sectors
EXT_C_SECTORS = 10023 * MIB                      # 20527104: the trial machine's C: (10023 MB at 1 MiB)
EXT_C_NEW_SECTORS = EXT_DISK_SECTORS - C_START   # DISKPART EXTEND without SIZE: every sector after C:
EXT_ROOT = '/TESTS/EXTEND'
EXT_CLUSTER_SECTORS = 8                          # 4 KiB clusters, as the machine's C: and the canonical image
EXT_CENSUS_SLACK = 16384                         # clusters the guest may write between a mount and the shutdown
EXT_EXPECTED = 'extend-expected.json'              # the planted files' sizes and SHA-256, beside result.json
EXT_MTIME = 946684800                            # fixed host times of the planted tree (2000-01-01)
EXT_SPACER_CLUSTERS = (1, 2, 3, 5, 8, 13, 21, 34)
EXT_COUNTS = {'dirs': 380, 'anchors': 600, 'frag': 120, 'small': 1694, 'medium': 200, 'big': 6}
EXT_LEAF = 'DEEP' + ''.join('/L%02d' % n for n in range(1, 15))     # a 15-level chain below EXT_ROOT


def _rand(label, low, high):
    """Deterministic integer in [low, high] (SHA-256, independent of the Python version)."""
    return low + int.from_bytes(hashlib.sha256(label.encode()).digest()[:8], 'big') % (high - low + 1)


def ext_content(seed, size):
    """Deterministic file bytes (SHAKE-256: fast enough for hundreds of MB)."""
    return hashlib.shake_256(seed.encode()).digest(size) if size else b''


def extend_plan(scale=1.0):
    """The planted tree, a pure function of `scale` (1.0: the trial machine's size). Relative paths
    below EXT_ROOT. kind: anchor | spacer | frag | bulk (spacers are deleted before the run)."""
    count = lambda name: max(1, round(EXT_COUNTS[name] * scale))
    size = lambda low, high, label: round(_rand(label, low, high) * min(scale, 1.0))
    dirs = ['ANCHOR', 'DEEP']
    for level in range(1, 15):
        dirs.append('DEEP' + ''.join('/L%02d' % n for n in range(1, level + 1)))
    wanted = max(count('dirs'), len(dirs) + 1)
    for k in range(wanted - len(dirs)):
        parents = [''] + [d for d in dirs if d.count('/') < 8 and d != 'ANCHOR']
        parent = parents[_rand('dir-parent-%d' % k, 0, len(parents) - 1)]
        name = ('D%04d' % k, 'Long Folder Name %04d' % k, 'Misc (%04d)' % k)[k % 3]
        dirs.append((parent + '/' if parent else '') + name)
    files = []

    def add(kind, path, nbytes):
        files.append({'kind': kind, 'path': path, 'size': nbytes, 'seed': 'ext:' + path})

    for k in range(count('anchors')):
        add('anchor', 'ANCHOR/A%04d.BIN' % k, size(4096, 28672, 'anchor-%d' % k))
    frag_bytes = 0
    for k in range(count('frag')):
        nbytes = size(262144, 1572864, 'frag-%d' % k)
        frag_bytes += nbytes
        add('frag', EXT_LEAF + '/Fragmented file %03d.dat' % k, nbytes)
    spacer_bytes, k = 0, 0
    while spacer_bytes < frag_bytes * 1.2:
        nbytes = EXT_SPACER_CLUSTERS[_rand('spacer-%d' % k, 0, len(EXT_SPACER_CLUSTERS) - 1)] * 4096
        add('spacer', 'ANCHOR/SP%04d.TMP' % k, nbytes)
        spacer_bytes += nbytes
        k += 1
    bulk_dirs = [d for d in dirs if d != 'ANCHOR']
    styles = ('F%07d.DAT', 'Document %05d (copy).txt', 'Photo_%05d.JPG', 'readme%05d.TXT')
    index = 0
    for group, low, high in (('big', 20971520, 50331648), ('medium', 131072, 1310720), ('small', 0, 98304)):
        for k in range(count(group)):
            where = bulk_dirs[_rand('bulk-dir-%d' % index, 0, len(bulk_dirs) - 1)]
            add('bulk', where + '/' + styles[index % 4] % index, size(low, high, 'bulk-%s-%d' % (group, k)))
            index += 1
    # Copy order of the anchor folder: spacers interleaved with anchors, in proportion.
    anchors = [f for f in files if f['kind'] == 'anchor']
    spacers = [f for f in files if f['kind'] == 'spacer']
    order, a, sp = [], 0, 0
    while a < len(anchors) or sp < len(spacers):
        if a < len(anchors) and (sp >= len(spacers) or a * len(spacers) <= sp * len(anchors)):
            order.append(anchors[a]); a += 1
        else:
            order.append(spacers[sp]); sp += 1
    return {'dirs': dirs, 'files': files, 'anchor_order': order,
            'kept': [f for f in files if f['kind'] != 'spacer']}


def extend_expected(plan):
    """[(logical path, size, sha256)] of every file that stays (computed from the content)."""
    return [(EXT_ROOT + '/' + f['path'], f['size'], hashlib.sha256(ext_content(f['seed'], f['size'])).hexdigest())
            for f in plan['kept']]


def write_extend_sources(directory, plan):
    """The host trees: `ext-anchor` (anchor folder, spacers included), `ext-frag`, `ext-bulk`."""
    top = Path(directory)
    made = set()
    for f in plan['files']:
        tree = 'ext-anchor' if f['kind'] in ('anchor', 'spacer') else 'ext-frag' if f['kind'] == 'frag' else 'ext-bulk'
        path = top / tree / f['path']
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(b'\x5a' * f['size'] if f['kind'] == 'spacer' else ext_content(f['seed'], f['size']))
        os.utime(path, (EXT_MTIME, EXT_MTIME))
        made.add(path.parent)
    for d in plan['dirs']:
        (top / 'ext-bulk' / d).mkdir(parents=True, exist_ok=True)
        made.add(top / 'ext-bulk' / d)
    for path in made:
        for folder in (path, *path.parents):
            if folder == top:
                break
            os.utime(folder, (EXT_MTIME, EXT_MTIME))


def _mtools(args, timeout=3600):
    p = lifetime.run([str(a) for a in args], capture_output=True, timeout=timeout,
                       env=dict(os.environ, LC_ALL='C', TZ='UTC', MTOOLS_SKIP_CHECK='1'))
    if p.returncode:
        raise ValueError('fixture command failed: ' + ' '.join(map(str, args))[:300] + '\n' +
                         p.stderr.decode(errors='replace')[-1500:])
    return p


def _chunks(items, n):
    for i in range(0, len(items), n):
        yield items[i:i + n]


def reset_free_hint(volume):
    """FSInfo FSI_Nxt_Free = 0xFFFFFFFF ("unknown"): mtools allocates from cluster 2 again, so the
    next files fill the holes the deleted spacers left (Microsoft FAT specification 1.03)."""
    path, _, offset = str(volume).partition('@@')       # mtools' image@@byte-offset form is accepted
    base = int(offset or 0)
    with Path(path).open('r+b') as stream:
        stream.seek(base)
        boot = stream.read(512)
        info = struct.unpack_from('<H', boot, 48)[0]
        stream.seek(base + info * 512)
        sector = bytearray(stream.read(512))
        if struct.unpack_from('<I', sector, 0)[0] != 0x41615252 or struct.unpack_from('<I', sector, 484)[0] != 0x61417272:
            raise ValueError('no FSInfo sector')
        struct.pack_into('<I', sector, 492, 0xffffffff)
        stream.seek(base + info * 512)
        stream.write(sector)


def plant_extend(volume, directory, plan, root_physical, cancel_event=None):
    """Plant `plan` below root_physical on the FAT32 volume (a file or FUSE slice); the host trees
    were written by write_extend_sources. Returns {'files': .., 'dirs': .., 'spacers': ..}."""
    top = Path(directory)
    base = '::' + root_physical

    def check_cancel():
        if cancel_event is not None and cancel_event.is_set():
            raise EvidenceError('peer failed during fixture staging')

    parent = ''
    for part in root_physical.strip('/').split('/'):
        parent += '/' + part
        try:
            _mtools(['mdir', '-i', volume, '::' + parent + '/'])
        except ValueError:
            _mtools(['mmd', '-i', volume, '::' + parent])
    for chunk in _chunks(['::' + root_physical + '/' + d for d in sorted(plan['dirs'], key=lambda d: (d.count('/'), d))], 100):
        check_cancel()
        _mtools(['mmd', '-i', volume, *chunk])
    # 1. anchors and spacers, interleaved on disk; 2. the spacers deleted: holes between the anchors.
    ordered = [top / 'ext-anchor' / f['path'] for f in plan['anchor_order']]
    for chunk in _chunks(ordered, 400):
        check_cancel()
        _mtools(['mcopy', '-i', volume, *chunk, base + '/ANCHOR/'])
    spacers = [base + '/' + f['path'] for f in plan['files'] if f['kind'] == 'spacer']
    for chunk in _chunks(spacers, 400):
        _mtools(['mdel', '-i', volume, *chunk])
    # 3. the free-cluster hint forgotten, the fragmented files fill the holes first-fit.
    reset_free_hint(volume)
    frag = [f for f in plan['files'] if f['kind'] == 'frag']
    for chunk in _chunks([top / 'ext-frag' / f['path'] for f in frag], 120):
        check_cancel()
        _mtools(['mcopy', '-i', volume, *chunk, base + '/' + EXT_LEAF + '/'])
    # 4. the rest, contiguous where room allows.
    entries = sorted(p for p in (top / 'ext-bulk').iterdir())
    for chunk in _chunks(entries, 64):
        check_cancel()
        _mtools(['mcopy', '-s', '-i', volume, *chunk, base + '/'])
    return {'files': len(plan['kept']), 'dirs': len(plan['dirs']), 'spacers': len(spacers)}


# ---- reading the volume back (no mtools: one pass over the FAT) ----------------------------

def _lookup(fat, first, parts):
    cluster = first
    for part in parts:
        for name, attr, nxt, size, _ in fat.entries(cluster):
            if name.casefold() == part.casefold():
                cluster = nxt
                break
        else:
            raise ValueError('missing folder ' + part)
    return cluster


def walk_planted(stream, root_physical, offset=0):
    """{relative path: (size, sha256, runs, directory?)} below root_physical, by one walk of the
    directories and one read of every cluster chain (runs coalesced). Raises ValueError on a
    broken chain or folder."""
    from win32_inventory import FatVolume
    fat = FatVolume(stream, offset)
    start = _lookup(fat, 0, [p for p in root_physical.split('/') if p])
    found, pending = {}, [('', start)]
    visited = set()
    while pending:
        prefix, cluster = pending.pop()
        if cluster in visited:
            raise ValueError('folder cycle at ' + prefix)
        visited.add(cluster)
        for name, attr, nxt, size, _ in fat.entries(cluster):
            path = prefix + name
            if attr & 0x10:
                found[path + '/'] = (0, None, 0, True)
                pending.append((path + '/', nxt))
                continue
            digest, runs = hashlib.sha256(), 0
            if size:
                chain = fat.chain(nxt)
                if len(chain) * fat.cluster_bytes < size or (len(chain) - 1) * fat.cluster_bytes >= size:
                    raise ValueError('chain length of %s does not match its size' % path)
                left, at = size, 0
                while at < len(chain):
                    end = at + 1
                    while end < len(chain) and chain[end] == chain[end - 1] + 1 and end - at < 256:
                        end += 1
                    take = min(left, (end - at) * fat.cluster_bytes)
                    digest.update(fat.read(fat.cluster_offset(chain[at]), take))
                    left -= take
                    runs += 1 if at == 0 or chain[at] != chain[at - 1] + 1 else 0
                    at = end
            found[path] = (size, digest.hexdigest(), max(runs, 1) if size else 0, False)
    return found


def fsinfo_free(boot, read):
    """FSI_Free_Count of a FAT32 volume (Microsoft FAT specification 1.03, "FAT32 FSInfo Sector Structure":
    the sector BPB_FSInfo names, FSI_LeadSig 0x41615252 at 0, FSI_StrucSig 0x61417272 at 484, FSI_TrailSig
    0xAA550000 at 508, FSI_Free_Count at 488), or None when the volume has no valid FSInfo sector.
    `read(offset, length)` reads the volume."""
    if len(boot) < 512 or boot[510:512] != b'\x55\xaa' or struct.unpack_from('<H', boot, 22)[0]:
        return None
    sector = struct.unpack_from('<H', boot, 48)[0]
    per = struct.unpack_from('<H', boot, 11)[0]
    if not sector or sector == 0xffff or sector >= struct.unpack_from('<H', boot, 14)[0]:
        return None
    info = read(sector * per, 512)
    if (len(info) < 512 or struct.unpack_from('<I', info, 0)[0] != 0x41615252 or
            struct.unpack_from('<I', info, 484)[0] != 0x61417272 or struct.unpack_from('<I', info, 508)[0] != 0xaa550000):
        return None
    return struct.unpack_from('<I', info, 488)[0]


def fat_census(stream, offset=0):
    """(clusters, free clusters, FAT sectors, sectors per cluster, reserved, total sectors, hidden, FSInfo's
    FSI_Free_Count or None) from the boot sector, the FSInfo sector and one pass over the first FAT."""
    from win32_inventory import FatVolume
    fat = FatVolume(stream, offset)
    words = memoryview(fat.fat).cast('I')
    free = sum(1 for i in range(2, fat.clusters + 2) if not words[i] & 0x0fffffff)
    boot = fat.read(0, 512)
    return {'clusters': fat.clusters, 'free': free, 'fat_sectors': struct.unpack_from('<I', boot, 36)[0],
            'cluster_sectors': fat.spc, 'reserved': fat.reserved, 'total': struct.unpack_from('<I', boot, 32)[0],
            'hidden': struct.unpack_from('<I', boot, 28)[0], 'fsinfo_free': fsinfo_free(boot, fat.read)}


def free_runs(stream, offset=0):
    """[(first cluster, length)] of the free clusters of a FAT32 volume, in order."""
    from win32_inventory import FatVolume
    fat = FatVolume(stream, offset)
    words = memoryview(fat.fat).cast('I')
    runs, first = [], None
    for c in range(2, fat.clusters + 2):
        if not words[c] & 0x0fffffff:
            if first is None:
                first = c
        elif first is not None:
            runs.append((first, c - first))
            first = None
    if first is not None:
        runs.append((first, fat.clusters + 2 - first))
    return runs


def compare_planted(found, expected):
    """Problems between walk_planted's result and extend_expected's rows (empty: identical)."""
    problems, wanted = [], {}
    for logical, size, sha in expected:
        wanted[logical[len(EXT_ROOT) + 1:]] = (size, sha)
    for path, (size, sha) in wanted.items():
        got = found.get(path)
        if got is None:
            problems.append('missing ' + path)
        elif got[0] != size or got[1] != sha:
            problems.append('differs ' + path)
    extra = [p for p, row in found.items() if not row[3] and p not in wanted]
    if extra:
        problems.append('%d unplanned files, e.g. %s' % (len(extra), extra[0]))
    return problems


def fragmented(found):
    """Number of planted files with more than one cluster run."""
    return sum(1 for row in found.values() if not row[3] and row[2] > 1)


# ---- the production resizer on the host ------------------------------------------------------

RESIZER_RECORDS = ('resize_records', 'owner_relocate', 'fatview')


def build_resizer(directory, sanitize=False):
    """Build the kernel transaction harness and its separate FAT utility into
    `directory`; returns the executable. Same sources and flags as test_fatresize.build()."""
    out = Path(directory)
    out.mkdir(parents=True, exist_ok=True)
    san = ['-fsanitize=address,undefined', '-fno-sanitize-recover=all'] if sanitize else []
    opt = ['-O1', '-g'] if sanitize else ['-O2']
    import runpy
    runpy.run_path(str(ROOT / 'apps/fatresz/build.py'))['build'](out / 'fatresz', 'clang', True)
    env = dict(os.environ, TMPDIR=str(out))
    tool = out / 'fatresize_tool'
    lifetime.run(['clang', '-std=c17', *opt, '-Wall', '-Wextra', '-Werror', '-Wno-macro-redefined', *san, '-DFS_HOST',
                    '-D_POSIX_C_SOURCE=200809L', '-pthread', '-I', str(ROOT / 'src/kernel/include'),
                    '-I', str(ROOT / 'src/kernel/fs'), str(ROOT / 'tests/host/fs/fatresize_tool.c'),
                    str(ROOT / 'src/kernel/fs/fatresize.c'), str(ROOT / 'src/kernel/fs/scandisk.c'),
                    *(str(ROOT / ('src/kernel/fs/%s.c' % n)) for n in RESIZER_RECORDS),
                    str(ROOT / 'src/kernel/lib/sha256.c'), str(ROOT / 'src/kernel/fs/fs_port.c'),
                    str(ROOT / 'src/kernel/lib/fmt.c'), str(ROOT / 'tests/host/fs/resize_program.c'),
                    '-DCIUKI_FATRESZ_HOST_PATH="' + str((out / 'fatresz').resolve()) + '"', '-o', str(tool)], check=True, env=env, timeout=600)
    return tool


def run_resizer(tool, disk, old_start, old_count, new_start, new_count, extra=(), timeout=7200):
    """fatresize_tool DISK run 0 0 OLD NEW; returns its key=value lines as a dict."""
    p = lifetime.run([str(tool), str(disk), 'run', '0', '0', str(old_start), str(old_count), str(new_start),
                        str(new_count), *extra], capture_output=True, text=True, timeout=timeout)
    out = {'_text': p.stdout, '_stderr': p.stderr[-1500:], 'returncode': p.returncode}
    for line in p.stdout.splitlines():
        if '=' in line:
            key, value = line.split('=', 1)
            out.setdefault(key, value)
    return out


# ---- the case ----------------------------------------------------------------------------------

def _terminal_open(tag):
    """Win+R, `terminal`, the launch and focus records."""
    return [
        {'name': tag + '-run', 'check': 'ui', 'actions': [{'keys': 'meta_l+r', 'pause': 1}],
         'screen_settle': {'changed': True, 'stable': 1.5, 'timeout': 30}, 'note': 'Win+R opens Run'},
        {'name': tag + '-type', 'check': 'ui', 'actions': [{'text': 'terminal'}, {'keys': 'ret'}]},
        {'name': tag + '-window', 'check': 'ui', 'timeout': 120, 'settle': 5,
         'wait': [r'^\[user \d+\] \[desktop\] launch name=terminal pid=(?P<%s_pid>[1-9]\d*) error=0 ' % tag,
                  r'^\[user \d+\] \[desktop\] focus pid=<<%s_pid>> window=\d+ titled=\d internal=0 app=terminal$' % tag],
         'fail': [r'^\[user \d+\] \[desktop\] launch name=terminal pid=0 '],
         'note': 'Terminal'},
    ]


def extend_recipe():
    c_new = EXT_C_NEW_SECTORS
    steps = [{'template': 'boot', 'prefix': 'b1', 'check': 'boot', 'settle': 10}]
    steps.append({'name': 'b1-quiet', 'check': 'boot', 'settle': 20})
    steps.append({'name': 'b1-mount', 'check': 'ui', 'since': 'boot', 'timeout': 300,
                  'wait': CLEAN_MOUNT.format(c=r'(?P<b1_clusters>\d+)', f=r'(?P<b1_free>\d+)'),
                  'fail': COUNTING_MOUNT,
                  'note': 'the 10 GB C: before the extension, mounted on the FSInfo free count the staging left '
                          '(fsck.fat checked it); the figures are compared with the staging census after shutdown'})
    steps += _terminal_open('x1')
    steps.append({'name': 'x1-diskpart', 'check': 'ui',
                  'actions': [{'text': 'diskpart'}, {'keys': 'ret'}, {'sleep': 20}, {'screendump': 'extend-diskpart'}],
                  'note': 'DISKPART> reads the disks'})
    steps.append({'name': 'x1-select', 'check': 'ui',
                  'actions': [{'text': 'select volume c'}, {'keys': 'ret'}, {'sleep': 5}, {'screendump': 'extend-select'}]})
    steps.append({'name': 'x1-extend', 'check': 'ui',
                  'actions': [{'text': 'extend'}, {'keys': 'ret'}, {'sleep': 5}, {'screendump': 'extend-extend'}],
                  'note': 'C: is the system volume: scheduled for the next start'})
    steps.append({'name': 'x1-scheduled', 'check': 'ui', 'timeout': 300,
                  'wait': r'^\[resize\] scheduled disk=0 %d\+%d -> %d\+%d result=0$' % (C_START, EXT_C_SECTORS, C_START, c_new),
                  'fail': r'^\[resize\] scheduled disk=\d+ \d+\+\d+ -> \d+\+\d+ result=-\d+$'})
    steps.append({'name': 'x1-exit', 'check': 'ui',
                  'actions': [{'text': 'exit'}, {'keys': 'ret'}, {'sleep': 3}, {'screendump': 'extend-scheduled'}],
                  'note': 'DISKPART> exit; the Terminal stays for the screendump'})
    steps.append({'name': 'x1-restart', 'check': 'restart', 'arm': 'reset', 'settle': 5,
                  'actions': [{'keys': 'alt+f4'}, {'sleep': 3},
                              {'keys': ['esc', 'esc', 'ctrl+esc', 'u'], 'pause': 1.0}, {'sleep': 2},
                              {'keys': 'r', 'pause': 1.0}, {'keys': 'ret'}],
                  'note': 'Start > Shut Down... > Restart (R) > Enter'})
    steps.append({'name': 'x1-power', 'check': 'restart', 'timeout': 240,
                  'wait': [r'^\[power\] reboot requested by pid \d+ attempt=\d+ progress=\d+ storage=\w+$',
                           r'^\[storage\] completion drive=C kind=durable result=0 ',
                           r'^\[power\] stage=reset fallback=8042-triple-fault$'],
                  'fail': [r'^\[power\] native quiesce failed']})
    steps.append({'name': 'x1-reset', 'check': 'restart', 'wait_event': 'RESET', 'timeout': 120})
    # -- second boot: the scheduled resize runs before C: is mounted
    steps.append({'template': 'boot', 'prefix': 'b2', 'check': 'boot', 'settle': 10, 'timeout': 3600})
    steps.append({'name': 'b2-startup', 'check': 'resize-start', 'since': 'boot', 'timeout': 120,
                  'wait': [r'^\[resize\] start-up disk=0 state=\d+: running the scheduled resize$',
                           r'^\[resize\] start-up disk=0 result=0 state=\d+ replayed=\d+ held=(?P<x_held>\d+) '
                           r'journal=(?P<x_journal>\d+) records=\d+ runs=(?P<x_runs>\d+) '
                           r'elapsed_ms=(?P<x_resize_ms>\d+) peak_kib=(?P<x_peak_kib>\d+) low_free_kib=(?P<x_low_kib>\d+) '],
                  'fail': r'^\[resize\] start-up disk=\d+ result=-\d+ '})
    steps.append({'name': 'b2-screen', 'check': 'boot', 'screen': {'geometry': [1024, 768], 'desktop': True}})
    steps.append({'name': 'b2-quiet', 'check': 'boot', 'settle': 20})
    # -- restart again: the loader itself mounts the 59 GB C: (a third start)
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
    steps.append({'template': 'boot', 'prefix': 'b3', 'check': 'resized-boot', 'settle': 10, 'timeout': 3600})
    steps.append({'name': 'b3-volume', 'check': 'resized-boot', 'since': 'boot', 'timeout': 300,
                  'wait': CLEAN_MOUNT.format(c=r'(?P<b3_clusters>\d+)', f=r'(?P<b3_free>\d+)'),
                  'fail': [r'^\[resize\] start-up disk=\d+ state=\d+: running the scheduled resize$', COUNTING_MOUNT],
                  'note': 'C: mounted at the full size on its FSInfo free count (the resize wrote it; no census)'})
    steps.append({'name': 'b3-quiet', 'check': 'resized-boot', 'settle': 20})
    steps += [dict(step, check='resized-boot') for step in _terminal_open('x2')]
    steps.append({'name': 'x2-diskfree', 'check': 'resized-boot',
                  'actions': [{'text': 'fsutil volume diskfree c:'}, {'keys': 'ret'}, {'sleep': 6}, {'screendump': 'extend-diskfree'},
                              {'text': 'diskpart'}, {'keys': 'ret'}, {'sleep': 15},
                              {'text': 'list volume'}, {'keys': 'ret'}, {'sleep': 4}, {'screendump': 'extend-listvolume'},
                              {'text': 'exit'}, {'keys': 'ret'}, {'sleep': 2}, {'keys': 'alt+f4'}, {'sleep': 3}],
                  'note': 'free space and the volume list as the machine would show them (reviewed by eye; the figures are '
                          'also checked from the clean_mount records and the overlay)'})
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
    return {
        'id': EXT_CASE_ID, 'kind': 'acceptance', 'probe': 'acceptance', 'profile': 'qemu-t23',
        'timeout': 7200, 'item': 18, 'resets': 2, 'disk_resize': True,
        'title': 'C: extension of the trial machine: a 10023 MB FAT32 C: with about 970 MB in 5,500 files extended by DISKPART '
                 'to the end of a 64 GiB disk at the next start, a third start whose loader mounts the grown C:, '
                 'partition table, BPB, fsck.fat and every planted file checked on the overlay after shutdown',
        'expected': {'evidence_kind': 'acceptance'},
        'items': {'18': ['ui', 'resize-start', 'restart', 'resized-boot', 'shutdown', CHECK]},
        'forbid': [r'^\[resize\] (?:online|start-up) disk=\d+ result=-\d+ ', r'^\[resize\] republish drive=\w result=-?\d+',
                   r'^\[owner\] store unavailable', LOADER_FATAL],
        'steps': steps,
        'assertions': [
            {'name': 'scheduled-c', 'check': 'ui', 'from': 'x1-extend', 'to': 'x1-scheduled', 'min': 1, 'max': 1,
             'pattern': r'^\[resize\] scheduled disk=0 '},
            {'name': 'startup-c', 'check': 'resize-start', 'from': 'b2-loader', 'to': 'b2-startup', 'min': 1, 'max': 1,
             'pattern': r'^\[resize\] start-up disk=0 result=0 '},
            {'name': 'precheck-c', 'check': 'resize-start', 'from': 'b2-loader', 'to': 'b2-startup', 'min': 1,
             'pattern': r'^\[resize\] precheck start=%d result=0 ' % C_START},
            {'name': 'no-resize-error', 'check': 'resize-start', 'from': 'start', 'to': 'end', 'max': 0,
             'pattern': r'^\[resize\] (?:online|start-up) disk=\d+ result=-\d+ '},
            {'name': 'no-owner-loss', 'check': 'resized-boot', 'from': 'b2-loader', 'to': 'b3-quiet', 'max': 0,
             'pattern': r'^\[owner\] store unavailable'},
            {'name': 'third-start-loader', 'check': 'resized-boot', 'from': 'b2-reset', 'to': 'b3-quiet', 'min': 1, 'max': 1,
             'pattern': r'^\[loader\] stage=handoff completed=1 stalled=0 failed=0$'},
            {'name': 'third-start-no-resize', 'check': 'resized-boot', 'from': 'b2-reset', 'to': 'b3-quiet', 'max': 0,
             'pattern': r'^\[resize\] start-up disk=\d+ '},
        ],
    }


# ---- staging and evidence of acc-disk-extend-big ----------------------------------------------

def stage_extend(host, case, image, overlay, directory, root, cancel_event=None):
    """The overlay grown to 64 GiB, the canonical C: extended to 10023 MiB by the production resizer
    (through the whole-disk FUSE slice), the plan planted and read back (fsck.fat, hashes)."""
    directory = dos_fixtures.check_output(directory, root)
    overlay = Path(overlay)
    if overlay.resolve() != (directory / 'run.qcow2').resolve() or overlay.is_symlink():
        raise res.Refusal('disk extend staging requires the private run overlay')
    if not shutil.which('clang'):
        raise res.Refusal('disk extend staging builds the production resizer for the host: clang is missing')
    start, size = dos_games.partition(image)
    if (start // SECTOR, size // SECTOR) != (C_START, C_SECTORS):
        raise res.Refusal('canonical C: geometry changed: %d+%d' % (start // SECTOR, size // SECTOR))
    began = time.monotonic()
    lifetime.run(['qemu-img', 'resize', '-f', 'qcow2', str(overlay), str(EXT_DISK_SECTORS * SECTOR)],
                   check=True, stdout=subprocess.DEVNULL, timeout=60)
    tool = build_resizer(directory / 'resizer')
    with host.export_writable(overlay, directory, 0, EXT_DISK_SECTORS * SECTOR) as disk:
        grown = run_resizer(tool, disk, C_START, C_SECTORS, C_START, EXT_C_SECTORS)
    shutil.rmtree(directory / 'resizer')
    if grown['returncode'] or grown.get('result') != '0' or grown.get('leak') != '0':
        raise res.Refusal('staging resize of the canonical C: failed: %s' % (grown.get('reason') or grown['_stderr'] or grown['_text'][-200:]))
    table = parse_table(host.overlay_read(overlay, 0, SECTOR))
    if (table[0][2], table[0][3]) != (C_START, EXT_C_SECTORS) or any(t[1] or t[2] or t[3] for t in table[1:]):
        raise res.Refusal('staged partition table: %r' % (table,))
    if host.overlay_read(overlay, 2047 * SECTOR, SECTOR) != bytes(SECTOR):
        raise res.Refusal('the staging resize left its header in sector 2047')
    plan = extend_plan()
    write_extend_sources(directory, plan)
    expected = extend_expected(plan)
    import native_paths
    with host.export_writable(overlay, directory, C_START * SECTOR, EXT_C_SECTORS * SECTOR) as volume:
        layout = native_paths.detect(volume)
        root_physical = layout.physical(EXT_ROOT)
        if layout.physical(EXT_ROOT + '/ANCHOR/A0000.BIN') != root_physical + '/ANCHOR/A0000.BIN':
            raise res.Refusal('the planted tree does not map below one physical folder on this layout')
        dos_fixtures.run(['fsck.fat', '-n', volume])
        planted = plant_extend(volume, directory, plan, root_physical, cancel_event)
        _run_long(['fsck.fat', '-n', volume])
        with Path(volume).open('rb') as stream:
            found = walk_planted(stream, root_physical)
            census = fat_census(stream)
    problems = compare_planted(found, expected)
    if problems:
        raise res.Refusal('planted tree differs on readback: ' + '; '.join(problems[:3]))
    # The 2,620 rows stay in the run directory (result.json would carry them into every summary).
    (Path(directory) / EXT_EXPECTED).write_text(json.dumps(expected) + '\n')
    for tree in ('ext-anchor', 'ext-frag', 'ext-bulk'):
        shutil.rmtree(Path(directory) / tree)
    used = (census['clusters'] - census['free']) * census['cluster_sectors'] * SECTOR
    return {'disk_sectors': EXT_DISK_SECTORS, 'c': {'start': C_START, 'sectors': EXT_C_SECTORS},
            'expected_after': {'c': {'start': C_START, 'sectors': EXT_C_NEW_SECTORS}},
            'grow': {k: grown.get(k) for k in ('journal', 'runs', 'deferred', 'records', 'elapsed_ms', 'peak_kib', 'writes')},
            'before': dict(census, used_mib=used >> 20), 'planted': planted, 'fragmented': fragmented(found),
            'root_physical': root_physical, 'files': {'C': len(expected)}, 'expected_file': EXT_EXPECTED,
            'staging_seconds': round(time.monotonic() - began, 1)}


def _run_long(args, timeout=1800):
    p = lifetime.run([str(a) for a in args], capture_output=True, timeout=timeout)
    if p.returncode:
        raise ValueError('fixture command failed: ' + ' '.join(map(str, args)) + '\n' +
                         (p.stdout + p.stderr).decode(errors='replace')[-1500:])
    return p


GUEST_RECORDS = {
    'startup': re.compile(r'^\[resize\] start-up disk=0 result=(-?\d+) state=\d+ replayed=(\d+) held=(\d+) journal=(\d+) records=(\d+) '
                          r'runs=(\d+) elapsed_ms=(\d+) peak_kib=(\d+) low_free_kib=(\d+) ', re.M),
    'mount': re.compile(r'^\[storage\] clean_mount clusters=(\d+) free=(\d+) source=(\w+)$', re.M),
    'settle': re.compile(r'^\[storage\] system volume settle drive=C pending=(\d) mode=(\w+) steps=(\d+) ms=(\d+) ', re.M),
    'memory': re.compile(r'^\[mm\] usable RAM (\d+) KiB, free DMA (\d+) pages, free NORMAL (\d+) pages$', re.M),
}


def guest_records(directory):
    """The kernel's own figures of the run, from its serial log: {} when there is no log."""
    path = Path(directory) / 'serial.log'
    if not path.is_file():
        return {}
    text = path.read_text(errors='replace')
    out = {key: pattern.findall(text) for key, pattern in GUEST_RECORDS.items()}
    # fx-extendacc: the volume mounts before the start-up resize (the 10 GB C:) and after it (the grown C:).
    resized = GUEST_RECORDS['startup'].search(text)
    if resized:
        out['mount_before'] = GUEST_RECORDS['mount'].findall(text, 0, resized.start())
        out['mount_after'] = GUEST_RECORDS['mount'].findall(text, resized.end())
    return {key: rows for key, rows in out.items() if rows}


def expected_rows(directory, fixture):
    """The planted files [(logical path, size, sha256)]: inline in a fixture, else the run directory's file."""
    rows = fixture['files']['C']
    if isinstance(rows, list):
        return [tuple(r) for r in rows]
    return [tuple(r) for r in json.loads((Path(directory) / fixture['expected_file']).read_text())]


def verify_extend(host, case, overlay, directory, fixture):
    """Partition table, BPB and FAT size, fsck.fat -n, every planted file and the guest's own
    figures, from the overlay after QEMU stopped (a disk-evidence row)."""
    rows, problems, detail = [], [], {}
    after = fixture['expected_after']['c']

    def want(label, ok, text):
        if not ok:
            problems.append(label + ': ' + text)
        return ok

    table = parse_table(host.overlay_read(overlay, 0, SECTOR))
    detail['table'] = [{'type': t[1], 'start': t[2], 'sectors': t[3]} for t in table[:3]]
    _, ptype, start, sectors = table[0]
    want('c-extent', (start, sectors) == (after['start'], after['sectors']),
         'table has %d+%d, expected %d+%d' % (start, sectors, after['start'], after['sectors']))
    want('c-type', ptype in (0x0b, 0x0c), 'type 0x%02x' % ptype)
    want('table-extra', not any(t[1] or t[2] or t[3] for t in table[1:]), 'unexpected partition entries')
    want('header-cleared', host.overlay_read(overlay, 2047 * SECTOR, SECTOR) == bytes(SECTOR), 'the resize header in sector 2047 is still there')
    if start and sectors:
        with host.export_readonly(overlay, directory, start * SECTOR, sectors * SECTOR) as volume:
            checked = host.checker(['fsck.fat', '-n', str(volume)], directory, 1800)
            ok = checked['returncode'] == 0
            rows.append({'path': 'C: fsck.fat -n', 'present': True, 'size': None, 'match': ok})
            want('c-fsck', ok, 'fsck.fat -n returned %d: %s' % (checked['returncode'], checked['output'][-300:]))
            try:
                with Path(volume).open('rb') as stream:
                    census = fat_census(stream)
                    found = walk_planted(stream, fixture['root_physical'])
                detail['C'] = dict(census, size_mib=census['total'] // MIB, fat_mib=round(census['fat_sectors'] / MIB, 1),
                                   fragmented=fragmented(found))
                good = (census['hidden'] == start and census['cluster_sectors'] == EXT_CLUSTER_SECTORS and census['reserved'] == 160 and
                        census['total'] <= sectors and sectors - census['total'] < 4096 and
                        (census['total'] - census['reserved'] - 2 * census['fat_sectors']) // census['cluster_sectors'] == census['clusters'] and
                        census['fat_sectors'] * 128 >= census['clusters'] + 2 and 65525 <= census['clusters'] < 0x0ffffff5)
                rows.append({'path': 'C: BPB total=%d sectors (%d MiB), FAT %d sectors, %d clusters of %d KiB' % (
                    census['total'], census['total'] // MIB, census['fat_sectors'], census['clusters'], census['cluster_sectors'] // 2),
                    'present': True, 'size': census['total'] * SECTOR, 'match': good})
                want('c-bpb', good, 'BPB %r in a %d+%d partition' % (census, start, sectors))
                # fx-extendacc: the free count the next mount trusts. After a clean shutdown FSI_Free_Count must be
                # the FAT's real free clusters (fsck.fat -n also fails on "Free cluster summary wrong").
                exact = census['fsinfo_free'] == census['free']
                rows.append({'path': 'C: FSInfo free count %s, FAT free clusters %d' % (census['fsinfo_free'], census['free']),
                             'present': census['fsinfo_free'] is not None, 'size': None, 'match': exact})
                want('c-fsinfo', exact, 'FSInfo FSI_Free_Count %r, the FAT has %d free clusters' % (census['fsinfo_free'], census['free']))
                planted = expected_rows(directory, fixture)
                differs = compare_planted(found, planted)
                kept = [row for row in found.values() if not row[3]]
                rows.append({'path': 'C:' + EXT_ROOT.replace('/', '\\') + ' (%d files, SHA-256 of each)' % len(planted),
                             'present': True, 'size': sum(r[0] for r in kept), 'match': not differs})
                want('c-files', not differs, '; '.join(differs[:3]))
                want('c-fragmented', detail['C']['fragmented'] >= max(1, fixture['fragmented'] // 2),
                     '%d fragmented files left of %d planted' % (detail['C']['fragmented'], fixture['fragmented']))
            except (OSError, ValueError) as error:
                rows.append({'path': 'C: BPB and files', 'present': False, 'size': None, 'match': False})
                problems.append('c-read: ' + str(error))
                census = None
    else:
        census = None
    # The guest's own figures (serial log): the resize, the free counts it mounted C: with, memory.
    guest = guest_records(directory)
    startup = guest.get('startup', [])
    want('guest-resize', len(startup) == 1 and startup[0][0] == '0', 'no single successful [resize] start-up record: %r' % (startup,))
    if startup:
        keys = ('result', 'replayed', 'held', 'journal', 'records', 'runs', 'elapsed_ms', 'peak_kib', 'low_free_kib')
        detail['resize'] = dict(zip(keys, map(int, startup[0])))
    # fx-extendacc: a clean FAT32 mount trusts FSInfo (fat.c fat_trust_clean), so the free count the guest
    # shows after the extension is the one the resize wrote (libparted fat_info_sector_generate) and the
    # guest then kept. Before the resize: exactly the staging census (fsck.fat checked FSInfo then). After
    # it (the second start and the third): the grown volume's cluster count, from FSInfo, at most
    # EXT_CENSUS_SLACK clusters above the free clusters left at shutdown (what the guest wrote since).
    before = [tuple(r) for r in guest.get('mount_before', [])]
    resized = [tuple(r) for r in guest.get('mount_after', [])]
    detail['mounts'] = {'before': [list(r) for r in before], 'after': [list(r) for r in resized]}
    staged = fixture.get('before')
    if staged:
        want('guest-mount-before', bool(before) and before[0] == (str(staged['clusters']), str(staged['free']), 'fsinfo'),
             'first mount of the 10 GB C: %r, staged %d clusters with %d free' % (before[:1], staged['clusters'], staged['free']))
    if census and len(resized) >= 2:
        for clusters, free, source in resized:
            want('guest-mount-size', int(clusters) == census['clusters'],
                 'the guest mounted %s clusters after the resize, the BPB has %d' % (clusters, census['clusters']))
            want('guest-mount-source', source == 'fsinfo', 'a mount after the resize took its free count from %s' % source)
            want('guest-mount-free', 0 <= int(free) - census['free'] <= EXT_CENSUS_SLACK,
                 'the guest mounted C: with %s free clusters, the FAT has %d now' % (free, census['free']))
    else:
        want('guest-mount-after', False, '%d [storage] clean_mount records after the start-up resize (the second and '
             'the third start need one each) or no volume' % len(resized))
    settle = guest.get('settle', [])
    if settle:
        pending, mode, steps, ms = settle[-1]
        detail['settle'] = {'pending': int(pending), 'mode': mode, 'steps': int(steps), 'ms': int(ms)}
        want('guest-settle', pending == '0' and mode == 'rw', 'C: settled pending=%s mode=%s' % (pending, mode))
    if guest.get('memory'):
        detail['memory'] = dict(zip(('usable_kib', 'free_dma_pages', 'free_normal_pages'), map(int, guest['memory'][-1])))
    return {'check': CHECK, 'required': True, 'status': 'fail' if problems else 'pass', 'files': rows,
            'menu_links': [], 'link_targets': [], 'menu_link_ok': True, 'resize': detail,
            **({'error': '; '.join(problems)[:400]} if problems else {})}


# ---- fx-hlspace: a case's own larger system disk -------------------------------------------------
#
# An acceptance case may declare `"disk_grow": {"disk_mib": N, "reason": "..."}`: before the first
# boot its private qcow2 overlay is grown to an N MiB disk (`qemu-img resize`; the backing canonical
# image is untouched) and the canonical C: (2048+1046528) is extended over every sector after it by
# the production FAT32 resizer (src/kernel/fs/fatresize.c, the code behind Disk Management's
# Resize/Move and DISKPART EXTEND, built for the host exactly as acc-disk-extend-big builds it).
# The guest then boots the canonical image's own content on an N MiB disk, as the hardware images
# (1 GiB) and a Setup CD install (the whole target disk) give it. No build variant, no image copy,
# no product change: acc-hl's Half-Life setup needs about 400 MB, which the canonical 512 MiB image
# never had free (docs/validation/fx-hlspace.md).

GROW_KEY = 'disk_grow'
GROW_MIN_MIB = 1024                  # the hardware images' size (owner 2026-11-16); at least twice C:
GROW_MAX_MIB = 64 * 1024             # acc-disk-extend-big's 64 GiB sparse disk
GROW_REASON_MAX = 600


def validate_grow(case):
    """The `disk_grow` declaration of an acceptance case (acceptance.validate_case calls it)."""
    spec = case.get(GROW_KEY)
    acceptance.refuse(isinstance(spec, dict) and set(spec) == {'disk_mib', 'reason'},
                      'disk_grow: {"disk_mib": <MiB>, "reason": <text>}')
    acceptance.refuse(type(spec['disk_mib']) is int and GROW_MIN_MIB <= spec['disk_mib'] <= GROW_MAX_MIB,
                      'disk_grow.disk_mib: an integer from %d to %d' % (GROW_MIN_MIB, GROW_MAX_MIB))
    acceptance.refuse(isinstance(spec['reason'], str) and spec['reason'].strip() and len(spec['reason']) <= GROW_REASON_MAX,
                      'disk_grow.reason: a nonempty text of at most %d characters' % GROW_REASON_MAX)
    # The canonical C: is what is extended: not a case's own base image, not a resize case's layout.
    acceptance.refuse(not case.get('base_image'), 'disk_grow extends the canonical C:, not a base_image')
    acceptance.refuse('disk_resize' not in case, 'disk_grow and disk_resize stage the disk differently')
    return spec


def grow_geometry(spec):
    """(disk sectors, new C: sectors) of a disk_grow declaration: C: keeps its start and takes the rest."""
    disk = spec['disk_mib'] * MIB
    return disk, disk - C_START


def grown_extent(fixture):
    """(byte offset, byte size) of the grown C: of a staged run, for the readers of the overlay after
    the run (win32_inventory.overlay_delta); None when the run was not grown."""
    if not fixture:
        return None
    c = fixture['c']
    return c['start'] * SECTOR, c['sectors'] * SECTOR


def _census_row(census):
    used = (census['clusters'] - census['free']) * census['cluster_sectors'] * SECTOR
    return dict(census, free_bytes=census['free'] * census['cluster_sectors'] * SECTOR, used_bytes=used)


def stage_grow(host, case, image, overlay, directory, root, cancel_event=None):
    """The run's overlay grown to disk_grow.disk_mib and the canonical C: extended over it by the
    production resizer (whole-disk FUSE slice), then checked: partition table, resize header gone,
    fsck.fat -n, BPB, FSInfo equal to the FAT's free clusters, used clusters unchanged."""
    spec = validate_grow(case)
    directory = dos_fixtures.check_output(directory, root)
    overlay = Path(overlay)
    if overlay.resolve() != (directory / 'run.qcow2').resolve() or overlay.is_symlink():
        raise res.Refusal('disk_grow staging requires the private run overlay')
    if not shutil.which('clang'):
        raise res.Refusal('disk_grow staging builds the production resizer for the host: clang is missing')
    start, size = dos_games.partition(image)
    if (start // SECTOR, size // SECTOR) != (C_START, C_SECTORS):
        raise res.Refusal('canonical C: geometry changed: %d+%d' % (start // SECTOR, size // SECTOR))
    disk_sectors, c_sectors = grow_geometry(spec)
    began = time.monotonic()
    with Path(image).open('rb') as stream:       # the overlay still reads its backing file here
        before = fat_census(stream, start)
    lifetime.run(['qemu-img', 'resize', '-f', 'qcow2', str(overlay), str(disk_sectors * SECTOR)],
                 check=True, stdout=subprocess.DEVNULL, timeout=60)
    if cancel_event is not None and cancel_event.is_set():
        raise EvidenceError('peer failed during fixture staging')
    try:
        tool = build_resizer(directory / 'resizer')
        with host.export_writable(overlay, directory, 0, disk_sectors * SECTOR) as disk:
            grown = run_resizer(tool, disk, C_START, C_SECTORS, C_START, c_sectors, timeout=1800)
    finally:
        shutil.rmtree(directory / 'resizer', ignore_errors=True)
    if grown['returncode'] or grown.get('result') != '0' or grown.get('leak') != '0':
        raise res.Refusal('staging resize of the canonical C: failed: %s' % (grown.get('reason') or grown['_stderr'] or grown['_text'][-200:]))
    table = parse_table(host.overlay_read(overlay, 0, SECTOR))
    if (table[0][1], table[0][2], table[0][3]) != (before_type(image), C_START, c_sectors) or any(t[1] or t[2] or t[3] for t in table[1:]):
        raise res.Refusal('staged partition table: %r' % (table,))
    if host.overlay_read(overlay, 2047 * SECTOR, SECTOR) != bytes(SECTOR):
        raise res.Refusal('the staging resize left its header in sector 2047')
    with host.export_readonly(overlay, directory, C_START * SECTOR, c_sectors * SECTOR) as volume:
        _run_long(['fsck.fat', '-n', volume], timeout=1800)
        with Path(volume).open('rb') as stream:
            after = fat_census(stream)
    problems = []
    if after['hidden'] != C_START or after['total'] > c_sectors or after['total'] <= C_SECTORS:
        problems.append('BPB hidden=%d total=%d' % (after['hidden'], after['total']))
    if after['cluster_sectors'] != before['cluster_sectors'] or after['reserved'] != before['reserved']:
        problems.append('cluster size or reserved area changed')
    if after['fsinfo_free'] != after['free']:
        problems.append('FSInfo free %r, FAT free %d' % (after['fsinfo_free'], after['free']))
    if after['clusters'] - after['free'] != before['clusters'] - before['free']:
        problems.append('used clusters %d -> %d' % (before['clusters'] - before['free'], after['clusters'] - after['free']))
    if problems:
        raise res.Refusal('grown C: check failed: ' + '; '.join(problems))
    return {'disk_mib': spec['disk_mib'], 'disk_sectors': disk_sectors, 'c': {'start': C_START, 'sectors': c_sectors},
            'before': _census_row(before), 'after': _census_row(after),
            'grow': {k: grown.get(k) for k in ('journal', 'runs', 'deferred', 'records', 'elapsed_ms', 'peak_kib', 'writes')},
            'staging_seconds': round(time.monotonic() - began, 1)}


def before_type(image):
    """The canonical C:'s partition type (0x0b/0x0c), kept by the resizer."""
    with Path(image).open('rb') as stream:
        return stream.read(SECTOR)[450]


if __name__ == '__main__':
    if sys.argv[1:] == ['write-suite']:
        print(write_suite())
    elif sys.argv[1:] == ['check-suite']:
        suite = json.loads((ROOT / SUITE).read_text())
        assert suite['cases'] == [case_recipe(), extend_recipe()], 'suite file differs from the recipe'
        print('ok')
    else:
        sys.exit('usage: disk_resize.py write-suite | check-suite')
