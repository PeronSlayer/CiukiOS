"""fx-dosclose round 2: a block-backend fault armed at run time, after a serial marker.

The case-level ``fault`` of run.py is armed when QEMU opens the disk, so it
fires on the first matching I/O after boot. A failure-path case for the
lazy writer needs the fault armed later, after the guest has written the
file whose sector is to fail. Declaration (case JSON)::

    "fault": {"layer": "host-block-backend", "target": "usb",
              "arm": {"after": "<regex on one serial line>", "occurrence": 1},
              "iotype": "write", "errno": 5, "once": false,
              "file": "F00000.TXT"}            # or "sector": N, or "sector": "marker"

The drive is opened without blkdebug and with named nodes (``drive_graph``).
When the marker line is seen, the runner adds a blkdebug node over the
drive's lower node and reopens the format node with that blkdebug node as
its ``file`` child: QMP ``blockdev-add`` + ``blockdev-reopen``. QEMU allows
replacing ``file`` on reopen since the series "block: Allow changing
bs->file on reopen" (Alberto Garcia, merged 2021-06-30,
https://lore.kernel.org/all/20210630160206.276439-15-kwolf@redhat.com/;
blockdev-reopen stable in the same series; iotest 245
``test_insert_throttle_filter`` inserts a filter between a format node and
its file node the same way). The blkdebug rule uses ``event: none``, armed
when the node opens (run.py ``blkdebug_config``: QEMU block/blkdebug.c), and
filters by ``iotype`` (QEMU 4.1, "blkdebug: Add @iotype error option",
https://patchew.org/QEMU/20190410205715.2209-1-mreitz@redhat.com/20190410205715.2209-4-mreitz@redhat.com)
and ``sector``. The filter sits above any qcow2 layer, so ``sector`` is a
guest LBA. ``once: false`` models a sector that never takes a write (a bad
sector); ``once: true`` a transient fault.

The fault must reach the cache as a per-request error: the parallel/serial
ATA drivers quarantine the channel after a failed data command (ata.c
``failure``, sata_native.c), so a meaningful round-2 case targets the USB
stick, whose driver fails only the command with CHECK CONDITION sense
(usb_storage.c fx-17). The ``boot`` target is accepted for completeness.
SPDX-License-Identifier: GPL-2.0-only
"""
import re
import struct

from resources import Refusal
from evidence import EvidenceError

FAULT_NODE = 'ciuki-fault'
# target -> (format node reopened, lower node the blkdebug filter wraps, drive id)
NODES = {
    'boot': ('ciuki-boot-fmt', 'ciuki-boot-qcow2', 'ciuki-boot-drive'),
    'usb': ('ciuki-usb-fmt', 'ciuki-usb-file', 'ciuki-usb'),
}
IOTYPES = ('write', 'flush')
SAFE_CACHE = ('writeback', 'writethrough')
SHORT_NAME = re.compile(r'[A-Z0-9_$~!#%&\-{}()@\'`^]{1,8}(\.[A-Z0-9_$~!#%&\-{}()@\'`^]{1,3})?')


def armed(case):
    """True when the case's fault is armed after a serial marker."""
    fault = case.get('fault')
    return bool(fault) and 'arm' in fault


