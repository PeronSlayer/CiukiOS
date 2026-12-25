#!/usr/bin/env python3
"""f5-15C host inventory of the `installers` tier: exact C: deltas.

After a verified QEMU teardown the runner compares the canonical image's
system volume with the run's copy-on-write overlay (a read-only FUSE slice
through run.Host.export_readonly): every added, changed and removed file and
directory (sizes and SHA-256 of the overlay bytes), the registry delta of the
committed w32srv hive slots (the CRG1 text format of apps/w32srv/storage.c: on a
secured store `C:\\System\\Security\\Registry\\Machine\\SYSTEM.CRG.<0|1>`, `USER.CRG.<0|1>` and
each profile's `Settings\\Registry\\USER.CRG.<0|1>`; on an unsecured one `C:\\WINDOWS\\...`) and the targets of the
CiukiOS shell links (`CIUKLNK3`, apps/desktop/shell_link.h). This evidence is
independent of the guest: the guest observer's own inventory records are
compared with it, and the calibration writes it into the workload manifest.

FAT reading follows the Microsoft FAT specification (sections 3-7: BPB,
FAT12/16/32 determination by cluster count, directory entries, long-name
entries with their short-name checksum):
https://academy.cba.mit.edu/classes/networking_communications/SD/FAT.pdf
Read-only; never writes an image, never mounts anything.
"""
import hashlib
import re
import struct
import zlib

import native_paths

# Mirrors src/probes/win32_installers/title_controller.h title_path_class():
# files the system itself rewrites on any boot, never installer output.
# fx-instacc round 2 (lead decision 2): the secured store's machine hive slots
# (apps/w32srv/storage.c filename(); sec-k06) and the owned restart journals
# (apps/registry/restart_work.c) beside the legacy hive slots and CIUKIRST.LOG.
EXCLUDED = ('C:\\WINDOWS\\SYSTEM.CRG.', 'C:\\WINDOWS\\USER.CRG.', 'C:\\WINDOWS\\CIUKIRST.LOG',
            'C:\\SYSTEM\\LOGS\\', 'C:\\SYSTEM\\BOOTLOG', 'C:\\PAGEFILE.SYS',
            'C:\\SYSTEM\\SECURITY\\REGISTRY\\MACHINE\\SYSTEM.CRG.',
            'C:\\SYSTEM\\SECURITY\\REGISTRY\\MACHINE\\USER.CRG.', 'C:\\SYSTEM\\SECURITY\\RESTART\\')
# ... and below one profile folder (either layout): the personal hive slots
# and the personal restart journal. Mirrors title_controller.h title_profile_excluded().
PROFILE_ROOTS = ('C:\\WINDOWS\\PROFILES\\', 'C:\\CIUKIOS\\USERS\\')
PROFILE_EXCLUDED = ('\\SETTINGS\\REGISTRY\\USER.CRG.0', '\\SETTINGS\\REGISTRY\\USER.CRG.1', '\\SETTINGS\\RESTART\\')


def profile_excluded(upper):
    """An upper-cased path below a profile root: its personal hive slot or restart journal file."""
    for root in PROFILE_ROOTS:
        if upper.startswith(root):
            rest = upper[len(root):]
            cut = rest.find('\\')
            if cut <= 0:
                return False
            tail = rest[cut:]
            return any(tail == p if not p.endswith('\\') else (tail.startswith(p) and len(tail) > len(p))
                       for p in PROFILE_EXCLUDED)
    return False
TEMP = 'C:\\WINDOWS\\TEMP\\'
HIVES = (('SYSTEM', 0, 'HKLM'), ('USER', 1, 'HKU'))
# fx-instacc: the secured store's locations (hive_pairs; apps/w32srv/storage.c filename()).
MACHINE_HIVES = 'C:\\System\\Security\\Registry\\Machine'
PERSONAL_HIVE = re.compile(r'^(C:\\.+)\\SETTINGS\\REGISTRY\\USER\.CRG\.[01]$')
CRG_COMMITTED = 0x43524731
MAX_FILE = 512 * 1024 ** 2
FOREIGN_LINK = '<foreign>'


