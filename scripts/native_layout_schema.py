#!/usr/bin/env python3
"""L0 host-only wire oracle; never imported by a builder, loader or kernel.

Explicit little-endian offsets are specified in docs/design/native-layout-contract.md.
CRC detects damage; neither this codec nor its tests establish storage atomicity.
SPDX-License-Identifier: GPL-2.0-only
"""
from dataclasses import dataclass
import struct
import zlib


@dataclass(frozen=True)
class Field:
    name: str
    offset: int
    form: str


# A form is a struct integer code or an exact byte count. All unlisted bytes
# (including alignment holes) MUST be zero. No C structure layout is serialized.
COMMON = (Field('sequence', 16, 'Q'), Field('volume', 24, 'Q'),
          Field('transaction', 32, 'Q'), Field('generation', 40, 'Q'))
SPECS = {
    'selector': (b'CLAY', 512, (
        ('layout', 64, 'I'), ('recovery_floor', 68, 'I'), ('state', 72, 'I'),
        ('direction', 76, 'I'), ('journal_sequence', 80, 'Q'), ('previous_generation', 88, 'Q'),
        ('bundle_sha256', 96, '32s'), ('plan_sha256', 128, '32s'),
        ('bridge_sha256', 160, '32s'), ('recovery_sha256', 192, '32s'),
        ('kernel_path', 224, '64s'), ('recovery_path', 288, '64s'))),
    'checkpoint': (b'CJCP', 512, (
        ('from_layout', 64, 'I'), ('to_layout', 68, 'I'), ('state', 72, 'I'),
        ('direction', 76, 'I'), ('pending_sequence', 80, 'Q'), ('settled_sequence', 88, 'Q'),
        ('inverse_count', 96, 'I'), ('intent_count', 100, 'I'),
        ('plan_sha256', 104, '32s'), ('log_sha256', 136, '32s'), ('bundle_sha256', 168, '32s'))),
    'intent': (b'CINT', 65536, (
        ('operation', 64, 'I'), ('inverse_operation', 68, 'I'), ('status', 72, 'I'),
        ('patch_count', 76, 'I'), ('owner_key', 80, 'Q'), ('locator', 88, 'Q'),
        ('first_cluster', 96, 'I'), ('file_size', 100, 'I'),
        ('source_parent', 104, 'I'), ('target_parent', 108, 'I'),
        ('reservation', 112, 'Q'), ('inverse_sequence', 120, 'Q'),
        ('source_path', 128, '160s'), ('target_path', 288, '160s'),
        ('object_sha256', 448, '32s'), ('patches_sha256', 480, '32s'),
        ('patches', 512, '62720s'))),
    'alias': (b'CALI', 512, (
        ('source_path', 64, '160s'), ('target_path', 224, '160s'),
        ('uid', 384, 'I'), ('folder_id', 388, 'I'), ('owner_key', 392, 'Q'),
        ('owner_generation', 400, 'Q'), ('source_volume', 408, 'Q'),
        ('target_volume', 416, 'Q'), ('scope', 424, 'I'), ('alias_flags', 428, 'I'))),
    'allocation': (b'CAFR', 512, (
        ('uid', 64, 'I'), ('state', 68, 'I'), ('owner_key', 72, 'Q'),
        ('owner_generation', 80, 'Q'), ('account_generation', 88, 'Q'),
        ('sid', 96, '12s'), ('login_at_allocation', 108, '32s'),
        ('folder_name', 140, '41s'), ('short_name', 181, '11s'),
        ('root_path', 192, '64s'), ('old_root_path', 256, '64s'),
        ('account_sha256', 320, '32s'))),
    'table': (b'CTBL', 512, (
        ('record_magic', 64, '4s'), ('count', 68, 'I'), ('record_bytes', 72, 'I'),
        ('data_bytes', 80, 'Q'), ('data_sha256', 88, '32s'))),
    'policy': (b'CPOL', 512, (
        ('path', 64, '160s'), ('kind', 224, 'I'), ('scope', 228, 'I'),
        ('uid', 232, 'I'), ('owner_key', 240, 'Q'), ('owner_generation', 248, 'Q'),
        ('object_sha256', 256, '32s'))),
    'projection': (b'CPRJ', 512, (
        ('uid', 64, 'I'), ('folder_id', 68, 'I'), ('scope', 72, 'I'),
        ('path', 80, '160s'))),
}
TABLE_NAMES = ('accounts', 'owners', 'aliases', 'allocations', 'policy', 'projections')
SPECS['bundle'] = (b'CBND', 4096, tuple(
    (name + suffix, 64 + i * 104 + offset, form)
    for i, name in enumerate(TABLE_NAMES)
    for suffix, offset, form in (('_path', 0, '64s'), ('_sha256', 64, '32s'), ('_bytes', 96, 'Q'))))


def fields(kind):
    return COMMON + tuple(Field(*f) for f in SPECS[kind][2])


def padded(text, length):
    """NUL terminated UTF-8, zero tail. Canonical paths are validated by lanes L1/L3."""
    raw = text.encode('utf-8')
    if b'\0' in raw or len(raw) >= length:
        raise ValueError('string exceeds wire field or contains NUL')
    return raw.ljust(length, b'\0')


