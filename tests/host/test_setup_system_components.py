"""Setup media component metadata and availability in both layouts (fx-isofix1/2)."""
# SPDX-License-Identifier: GPL-2.0-only
import copy
import importlib.util
import json
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
spec = importlib.util.spec_from_file_location('setup_cd', ROOT / 'scripts/build_cd.py')
cd = importlib.util.module_from_spec(spec)
spec.loader.exec_module(cd)


class SystemComponents(unittest.TestCase):
    def setUp(self):
        self.config = json.loads((ROOT / 'config/cd-components.json').read_text())

    def test_metadata_survives_both_layouts(self):
        paths = {'/system/licenses/jitterentropy-LICENSE.txt': 'jitterentropy',
                 '/system/licenses/lwip-LICENSE.txt': 'lwip',
                 '/System/firmware/R100_cp.bin': 'radeon-firmware',
                 '/system/dos/FREEDOS.IMG': 'dos-reference',
                 '/system/VMM.ELF': 'system'}
        system = {c['id'] for c in self.config['components'] if c.get('system_component', False)}
        self.assertTrue({'system', 'jitterentropy', 'lwip', 'radeon-firmware'} <= system)
        self.assertNotIn('dos-reference', system)
        assignment, _, _ = cd.eligibility(self.config, paths, [])
        self.assertEqual(assignment, paths)
        with tempfile.TemporaryDirectory() as temp:
            work = Path(temp)
            files = {}
            for i, path in enumerate(paths):
                files[path] = work / str(i)
                files[path].write_bytes(path.encode())
            for layout in (0, 1):
                staged = dict(files)
                dirs, placement = ['/System', '/system/licenses', '/System/firmware', '/system/dos'], {}
                if layout:
                    dirs, placement = cd.native_boot_payloads(staged, dirs, work, 1234567890)
                assigned, _, _ = cd.eligibility(self.config, staged, [])
                records, folders = cd.boot_manifest_records(staged, dirs, {}, assigned, placement,
                                                            system_components=system)
                for record in records:
                    self.assertIs(record['system_component'], record['component'] != 'dos-reference')
                    if layout:
                        self.assertEqual(record['physical_path'], placement[record['path']])
                self.assertTrue(next(r['system_component'] for r in folders if r['path'] == '/System'))

    def test_flag_is_not_inferred_from_component_name(self):
        config = copy.deepcopy(self.config)
        row = next(c for c in config['components'] if c['id'] == 'radeon-firmware')
        row['id'] = 'future-system'
        assigned, _, _ = cd.eligibility(config, ['/System/firmware/new.bin'], [])
        self.assertEqual(assigned['/System/firmware/new.bin'], 'future-system')
        self.assertTrue(row['system_component'])

    def test_non_boolean_metadata_is_rejected(self):
        for value in (0, 1, None, 'true', [], {}):
            with self.subTest(value=value):
                config = copy.deepcopy(self.config)
                config['components'][0]['system_component'] = value
                with self.assertRaisesRegex(ValueError, 'system_component must be boolean'):
                    cd.eligibility(config, [], [])


