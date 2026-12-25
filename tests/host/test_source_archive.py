"""Pinned source references retain exact offline reconstruction and refuse duplication."""
import hashlib
import io
import json
from pathlib import Path
import sys
import tarfile
import tempfile
import unittest
from unittest.mock import patch
import zipfile

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'scripts'))
import source_archive as source
import release_stable as release


class SourceArchiveTests(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory()
        self.addCleanup(self.temporary.cleanup)
        self.root = Path(self.temporary.name)
        self.upstream = self.root / 'UPSTREAM.TXZ'
        self.original = b'upstream source\n'
        with tarfile.open(self.upstream, 'w:xz') as archive:
            entry = tarfile.TarInfo('upstream/source.c')
            entry.size = len(self.original)
            archive.addfile(entry, io.BytesIO(self.original))
        self.blobs = {'third_party/wine/original.c': self.original,
                      'third_party/wine/changed.c': self.original + b'patched\n',
                      'config/pin.json': json.dumps({'sha256': hashlib.sha256(self.upstream.read_bytes()).hexdigest()}).encode()}
        self.config = {'source_tree': {'include': ['third_party/wine/'], 'deduplicate_pinned': True},
                       'archives': {'UPSTREAM.TXZ': {'kind': 'pinned', 'pin': 'config/pin.json', 'key': 'sha256'}}}

    def references(self):
        return source.pinned_references(self.root, self.config, set(self.blobs), self.blobs.__getitem__,
                                        {'UPSTREAM.TXZ': self.upstream})

    def test_only_exact_originals_are_replaced(self):
        refs = self.references()
        self.assertEqual(set(refs), {'third_party/wine/original.c'})
        self.assertEqual(refs['third_party/wine/original.c']['member'], 'upstream/source.c')

    def test_solid_archive_is_deterministic_and_within_decoder_cap(self):
        entries = [('ciukios/one.c', self.original, True), ('ciukios/two.c', self.original, False)]
        first, second = self.root / 'one.txz', self.root / 'two.txz'
        source.write(first, entries, 123)
        source.write(second, entries, 123)
        self.assertEqual(first.read_bytes(), second.read_bytes())
        import lzma
        decoder = lzma.LZMADecompressor(memlimit=128 * 1024 * 1024)
        decoder.decompress(first.read_bytes())
        self.assertTrue(decoder.eof)
        with tarfile.open(first) as archive:
            self.assertEqual([(m.mode, m.uid, m.gid, m.mtime) for m in archive],
                             [(0o755, 0, 0, 123), (0o644, 0, 0, 123)])

    def test_whole_archive_is_referenced_instead_of_copied(self):
        self.blobs['third_party/upstream.txz'] = self.upstream.read_bytes()
        refs = self.references()
        self.assertNotIn('member', refs['third_party/upstream.txz'])

    def test_pin_mismatch_is_refused(self):
        self.upstream.write_bytes(self.upstream.read_bytes() + b'changed')
        with self.assertRaisesRegex(ValueError, 'differs from pin'):
            self.references()

    def test_git_blob_oracle_agrees_with_working_bytes(self):
        objects = {name: hashlib.sha1(f'blob {len(data)}\0'.encode() + data).hexdigest()
                   for name, data in self.blobs.items()}
        self.assertEqual(self.references(), source.pinned_references(
            self.root, self.config, set(self.blobs), self.blobs.__getitem__,
            {'UPSTREAM.TXZ': self.upstream}, objects=objects))

    def test_release_accepts_references_and_rejects_changed_manifest(self):
        self.blobs.update({name: b'fixture\n' for name in (
            'scripts/win32/recipe.py', 'third_party/wine/patches/fix.patch',
            'config/wine-pin.json', 'config/wine-upper.json', 'third_party/wine/SOURCE-OFFER.txt')})
        refs = self.references()
        for row in refs.values():
            row['mode'] = '0644'
        wanted = {'ciukios/' + name: ('100644', hashlib.sha1(f'blob {len(data)}\0'.encode() + data).hexdigest())
                  for name, data in self.blobs.items()}
        target = self.root / 'CIUKIOS.TXZ'
        entries = [('ciukios/' + name, data, False) for name, data in self.blobs.items() if name not in refs]
        # The synthetic commit has no attributes: checkout bytes are the blobs.
        with patch.object(release, 'source_files', side_effect=lambda *args: dict(wanted)), \
             patch.object(release, 'checkout_objects', side_effect=lambda root, commit, files: files), \
             patch.object(release, 'verify_source_closure', return_value={'findings': []}), \
             patch.object(release, 'git_bytes', side_effect=lambda root, commit, name: self.blobs[name]):
            source.write(target, sorted(entries + [(source.REFERENCE_MEMBER, source.reference_bytes(refs), False)]), 0)
            self.assertEqual(release.verify_source_archive(target, self.root, 'fixture', self.config), {'findings': []})
            source.write(target, sorted(entries + [(source.REFERENCE_MEMBER, b'{}\n', False)]), 0)
            with self.assertRaisesRegex(release.Refusal, 'differs from built commit'):
                release.verify_source_archive(target, self.root, 'fixture', self.config)

    def test_zip_members_are_supported(self):
        with zipfile.ZipFile(self.upstream, 'w') as archive:
            archive.writestr('upstream/source.c', self.original)
        self.blobs['config/pin.json'] = json.dumps({'sha256': hashlib.sha256(self.upstream.read_bytes()).hexdigest()}).encode()
        self.assertEqual(set(self.references()), {'third_party/wine/original.c'})

    def test_restore_hashes_modes_and_changed_destination(self):
        refs = self.references()
        for row in refs.values():
            row['mode'] = '0755'
        extracted = self.root / 'extracted'
        manifest = extracted / source.REFERENCE_MEMBER.removeprefix('ciukios/')
        manifest.parent.mkdir(parents=True)
        manifest.write_bytes(source.reference_bytes(refs))
        source.restore(extracted, self.root)
        restored = extracted / 'third_party/wine/original.c'
        self.assertEqual(restored.read_bytes(), self.original)
        self.assertEqual(restored.stat().st_mode & 0o777, 0o755)
        source.restore(extracted, self.root)
        restored.write_bytes(b'local modification')
        with self.assertRaisesRegex(ValueError, 'overwrite changed file'):
            source.restore(extracted, self.root)

    def test_restore_rejects_traversal_and_symlink(self):
        refs = self.references()
        row = next(iter(refs.values()))
        row['mode'] = '0644'
        extracted = self.root / 'extracted'
        manifest = extracted / source.REFERENCE_MEMBER.removeprefix('ciukios/')
        manifest.parent.mkdir(parents=True)
        manifest.write_bytes(source.reference_bytes({'../escape.c': row}))
        with self.assertRaisesRegex(ValueError, 'unsafe source reference path'):
            source.restore(extracted, self.root)
        (extracted / 'third_party').symlink_to(self.root, target_is_directory=True)
        manifest.write_bytes(source.reference_bytes(refs))
        with self.assertRaisesRegex(ValueError, 'symlink'):
            source.restore(extracted, self.root)

    def test_duplicate_stored_and_referenced_is_refused_by_release(self):
        # Exercise the real archive verifier; Git and unrelated release policy
        # assertions are synthetic. Duplicate bytes cannot be blessed by the
        # reference manifest beside a second stored copy.
        refs = self.references()
        for row in refs.values():
            row['mode'] = '0644'
        wanted = {'ciukios/' + name: ('100644', hashlib.sha1(f'blob {len(data)}\0'.encode() + data).hexdigest())
                  for name, data in self.blobs.items()}
        target = self.root / 'CIUKIOS.TXZ'
        entries = [('ciukios/' + name, data, False) for name, data in self.blobs.items()]
        entries.append((source.REFERENCE_MEMBER, source.reference_bytes(refs), False))
        source.write(target, sorted(entries), 0)
        with patch.object(release, 'source_files', return_value=wanted), \
             patch.object(release, 'checkout_objects', side_effect=lambda root, commit, files: files), \
             patch.object(release, 'verify_source_closure', return_value={'findings': []}), \
             patch.object(release, 'git_bytes', side_effect=lambda root, commit, name: self.blobs[name]):
            with self.assertRaisesRegex(release.Refusal, 'entries differ from built commit'):
                release.verify_source_archive(target, self.root, 'fixture', self.config)


if __name__ == '__main__':
    unittest.main()
