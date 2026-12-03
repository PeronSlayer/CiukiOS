"""Acceptance resolver classifications from actual authored PE export tables."""
import hashlib
import json
import re
from pathlib import Path
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))
from scripts.win32 import acceptance_census as ac, fixtures


class CensusResolutionTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.base = Path(self.temp.name)
        self.providers = self.base / 'providers'; self.providers.mkdir()
        self.coverage = self.base / 'provider-coverage.json'
        self.provider = self.providers / 'provider.dll'
        self.provider.write_bytes(fixtures.synthetic({'id': 'provider', 'features': ['dll', 'exports']}))

    def resolver(self, state='implemented'):
        self.coverage.write_text(json.dumps({'exports': [{'name': 'FixtureValue', 'status': state, 'directive': 'f5-test'}]}))
        return ac.Resolver([self.providers], [self.coverage])

    def test_implemented_stub_and_ordinal_alias_are_computed(self):
        for value, expected in [('implemented', 'implemented'), ('W21 typed failure', 'W21 stub')]:
            r = self.resolver(value)
            self.assertEqual(r.resolve('PROVIDER.DLL', 'FixtureValue')['resolution'], expected)
            self.assertEqual(r.resolve('provider.dll', '#7')['resolution'], expected)
            self.assertEqual(r.resolve('provider.dll', '#8')['resolution'], 'unresolved')
            self.assertEqual(r.resolve('provider.dll', 'Missing')['resolution'], 'unresolved')

    def test_presence_without_classification_cannot_pass(self):
        r = ac.Resolver([self.providers])
        self.assertEqual(r.resolve('provider.dll', 'FixtureValue')['reason'], 'export-classification-pending')
        r = self.resolver(); self.provider.unlink()
        self.assertEqual(ac.Resolver([self.providers], [self.coverage]).resolve('provider.dll', 'FixtureValue')['resolution'], 'unresolved')

    def test_forwarder_to_stub_and_cycle(self):
        forward = self.providers / 'forward.dll'
        forward.write_bytes(fixtures.synthetic({'id': 'forward', 'features': ['dll', 'forward-ordinal'],
                                               'forwarder': 'provider.#7'}))
        result = self.resolver('W21 typed failure').resolve('forward.dll', 'FixtureValue')
        self.assertEqual(result['resolution'], 'W21 stub')
        self.assertEqual(result['chain'], ['forward.dll!FixtureValue', 'provider.dll!#7'])
        forward.write_bytes(fixtures.synthetic({'id': 'forward', 'features': ['dll', 'forward-name'],
                                               'forwarder': 'forward.FixtureValue'}))
        self.assertEqual(self.resolver().resolve('forward.dll', '#7')['reason'], 'forwarder-cycle-or-depth')

    def test_w24_requires_explicit_directive_and_generated_stub_metadata(self):
        self.coverage.write_text(json.dumps({'exports': [{'name': 'Absent', 'status': 'W24 refusal', 'directive': 'f5-owner-decision'}]}))
        r = ac.Resolver([], [self.coverage])
        self.assertEqual(r.resolve('provider.dll', 'Absent')['resolution'], 'W24 refusal')
        metadata = {'dlls': [{'name': 'provider.dll', 'exports': [{'name': 'FixtureValue', 'ordinal': 7, 'implementation': None}]}]}
        self.coverage.write_text(json.dumps(metadata))
        r = ac.Resolver([self.providers], [self.coverage])
        self.assertEqual(r.resolve('provider.dll', '#7')['resolution'], 'W21 stub')
        self.assertEqual(r.resolve('provider.dll', '#7')['directive'], 'f5-08')

    def test_store_hash_and_duplicate_provider_refusals(self):
        store = self.providers / 'builtin-store.json'
        store.write_text(json.dumps({'dlls': [{'path': 'provider.dll', 'sha256': '0' * 64}]}))
        with self.assertRaisesRegex(ValueError, 'hash mismatch'): ac.Resolver([self.providers])
        store.unlink()
        with self.assertRaisesRegex(ValueError, 'duplicate provider'): ac.Resolver([self.providers, self.providers])

    def test_regenerated_absent_inputs_are_explicit_and_reproducible(self):
        (self.base / 'tests/win32').mkdir(parents=True)
        (self.base / 'tests/win32/workloads.json').write_bytes((ROOT / 'tests/win32/workloads.json').read_bytes())
        result = ac.generate(self.base)
        self.assertEqual(result, ac.generate(self.base))
        self.assertEqual(len(result['workloads']), 10)
        self.assertFalse(result['complete'])
        self.assertEqual(sum(result['counts'].values()), 0)
        self.assertTrue(all('acceptance_executables_absent' in r['missing'] for r in result['workloads']))
        # Add an authored binary under the Diablo extraction location, with
        # known mixed static imports; no commercial executable enters the test.
        folder = self.base / 'build/downloads/win32/diablo-shareware/extracted'
        folder.mkdir(parents=True)
        (folder / 'SETUP.EXE').write_bytes(fixtures.synthetic({'id': 'importer', 'features': ['import-mixed']}))
        result = ac.generate(self.base, self.resolver('W21 typed failure'))
        self.assertEqual(len(result['imports']), 2)
        self.assertEqual(result['counts']['W21 stub'], 1)
        self.assertEqual(result['counts']['unresolved'], 1)  # #11 not exported
        self.assertEqual(result['unresolved'][0]['symbol'], '#11')


