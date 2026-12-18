"""L0 wire-contract rejection cases and production-trie budget, host only.
Run: nice -n 19 python3 -B tests/host/test_native_layout_contract.py
SPDX-License-Identifier: GPL-2.0-only
"""
import hashlib
import importlib.util
import json
from pathlib import Path
import re
import struct
import subprocess
import sys
import tempfile
import unittest
import zlib

ROOT = Path(__file__).resolve().parents[2]
SPEC = importlib.util.spec_from_file_location('native_layout_schema', ROOT / 'scripts/native_layout_schema.py')
wire = importlib.util.module_from_spec(SPEC)
sys.modules[SPEC.name] = wire
SPEC.loader.exec_module(wire)


def fixture(kind):
    values = {f.name: bytes(struct.calcsize(f.form)) if f.form.endswith('s') else 1 for f in wire.fields(kind)}
    for key in values:
        if key.endswith('_path') or key == 'path':
            values[key] = wire.padded('/System/VMM.ELF', len(values[key]))
    if kind == 'checkpoint':
        values.update(from_layout=0, to_layout=1)
    if kind == 'table':
        values.update(record_magic=b'CAFR', record_bytes=512, data_bytes=512)
    if kind == 'intent':
        patch = bytearray(1120)
        struct.pack_into('<QII', patch, 0, 42, 1, 512)
        patch[16] = 1
        patch[608] = 7
        values['patches'] = bytes(patch).ljust(62720, b'\0')
        values['patches_sha256'] = hashlib.sha256(patch).digest()
    return values


def checksum(data):
    data = bytearray(data)
    struct.pack_into('<I', data, 48, 0)
    struct.pack_into('<I', data, 48, zlib.crc32(data))
    return bytes(data)


class WireTests(unittest.TestCase):
    def test_round_trip_offsets_and_golden_header(self):
        for kind, (magic, size, _) in wire.SPECS.items():
            with self.subTest(kind=kind):
                values = fixture(kind)
                data = wire.encode(kind, values)
                self.assertEqual(len(data), size)
                self.assertEqual(data[:16], magic + struct.pack('<HHII', 1, 64, size, 0))
                self.assertEqual(data[16:48], struct.pack('<QQQQ', 1, 1, 1, 1))
                self.assertEqual(wire.decode(kind, data), values)
                used = set(range(64))
                for f in wire.fields(kind):
                    extent = set(range(f.offset, f.offset + struct.calcsize('<' + f.form)))
                    if f.offset >= 64:
                        self.assertFalse(extent & used)
                    used |= extent
                self.assertLessEqual(max(used), size - 1)

    def test_every_truncation_and_each_sector_torn(self):
        for kind in wire.SPECS:
            data = wire.encode(kind, fixture(kind))
            for at in range(len(data)):
                with self.assertRaises(ValueError):
                    wire.decode(kind, data[:at])
            for at in range(0, len(data), 512):
                damaged = bytearray(data)
                damaged[at + 20] ^= 1
                with self.assertRaises(ValueError):
                    wire.decode(kind, damaged)
            with self.assertRaises(ValueError):
                wire.decode(kind, data + b'\0')

    def test_unknown_version_reserved_flags_and_zero_identity(self):
        for kind in wire.SPECS:
            data = wire.encode(kind, fixture(kind))
            for at in (0, 4, 6, 8, 12, 52, 56):
                damaged = bytearray(data)
                damaged[at] ^= 0x40
                with self.assertRaises(ValueError):
                    wire.decode(kind, checksum(damaged))
            for key in ('sequence', 'volume', 'generation'):
                with self.assertRaises(ValueError):
                    wire.encode(kind, dict(fixture(kind), **{key: 0}))

    def test_selector_torn_slot_conflict_foreign_and_no_silent_old(self):
        old = wire.encode('selector', fixture('selector'))
        new_values = dict(fixture('selector'), sequence=2, generation=2)
        new = wire.encode('selector', new_values)
        self.assertEqual(wire.select([old, new], 1), new_values)
        for at in range(len(new)):
            self.assertEqual(wire.select([old, new[:at]], 1)['sequence'], 1)
        with self.assertRaises(ValueError):
            wire.select([b'', b''], 1)
        with self.assertRaises(ValueError):
            wire.select([old, wire.encode('selector', dict(fixture('selector'), generation=2))], 1)
        with self.assertRaises(ValueError):
            wire.select([old, new], 9)
        with self.assertRaises(ValueError):
            wire.encode('selector', dict(fixture('selector'), recovery_floor=0))

    def test_intent_bounds_reserved_bytes_and_duplicate_sectors(self):
        values = fixture('intent')
        for change in (dict(patch_count=0), dict(patch_count=57), dict(operation=9), dict(inverse_operation=2),
                       dict(patches_sha256=bytes(32))):
            with self.assertRaises(ValueError):
                wire.encode('intent', dict(values, **change))
        patches = values['patches'][:1120] * 2
        with self.assertRaises(ValueError):
            wire.encode('intent', dict(values, patch_count=2, patches=patches.ljust(62720, b'\0'),
                                      patches_sha256=hashlib.sha256(patches).digest()))
        for at in (80, 609):
            patch = bytearray(values['patches'][:1120])
            patch[at] = 2
            with self.assertRaises(ValueError):
                wire.encode('intent', dict(values, patches=bytes(patch).ljust(62720, b'\0'),
                                          patches_sha256=hashlib.sha256(patch).digest()))

    def test_documented_offsets_match_oracle(self):
        doc = (ROOT / 'docs/design/native-layout-contract.md').read_text()
        for kind in wire.SPECS:
            for f in wire.fields(kind):
                self.assertIn(f'| {kind} | {f.offset} | {struct.calcsize(f.form)} | `{f.name}` |', doc)