def _validate(kind, values):
    if any(not values[k] for k in ('sequence', 'volume', 'generation')):
        raise ValueError('zero sequence, volume or generation')
    if kind in ('selector', 'checkpoint'):
        if values['state'] not in range(1, 11) or values['direction'] not in (0, 1, 2):
            raise ValueError('unknown migration state/direction')
    if kind == 'selector':
        if values['layout'] not in (0, 1) or values['recovery_floor'] != 1:
            raise ValueError('unsupported layout/recovery floor')
    if kind == 'checkpoint' and (values['from_layout'], values['to_layout']) != (0, 1):
        raise ValueError('unsupported layout pair')
    if kind == 'alias' and (values['scope'] not in (1, 2, 3) or values['alias_flags'] & ~3):
        raise ValueError('unknown alias scope/flags')
    if kind == 'allocation' and values['state'] not in (1, 2, 3):
        raise ValueError('unknown allocation state')
    if kind == 'policy':
        if values['kind'] > 14 or values['scope'] not in (1, 2):
            raise ValueError('unknown policy kind/scope')
        if values['scope'] == 1 and (values['uid'] or values['owner_key'] or values['owner_generation'] or any(values['object_sha256'])):
            raise ValueError('prefix rule has object credentials')
        if values['scope'] == 2 and (values['kind'] not in (7, 8) or not values['owner_key'] or not values['owner_generation'] or not any(values['object_sha256'])):
            raise ValueError('invalid shared/creator exception identity')
        if values['scope'] == 2 and values['kind'] == 7 and values['uid']:
            raise ValueError('shared exception has a creator uid')
    if kind == 'projection' and values['scope'] not in (1, 2):
        raise ValueError('unknown projection scope')
    if kind == 'table':
        if values['record_magic'] not in (b'CALI', b'CAFR', b'CPOL', b'CPRJ'):
            raise ValueError('unknown table element')
        if values['record_bytes'] != 512 or values['data_bytes'] != values['count'] * 512:
            raise ValueError('inconsistent table length')
    if kind == 'intent':
        import hashlib
        count = values['patch_count']
        if count not in range(1, 57) or values['operation'] not in (1, 2, 3) or values['inverse_operation'] != values['operation']:
            raise ValueError('unknown intent operation or count')
        if values['status'] != 1:
            raise ValueError('intents are immutable PREPARED records')
        used = values['patches'][:count * 1120]
        if any(values['patches'][count * 1120:]) or hashlib.sha256(used).digest() != values['patches_sha256']:
            raise ValueError('bad patch payload')
        seen = set()
        for at in range(0, len(used), 1120):
            patch = used[at:at + 1120]
            lba, role, length = struct.unpack_from('<QII', patch)
            if not lba or lba in seen or role not in (1, 2, 3, 4) or length != 512 or any(patch[80:96]):
                raise ValueError('bad/duplicate sector patch')
            seen.add(lba)
            mask, before, after = patch[16:80], patch[96:608], patch[608:1120]
            if not any(mask):
                raise ValueError('empty patch mask')
            for i in range(512):
                if not (mask[i // 8] & (1 << (i % 8))) and before[i] != after[i]:
                    raise ValueError('patch changes an unreserved byte')
    for key, value in values.items():
        if key.endswith('_path') or key in ('path', 'folder_name', 'login_at_allocation'):
            if b'\0' not in value or any(value[value.index(0):]):
                raise ValueError('unterminated/nonzero string tail')
            try:
                value[:value.index(0)].decode('utf-8')
            except UnicodeDecodeError as exc:
                raise ValueError('invalid UTF-8 string') from exc


def encode(kind, values):
    magic, size, _ = SPECS[kind]
    expected = {f.name for f in fields(kind)}
    if set(values) != expected:
        raise ValueError('missing/unknown record fields')
    _validate(kind, values)
    out = bytearray(size)
    struct.pack_into('<4sHHII', out, 0, magic, 1, 64, size, 0)
    struct.pack_into('<I', out, 52, max(f.offset + struct.calcsize('<' + f.form) for f in fields(kind)) - 64)
    for f in fields(kind):
        if f.form.endswith('s') and (not isinstance(values[f.name], bytes) or len(values[f.name]) != struct.calcsize(f.form)):
            raise ValueError('wrong byte field length')
        try:
            struct.pack_into('<' + f.form, out, f.offset, values[f.name])
        except (struct.error, TypeError) as exc:
            raise ValueError('wire integer out of range/type') from exc
    struct.pack_into('<I', out, 48, zlib.crc32(out))
    return bytes(out)


def decode(kind, data):
    magic, size, _ = SPECS[kind]
    if len(data) != size:
        raise ValueError('torn/trailing record')
    if struct.unpack_from('<4sHHII', data) != (magic, 1, 64, size, 0):
        raise ValueError('magic/version/length/flags mismatch')
    checked = bytearray(data)
    crc = struct.unpack_from('<I', checked, 48)[0]
    struct.pack_into('<I', checked, 48, 0)
    if zlib.crc32(checked) != crc:
        raise ValueError('record checksum mismatch')
    values = {f.name: struct.unpack_from('<' + f.form, data, f.offset)[0] for f in fields(kind)}
    if encode(kind, values) != data:
        raise ValueError('reserved bytes/payload length mismatch')
    return values


def select(slots, volume):
    """Choose the newest structurally valid selector, never synthesize OLD.

    L2 must additionally validate the bundle, kernel digests and recovery floor.
    Equal sequences with different records are corruption. No sequence wrap.
    """
    valid = []
    for slot in slots:
        try:
            values = decode('selector', slot)
        except ValueError:
            continue
        if values['volume'] != volume:
            raise ValueError('foreign selector volume')
        valid.append((values['sequence'], slot, values))
    if not valid:
        raise ValueError('controlled read-only recovery: no valid selector')
    if len(valid) == 2 and valid[0][0] == valid[1][0] and valid[0][1] != valid[1][1]:
        raise ValueError('contradictory selector sequence')
    return max(valid, key=lambda row: row[0])[2]