def path_class(path, layout=None):
    canonical = native_paths.dos_logical(layout, path) if layout else path
    spellings = [path]
    if layout and path[:3].upper() == 'C:\\':
        spellings = ['C:' + p.replace('/', '\\')
                     for p in layout.logical_spellings('/' + path[3:].replace('\\', '/'))]
    uppers = [p.upper() for p in spellings]
    if any(upper.startswith(p.upper()) for upper in uppers for p in EXCLUDED) or any(map(profile_excluded, uppers)):
        return 'excluded'
    if any(upper.startswith(TEMP) for upper in uppers):
        return 'temp'
    if canonical.upper().startswith('C:\\SYSTEM\\') or canonical.upper() == 'C:\\SYSTEM':
        return 'system'
    return 'ordinary'


def shell_relative(path):
    """Path below the common shell root or one Windows profile root.

    CSIDL_PROGRAMS is personal in a profile session; the common Start Menu
    alone misses links written by the original VISE installer (fx-acc2-q3).
    Match components, not an arbitrary embedded 'Start Menu' directory.
    """
    parts = path.replace('/', '\\').upper().split('\\')
    if len(parts) < 4 or parts[0] != 'C:' or any(p in ('', '.', '..') for p in parts):
        return ()
    if parts[1] == 'WINDOWS':
        if parts[2] == 'PROFILES':
            return parts[4:] if len(parts) >= 6 else ()
        return parts[2:]
    if parts[1:3] == ['CIUKIOS', 'SHARED']:
        return parts[3:]
    if parts[1:3] == ['CIUKIOS', 'USERS'] and len(parts) >= 6:
        return parts[4:]
    return ()


def is_link(path):
    parts = shell_relative(path)
    return bool(parts and parts[-1].endswith('.LNK') and
                (parts[0] in ('START MENU', 'DESKTOP') or parts[:2] == ['DOCUMENTS', 'DESKTOP']))


def is_menu_link(path):
    parts = shell_relative(path)
    return len(parts) >= 3 and parts[:2] == ['START MENU', 'PROGRAMS'] and parts[-1].endswith('.LNK')


