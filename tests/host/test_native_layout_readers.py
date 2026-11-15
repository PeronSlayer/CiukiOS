"""L1 production readers/allocation; independent L0 bytes, ASan/UBSan/LSan.
Run: nice -n 19 python3 -B tests/host/test_native_layout_readers.py
SPDX-License-Identifier: GPL-2.0-only
"""
import hashlib
import importlib.util
import json
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest
import zlib

ROOT = Path(__file__).resolve().parents[2]
SPEC = importlib.util.spec_from_file_location('l1_wire', ROOT / 'scripts/native_layout_schema.py')
wire = importlib.util.module_from_spec(SPEC)
sys.modules[SPEC.name] = wire
SPEC.loader.exec_module(wire)
IDENTITY = dict(sequence=1, volume=77, transaction=42, generation=10)
KINDS = ('alias', 'allocation', 'table', 'policy', 'projection', 'bundle')


def checked(data):
    data = bytearray(data)
    struct.pack_into('<I', data, 48, 0)
    struct.pack_into('<I', data, 48, zlib.crc32(data))
    return bytes(data)


def allocation(uid=1000, state=1, account_digest=bytes([1]) * 32):
    name = {500: 'CiukiAdministrator', 501: 'Guest', 1000: 'Alice', 1001: 'Retired'}[uid]
    short = {500: b'CIUKIA~7   ', 501: b'GUEST      ', 1000: b'ALICE      ', 1001: b'RETIRED    '}[uid]
    return dict(IDENTITY, uid=uid, state=state, owner_key=uid+100, owner_generation=20,
                account_generation=8, sid=struct.pack('<III', 1, 2, 3),
                login_at_allocation=wire.padded(name, 32), folder_name=wire.padded(name, 41), short_name=short,
                root_path=wire.padded('/CiukiOS/Users/'+name, 64),
                old_root_path=wire.padded(f'/Windows/Profiles/u{uid:08x}', 64), account_sha256=account_digest)


def alias():
    return dict(IDENTITY, source_path=wire.padded('/Windows/Profiles/u000003e8/Documents/Desktop', 160),
                target_path=wire.padded('/CiukiOS/Users/Alice/Desktop', 160), uid=1000, folder_id=5,
                owner_key=1100, owner_generation=20, source_volume=77, target_volume=77, scope=2, alias_flags=2)


def table(kind, rows):
    body = b''.join(wire.encode(kind, row) for row in rows)
    return wire.encode('table', dict(IDENTITY, record_magic=wire.SPECS[kind][0], count=len(rows),
                                   record_bytes=512, data_bytes=len(body), data_sha256=hashlib.sha256(body).digest())) + body


def accounts(renamed=False):
    p = bytearray(96+3*256)
    p[:8] = b'CIUKISEC'
    struct.pack_into('<IIQIIIIIII', p, 8, 2, 96, 8, 1002, 3, 0, 256, 1, 2, 3)
    struct.pack_into('<I', p, 52, 2)  # ACCT_SETUP
    for i, (uid, name, groups) in enumerate(((500, 'CiukiAdministrator', 3), (501, 'Guest', 4),
                                            (1000, 'ALIceRenamed' if renamed else 'Alice', 3))):
        at = 96+256*i
        struct.pack_into('<IIIIII', p, at, uid, 5 if i == 2 else 2, groups, 1 if i == 2 else 0,
                         10000 if i == 2 else 0, 0)
        p[at+24:at+56] = wire.padded(name, 32)
        if i == 2:
            p[at+56:at+72] = bytes([1])*16
            p[at+72:at+104] = bytes([2])*32
    p[64:96] = hashlib.sha256(p).digest()
    return bytes(p)


