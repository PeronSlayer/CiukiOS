"""Read-only plans, exact reservation arithmetic and migration-only requests.
SPDX-License-Identifier: GPL-2.0-only
"""
import copy
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'scripts'))
import native_layout_plan as layout


def fixture():
    accounts = []
    for uid, name, short in ((500, 'CiukiAdministrator', b'CIUKIA~7   '), (501, 'Guest', b'GUEST      '),
                             (1000, 'CiukiUser', b'CIUKIU~4   ')):
        accounts.append(dict(uid=uid, state=1, owner_key=uid+100, owner_generation=20, account_generation=8,
                             sid='010000000200000003000000', login_at_allocation=name, folder_name=name,
                             short_name=short.hex(), root_path='/CiukiOS/Users/'+name,
                             old_root_path=f'/Windows/Profiles/u{uid:08x}', account_sha256='1'*64))
    operations = []
    for ordinal, a in enumerate(accounts, 1):
        operations.append(dict(ordinal=ordinal, operation=1, source_folder_id=4, target_folder_id=4, uid=a['uid'],
                               owner_key=a['owner_key'], locator=100+ordinal, source_volume='000000000000004d',
                               target_volume='000000000000004d', source_path=a['old_root_path'], target_path=a['root_path'],
                               source_sfn=a['short_name'], target_sfn=a['short_name'], attributes=16,
                               timestamps=[1, 2, 3, 4, 5], first_cluster=10+ordinal, file_size=0,
                               content_sha256=hashlib.sha256(('profile-'+a['login_at_allocation']).encode()).hexdigest(),
                               inverse_ordinal=ordinal, patch_sector_count=5, reservation_bytes=4096, dependencies=[]))
    space = layout.space_report(cluster_bytes=4096, available_clusters=10000, metadata_sizes=[4096, 512, 512, 2048, 512, 512, 512],
                                destination_growth_clusters=3, operations=len(operations), inverse_clusters=3,
                                package_rollback_sizes=[4097, 1], rewrite_backup_sizes=[100, 1], reserve_clusters=10)
    return dict(schema='nlplan-1', volume='000000000000004d', machine_sid=[1, 2, 3], installed_identity='1'*64,
                bridge_sha256=hashlib.sha256(b'bridge executable').hexdigest(), recovery_sha256=hashlib.sha256(b'recovery executable').hexdigest(),
                from_layout=0, to_layout=1, account_generation=8, owner_generation=20, allocations=accounts,
                operations=operations, aliases=[], projections=[], space=space, blockers=[])