class ManifestAvailability(unittest.TestCase):
    """Tiny payloads through the real CD staging/writers and Setup C consumer.

    No disk/ISO build. Include every configured optional catalogue path, the
    CD-only full bank and shared UNIFIED.IMG; Base retains its five notices.
    """
    @classmethod
    def setUpClass(cls):
        cls.temp = tempfile.TemporaryDirectory(prefix='setup-manifest-')
        cls.work = Path(cls.temp.name)
        cls.binary = cls.work / 'component-manifest'
        subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                        '-D_POSIX_C_SOURCE=200809L', '-fsanitize=address,undefined',
                        '-fno-sanitize-recover=undefined', '-ffunction-sections', '-fdata-sections',
                        '-Wl,--gc-sections', '-I'+str(ROOT/'src/kernel/include'),
                        '-I'+str(ROOT/'sdk/libsetup/include'),
                        '-idirafter', str(ROOT/'sdk/sysroot-overlay/include'),
                        *(str(ROOT/p) for p in ('tests/host/setup/component_manifest_test.c',
                                               'apps/setup/media.c', 'apps/setup/catalog.c', 'apps/setup/inf.c')),
                        '-o', str(cls.binary)], check=True)
        cls.config = json.loads((ROOT/'config/cd-components.json').read_text())
        cls.optional = cd.module('availability_setup_components', ROOT/'scripts/setup_components.py')

    @classmethod
    def tearDownClass(cls):
        cls.temp.cleanup()

    def manifest(self, work, *, layout=0, games_edition=False, absent=()):
        work.mkdir()
        paths = {'/system/VMM.ELF'}
        for row in self.config['optional_components']:
            paths.update(p+'fixture.bin' if p.endswith('/') else p for p in row['paths'])
        for row in self.config['components']:
            if row.get('package'):
                paths.add(row['paths'][0].replace('*', 'fixture.txt'))
        if games_edition:
            paths.add('/Games/CIUKIGAM.IMG')
        sources, extra = {}, {}
        for i, path in enumerate(sorted(paths)):
            owner = cd.assign(path, self.config['components'])['id']
            if owner in absent:
                continue
            source = work / str(i)
            source.write_bytes(path.encode('ascii'))
            (extra if owner == 'soundfont' else sources)[path] = source
        optional_records = [dict(path=p, size=s.stat().st_size, sha256=cd.sha256_file(s))
                            for p, s in extra.items()]
        self.optional.stage(self.config, sources, work/'catalogue', optional_records=optional_records)
        payloads = [dict(path=p, size=s.stat().st_size, sha256=cd.sha256_file(s))
                    for p, s in sources.items()]
        directories, placement = [], {}
        if layout:
            directories, placement = cd.native_boot_payloads(sources, [], work, 1234567890)
        assignment, present, _ = cd.eligibility(self.config, {*sources, *extra}, [])
        self.assertEqual('soundfont' in present, bool(extra))
        boot, folders = cd.boot_manifest_records(sources, directories, {}, assignment, placement,
            system_components={r['id'] for r in self.config['components'] if r.get('system_component', False)})
        iso = work/'iso'
        shared = self.optional.stage_cd(self.config, payloads, sources, iso, optional_sources=extra,
                                       shared_boot_paths=self.optional.SHARED_BOOT_PATHS)
        if 'sources' not in absent:
            (iso/'SOURCES').mkdir()
            (iso/'SOURCES/CIUKIOS.TXZ').write_bytes(b'source archive stand-in')
        iso_files = {p.relative_to(iso).as_posix(): p for p in iso.rglob('*') if p.is_file()}
        iso_files.update({p: sources[logical] for p, logical in shared.items()})
        records = cd.iso_manifest_records(iso_files, self.config, image_layout=layout)
        manifest = work/'manifest.json'
        manifest.write_text(json.dumps(dict(boot_image=dict(files=boot, directories=folders), iso_tree=records)))
        return manifest, records, iso_files

    def selection(self, manifest):
        output = subprocess.check_output([self.binary, manifest], text=True)
        available, selected, banks = output.split()
        return int(available, 16), int(selected, 16), int(banks)

    def test_canonical_defaults_and_every_optional_catalogue_row(self):
        expected = {'soundfont': {'soundfont'}, 'games-native': {'system'}, 'accessories': {'system'},
                    'network-client': {'netsurf'}, 'multimedia': {'system'}, 'developer': {'system', 'devtools'},
                    'windows': {'windows'}, 'dos': {'dos', 'dos-unified'}, 'dos-reference': {'dos-reference'},
                    'radeon-firmware': {'radeon-firmware'}}
        for layout in (0, 1):
            for edition in ('base', 'games'):
                with self.subTest(layout=layout, edition=edition):
                    manifest, records, files = self.manifest(self.work/f'{edition}-{layout}', layout=layout,
                                                           games_edition=edition == 'games')
                    available, selected, banks = self.selection(manifest)
                    self.assertEqual(available, 0xff)
                    self.assertEqual(selected, 0x5f)  # canonical default, including the CD-only bank
                    self.assertEqual(banks, 1)
                    by_path = {r['path']: r for r in records}
                    audited = {}
                    for line in files['COMPONEN/SETUP.LST'].read_text().splitlines():
                        fields = line.split('\t')
                        if fields[0] == 'F':
                            record = by_path['COMPONEN/'+fields[2]]
                            audited.setdefault(fields[1], set()).add(record['component'])
                            self.assertIs(record['system_component'], record['component'] in ('system', 'radeon-firmware'))
                            self.assertEqual(record['sha256'], fields[4])
                            self.assertEqual(record['size'], int(fields[3]))
                    self.assertEqual(audited, expected)
                    self.assertEqual(by_path['SOURCES/CIUKIOS.TXZ']['component'], 'sources')
                    if layout:
                        self.assertEqual(by_path['SOURCES/CIUKIOS.TXZ']['physical_path'],
                                         '/CiukiOS/System/Sources/CIUKIOS.TXZ')
                    if layout == 1 and edition == 'base':
                        # Reproduce the old producer's unclassified ISO
                        # records: the present bank disappears from defaults.
                        old = json.loads(manifest.read_text())
                        for record in old['iso_tree']:
                            record.pop('component', None)
                            record.pop('system_component', None)
                        broken = manifest.with_name('old-producer.json')
                        broken.write_text(json.dumps(old))
                        self.assertEqual(self.selection(broken), (0xbf, 0x1f, 0))

    def test_only_absent_setup_payloads_are_filtered(self):
        for layout in (0, 1):
            for bit, ids in ((1, ('dos', 'dos-unified', 'dos-reference')), (2, ('windows',)),
                             (3, ('netsurf',)), (4, ('games', 'wolf3d', 'doom', 'quake', 'war2-demo', 'duke3d-shareware')),
                             (5, ('devtools',)), (6, ('soundfont',)), (7, ('sources',))):
                with self.subTest(layout=layout, absent=ids):
                    manifest, _, _ = self.manifest(self.work/f'absent-{layout}-{bit}', layout=layout, absent=ids)
                    available, selected, banks = self.selection(manifest)
                    self.assertEqual(available, 0xff & ~(1 << bit))
                    default = 0x5f & ~(1 << bit)
                    if bit == 1:
                        default &= ~0x10  # games require DOS
                    self.assertEqual(selected, default)
                    self.assertEqual(banks, 0 if bit == 6 else 1)

    def test_unclassified_or_unlisted_staged_payload_is_rejected(self):
        _, _, files = self.manifest(self.work/'invalid')
        config = copy.deepcopy(self.config)
        next(c for c in config['components'] if c['id'] == 'soundfont')['paths'] = []
        with self.assertRaisesRegex(ValueError, 'without a component'):
            cd.iso_manifest_records(files, config)
        unlisted = dict(files, **{'COMPONEN/F9999999.BIN': next(iter(files.values()))})
        with self.assertRaisesRegex(ValueError, 'differ from the staged catalogue'):
            cd.iso_manifest_records(unlisted, self.config)


if __name__ == '__main__':
    unittest.main()
