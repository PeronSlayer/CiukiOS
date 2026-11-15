#!/usr/bin/env python3
"""Strict read-only nlplan-1 admission and cup=3 wire support.

This module validates a planner's measured snapshot; it is not a disk scanner
or permission to mutate it. No production staging path calls this yet.
SPDX-License-Identifier: GPL-2.0-only
"""
import argparse
import hashlib
import json
from pathlib import Path
import re
import sys

ROOT = Path(__file__).resolve().parents[1]
U64 = (1 << 64) - 1
TOP = set('schema volume machine_sid installed_identity bridge_sha256 recovery_sha256 from_layout to_layout '
          'account_generation owner_generation allocations operations aliases projections space blockers'.split())
SPACE = set('cluster_bytes available_clusters metadata_clusters destination_growth_clusters journal_clusters '
            'inverse_clusters package_rollback_clusters rewrite_backup_clusters reserve_clusters peak_required_clusters'.split())
ALLOCATION = set('uid state owner_key owner_generation account_generation sid login_at_allocation folder_name '
                 'short_name root_path old_root_path account_sha256'.split())
OPERATION = set('ordinal operation source_folder_id target_folder_id uid owner_key locator source_volume target_volume '
                'source_path target_path source_sfn target_sfn attributes timestamps first_cluster file_size content_sha256 '
                'inverse_ordinal patch_sector_count reservation_bytes dependencies'.split())
ALIAS = set('source_path target_path uid folder_id owner_key owner_generation source_volume target_volume scope alias_flags'.split())
PROJECTION = set('uid folder_id scope path'.split())
KEYS = ('cup', 'version', 'created', 'base_image_sha256', 'base_identity', 'target_identity', 'capability',
        'layout_schema', 'layout_from', 'layout_to', 'recovery_floor', 'bridge_sha256', 'recovery_sha256',
        'system_volume', 'account_generation', 'owner_generation', 'plan_sha256', 'operation')
FIXED = dict(cup='3', capability='layout-migration=nlm1', layout_schema='1', layout_from='0', layout_to='1',
             recovery_floor='1', operation='profile-layout-v1')


def fields(value, keys):
    if not isinstance(value, dict) or set(value) != keys:
        raise ValueError('missing/unknown fields: ' + ','.join(sorted(set(value) ^ keys)) if isinstance(value, dict)
                         else 'expected object')


def integer(value, minimum=0, maximum=U64):
    if type(value) is not int or not minimum <= value <= maximum:
        raise ValueError('integer outside wire bounds')
    return value


def hextext(value, count, nonzero=False):
    if not isinstance(value, str) or not re.fullmatch('[0-9a-f]{'+str(count)+'}', value) or (nonzero and not int(value, 16)):
        raise ValueError('invalid lowercase hexadecimal identity')
    return value


def path(value, empty=False):
    if empty and value == '':
        return value
    if not isinstance(value, str) or not value.startswith('/') or len(value.encode('utf-8')) >= 160:
        raise ValueError('invalid/overlong canonical path')
    if value == '/':
        return value
    for component in value[1:].split('/'):
        if (not component or component in ('.', '..') or component[-1] in ' .' or
                any(ord(c) < 32 or c in '\\:*?"<>|' for c in component)):
            raise ValueError('invalid canonical component')
    return value


def allocation_sfn(value):
    raw = bytes.fromhex(hextext(value, 22))
    allowed = b"ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789$%'-_@~`!()^#&"
    if raw[0] == 32:
        raise ValueError('empty allocated SFN')
    for component in (raw[:8], raw[8:]):
        if any(c not in allowed for c in component.rstrip(b' ')):
            raise ValueError('invalid allocated SFN or interior padding')
    base = raw[:8].rstrip(b' ').decode('ascii')
    if re.fullmatch('CON|PRN|AUX|NUL|CONIN\\$|CONOUT\\$|COM[1-9]|LPT[1-9]', base):
        raise ValueError('reserved allocated SFN')
    return raw


def add(*values):
    result = 0
    for value in values:
        result += integer(value)
        integer(result)
    return result


def clusters(size, cluster):
    integer(size)
    return size // cluster + bool(size % cluster)


def journal_clusters(operations, cluster):
    # Separate allocation rounding for SELECT.0/.1, CHECK.0/.1, INTENT.0/.1,
    # LOG0/LOG1. Append-only logs reserve both forward AND current-data inverse.
    integer(operations, maximum=2048)
    return add(4 * clusters(512, cluster), 2 * clusters(65536, cluster),
               2 * clusters(2 * operations * 65536, cluster))