class PlanTests(unittest.TestCase):
    def test_canonical_repeated_read_only(self):
        p = fixture(); original = copy.deepcopy(p)
        first = layout.canonical(p)
        self.assertEqual(first, layout.canonical(p))
        self.assertEqual(layout.read_plan(first), p)
        self.assertEqual(p, original)
        self.assertTrue(first.endswith(b'\n') and not first.endswith(b'\n\n'))
        with self.assertRaises(ValueError):
            layout.read_plan(json.dumps(p, indent=2).encode())
        with self.assertRaises(ValueError):
            layout.read_plan(first.replace(b'"schema":', b'"schema":"nlplan-1","schema":'))

    def test_peak_below_at_above_and_per_file_rounding(self):
        p = fixture(); space = p['space']; peak = space['peak_required_clusters']
        self.assertEqual(space['package_rollback_clusters'], 3)
        self.assertEqual(space['rewrite_backup_clusters'], 2)
        self.assertEqual(space['journal_clusters'], 4+2*16+2*6*16)
        for available in (peak-1, peak, peak+1):
            p['space']['available_clusters'] = available
            if available < peak:
                with self.assertRaises(ValueError):
                    layout.stageable(p)
            else:
                layout.stageable(p)
        with self.assertRaises(ValueError):
            layout.add(layout.U64, 1)
        with self.assertRaises(ValueError):
            layout.space_report(cluster_bytes=4096, available_clusters=1, metadata_sizes=[layout.U64]*4096,
                                destination_growth_clusters=layout.U64, operations=1, inverse_clusters=0,
                                package_rollback_sizes=[], rewrite_backup_sizes=[], reserve_clusters=0)

    def test_typed_paths_generations_and_overflow(self):
        mutations = (lambda p: p.update(schema='nlplan-2'), lambda p: p.update(extra=1),
                     lambda p: p['operations'][0].update(target_path='/Windows/Profiles/foreign'),
                     lambda p: p['operations'][0].update(target_volume='000000000000004e'),
                     lambda p: p['operations'][0].update(owner_key=999),
                     lambda p: p['operations'][0].update(file_size=1 << 32),
                     lambda p: p['operations'][0].update(first_cluster=0),
                     lambda p: p['operations'][0].update(patch_sector_count=57),
                     lambda p: p['operations'][0].update(dependencies=[1]),
                     lambda p: p['allocations'][0].update(owner_generation=21),
                     lambda p: p['space'].update(journal_clusters=1),
                     lambda p: p['allocations'][1].update(short_name=p['allocations'][0]['short_name']),
                     lambda p: p['allocations'][1].update(short_name=b'CON        '.hex()),
                     lambda p: p['allocations'][1].update(short_name=b'GU EST     '.hex()),
                     lambda p: p['allocations'][1].update(old_root_path='/Windows/Profiles/../System'),
                     lambda p: p['space'].update(reserve_clusters=True))
        for mutate in mutations:
            p = fixture(); mutate(p)
            with self.subTest(mutate=mutate), self.assertRaises(ValueError):
                layout.canonical(p)
        p=fixture(); p['allocations'][0]['owner_generation']=19
        layout.read_plan(layout.canonical(p))  # retained binding predates the store generation

    def test_blockers_are_reportable_but_never_stageable(self):
        p = fixture(); p['blockers'] = [dict(code='foreign-object', path='/Windows/Desktop', uid=1000, owner_key=1100,
                                           resolution='Classify conflicting content without hiding either object')]
        layout.read_plan(layout.canonical(p))
        with self.assertRaises(ValueError):
            layout.stageable(p)

    def test_manifest_exact_order_and_rejections(self):
        # Run date before constructing or writing a signing timestamp.
        created = subprocess.check_output(['date', '-u', '+%Y-%m-%dT%H:%M:%SZ'], text=True).strip()
        data = layout.migration_manifest(layout.canonical(fixture()), version='test-bridge', created=created)
        request = layout.parse_migration(data)
        self.assertEqual(request['plan_sha256'], hashlib.sha256(layout.canonical(fixture())).hexdigest())
        for bad in (data+b'\n', data.replace(b'cup=3\n', b'cup=2\n'), data.replace(b'\n', b'\r\n'),
                    data+b'file add 1 '+b'1'*64+b' /Documents/private\n',
                    data.replace(b'account_generation=8', b'account_generation=08'),
                    data.replace(b'account_generation=8', b'account_generation=18446744073709551616'),
                    data.replace(b'target_identity='+b'1'*64, b'target_identity='+b'2'*64)):
            with self.subTest(bad=bad[:40]), self.assertRaises(ValueError):
                layout.parse_migration(bad)

    def test_sign_inspect_and_hash_binding(self):
        import make_update as make
        from types import SimpleNamespace
        out = ROOT / 'build/host/native-layout'; out.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=out) as temp:
            work = Path(temp); (work/'plan').write_bytes(layout.canonical(fixture()))
            (work/'bridge').write_bytes(b'bridge executable'); (work/'recovery').write_bytes(b'recovery executable')
            subprocess.run(['openssl', 'ecparam', '-name', 'prime256v1', '-genkey', '-noout', '-out', str(work/'key')], check=True,
                           stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            subprocess.run(['openssl', 'ec', '-in', str(work/'key'), '-pubout', '-out', str(work/'pub')], check=True,
                           stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            args = SimpleNamespace(plan=work/'plan', bridge_kernel=work/'bridge', recovery_kernel=work/'recovery',
                                   version='test-bridge', base_image_sha256='unknown', out=work/'package', key=work/'key')
            make.build_migration(args)
            self.assertEqual(make.inspect(SimpleNamespace(package=work/'package', pub=work/'pub')), 0)
            manifest, signature, payload = make.parse_package((work/'package').read_bytes())
            self.assertEqual(payload, b''); self.assertTrue(make.verify(manifest, signature, work/'pub'))
            (work/'bridge').write_bytes(b'other bridge')
            with self.assertRaises(SystemExit):
                make.build_migration(args)

    def test_kernel_parser_and_old_agent_rejection(self):
        out = ROOT / 'build/host/native-layout'; out.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=out) as temp:
            work = Path(temp)
            created = subprocess.check_output(['date', '-u', '+%Y-%m-%dT%H:%M:%SZ'], text=True).strip()
            (work/'request').write_bytes(layout.migration_manifest(layout.canonical(fixture()), version='test-bridge', created=created))
            command = ['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-ffunction-sections', '-fdata-sections',
                       '-Wl,--gc-sections', '-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-DFS_HOST',
                       '-D_POSIX_C_SOURCE=200809L', '-pthread', '-I'+str(ROOT/'src/kernel/include'), '-I'+str(ROOT/'src/kernel/fs'),
                       str(ROOT/'tests/host/security/native_layout_manifest_test.c'), str(ROOT/'src/kernel/fs/native_layout_update.c'),
                       str(ROOT/'src/kernel/fs/update_manifest.c'), '-o', str(work/'parser')]
            subprocess.run(command, check=True)
            result = subprocess.run([str(work/'parser'), str(work/'request')], capture_output=True, text=True,
                                    env=dict(os.environ, TMPDIR=str(work)), timeout=30)
            print(result.stdout, end='')
            self.assertEqual(result.returncode, 0, result.stdout+result.stderr)

    def test_native_consumer_target_compile(self):
        # Only objects: the canonical builder is read, never invoked.
        import runpy
        flags = runpy.run_path(str(ROOT/'scripts/build_kernel.py'))['CFLAGS']
        out = ROOT/'build/host/native-layout'; out.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=out) as temp:
            for source in ('proc/security.c', 'proc/spawn.c', 'vm/dos_identity.c', 'drivers/joystick_storage.c'):
                subprocess.run(['clang', *flags, '-I'+str(ROOT/'src/kernel/include'), '-c',
                                str(ROOT/'src/kernel'/source), '-o', str(Path(temp)/(Path(source).stem+'.o'))], check=True)
        print('PASS native profile consumers: four i686 objects, canonical compiler flags, no image build')


if __name__ == '__main__':
    unittest.main()