def owner(rows, account_digest, layout, store=False, roots=False):
    stride = 160 if store else 112
    p = bytearray((224 if store else 160)+len(rows)*stride+(160 if roots else 0))
    p[:8] = b'CIUKIOWN' if store else b'CIUKIOCP'
    struct.pack_into('<II', p, 8, 1 if store or not roots else 2, 224 if store else 160)
    struct.pack_into('<III', p, 24, 1, 2, 3)
    struct.pack_into('<Q', p, 40, 77)
    if store:
        struct.pack_into('<Q', p, 16, 1)
        struct.pack_into('<I', p, 36, len(rows))
        struct.pack_into('<QQQQQQQ', p, 48, 20, 20, 2000, 3000, 30, 1, 8)
        struct.pack_into('<IIII', p, 104, 1002, int(roots), 0, 0xffffffff)
        struct.pack_into('<Q', p, 176, 8)
        p[192:224] = account_digest
    else:
        struct.pack_into('<I', p, 16, len(rows))
        struct.pack_into('<QQ', p, 48, 1, 8)
        p[64:96] = account_digest
        struct.pack_into('<QQQQQI', p, 96, 20, 20, 2000, 3000, 30, 1002)
        struct.pack_into('<I', p, 140, int(roots))
    for i, row in enumerate(rows):
        at = (224 if store else 160)+stride*i
        struct.pack_into('<IIQQQQ', p, at, row['uid'], 2 if row['state'] == 2 else 1,
                         row['owner_key'], row['owner_generation'], 77, row['uid']+1000)
        p[at+40:at+104] = row['root_path'] if layout else row['old_root_path']
        if store:
            p[at+144:at+148] = struct.pack('<I', int(row['state'] == 2))
    if roots:
        at = (224 if store else 160)+stride*len(rows)
        struct.pack_into('<IIQQQQ', p, at, 1000, 1, 1999, 20, 77, 2999)
        p[at+40:at+104] = wire.padded('/Unmanaged', 64)
        p[at+112:at+144] = bytes([3])*32
    if store:
        p[128:160] = hashlib.sha256(p).digest()
    return bytes(p)


def fixture(layout=1, renamed=False, state=1, store=False, roots=False):
    account = accounts(renamed)
    digest = hashlib.sha256(account).digest()
    rows = [allocation(uid, 2 if uid == 1001 else state if uid == 1000 else 1, digest) for uid in (500, 501, 1000, 1001)]
    blobs = [account, owner(rows, digest, layout, store, roots), table('alias', [alias()]),
             table('allocation', rows), table('policy', [dict(IDENTITY, path=wire.padded('/CiukiOS', 160),
                 kind=4, scope=1, uid=0, owner_key=0, owner_generation=0, object_sha256=bytes(32))]),
             table('projection', [])]
    return blobs


def bundle(blobs):
    values = dict(IDENTITY)
    for key, data in zip(wire.TABLE_NAMES, blobs):
        values[key+'_path'] = wire.padded('/System/Update/NLAY/'+key, 64)
        values[key+'_sha256'] = hashlib.sha256(data).digest()
        values[key+'_bytes'] = len(data)
    return wire.encode('bundle', values)


def with_receipt(blobs, layout, store):
    p = bytearray(blobs[1])
    struct.pack_into('<Q', p, 56 if store else 104, 21)
    struct.pack_into('<I', p, 112 if store else 20, 1)
    q = bytearray(288)
    struct.pack_into('<IIIIIII', q, 0, 1, 160, 0, 1, 1, 2, 3)
    struct.pack_into('<QQQQ', q, 32, 77, 22, 8, 20)
    q[64:96] = hashlib.sha256(blobs[0]).digest()
    q[96:128] = bytes([3])*32
    root = '/CiukiOS/Users/Alice' if layout else '/Windows/Profiles/u000003e8'
    struct.pack_into('<IIQQQQII', q, 160, 1000, 3, 1100, 20, 77, 0, len(root)+1, 1)
    q[208:272] = wire.padded(root, 64)
    q[128:160] = hashlib.sha256(q).digest()
    struct.pack_into('<I', q, 8, 1)
    result = struct.pack('<IIQQII', 1000, 0, 1100, 20, 3, 0)
    if store:
        p += struct.pack('<QQIIII', 22, 21, 3, 1, 288, 0)+q+result
        p[128:160] = bytes(32)
        p[128:160] = hashlib.sha256(p).digest()
    else:
        reply = bytearray(96)
        struct.pack_into('<IIIIIII', reply, 0, 1, 96, 3, 1, 1, 2, 3)
        struct.pack_into('<QQQ', reply, 32, 77, 22, 21)
        reply[64:96] = q[128:160]
        reply += result
        p += struct.pack('<II', 288, len(reply))+q+reply
    blobs[1] = bytes(p)
    return blobs