class FatVolume:
    """A read-only FAT16/FAT32 volume in a seekable binary stream."""

    def __init__(self, stream, offset=0):
        self.stream, self.offset = stream, offset
        boot = self.read(0, 512)
        if boot[510:512] != b'\x55\xaa':
            raise ValueError('FAT boot sector signature missing')
        self.sector = struct.unpack_from('<H', boot, 11)[0]
        self.spc = boot[13]
        self.reserved = struct.unpack_from('<H', boot, 14)[0]
        self.fats = boot[16]
        root_entries = struct.unpack_from('<H', boot, 17)[0]
        total = struct.unpack_from('<H', boot, 19)[0] or struct.unpack_from('<I', boot, 32)[0]
        fat_size = struct.unpack_from('<H', boot, 22)[0] or struct.unpack_from('<I', boot, 36)[0]
        if self.sector not in (512, 1024, 2048, 4096) or not self.spc or self.spc & (self.spc - 1) or not self.fats:
            raise ValueError('invalid FAT geometry')
        self.root_sectors = (root_entries * 32 + self.sector - 1) // self.sector
        self.data = self.reserved + self.fats * fat_size + self.root_sectors
        self.clusters = (total - self.data) // self.spc
        if self.clusters < 4085:
            raise ValueError('FAT12 volumes are not inventoried')
        self.kind = 16 if self.clusters < 65525 else 32
        self.root_cluster = struct.unpack_from('<I', boot, 44)[0] if self.kind == 32 else 0
        self.cluster_bytes = self.sector * self.spc
        self.fat = self.read(self.reserved * self.sector, fat_size * self.sector)

    def read(self, at, length):
        self.stream.seek(self.offset + at)
        data = self.stream.read(length)
        if len(data) != length:
            raise ValueError('truncated FAT volume read')
        return data

    def next(self, cluster):
        if self.kind == 16:
            value = struct.unpack_from('<H', self.fat, cluster * 2)[0]
            return None if value >= 0xfff8 else value
        value = struct.unpack_from('<I', self.fat, cluster * 4)[0] & 0x0fffffff
        return None if value >= 0x0ffffff8 else value

    def chain(self, first):
        clusters, seen, cluster = [], set(), first
        while cluster is not None:
            if not 2 <= cluster < self.clusters + 2 or cluster in seen:
                raise ValueError('invalid or looping FAT chain')
            seen.add(cluster)
            clusters.append(cluster)
            cluster = self.next(cluster)
        return clusters

    def cluster_offset(self, cluster):
        return (self.data + (cluster - 2) * self.spc) * self.sector

    def directory_bytes(self, first):
        if first == 0 and self.kind == 16:
            return self.read((self.reserved + self.fats * (len(self.fat) // self.sector)) * self.sector,
                             self.root_sectors * self.sector)
        if first == 0:
            first = self.root_cluster
        return b''.join(self.read(self.cluster_offset(c), self.cluster_bytes) for c in self.chain(first))

    def entries(self, first):
        """(name, attr, first cluster, size, write stamp) of one directory."""
        data, long_parts, checksum = self.directory_bytes(first), {}, None
        for at in range(0, len(data), 32):
            e = data[at:at + 32]
            if e[0] == 0:
                break
            if e[0] == 0xe5:
                long_parts, checksum = {}, None
                continue
            attr = e[11]
            if attr == 0x0f:
                order = e[0] & 0x1f
                if e[0] & 0x40:
                    long_parts, checksum = {}, e[13]
                units = e[1:11] + e[14:26] + e[28:32]
                long_parts[order] = units
                continue
            short = e[0:11]
            total = 0
            for b in short:
                total = ((total >> 1) | ((total & 1) << 7)) + b & 0xff
            name = None
            if long_parts and checksum == total and set(long_parts) == set(range(1, len(long_parts) + 1)):
                raw = b''.join(long_parts[i] for i in sorted(long_parts))
                text = raw.decode('utf-16-le', errors='replace')
                name = text.split('\x00', 1)[0]
            long_parts, checksum = {}, None
            if attr & 0x08:
                continue
            if name is None:
                base, ext = short[:8].decode('cp437').rstrip(), short[8:].decode('cp437').rstrip()
                if base.startswith('\x05'):
                    base = '\xe5' + base[1:]
                if e[12] & 0x08:
                    base = base.lower()
                if e[12] & 0x10:
                    ext = ext.lower()
                name = base + ('.' + ext if ext else '')
            if name in ('.', '..'):
                continue
            first_cluster = struct.unpack_from('<H', e, 26)[0] | (struct.unpack_from('<H', e, 20)[0] << 16 if self.kind == 32 else 0)
            stamp = struct.unpack_from('<H', e, 24)[0] << 16 | struct.unpack_from('<H', e, 22)[0]
            yield name, attr, first_cluster, struct.unpack_from('<I', e, 28)[0], stamp

    def walk(self):
        """Every entry below the root: upper-case path -> record (C:\\ paths)."""
        result, pending, visited = {}, [('C:', 0)], set()
        while pending:
            prefix, cluster = pending.pop()
            for name, attr, first, size, stamp in self.entries(cluster):
                path = prefix + '\\' + name
                directory = bool(attr & 0x10)
                result[path.upper()] = {'path': path, 'directory': directory, 'size': 0 if directory else size,
                                        'first': first, 'stamp': stamp, 'attr': attr}
                if directory and first:
                    if first in visited:
                        raise ValueError('directory cycle at ' + path)
                    visited.add(first)
                    pending.append((path, first))
        return result

    def content(self, record):
        size = record['size']
        if size > MAX_FILE:
            raise ValueError('file exceeds the inventory bound: ' + record['path'])
        if not size:
            return b''
        out = bytearray()
        for cluster in self.chain(record['first']):
            out += self.read(self.cluster_offset(cluster), self.cluster_bytes)
            if len(out) >= size:
                break
        if len(out) < size:
            raise ValueError('FAT chain shorter than the file size: ' + record['path'])
        return bytes(out[:size])


def link_target(data):
    """Target of a CiukiOS shell link (v3, or v4 with the target's identity
    as IPersistFile::Save writes it for an existing target: header 72 bytes,
    sdk/win32/shell/link.c, apps/desktop/shell_link.h desk_link_decode), or
    None for another format. fx-hlacc3 round 2: v4 links (an installer's
    IShellLink shortcut) were reported as foreign."""
    header = 72 if data[:8] == b'CIUKLNK4' else 40 if data[:8] == b'CIUKLNK3' else 0
    if not header or len(data) < header or struct.unpack_from('<I', data, 8)[0] not in (1, 3, 7):
        return None
    lengths = struct.unpack_from('<5I', data, 16)
    at, fields = header, []
    for n in lengths:
        if n > len(data) - at:
            return None
        fields.append(data[at:at + n].decode('utf-8', errors='replace'))
        at += n
    return fields[1] if at == len(data) else None


def _decode(text):
    out, i = bytearray(), 0
    while i < len(text):
        if text[i] == '\\':
            if text[i + 1:i + 2] != 'x':
                raise ValueError('invalid registry escape')
            out.append(int(text[i + 2:i + 4], 16))
            i += 4
        else:
            out += text[i].encode('utf-8')
            i += 1
    return out.decode('utf-8')


def parse_hive(data, hive):
    """Committed CRG1 slot -> (sequence, {KEY: (path, {VALUE: (name, type, hex)})}).

    fx-w32fix round 2: the registry rewrites a slot in place, so the file may
    be longer than its record; the CRC-checked declared length is the record
    and later bytes are stale (apps/w32srv/storage.c valid())."""
    if len(data) < 40 or data[:4] != b'CRG1':
        return None
    version, number, low, high, length, text_crc, header_crc, committed, zero = struct.unpack_from('<IIIIIIIII', data, 4)
    if version != 1 or number != hive or committed != CRG_COMMITTED or zero or len(data) < 40 + length:
        return None
    text = data[40:40 + length]
    if zlib.crc32(data[:28]) != header_crc or zlib.crc32(text) != text_crc:
        return None
    keys, current = {}, None
    for line in text.decode('ascii').split('\n'):
        if not line:
            continue
        if line.startswith('['):
            path = _decode(line[1:-1])
            current = keys.setdefault(path.upper(), (path, {}))
        else:
            if current is None:
                raise ValueError('registry value before a key')
            name, rest = line.split('=', 1)
            vtype, hexdata = rest.split(':', 1)
            name = _decode(name)
            current[1][name.upper()] = (name, int(vtype, 16), hexdata)
    return (high << 32 | low), keys


def _committed(volume, files, paths, hive):
    """The committed slot with the highest sequence among `paths` (one hive's 0/1 pair)."""
    best = None
    for path in paths:
        record = files.get(path.upper())
        if not record or record['directory']:
            continue
        parsed = parse_hive(volume.content(record), hive)
        if parsed and (best is None or parsed[0] > best[0]):
            best = parsed
    return best


def hive_pairs(files, layout):
    """(hive number, slot paths) of every hive the w32srv/REGISTRY stores write.

    fx-instacc: since sec-k06 (abf4195a4) the store is secured (apps/w32srv/storage.c
    filename(), apps/registry/main.c): HKLM and HKU\\.DEFAULT in
    /System/Security/Registry/Machine/{SYSTEM,USER}.CRG.<slot>, each user's HKU\\<SID> in
    <profile>/Settings/Registry/USER.CRG.<slot> (a mounted user hive is written as kind 1).
    The legacy C:\\WINDOWS\\{SYSTEM,USER}.CRG.<slot> of an unsecured store are read only
    when the volume has no secured machine hive: on a secured volume they are the unowned
    v1 inputs the broker quarantines (apps/registry/restart_posix.c rj_posix_legacy), never
    the live registry. Reading only the legacy names made every registry_present probe
    fail and every registry_absent probe pass vacuously on the image (acc-installer-nsis3-authored
    00f1da66: the Uninstall key was committed in the machine hive, the probe saw no key)."""
    machine = [(hive, [native_paths.dos_physical(layout, '%s\\%s.CRG.%d' % (MACHINE_HIVES, stem, slot))
                       for slot in (0, 1)]) for stem, hive, _ in HIVES]
    pairs = [(hive, slots) for hive, slots in machine if any(s.upper() in files for s in slots)]
    if not pairs:
        pairs = [(hive, [native_paths.dos_physical(layout, 'C:\\WINDOWS\\%s.CRG.%d' % (stem, slot))
                         for slot in (0, 1)]) for stem, hive, _ in HIVES]
    personal = {}
    for key, record in files.items():
        match = PERSONAL_HIVE.match(key)
        if match and not record['directory']:
            personal.setdefault(match.group(1), []).append(record['path'])
    return pairs + [(1, sorted(personal[folder])) for folder in sorted(personal)]


def registry(volume, files):
    """Merged committed hives of a walked volume (per hive, the highest valid sequence wins)."""
    merged = {}
    layout = native_paths.from_fat(volume, files)
    for hive, paths in hive_pairs(files, layout):
        best = _committed(volume, files, paths, hive)
        if best:
            merged.update(best[1])
    return merged


def registry_delta(before, after):
    added, removed, changed = [], [], []
    for key, (path, values) in sorted(after.items()):
        if key not in before:
            added.append({'key': path, 'values': {v[0]: '%08x:%s' % (v[1], v[2]) for v in values.values()}})
            continue
        old = before[key][1]
        for name in sorted(set(values) | set(old)):
            a, b = old.get(name), values.get(name)
            if a != b:
                changed.append({'key': path, 'value': (b or a)[0], 'before': a and '%08x:%s' % (a[1], a[2]),
                                'after': b and '%08x:%s' % (b[1], b[2])})
    for key, (path, _) in sorted(before.items()):
        if key not in after:
            removed.append({'key': path})
    return {'added_keys': added, 'removed_keys': removed, 'changed_values': changed}


# ---- fx-accuninst: absence probes of the run's C: --------------------------
# An uninstall case proves that files, links, registry keys and a bundled
# title's directory are gone; the delta lists only what differs from the
# canonical image, so the probes read the overlay's own C: (and the unified
# DOS base inside it) while it is open. Results are bounded lists.
PROBE_LIST = 20
FAT_PARTITIONS = (0x01, 0x04, 0x06, 0x0b, 0x0c, 0x0e)


def nested_volume(volume, files, image):
    """The FAT volume of a contiguous image file on `volume` (the unified
    DOS base C:\\SYSTEM\\DOS\\UNIFIED.IMG: an MBR with one FAT16 partition
    at LBA 63, scripts/build_dos_image.py), or of a superfloppy image."""
    record = files.get(image.upper())
    if not record or record['directory']:
        raise ValueError('nested image absent: ' + image)
    chain = volume.chain(record['first'])
    if not chain or chain != list(range(chain[0], chain[0] + len(chain))):
        raise ValueError('nested image is not contiguous: ' + image)
    start = volume.cluster_offset(chain[0])
    head = volume.read(start, 512)
    offset = 0
    if head[510:512] == b'\x55\xaa' and head[0] not in (0xeb, 0xe9):
        for slot in range(4):
            entry = 0x1be + 16 * slot
            lba = struct.unpack_from('<I', head, entry + 8)[0]
            if head[entry + 4] in FAT_PARTITIONS and lba and lba * 512 < record['size']:
                offset = lba * 512
                break
    return FatVolume(volume.stream, volume.offset + start + offset)


def probe(volume, files, keys, spec):
    """Absence probes (acceptance disk spec), case-insensitive and anchored:
    `absent` matched against every C:\\... path, `registry_absent` against
    every committed hive key (HKLM\\..., HKU\\<user>\\...; `registry_present`
    is the same match, which must find at least one key), `text_absent`
    {path, pattern} at each line of a file's UTF-8 text, `nested_absent`
    {image, paths} inside a nested FAT image and `dos_c` {absent, present}
    paths on the desktop DOS Box's C:. `state` {files, menu_links} is not an
    absence probe: the named files and every Start-menu link of this volume,
    for a case that starts from its own image (fx-hlacc3)."""
    out = {}
    layout = native_paths.from_fat(volume, files)
    # fx-instexit: `profile_uid` (the initiating session account, as for the
    # spec's `files`) makes the path probes see what a program of that session
    # wrote through its session views: C:\WINDOWS\TEMP is that account's own
    # Temp (config/native-layout-folders.json). acc-installer-restart b934bd87
    # read C:\WINDOWS\TEMP\SHELLAUD.LOG at the machine's compatibility
    # Windows directory, found nothing and failed `copied` although the file
    # was in the user's Temp. An account without a committed profile is an
    # error of the probe, never a silent machine-view answer.
    profile = None
    if layout.layout and spec.get('profile_uid') is not None:
        profile = layout.profiles.get(spec['profile_uid'])
        if not profile:
            out['error'] = 'no committed profile for uid %d' % spec['profile_uid']
    if spec.get('absent'):
        out['absent'] = []
        logical = _logical_index(layout, files)
        for pattern in spec['absent']:
            expression = re.compile(pattern, re.I)
            hits = sorted(native_paths.dos_logical(layout, r['path']) for r in logical.values()
                          if any(expression.match('C:' + p.replace('/', '\\')) for p in
                                 layout.logical_spellings('/' + r['path'][3:].replace('\\', '/'), profile)))
            out['absent'].append({'pattern': pattern, 'count': len(hits), 'present': hits[:PROBE_LIST]})
    if spec.get('registry_absent'):
        out['registry_absent'] = []
        for pattern in spec['registry_absent']:
            expression = re.compile(pattern, re.I)
            hits = sorted(path for path, _ in keys.values() if expression.match(path))
            out['registry_absent'].append({'pattern': pattern, 'count': len(hits), 'present': hits[:PROBE_LIST]})
    if spec.get('registry_present'):
        out['registry_present'] = []
        for pattern in spec['registry_present']:
            expression = re.compile(pattern, re.I)
            hits = sorted(path for path, _ in keys.values() if expression.match(path))
            out['registry_present'].append({'pattern': pattern, 'count': len(hits), 'present': hits[:PROBE_LIST]})
    if spec.get('text_absent'):
        out['text_absent'] = []
        for row in spec['text_absent']:
            record = files.get(native_paths.dos_physical(layout, row['path'], profile).upper())
            text = volume.content(record).decode('utf-8', errors='replace') if record and not record['directory'] else None
            found = [m.group(0)[:120] for m in re.finditer(row['pattern'], text or '', re.I | re.M)]
            out['text_absent'].append({'path': row['path'], 'pattern': row['pattern'], 'exists': text is not None,
                                       'count': len(found), 'present': found[:PROBE_LIST]})
    nested = spec.get('nested_absent')
    if nested:
        result = {'image': nested['image'], 'paths': []}
        try:
            inner = nested_volume(volume, files, native_paths.dos_physical(layout, nested['image'])).walk()
            for path in nested['paths']:
                result['paths'].append({'path': path, 'present': path.upper() in inner})
        except ValueError as error:
            result['error'] = str(error)
        out['nested_absent'] = result
    dos_c = spec.get('dos_c')
    if dos_c:
        # fx-accuninst G1/G10: the desktop DOS Box's C: (the unified base and
        # the user's journal, replayed by dos_games.desktop_c as the kernel does).
        result = {'paths': []}
        try:
            import dos_games
            found = dos_games.desktop_c(volume.stream) if volume.offset == 0 else None
            if found is None:
                result['error'] = 'no desktop DOS Box C: journal for the base'
            else:
                disk, start, facts = found
                inner = FatVolume(disk, start).walk()
                result['journal'] = facts.get('journal')
                for want in ('absent', 'present'):
                    for path in dos_c.get(want, []):
                        result['paths'].append({'path': path, 'want': want, 'present': path.upper() in inner})
        except (ValueError, OSError, struct.error) as error:
            result['error'] = str(error)
        out['dos_c'] = result
    state = spec.get('state')
    if state:
        # fx-hlacc3 round 2: a case that starts from its own image (acc-hl-play:
        # Half-Life installed on the base) is judged on the disk it ran on, not
        # on what the run changed: the named files and every Start-menu link of
        # the final C: (the base image under the run's overlay).
        result = {'files': [], 'menu_links': []}
        for path in state.get('files', []):
            record = files.get(native_paths.dos_physical(layout, path).upper())
            row = {'path': path, 'present': bool(record) and not record['directory']}
            if row['present']:
                data = volume.content(record)
                row.update(size=record['size'], sha256=hashlib.sha256(data).hexdigest())
            result['files'].append(row)
        if state.get('menu_links'):
            for record in sorted(files.values(), key=lambda r: r['path'].upper()):
                path = native_paths.dos_logical(layout, record['path'])
                if not record['directory'] and is_menu_link(path):
                    result['menu_links'].append({'path': path, 'target': link_target(volume.content(record)) or FOREIGN_LINK})
        out['state'] = result
    return out


def _logical_index(layout, files):
    """Logical comparison keys, original physical records for byte reads."""
    result = {}
    for record in files.values():
        key = native_paths.dos_logical(layout, record['path']).upper()
        if key in result:
            # Layout 1 splits the logical System directory between its native
            # root and the loader-pinned physical /System. Their children
            # remain distinct records; the logical directory is one object.
            if (record['directory'] and result[key]['directory'] and
                    {record['path'].upper(), result[key]['path'].upper()} ==
                    {'C:\\SYSTEM', 'C:\\CIUKIOS\\SYSTEM'}):
                continue
            raise ValueError('colliding logical inventory path: ' + key)
        result[key] = record
    return result


def delta(base, after, probe_spec=None):
    """Exact file/registry delta in logical evidence paths, on either layout.
    With probe_spec, include after-volume absence probes as delta['probe']."""
    before_physical, after_physical = base.walk(), after.walk()
    before_layout = native_paths.from_fat(base, before_physical)
    after_layout = native_paths.from_fat(after, after_physical)
    before_files = _logical_index(before_layout, before_physical)
    after_files = _logical_index(after_layout, after_physical)
    out = {'added': [], 'changed': [], 'removed': [], 'excluded': 0, 'temp': [], 'system_writes': 0, 'links': [],
           'layout': after_layout.layout, 'path_views': after_layout.rows,
           'profiles': {str(uid): root for uid, root in after_layout.profiles.items()}}
    for key in sorted(after_files):
        record, old = after_files[key], before_files.get(key)
        if old and (record['directory'] or (old['size'], old['stamp'], old['first']) == (record['size'], record['stamp'], record['first'])):
            continue
        path = native_paths.dos_logical(after_layout, record['path'])
        kind = path_class(record['path'], after_layout)
        if kind == 'excluded':
            out['excluded'] += 1
            continue
        if kind == 'system':
            out['system_writes'] += 1
        row = {'path': path, 'kind': 'directory' if record['directory'] else 'file'}
        if not record['directory']:
            data = after.content(record)
            row.update(size=record['size'], sha256=hashlib.sha256(data).hexdigest())
            if is_link(path):
                # A link in another format (an installer's own MS-SHLLINK file) is
                # recorded with the same token the kernel observer publishes.
                out['links'].append({'path': path, 'target': link_target(data) or FOREIGN_LINK})  # '' too
            if old:
                before_data = base.content(old)
                if before_data == data:
                    continue  # rewritten with identical bytes: no content delta
                row['before'] = {'size': old['size'], 'sha256': hashlib.sha256(before_data).hexdigest()}
        if kind == 'temp':
            out['temp'].append(row)
        else:
            out['changed' if old else 'added'].append(row)
    for key in sorted(before_files):
        if key not in after_files:
            path = native_paths.dos_logical(before_layout, before_files[key]['path'])
            kind = path_class(before_files[key]['path'], before_layout)
            if kind == 'excluded':
                out['excluded'] += 1
                continue
            if kind == 'system':
                out['system_writes'] += 1
            out['removed'].append({'path': path,
                                   'kind': 'directory' if before_files[key]['directory'] else 'file'})
    after_keys = registry(after, after_physical)
    out['registry'] = registry_delta(registry(base, before_physical), after_keys)
    out['menu_links'] = sorted(link['path'] for link in out['links'] if is_menu_link(link['path']))
    if probe_spec:
        out['probe'] = probe(after, after_physical, after_keys, probe_spec)
    return out


def partition(image):
    """(offset, size) of the canonical image's first MBR partition (C:)."""
    with open(image, 'rb') as stream:
        mbr = stream.read(512)
    if mbr[510:512] != b'\x55\xaa':
        raise ValueError('canonical image lacks an MBR signature')
    start, sectors = struct.unpack_from('<II', mbr, 454)
    if not start or not sectors:
        raise ValueError('canonical image has no first partition')
    return start * 512, sectors * 512


def overlay_delta(host, image, overlay, directory, probe_spec=None, after=None):
    """Host evidence of one run: canonical C: versus the overlay's C:.
    fx-hlspace: `after` is the (byte offset, byte size) of the overlay's C: when the run grew it
    before booting (disk_resize.stage_grow); by default the overlay's C: is the image's."""
    offset, size = partition(image)
    view_offset, view_size = after or (offset, size)
    if view_offset != offset or view_size < size:
        raise ValueError('a grown C: keeps its start and does not shrink')
    with open(image, 'rb') as base_stream, host.export_readonly(overlay, directory, view_offset, view_size) as view:
        with open(view, 'rb') as after_stream:
            return delta(FatVolume(base_stream, offset), FatVolume(after_stream, 0), probe_spec)


# ---- manifest (tests/win32/workloads.json installed_files) --------------

def _fold(path):
    return str(path).replace('/', '\\').casefold()


def manifest_from_delta(observed, calibration):
    """Calibrated install manifest from an install-only run's host delta."""
    files = [{'name': r['path'], 'size': r['size'], 'sha256': r['sha256']} for r in observed['added'] if r['kind'] == 'file']
    return {'status': 'calibrated', 'entries': files,
            'directories': sorted(r['path'] for r in observed['added'] if r['kind'] == 'directory'),
            'changed': [{'name': r['path'], 'size': r['size'], 'sha256': r['sha256']} for r in observed['changed']],
            'removed': sorted(r['path'] for r in observed['removed']),
            'links': [link for link in observed['links']],
            'registry': observed['registry'],
            'calibration': calibration,
            'reason': 'calibrated by the QEMU installers tier; the lead accepts by setting status=verified'}


def residue_from_delta(observed):
    """What a full install+uninstall run leaves behind, exactly."""
    return {'files': [{'name': r['path'], 'size': r['size'], 'sha256': r['sha256']} for r in observed['added'] if r['kind'] == 'file'],
            'directories': sorted(r['path'] for r in observed['added'] if r['kind'] == 'directory'),
            'changed': [{'name': r['path'], 'size': r['size'], 'sha256': r['sha256']} for r in observed['changed']],
            'removed': sorted(r['path'] for r in observed['removed']),
            'registry': observed['registry']}


def _files(rows):
    return {_fold(r['name']): (r['size'], r.get('sha256')) for r in rows}


def compare_install(manifest, observed):
    """An install-only run's host delta against the verified manifest."""
    expected = {'files': _files(manifest['entries']), 'directories': {_fold(p) for p in manifest.get('directories', [])},
                'changed': _files(manifest.get('changed', [])), 'removed': {_fold(p) for p in manifest.get('removed', [])},
                'links': {_fold(l['path']): l['target'] for l in manifest.get('links', [])},
                'registry': manifest.get('registry')}
    actual = {'files': _files([{'name': r['path'], 'size': r['size'], 'sha256': r['sha256']} for r in observed['added'] if r['kind'] == 'file']),
              'directories': {_fold(r['path']) for r in observed['added'] if r['kind'] == 'directory'},
              'changed': _files([{'name': r['path'], 'size': r['size'], 'sha256': r['sha256']} for r in observed['changed']]),
              'removed': {_fold(r['path']) for r in observed['removed']},
              'links': {_fold(l['path']): l['target'] for l in observed['links']},
              'registry': observed['registry']}
    differences = sorted(k for k in expected if expected[k] is not None and expected[k] != actual[k])
    return {'match': not differences, 'differences': differences}


def compare_residue(residue, observed):
    expected = residue_from_delta({'added': [], 'changed': [], 'removed': [], 'registry': None}) if residue is None else residue
    actual = residue_from_delta(observed)
    keys = ('files', 'directories', 'changed', 'removed', 'registry')
    differences = []
    for key in keys:
        a, b = expected.get(key), actual.get(key)
        if key in ('files', 'changed'):
            a, b = _files(a or []), _files(b or [])
        elif key in ('directories', 'removed'):
            a, b = {_fold(p) for p in a or []}, {_fold(p) for p in b or []}
        if key == 'registry' and a is None:
            continue
        if a != b:
            differences.append(key)
    return {'match': not differences, 'differences': differences}


def compare_guest(manifest, inventory):
    """The guest observer's kernel-read inventory against the manifest: same
    files (case-insensitive paths, sizes, SHA-256) and the same link targets."""
    files = {_fold(r['path']): (r['size'], r['sha256']) for r in inventory if r['kind'] == 'file'}
    links = {_fold(r['path']): _fold(r['target']) for r in inventory if r['kind'] == 'link'}
    expected = _files(manifest['entries'])
    expected.update(_files(manifest.get('changed', [])))
    mismatched = sorted(k for k in expected if k not in files or files[k][0] != expected[k][0] or
                        (expected[k][1] and files[k][1] != expected[k][1]))
    unexpected = sorted(k for k in files if k not in expected)
    link_expected = {_fold(l['path']): _fold(l['target'] or '') for l in manifest.get('links', [])}
    return {'match': not mismatched and not unexpected and links == link_expected,
            'mismatched': mismatched, 'unexpected': unexpected, 'links_match': links == link_expected}