class FolderPolicyTests(unittest.TestCase):
    def test_folder_ids_projections_and_document_coverage(self):
        rows = json.loads((ROOT / 'config/native-layout-folders.json').read_text())['folders']
        self.assertEqual(len({r['id'] for r in rows}), len(rows))
        self.assertEqual(len({r['key'] for r in rows}), len(rows))
        doc = (ROOT / 'docs/design/native-layout-contract.md').read_text()
        for row in rows:
            self.assertIn(f"| {row['id']} `{row['key']}` |", doc)
            self.assertTrue(row['italian_resource'].startswith('folder.'))
            self.assertNotIn('\\', row['path'])
            self.assertIn(row['view_kind'], ('machine', 'data'))
            line = next(line for line in doc.splitlines() if line.startswith(f"| {row['id']} `{row['key']}` |"))
            self.assertTrue(line.endswith(f"| {row['view_kind']} |"))
        by_key = {r['key']: r for r in rows}
        self.assertEqual(by_key['DESKTOP']['path'], 'P/Desktop')
        self.assertEqual(by_key['ROAMING']['csidl'], 'APPDATA')
        self.assertEqual(by_key['COMPAT_WINDOWS']['compatibility'], ['/Windows'])

    def test_view_classes_and_marker_target_policy(self):
        spec = importlib.util.spec_from_file_location('view_policy', ROOT / 'scripts/native_layout_views.py')
        views = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(views)
        for source, target, scope in views.views():
            expected = 'data' if scope == views.SESSION_SCOPE or target.startswith('/CiukiOS/Shared') or \
                target.startswith('/CiukiOS/Users') or target.startswith('/CiukiOS/System/Profiles/Default') else 'machine'
            self.assertEqual(views.view_kind(target, scope), expected, source)
        for target in ('/Programs', '/Programs/Common Files', '/CiukiOS/System/Applications/terminal',
                       '/CiukiOS/System/Commands/ls', '/System/Update'):
            self.assertEqual(views.view_kind(target), 'machine', target)
        for target in ('/CiukiOS/Shared/Desktop', '/CiukiOS/Users/Alice/Desktop',
                       '/CiukiOS/System/Profiles/Default', '/CiukiOS/SystemX/other', '/unmanaged'):
            self.assertEqual(views.view_kind(target), 'data', target)
        self.assertEqual(views.view_kind('/Programs', views.USER), 'data')

    def test_production_trie_capacity_and_i686_sizes(self):
        rules = json.loads((ROOT / 'config/native-layout-policy.json').read_text())['rules']
        header = (ROOT / 'src/kernel/fs/security_policy.h').read_text()
        capacity = int(re.search(r'#define POLICY_RULES (\d+)u', header).group(1))
        prefixes = {tuple(r['path'].lower().strip('/').split('/')[:i])
                    for r in rules for i in range(1, len(r['path'].strip('/').split('/')) + 1)}
        needed = len(prefixes) + 1
        self.assertEqual((capacity, needed), (64, 52))
        out = ROOT / 'build/host/native-layout'
        out.mkdir(parents=True, exist_ok=True)
        # Copy just the private header and production trie source to let the
        # experiment change capacity without editing any production behavior.
        with tempfile.TemporaryDirectory(dir=out) as temporary:
            work = Path(temporary)
            (work / 'security_policy.c').write_bytes((ROOT / 'src/kernel/fs/security_policy.c').read_bytes())
            inc = ''.join('{'+json.dumps(r['path'])+', POLICY_'+r['kind']+'},\n' for r in rules)
            (work / 'rules.inc').write_text(inc)
            (work / 'measure.c').write_text('''#include "security_policy.h"
#include "owner.h"
#include <stdio.h>
int main(void) {
 setvbuf(stdout,0,_IONBF,0);
 struct policy_volume v;
 static struct owner_store owners;
 owners.volume=1;
 if(policy_init(&v,1,1,true,false,false,&owners)) return 1;
 printf("old=%u ",v.count);
 v.count=1;
 static const struct { const char *path; enum policy_kind kind; } rules[]={
#include "rules.inc"
 };
 int result=0;
 for(unsigned i=0;i<sizeof(rules)/sizeof(*rules);i++) {
   unsigned before=v.count; result=policy_rule_add(&v,rules[i].path,rules[i].kind);
   if(result) { if(v.count!=before) return 2; break; }
 }
 printf("capacity=%u count=%u result=%d rule=%zu volume=%zu stack=%zu\\n",
 POLICY_RULES,v.count,result,sizeof(struct policy_rule),sizeof(v),sizeof(uint16_t)*POLICY_RULES);
 return 0;
}
''')
            runtime_errors = []
            for limit in (48, needed, capacity):
                (work / 'security_policy.h').write_text(header.replace(f'#define POLICY_RULES {capacity}u', f'#define POLICY_RULES {limit}u'))
                exe = work / 'measure'
                command = ['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                           '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections',
                           '-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-DFS_HOST',
                           '-D_POSIX_C_SOURCE=200809L', '-pthread',
                           '-I'+str(work), '-I'+str(ROOT / 'src/kernel/include'), '-I'+str(ROOT / 'src/kernel/fs'),
                           str(work / 'measure.c'), str(work / 'security_policy.c'), str(ROOT / 'src/kernel/fs/path.c'), '-o', str(exe)]
                subprocess.run(command, check=True)
                run = subprocess.run([str(exe)], text=True, capture_output=True)
                result = run.stdout
                print(result, end='', flush=True)
                self.assertIn(f'capacity={limit}', result)
                # Both raw-load candidates are sealed, including the absent
                # alternate native tree in the legacy layout.
                self.assertIn('old=42 ', result)
                self.assertIn('result=-28' if limit < needed else f'count={needed} result=0', result)
                if run.returncode:
                    runtime_errors.append(f'capacity={limit} exit={run.returncode}\n' + run.stderr)
            # Still fail on any sanitizer/runtime error. Collect both sizes
            # first so a restricted LSan environment does not hide the budget.
            self.assertFalse(runtime_errors, '\n'.join(runtime_errors))

    def test_target_i686_policy_structure_sizes(self):
        header = (ROOT / 'src/kernel/fs/security_policy.h').read_text()
        out = ROOT / 'build/host/native-layout'
        out.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=out) as temporary:
            work = Path(temporary)
            for limit in (48, 49, 64):
                (work / 'security_policy.h').write_text(re.sub(r'#define POLICY_RULES \d+u', f'#define POLICY_RULES {limit}u', header))
                # No 32-bit libc, boot or image is involved.
                (work / 'sizes.c').write_text('#include "security_policy.h"\n'
                    'char measured_rule[sizeof(struct policy_rule)];\n'
                    'char measured_volume[sizeof(struct policy_volume)];\n'
                    'char measured_stack[sizeof(uint16_t)*POLICY_RULES];\n')
                obj = work / 'sizes.o'
                subprocess.run(['clang', '-target', 'i686-none-elf', '-ffreestanding', '-c',
                                '-I'+str(work), '-I'+str(ROOT / 'src/kernel/include'), '-I'+str(ROOT / 'src/kernel/fs'),
                                str(work / 'sizes.c'), '-o', str(obj)], check=True)
                symbols = subprocess.run(['nm', '-S', str(obj)], check=True, text=True, capture_output=True).stdout
                sizes = {line.split()[3]: int(line.split()[1], 16) for line in symbols.splitlines()}
                print(f'i686 capacity={limit} {sizes}', flush=True)
                self.assertEqual(sizes['measured_rule'], 68)
                self.assertEqual(sizes['measured_volume'], 44 + 68 * limit)
                self.assertEqual(sizes['measured_stack'], 2 * limit)


if __name__ == '__main__':
    unittest.main()