class NativeLayoutReaders(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.sanitizer_failures = []
        out = ROOT / 'build/host/native-layout'
        out.mkdir(parents=True, exist_ok=True)
        cls.temporary = tempfile.TemporaryDirectory(dir=out)
        cls.addClassCleanup(cls.temporary.cleanup)
        cls.work = Path(cls.temporary.name)
        cls.exe = cls.work / 'readers'
        sources = ['tests/host/security/native_layout_test.c', 'tests/host/security/native_views_test.c',
                   'src/kernel/fs/native_views.c', 'src/kernel/fs/native_layout.c',
                   'src/kernel/fs/owner.c', 'apps/accounts/native_layout.c',
                   'apps/accounts/codec.c', 'apps/accounts/crypto.c', 'src/kernel/lib/sha256.c',
                   *['src/kernel/fs/'+name+'.c' for name in ('native_layout_wire', 'native_layout_tables',
                     'native_folders', 'native_policy', 'owner_layout', 'owner_wire', 'security_policy', 'path')]]
        subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                        '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections',
                        '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                        '-DFS_HOST', '-D_POSIX_C_SOURCE=200809L', '-pthread',
                        '-I'+str(ROOT / 'src/kernel/include'), '-I'+str(ROOT / 'src/kernel/fs'),
                        *[str(ROOT / s) for s in sources], '-o', str(cls.exe)], check=True)

    @classmethod
    def tearDownClass(cls):
        # Keep collecting functional evidence in a restricted LSan sandbox,
        # but still fail the suite. Never change sanitizer options or pretend
        # that the required leak check succeeded (same policy as the L0 test).
        if cls.sanitizer_failures:
            raise AssertionError(f'{len(cls.sanitizer_failures)} reader processes failed LeakSanitizer\n'
                                 + cls.sanitizer_failures[0])

    def run_reader(self, *args, success=True):
        result = subprocess.run([str(self.exe), *map(str, args)], text=True, capture_output=True,
                                env=dict(os.environ, TMPDIR=str(self.work)), timeout=30)
        expected = 0 if success else 1
        if 'LeakSanitizer has encountered a fatal error.' in result.stderr:
            self.sanitizer_failures.append(result.stderr)
            self.assertIn(f'result={expected}\n', result.stdout, result.stdout+result.stderr)
        else:
            self.assertEqual(result.returncode, expected, result.stdout+result.stderr)
            self.assertNotIn('Sanitizer', result.stderr)
        return result.stdout

    def record(self, kind, data, success=True):
        (self.work / 'input').write_bytes(data)
        return self.run_reader('record', KINDS.index(kind), self.work, success=success)

    def generation(self, blobs, layout=1, success=True):
        for name, data in zip(('ACCOUNT', 'OWNER', 'ALIASES', 'FOLDERS', 'POLICY', 'PROJ'), blobs):
            (self.work / name).write_bytes(data)
        (self.work / 'BUNDLE').write_bytes(bundle(blobs))
        return self.run_reader('bundle', layout, self.work, success=success)

    def test_wire_oracle_roundtrip_every_byte_and_truncation(self):
        blobs = fixture()
        cases = {'alias': blobs[2][512:], 'allocation': blobs[3][512:1024], 'table': blobs[2][:512],
                 'policy': blobs[4][512:], 'projection': wire.encode('projection', dict(IDENTITY,
                 uid=1000, folder_id=5, scope=1, path=wire.padded('/CiukiOS/Users/Alice/Desktop', 160))),
                 'bundle': bundle(blobs)}
        for kind, data in cases.items():
            with self.subTest(kind=kind):
                self.record(kind, data)
                for offset in (4, 6, 8, 12, 52, 56, len(data)-1):
                    bad = bytearray(data); bad[offset] ^= 2
                    self.record(kind, checked(bad), False)
                for offset in (16, 24, 40):
                    bad = bytearray(data); bad[offset:offset+8] = bytes(8)
                    self.record(kind, checked(bad), False)

    def test_both_layouts_account_owner_codecs_and_stable_rename(self):
        for layout in (0, 1):
            for store in (False, True):
                for roots in (False, True):
                    with self.subTest(layout=layout, store=store, roots=roots):
                        output = self.generation(fixture(layout, renamed=True, store=store, roots=roots), layout)
                        path = '/CiukiOS/Users/Alice/Desktop' if layout else '/Windows/Profiles/u000003e8/Documents/Desktop'
                        self.assertIn('desktop=0:'+path, output)
                        self.assertIn('generation=8 owner=20', output)

    def test_reserved_dormant_builtin_retained_accounts(self):
        self.assertIn('desktop=-13:', self.generation(fixture(state=3)))
        self.run_reader('allocate')

    def test_owner_receipts_both_layouts_and_both_snapshot_codecs(self):
        for layout in (0, 1):
            for store in (False, True):
                blobs = with_receipt(fixture(layout, store=store), layout, store)
                self.generation(blobs, layout)
                for offset in (-32, -24, -16, -8):
                    bad = bytearray(blobs[1]); bad[offset] ^= 1
                    if store:
                        bad[128:160] = bytes(32); bad[128:160] = hashlib.sha256(bad).digest()
                    self.generation([blobs[0], bytes(bad), *blobs[2:]], layout, success=False)
        blobs = fixture(roots=True)
        bad = bytearray(blobs[1]); bad[160+4*112+144] = 1
        self.generation([blobs[0], bytes(bad), *blobs[2:]], success=False)

    def test_malformed_paths_ownership_snapshot_and_table_agreement(self):
        for index, offset in ((0, 8), (0, 64), (1, 8), (1, 24), (1, 56), (1, 64),
                              (1, 160+8), (1, 160+40)):
            blobs = fixture(); bad = bytearray(blobs[index]); bad[offset] ^= 1; blobs[index] = bytes(bad)
            self.generation(blobs, success=False)
        for key, value in (('uid', 1002), ('sid', bytes([9])*12), ('owner_key', 999),
                           ('owner_generation', 21), ('account_generation', 9), ('state', 2),
                           ('account_sha256', bytes([9])*32), ('root_path', wire.padded('/CiukiOS/Users/Other', 64))):
            blobs = fixture(); rows = [wire.decode('allocation', blobs[3][i:i+512]) for i in range(512, len(blobs[3]), 512)]
            rows[2][key] = value; blobs[3] = table('allocation', rows)
            self.generation(blobs, success=False)
        for path in ('/CiukiOS/Users/Alice/../Other', '/CiukiOS//Users/Alice', 'C:/CiukiOS/Users/Alice', '/CiukiOS/Users/Alice/'):
            row = allocation(); row['root_path'] = wire.padded(path, 64)
            self.record('allocation', wire.encode('allocation', row), False)
        for key, value in (('owner_key', 999), ('owner_generation', 99), ('target_volume', 78),
                           ('folder_id', 999), ('scope', 1)):
            blobs = fixture(); row = alias(); row[key] = value; blobs[2] = table('alias', [row])
            self.generation(blobs, success=False)
        for index in (2, 3, 4, 5):
            blobs = fixture(); blobs[index] += b'\0'; self.generation(blobs, success=False)
        blobs = fixture(); blobs[2] = table('alias', [alias(), alias()]); self.generation(blobs, success=False)

    def test_projection_and_suffix_alias_data(self):
        blobs = fixture()
        row = dict(IDENTITY, uid=1000, folder_id=5, scope=1, path=wire.padded('/CiukiOS/Users/Alice/Alternate', 160))
        blobs[5] = table('projection', [row])
        self.assertIn('desktop=0:/CiukiOS/Users/Alice/Alternate', self.generation(blobs))
        blobs[5] = table('projection', [dict(row, uid=1001)])
        self.generation(blobs, success=False)
        blobs[5] = table('projection', [dict(row, uid=0, scope=2)])
        self.generation(blobs, success=False)
        template = dict(alias(), scope=3, uid=0, owner_key=0, owner_generation=0,
                        target_path=wire.padded('/{profile}/Desktop', 160))
        self.record('alias', wire.encode('alias', template))
        tombstone = dict(alias(), uid=1001, owner_key=1101, alias_flags=1, target_path=bytes(160))
        self.record('alias', wire.encode('alias', tombstone))
        for uid in (0, 1000):
            exception = dict(IDENTITY, path=wire.padded('/CiukiOS/Shared/Desktop/Imported', 160),
                             kind=8, scope=2, uid=uid, owner_key=7, owner_generation=20,
                             object_sha256=bytes([1])*32)
            self.record('policy', wire.encode('policy', exception))

    def test_generated_folder_policy_tables_match_normative_inputs(self):
        rows = json.loads((ROOT / 'config/native-layout-folders.json').read_text())['folders']
        q = lambda value: json.dumps(value, ensure_ascii=True) if value is not None else '0'
        lines = ['/* Generated from config/native-layout-folders.json; checked by the L1 host suite. */']
        for row in rows:
            parts = [str(row['id']), q(row['key']), q(row['path']), q(row['english']), q(row['italian_resource']),
                     'POLICY_'+row['policy'], '{'+','.join(q(x) for x in row['compatibility']+[None]*(2-len(row['compatibility'])))+'}',
                     q(row['csidl']), q(row['known_folder']), q(row['registry']), q(';'.join(row['environment']))]
            lines.append('{'+','.join(parts)+'},')
        self.assertEqual((ROOT / 'src/kernel/fs/native_folders.inc').read_text(), '\n'.join(lines)+'\n')
        rules = json.loads((ROOT / 'config/native-layout-policy.json').read_text())['rules']
        expected = '/* Generated from config/native-layout-policy.json; checked by the L1 host suite. */\n'
        expected += ''.join('{'+json.dumps(r['path'])+',POLICY_'+r['kind']+'},\n' for r in rules)
        self.assertEqual((ROOT / 'src/kernel/fs/native_policy.inc').read_text(), expected)


if __name__ == '__main__':
    unittest.main()