def space_report(*, cluster_bytes, available_clusters, metadata_sizes, destination_growth_clusters,
                 operations, inverse_clusters, package_rollback_sizes, rewrite_backup_sizes, reserve_clusters):
    cluster = integer(cluster_bytes, 512, 32768)
    if cluster & (cluster - 1):
        raise ValueError('unsupported FAT cluster geometry')
    def rounded(sizes):
        total = 0
        for size in sizes:
            total = add(total, clusters(integer(size), cluster))
        return total
    result = dict(cluster_bytes=cluster, available_clusters=integer(available_clusters),
                  metadata_clusters=rounded(metadata_sizes), destination_growth_clusters=integer(destination_growth_clusters),
                  journal_clusters=journal_clusters(operations, cluster), inverse_clusters=integer(inverse_clusters),
                  package_rollback_clusters=rounded(package_rollback_sizes), rewrite_backup_clusters=rounded(rewrite_backup_sizes),
                  reserve_clusters=integer(reserve_clusters))
    result['peak_required_clusters'] = add(*(v for k, v in result.items() if k not in ('cluster_bytes', 'available_clusters')))
    return result


def _duplicates(pairs):
    result = {}
    for key, value in pairs:
        if key in result:
            raise ValueError('duplicate JSON key: '+key)
        result[key] = value
    return result


def canonical(plan):
    validate(plan)
    return (json.dumps(plan, sort_keys=True, separators=(',', ':'), ensure_ascii=True, allow_nan=False)+'\n').encode('ascii')


def read_plan(data):
    plan = json.loads(data, object_pairs_hook=_duplicates,
                      parse_constant=lambda _: (_ for _ in ()).throw(ValueError('noninteger JSON value')))
    if canonical(plan) != data:
        raise ValueError('plan is not canonical nlplan-1 bytes')
    return plan