def validate(case):
    """Normalize the declaration, or refuse it before QEMU starts."""
    fault = case.get('fault') or {}
    if fault.get('layer') != 'host-block-backend':
        raise Refusal('armed fault layer must be host-block-backend')
    unknown = set(fault) - {'layer', 'target', 'arm', 'iotype', 'errno', 'once', 'sector', 'file'}
    if unknown:
        raise Refusal('unknown armed fault fields: ' + ','.join(sorted(unknown)))
    target = fault.get('target', 'usb')
    if target not in NODES:
        raise Refusal('armed fault target must be boot or usb')
    arm = fault.get('arm')
    if not isinstance(arm, dict) or set(arm) - {'after', 'occurrence', 'required'}:
        raise Refusal('arm must be {"after": regex, "occurrence"?, "required"?}')
    after = arm.get('after')
    if not isinstance(after, str) or not after or len(after) > 512:
        raise Refusal('arm.after must be a regex of 1..512 characters')
    try:
        pattern = re.compile(after)
    except re.error as e:
        raise Refusal('arm.after is not a valid regex: ' + str(e)) from e
    occurrence = arm.get('occurrence', 1)
    if type(occurrence) is not int or not 1 <= occurrence <= 1000:
        raise Refusal('arm.occurrence must be an integer 1..1000')
    required = arm.get('required', True)
    if type(required) is not bool:
        raise Refusal('arm.required must be a boolean')
    iotype = fault.get('iotype', 'write')
    if iotype not in IOTYPES:
        raise Refusal('armed fault iotype must be write or flush')
    code = fault.get('errno')
    if type(code) is not int or not 1 <= code <= 4095:
        raise Refusal('armed fault errno must be an integer 1..4095')
    once = fault.get('once', False)
    if type(once) is not bool:
        raise Refusal('armed fault once must be a boolean')
    sector, name = fault.get('sector'), fault.get('file')
    if sector is not None and name is not None:
        raise Refusal('armed fault takes sector or file, not both')
    if iotype == 'flush' and (sector is not None or name is not None):
        raise Refusal('a flush fault has no sector')
    if iotype == 'write' and sector is None and name is None:
        raise Refusal('a write fault names its sector (a number, "marker" or a fixture file)')
    if sector == 'marker':
        if 'lba' not in pattern.groupindex:
            raise Refusal('sector "marker" needs a named group (?P<lba>...) in arm.after')
    elif sector is not None and (type(sector) is not int or sector < 0):
        raise Refusal('armed fault sector must be a non-negative integer or "marker"')
    if name is not None:
        if target != 'usb' or not isinstance(name, str) or not SHORT_NAME.fullmatch(name):
            raise Refusal('armed fault file is an 8.3 root name of the USB fixture')
    if case.get('disk_cache', 'writeback') not in SAFE_CACHE:
        raise Refusal('armed fault requires disk_cache writeback or writethrough')
    if case.get('crash_cut'):
        raise Refusal('armed fault and crash cut cannot share a drive')
    return {'target': target, 'pattern': pattern, 'after': after, 'occurrence': occurrence,
            'required': required, 'iotype': iotype, 'errno': code, 'once': once,
            'sector': sector, 'file': name}


def drive_graph(target, path, cache):
    """-drive arguments for a drive whose fault is armed later.

    usb: raw format node over the fixture's file node (raw: file offsets are
    guest LBAs). boot: raw over the qcow2 overlay, so the inserted filter sits
    above qcow2 and its sector filter sees guest LBAs (as run.py's read
    fault). Node names make both reachable by QMP.
    """
    fmt, lower, drive = NODES[target]
    if target == 'usb':
        return (f'id={drive},if=none,cache={cache},format=raw,node-name={fmt},'
                f'file.driver=file,file.node-name={lower},file.filename={path}')
    graph = ('json:{"driver":"raw","node-name":"%s","file":{"driver":"qcow2","node-name":"%s",'
             '"file":{"driver":"file","filename":"%s"}}}') % (fmt, lower, str(path).replace('"', ''))
    return 'file=' + graph.replace(',', ',,') + f',format=raw,if=ide,index=0,cache={cache},id={drive}'


def blkdebug_options(spec, sector):
    rule = {'event': 'none', 'iotype': spec['iotype'], 'errno': spec['errno'], 'once': spec['once']}
    if spec['iotype'] == 'write':
        if type(sector) is not int or sector < 0:
            raise EvidenceError('armed fault has no resolved sector')
        rule['sector'] = sector
    return {'driver': 'blkdebug', 'node-name': FAULT_NODE, 'image': NODES[spec['target']][1],
            'inject-error': [rule]}


def reopen_options(spec):
    """The complete option set of the format node (blockdev-reopen resets
    every unspecified option to its default; -drive set none of them)."""
    return {'options': [{'driver': 'raw', 'node-name': NODES[spec['target']][0], 'file': FAULT_NODE}]}


def fat_short_entry(name):
    base, _, ext = name.upper().partition('.')
    return base.ljust(8).encode('ascii') + ext.ljust(3).encode('ascii')