class StagedStoreAndClassificationTests(unittest.TestCase):
    """fx-bc-q3gate: the image's staged builtin store and reviewed classification."""
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.base = self.root / 'providers'; (self.base / 'generated').mkdir(parents=True)
        (self.base / 'staged').mkdir()
        self.placeholder = fixtures.synthetic({'id': 'placeholder', 'features': ['dll', 'exports']})
        self.wine = fixtures.synthetic({'id': 'wine', 'features': ['dll', 'exports']})
        self.core = fixtures.synthetic({'id': 'core', 'features': ['dll', 'exports']})
        (self.base / 'ole32.dll').write_bytes(self.placeholder)
        (self.base / 'generated' / 'ole32.dll').write_bytes(self.placeholder)
        (self.base / 'core.dll').write_bytes(self.core)
        (self.base / 'staged' / 'ole32.dll').write_bytes(self.wine)
        digest = lambda raw: hashlib.sha256(raw).hexdigest()
        core = {'name': 'core.dll', 'path': 'core.dll', 'sha256': digest(self.core)}
        (self.base / 'builtin-store.json').write_text(json.dumps({'dlls': [
            core, {'name': 'ole32.dll', 'path': 'ole32.dll', 'sha256': digest(self.placeholder)}]}))
        (self.base / 'staged' / 'builtin-store.json').write_text(json.dumps({'dlls': [
            core, {'name': 'ole32.dll', 'path': 'ole32.dll', 'sha256': digest(self.wine), 'wine_reused': True,
                   'replaces_census_placeholder_sha256': digest(self.placeholder)}]}))
        (self.root / 'config').mkdir()
        (self.root / 'config/wine-upper.json').write_text(json.dumps({'dlls': {'ole32.dll': {'qualified': True}}}))
        (self.root / 'specs').mkdir()
        (self.root / 'specs/ole32.spec').write_text('@ stdcall FixtureValue()\n@ stdcall Forwarded() other.Forwarded\n')
        (self.root / 'specs/core.spec').write_text('9 stdcall FixtureValue()\n')
        (self.root / 'src').mkdir()
        (self.root / 'src/core.c').write_text('int W32API FixtureValue(void) {\n  return 1;\n}\n')
        self.digest = digest

    def classification(self, *entries):
        path = self.root / 'classification.json'
        path.write_text(json.dumps({'schema': 1, 'entries': list(entries)}))
        return path

    def wine_entry(self, **extra):
        return {'dll': 'ole32.dll', 'provider': 'wine-reused', 'resolution': 'implemented', 'directive': 'f5-test',
                'symbols': ['FixtureValue'], 'wine_spec': 'specs/ole32.spec', 'evidence': 'authored fixture', **extra}

    def core_entry(self, **extra):
        return {'dll': 'core.dll', 'provider': 'ciukios', 'resolution': 'implemented', 'directive': 'f5-test',
                'symbols': ['FixtureValue'], 'sources': ['src/core.c'], 'evidence': 'authored fixture', **extra}

    def test_base_folder_resolves_the_staged_store_the_image_installs(self):
        r = ac.Resolver([self.base])
        digests = {Path(i['path']).name: i['sha256'] for i in r.inputs}
        self.assertEqual(digests['ole32.dll'], self.digest(self.wine))  # not the census placeholder
        self.assertEqual(r.kinds, {'core.dll': 'ciukios', 'ole32.dll': 'wine-reused'})
        self.assertEqual([s['staged'] for s in r.stores], [True])
        # The staged folder itself falls back to the base for unstaged builtins.
        staged = ac.Resolver([self.base / 'staged'])
        self.assertEqual(staged.kinds, r.kinds)
        self.assertEqual({Path(i['path']).name: i['sha256'] for i in staged.inputs}, digests)
        (self.base / 'staged' / 'ole32.dll').unlink()
        with self.assertRaisesRegex(ValueError, 'staged builtin missing'): ac.Resolver([self.base])

    def test_every_staged_lane_the_image_installs_resolves_from_the_stage(self):
        # fx-playwl: the image builder installs the help (wine_help) and Wine 9
        # graphics (wine_d3d) lanes from staged/ too. The base copy of such a
        # name keeps the base store's hash, so reading it against the staged
        # record was a 'builtin hash mismatch' that stopped every play gate.
        from scripts.win32 import upper_dlls
        staged = json.loads((self.base / 'staged' / 'builtin-store.json').read_text())
        for flag in ('wine_help', 'wine_d3d', 'wine_wsh'):
            name = flag + '.dll'
            lane = fixtures.synthetic({'id': flag, 'features': ['dll', 'exports']})
            (self.base / name).write_bytes(self.placeholder)
            (self.base / 'staged' / name).write_bytes(lane)
            staged['dlls'].append({'name': name, 'path': name, 'sha256': self.digest(lane), flag: True})
        (self.base / 'staged' / 'builtin-store.json').write_text(json.dumps(staged))
        r = ac.Resolver([self.base])
        digests = {Path(i['path']).name: i['sha256'] for i in r.inputs}
        for flag in ('wine_help', 'wine_d3d', 'wine_wsh'):
            self.assertEqual(digests[flag + '.dll'], self.digest(fixtures.synthetic({'id': flag, 'features': ['dll', 'exports']})))
            self.assertEqual(r.kinds[flag + '.dll'], 'wine-reused')
        # One definition: every staging flag the Win32 lanes write is known to
        # the resolver, and the image builder uses the same predicate.
        written = set(re.findall(r"""['"](wine_[a-z0-9_]+)['"]\s*:\s*True""",
                                 ''.join(p.read_text() for p in sorted((ROOT / 'scripts/win32').glob('*.py')))))
        self.assertEqual(written, set(upper_dlls.STAGED_FLAGS))
        self.assertIn('upper_dlls.staged_entry(dll)', (ROOT / 'scripts/build_image.py').read_text())

    def test_without_a_stage_the_placeholder_is_recognised_and_never_promoted(self):
        import shutil
        shutil.rmtree(self.base / 'staged')
        r = ac.Resolver([self.base], [], [self.classification(self.wine_entry())], self.root)
        self.assertEqual(r.kinds['ole32.dll'], 'census-placeholder')
        self.assertEqual(r.resolve('ole32.dll', 'FixtureValue')['reason'], 'classification-provider-mismatch')
        staged = ac.Resolver([self.base / 'missing'])
        self.assertEqual(staged.exports, {})

    def test_reviewed_classification_is_verified_and_applies_to_its_provider_kind(self):
        path = self.classification(self.wine_entry(), self.core_entry())
        r = ac.Resolver([self.base], [], [path], self.root)
        for dll in ('ole32.dll', 'core.dll'):
            for symbol in ('FixtureValue', '#7'):
                self.assertEqual(r.resolve(dll, symbol)['resolution'], 'implemented', (dll, symbol))
        # Build-local TMPDIR puts this fixture inside the repository.
        label = str(path.relative_to(ROOT)) if path.is_relative_to(ROOT) else 'classification.json'
        self.assertIn({'path': label, 'sha256': self.digest(path.read_bytes())}, r.inputs)
        # A generated table that says otherwise is a conflict, not an override.
        coverage = self.root / 'core-coverage.json'
        coverage.write_text(json.dumps({'exports': [{'name': 'FixtureValue', 'status': 'W21 typed failure', 'directive': 'f5-test'}]}))
        r = ac.Resolver([self.base], [coverage], [path], self.root)
        self.assertEqual(r.resolve('core.dll', 'FixtureValue')['reason'], 'classification-conflict')
        # Ordinal imports bind only at the ordinal of the specification.
        r = ac.Resolver([self.base], [], [self.classification(self.core_entry(ordinal_spec='specs/core.spec'))], self.root)
        self.assertEqual(r.resolve('core.dll', '#7')['reason'], 'classification-ordinal-mismatch')

    def test_unverifiable_classifications_are_refused(self):
        bad = [
            self.core_entry(sources=[]),
            self.core_entry(symbols=['Absent']),
            self.core_entry(resolution='W21 stub'),
            self.core_entry(provider='census-placeholder'),
            self.core_entry(evidence=' '),
            self.wine_entry(symbols=['Forwarded']),
            self.wine_entry(dll='core.dll'),
        ]
        for entry in bad:
            with self.subTest(entry=entry), self.assertRaises(ValueError):
                ac.load_classification(self.classification(entry), self.root)
        (self.root / 'src/core.c').write_text('int W32API FixtureValue(void);\n')  # a declaration only
        with self.assertRaisesRegex(ValueError, 'no definition'):
            ac.load_classification(self.classification(self.core_entry()), self.root)
        with self.assertRaisesRegex(ValueError, 'duplicate'):
            ac.load_classification(self.classification(self.wine_entry(), self.wine_entry()), self.root)

    def test_tracked_classification_matches_sources_specs_and_ordinals(self):
        classified = ac.load_classification(ROOT / ac.CLASSIFICATION, ROOT)
        by_dll = {}
        for (dll, symbol), value in classified.items():
            by_dll.setdefault(dll, set()).add(symbol)
            self.assertEqual(value['resolution'], 'implemented')
        self.assertEqual(len([s for s in by_dll['opengl32.dll'] if not s.startswith('wgl')]), 336)
        self.assertIn('SwapBuffers', by_dll['gdi32.dll'])
        self.assertIn('RtlUnwind', by_dll['ntdll.dll'])
        self.assertEqual(classified['ole32.dll', 'CoInitialize']['provider'], 'wine-reused')
        self.assertNotIn(('ole32.dll', 'CoCreateInstance'), classified)  # a combase forwarder
        # The CiukiOS wsock32 ordinal table agrees with the pinned Wine spec
        # for every classified ordinal import.
        from scripts.win32 import stubs
        for symbol in by_dll['wsock32.dll']:
            self.assertEqual(stubs.ORDINALS['wsock32.dll'][symbol], classified['wsock32.dll', symbol]['ordinal'], symbol)
        # Exports the image does not provide stay out of the classification.
        for absent in ('wglCopyContext', 'wglSwapLayerBuffers', 'wglUseFontOutlinesA'):
            self.assertNotIn(('opengl32.dll', absent), classified)


if __name__ == '__main__':
    unittest.main()