def validate(plan):
    fields(plan, TOP)
    if plan['schema'] != 'nlplan-1' or type(plan['from_layout']) is not int or type(plan['to_layout']) is not int or (plan['from_layout'], plan['to_layout']) != (0, 1):
        raise ValueError('unsupported layout plan')
    hextext(plan['volume'], 16, True)
    for key in ('installed_identity', 'bridge_sha256', 'recovery_sha256'):
        hextext(plan[key], 64, True)
    if not isinstance(plan['machine_sid'], list) or len(plan['machine_sid']) != 3 or not any(plan['machine_sid']):
        raise ValueError('invalid machine SID')
    for word in plan['machine_sid']:
        integer(word, maximum=(1 << 32)-1)
    for key in ('account_generation', 'owner_generation'):
        integer(plan[key], 1)
    for key in ('allocations', 'operations', 'aliases', 'projections', 'blockers'):
        if not isinstance(plan[key], list):
            raise ValueError('expected record list: '+key)
    folder_rows = json.loads((ROOT / 'config/native-layout-folders.json').read_text())['folders']
    folders = {row['id']: row for row in folder_rows}
    allocations, roots, shorts, keys = {}, set(), set(), set()
    previous = 0
    for row in plan['allocations']:
        fields(row, ALLOCATION)
        uid = integer(row['uid'], 1, (1 << 32)-2)
        if uid <= previous or (uid not in (500, 501) and uid < 1000):
            raise ValueError('allocations must be uid sorted')
        previous = uid
        integer(row['state'], 1, 3)
        integer(row['owner_key'], 1)
        integer(row['account_generation'], 1); integer(row['owner_generation'], 1)
        if row['account_generation'] != plan['account_generation'] or row['owner_generation'] > plan['owner_generation']:
            raise ValueError('allocation generation mismatch')
        if row['sid'] != b''.join(x.to_bytes(4, 'little') for x in plan['machine_sid']).hex():
            raise ValueError('allocation SID mismatch')
        short = allocation_sfn(row['short_name'])
        hextext(row['account_sha256'], 64, True)
        login, name = row['login_at_allocation'], row['folder_name']
        if not isinstance(login, str) or not re.fullmatch('[A-Za-z0-9_-]{1,31}', login):
            raise ValueError('invalid original login')
        if name not in (login, f'{login}-{uid:08x}') or re.fullmatch('(CON|PRN|AUX|NUL|COM[1-9]|LPT[1-9])', name, re.I):
            raise ValueError('invalid allocated component')
        if row['root_path'] != '/CiukiOS/Users/'+name or len(row['root_path'].encode()) >= 64:
            raise ValueError('invalid allocated root')
        path(row['old_root_path'], empty=True)
        if row['old_root_path'] and (len(row['old_root_path'].encode()) >= 64 or
                not re.fullmatch('/Windows/Profiles/(?:u[0-9a-f]{8}|[0-9]+)', row['old_root_path'])):
            raise ValueError('invalid retained legacy root')
        try:
            spelling = short[:8].decode('ascii').rstrip() + ('.'+short[8:].decode('ascii').rstrip() if short[8:].strip() else '')
        except UnicodeDecodeError as error:
            raise ValueError('invalid allocated SFN') from error
        folded = name.casefold()
        if (folded in roots or spelling.casefold() in roots or folded in shorts or short in shorts or
                row['owner_key'] in keys):
            raise ValueError('allocated LFN/SFN/key collision')
        roots.add(folded); shorts.update((short, spelling.casefold())); keys.add(row['owner_key']); allocations[uid] = row
    def folder_path(folder_id, uid):
        folder = folders.get(integer(folder_id, 1, 89))
        if folder is None:
            raise ValueError('unknown folder ID')
        location = folder['path']
        if location == 'P' or location.startswith('P/'):
            if uid not in allocations or allocations[uid]['state'] != 1:
                raise ValueError('missing active allocation')
            return allocations[uid]['root_path']+location[1:]
        if uid:
            raise ValueError('machine folder supplied with personal uid')
        if location == 'S' or location.startswith('S/'):
            location = '/CiukiOS/Shared'+location[1:]
        if location == 'Y' or location.startswith('Y/'):
            location = '/CiukiOS/System'+location[1:]
        return location
    destinations = set()
    for ordinal, row in enumerate(plan['operations'], 1):
        fields(row, OPERATION)
        integer(row['ordinal'], 1, 2048); integer(row['inverse_ordinal'], 1, 2048)
        if row['ordinal'] != ordinal or row['inverse_ordinal'] != ordinal or ordinal > 2048:
            raise ValueError('invalid operation ordering/log capacity')
        integer(row['operation'], 1, 3)
        uid = integer(row['uid'], maximum=(1 << 32)-2)
        integer(row['source_folder_id'], 1, 89)
        expected = folder_path(row['target_folder_id'], uid)
        for key in ('source_path', 'target_path'):
            path(row[key])
        if row['target_path'] != expected:
            raise ValueError('untyped destination: '+row['target_path'])
        if uid and (row['owner_key'] != allocations[uid]['owner_key']):
            raise ValueError('operation OWNER mismatch')
        for key in ('owner_key', 'locator'):
            integer(row[key], 1)
        if row['source_volume'] != plan['volume'] or row['target_volume'] != plan['volume']:
            raise ValueError('cross-volume relocation requires a separate authenticated decision')
        for key in ('source_sfn', 'target_sfn'):
            hextext(row[key], 22)
        hextext(row['content_sha256'], 64)
        integer(row['attributes'], maximum=255)
        integer(row['file_size'], maximum=(1 << 32)-1)
        integer(row['first_cluster'], maximum=0x0fffffef)
        if row['first_cluster'] < 2 and (row['first_cluster'] or row['file_size'] or row['attributes'] & 16):
            raise ValueError('invalid empty-file/directory first cluster')
        integer(row['patch_sector_count'], 1, 56)
        integer(row['reservation_bytes'])
        if not isinstance(row['timestamps'], list) or len(row['timestamps']) != 5:
            raise ValueError('expected five raw FAT date/time words')
        for word in row['timestamps']:
            integer(word, maximum=65535)
        deps = row['dependencies']
        if not isinstance(deps, list) or deps != sorted(set(deps)):
            raise ValueError('noncanonical dependency list')
        for dep in deps:
            integer(dep, 1, ordinal-1)
        folded = row['target_path'].casefold()
        if folded in destinations:
            raise ValueError('destination collision')
        destinations.add(folded)
    for row in plan['aliases']:
        fields(row, ALIAS)
        integer(row['uid'], maximum=(1 << 32)-2); integer(row['owner_key']); integer(row['owner_generation'])
        integer(row['alias_flags'], maximum=3)
        path(row['source_path']); path(row['target_path'], empty=bool(row['alias_flags'] & 1))
        integer(row['scope'], 1, 3); integer(row['alias_flags'], maximum=3)
        integer(row['folder_id'], 1, 89)
        if row['source_volume'] != plan['volume'] or row['target_volume'] != plan['volume']:
            raise ValueError('foreign alias volume')
        if row['scope'] == 2:
            a = allocations.get(row['uid'])
            if not a or row['owner_key'] != a['owner_key'] or row['owner_generation'] != a['owner_generation']:
                raise ValueError('alias OWNER mismatch')
        elif any(row[k] != 0 for k in ('uid', 'owner_key', 'owner_generation')):
            raise ValueError('unexpected alias OWNER')
        if row['scope'] == 3 and not row['alias_flags'] & 1 and not (row['target_path'] == '/{profile}' or row['target_path'].startswith('/{profile}/')):
            raise ValueError('invalid session alias template')
    order = lambda row: (row['source_path'].casefold(), row['scope'], row['uid'], row['owner_key'])
    alias_keys = [order(row) for row in plan['aliases']]
    if alias_keys != sorted(set(alias_keys)):
        raise ValueError('aliases must have unique sorted keys')
    projection_keys = set()
    for row in plan['projections']:
        fields(row, PROJECTION); path(row['path']); integer(row['scope'], 1, 2)
        integer(row['uid'], maximum=(1 << 32)-2)
        identity = (row['uid'], row['folder_id'], row['scope'])
        folder_path(row['folder_id'], row['uid'])
        if (row['scope'] == 2 and row['uid']) or identity in projection_keys:
            raise ValueError('duplicate/mismatched projection')
        projection_keys.add(identity)
    fields(plan['space'], SPACE)
    space = plan['space']; cluster = integer(space['cluster_bytes'], 512, 32768)
    if cluster & (cluster-1):
        raise ValueError('invalid cluster geometry')
    for value in space.values():
        integer(value)
    if space['journal_clusters'] != journal_clusters(len(plan['operations']), cluster):
        raise ValueError('journal reservation does not cover forward/inverse logs')
    peak = add(*(space[k] for k in SPACE if k not in ('cluster_bytes', 'available_clusters', 'peak_required_clusters')))
    if space['peak_required_clusters'] != peak:
        raise ValueError('incorrect peak space')
    for blocker in plan['blockers']:
        fields(blocker, {'code', 'path', 'uid', 'owner_key', 'resolution'})
        path(blocker['path']); integer(blocker['uid'], maximum=(1 << 32)-1); integer(blocker['owner_key'])
        if not all(isinstance(blocker[k], str) and blocker[k] for k in ('code', 'resolution')):
            raise ValueError('incomplete blocker')
    return plan