def fat_file_sector(read, name):
    """First data sector (image LBA) of an 8.3 root-directory file of a
    superfloppy FAT12/16/32 image (mkfs.fat fixture). read(offset, length).
    Microsoft FAT specification 1.03: BPB, root directory, FAT entries."""
    bpb = read(0, 512)
    if bpb[510:512] != b'\x55\xaa':
        raise Refusal('fixture boot sector lacks its signature')
    bytes_per_sector, spc = struct.unpack_from('<H', bpb, 11)[0], bpb[13]
    reserved, fats = struct.unpack_from('<H', bpb, 14)[0], bpb[16]
    root_entries = struct.unpack_from('<H', bpb, 17)[0]
    fat16_sectors = struct.unpack_from('<H', bpb, 22)[0]
    fat_sectors = fat16_sectors or struct.unpack_from('<I', bpb, 36)[0]
    if bytes_per_sector != 512 or not spc or spc & (spc - 1) or not reserved or not fats or not fat_sectors:
        raise Refusal('unsupported fixture FAT geometry')
    root_sectors = (root_entries * 32 + 511) // 512
    first_data = reserved + fats * fat_sectors + root_sectors
    entry = fat_short_entry(name)

    def scan(block):
        for i in range(0, len(block), 32):
            record = block[i:i + 32]
            if record[0] == 0:
                return None, True
            if record[0] != 0xe5 and record[11] != 0x0f and not record[11] & 0x18 and record[:11] == entry:
                first = struct.unpack_from('<H', record, 26)[0] | (struct.unpack_from('<H', record, 20)[0] << 16 if not fat16_sectors else 0)
                if first < 2:
                    raise Refusal('fixture file has no data cluster')
                return first, True
        return None, False

    if fat16_sectors:                      # FAT12/16: fixed root region
        first, _ = scan(read((reserved + fats * fat_sectors) * 512, root_sectors * 512))
    else:                                  # FAT32: root cluster chain
        cluster, seen, first = struct.unpack_from('<I', bpb, 44)[0], set(), None
        while 2 <= cluster < 0x0ffffff8 and first is None:
            if cluster in seen or len(seen) >= 256:
                raise Refusal('fixture root chain exceeds its bound')
            seen.add(cluster)
            first, ended = scan(read((first_data + (cluster - 2) * spc) * 512, spc * 512))
            if ended:
                break
            cluster = struct.unpack('<I', read(reserved * 512 + cluster * 4, 4))[0] & 0x0fffffff
    if first is None:
        raise Refusal('fixture file %s not found in the root directory' % name)
    return first_data + (first - 2) * spc


def image_reader(path):
    def read(offset, length):
        with open(path, 'rb') as stream:
            stream.seek(offset)
            data = stream.read(length)
        if len(data) != length:
            raise Refusal('truncated fixture image')
        return data
    return read


class FaultArm:
    """Watches serial lines; arms the declared fault once, by QMP."""

    def __init__(self, spec, sector=None):
        self.spec = spec
        self.sector = sector if sector is not None else spec['sector']
        self.seen = 0
        self.pending = None
        self.record = None

    def observe(self, line, elapsed):
        if self.record is not None or self.pending is not None:
            return
        text = line.rstrip('\r\n')
        match = self.spec['pattern'].search(text)
        if not match:
            return
        self.seen += 1
        if self.seen < self.spec['occurrence']:
            return
        sector = self.sector
        if sector == 'marker':
            try:
                sector = int(match.group('lba'), 0)
            except (TypeError, ValueError) as e:
                raise EvidenceError('fault marker has no numeric lba') from e
        self.pending = {'line': text, 'host_elapsed_seconds': round(elapsed, 3), 'sector': sector}

    def step(self, qmp):
        """Arm a pending marker. Returns True once armed."""
        if self.record is not None:
            return True
        if self.pending is None:
            return False
        add = blkdebug_options(self.spec, self.pending['sector'])
        reopen = reopen_options(self.spec)
        try:
            replies = [qmp.command('blockdev-add', add), qmp.command('blockdev-reopen', reopen)]
        except (OSError, RuntimeError) as e:
            raise EvidenceError('armed fault QMP insertion failed: ' + str(e)) from e
        self.record = {**self.pending, 'target': self.spec['target'], 'iotype': self.spec['iotype'],
                       'errno': self.spec['errno'], 'once': self.spec['once'],
                       'qmp': [{'execute': 'blockdev-add', 'arguments': add},
                               {'execute': 'blockdev-reopen', 'arguments': reopen}],
                       'replies': replies}
        self.pending = None
        return True

    def finish(self):
        if self.record is None and self.spec['required']:
            raise EvidenceError('armed fault marker never observed: ' + self.spec['after'])

    def evidence(self):
        return {'after': self.spec['after'], 'occurrence': self.spec['occurrence'],
                'observed_matches': self.seen, 'armed': self.record}