def stageable(plan):
    validate(plan)
    if plan['blockers']:
        raise ValueError('unresolved migration blockers')
    if plan['space']['peak_required_clusters'] > plan['space']['available_clusters']:
        raise ValueError('insufficient peak space')


def parse_migration(data):
    if not isinstance(data, bytes) or not data.endswith(b'\n') or len(data) > 262144:
        raise ValueError('invalid migration manifest extent')
    text = data.decode('ascii')
    lines = text.splitlines()
    if len(lines) != len(KEYS) or '\r' in text or '\x00' in text or any(ord(c) < 32 and c != '\n' for c in text):
        raise ValueError('invalid migration manifest framing')
    values = {}
    for key, line in zip(KEYS, lines):
        if not line.startswith(key+'='):
            raise ValueError('missing/duplicate/out-of-order migration key: '+key)
        values[key] = line[len(key)+1:]
        if not values[key] or any(ord(c) > 126 for c in values[key]):
            raise ValueError('empty/non-ASCII migration field')
    if any(values[key] != value for key, value in FIXED.items()):
        raise ValueError('unsupported layout migration capability')
    if len(values['version']) >= 48 or not re.fullmatch('[!-~]+', values['version']):
        raise ValueError('invalid version')
    import datetime
    try:
        datetime.datetime.strptime(values['created'], '%Y-%m-%dT%H:%M:%SZ')
    except ValueError as error:
        raise ValueError('invalid UTC signing time') from error
    if len(values['created']) != 20:
        raise ValueError('noncanonical UTC signing time')
    for key in ('base_identity', 'target_identity', 'bridge_sha256', 'recovery_sha256', 'plan_sha256'):
        hextext(values[key], 64, True)
    if values['base_identity'] != values['target_identity']:
        raise ValueError('migration is not based on the confirmed bridge')
    if values['base_image_sha256'] != 'unknown':
        hextext(values['base_image_sha256'], 64)
    hextext(values['system_volume'], 16, True)
    for key in ('account_generation', 'owner_generation'):
        if not re.fullmatch('[1-9][0-9]{0,19}', values[key]):
            raise ValueError('noncanonical generation')
        integer(int(values[key]), 1)
    return values


def migration_manifest(plan_bytes, *, version, created, base_image='unknown'):
    plan = read_plan(plan_bytes); stageable(plan)
    values = dict(FIXED, version=version, created=created, base_image_sha256=base_image,
                  base_identity=plan['installed_identity'], target_identity=plan['installed_identity'],
                  bridge_sha256=plan['bridge_sha256'], recovery_sha256=plan['recovery_sha256'],
                  system_volume=plan['volume'], account_generation=str(plan['account_generation']),
                  owner_generation=str(plan['owner_generation']), plan_sha256=hashlib.sha256(plan_bytes).hexdigest())
    result = ''.join(f'{key}={values[key]}\n' for key in KEYS).encode('ascii')
    parse_migration(result)
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('plan', type=Path)
    args = parser.parse_args()
    try:
        data = args.plan.read_bytes(); plan = read_plan(data)
        print('plan_sha256='+hashlib.sha256(data).hexdigest())
        stageable(plan)
    except (ValueError, OSError) as error:
        print('native layout plan: '+str(error), file=sys.stderr)
        return 1
    return 0


if __name__ == '__main__':
    sys.exit(main())
