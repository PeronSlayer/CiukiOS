"""fx-updlayout: signed updates of layout-0/1 FAT32 fixtures, no OS build.

Packages are built from base/target images. The production FAT/VFS, native
boot probe, signature verifier and update agent stage, cold-apply and roll
back them. A separate physical-tree model checks payloads and SFC after
each part. No sanitizer policy overrides.
SPDX-License-Identifier: GPL-2.0-only
"""
import hashlib
import json
from pathlib import Path
import random
import runpy
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'scripts'))
import make_update as make
import native_layout_image as layout
import native_layout_views as views

SANITIZERS = 'address,undefined'
if '--ubsan' in sys.argv:
    SANITIZERS = 'undefined'
    sys.argv.remove('--ubsan')


def run(*args):
    r = subprocess.run([str(a) for a in args], capture_output=True, text=True)
    if r.returncode:
        raise AssertionError(f'{args}: status={r.returncode}\n{r.stdout}\n{r.stderr}')
    return r.stdout


def digest(data):
    return hashlib.sha256(data).hexdigest()


class MarkerTests(unittest.TestCase):
    def test_marker_matches_builder_and_rejects_invalid_rows(self):
        data = (layout.HEADER + 'view\t/Programs/fixture\t/CiukiOS/System/Applications/fixture\nend\n').encode()
        rows = views.marker_views(data)
        self.assertEqual(views.resolve(rows, '/programs/FIXTURE/a'), '/CiukiOS/System/Applications/fixture/a')
        self.assertEqual(views.resolve(rows, '/System/VMM.ELF'), '/System/VMM.ELF')
        self.assertEqual(views.resolve(rows, '/System/SFC.LST'), '/CiukiOS/System/SFC.LST')
        for invalid in (b'', data[:-1], data + b'end\n', data.replace(b'end\n', b'\nend\n'),
                        data.replace(b'/Programs/fixture', b'/System'),
                        data.replace(b'/Programs/fixture', b'/Programs/../fixture'),
                        data.replace(b'/Programs/fixture', b'/Programs/fixture.'),
                        data.replace(b'view\t', b'view '), data.replace(b'fixture', b'fi\x00xture'),
                        data.replace(b'fixture', b'fi\xffxture'), data + b'x' * 65536):
            with self.subTest(invalid=invalid[:70]), self.assertRaises(ValueError):
                views.marker_views(invalid)


@unittest.skipUnless(all(shutil.which(t) for t in ('clang', 'openssl', 'mkfs.fat', 'mcopy', 'mmd', 'fsck.fat')),
                     'requires clang, openssl, dosfstools and mtools')
class UpdateLayoutTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        out = ROOT / 'build/host'
        out.mkdir(parents=True, exist_ok=True)
        cls.tmp = tempfile.TemporaryDirectory(prefix='update-layout-', dir=out)
        cls.work = Path(cls.tmp.name)
        cls.binary = cls.work / 'update_layout_test'
        cls.key, cls.pub = cls.work / 'key.pem', cls.work / 'public.pem'
        run('openssl', 'ecparam', '-name', 'prime256v1', '-genkey', '-noout', '-out', cls.key)
        run('openssl', 'ec', '-in', cls.key, '-pubout', '-out', cls.pub)
        der = subprocess.run(['openssl', 'ec', '-in', str(cls.key), '-pubout', '-outform', 'DER'],
                             check=True, capture_output=True).stdout
        cls.point = der[-65:].hex()
        recipe = runpy.run_path(str(ROOT / 'src/kernel/lib/bearssl/build.py'))
        sources = [ROOT / 'src/kernel/fs' / (s + '.c') for s in (
            'fs_port', 'blkreq', 'cache', 'path', 'fat', 'vfs', 'fs_ro', 'iso9660',
            'native_namespace', 'native_activation', 'update', 'update_manifest', 'update_delta', 'update_sign')]
        run('clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
            '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections',
            f'-fsanitize={SANITIZERS}', '-fno-sanitize-recover=all',
            '-DFS_HOST', '-D_POSIX_C_SOURCE=200809L', '-pthread',
            '-Wl,--wrap=update_verify_signature', *recipe['flags'](),
            '-I', ROOT / 'src/kernel/include', '-I', ROOT / 'src/kernel/fs', '-I', ROOT / 'tests/host/fs',
            *recipe['includes'](kernel=False), *sources, *recipe['sources'](),
            ROOT / 'tests/host/fs/fake.c', ROOT / 'src/kernel/lib/sha256.c',
            ROOT / 'tests/host/fs/update_layout_test.c', '-o', cls.binary)

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def image(self, folder, files, native, private):
        folder.mkdir()
        image = folder / 'ciukios.img'
        sources = {}
        for i, (p, data) in enumerate(files.items()):
            sources[p] = folder / f'f{i}'
            sources[p].write_bytes(data)
        if native:
            physical, directories, marker, report = layout.plan(
                sources, {'/System', '/System/Update'}, bundled=('/Programs/desktop',),
                is_native=lambda p: p.read_bytes().startswith(b'\x7fELF'))
            source = folder / 'marker'
            source.write_bytes(marker)
            physical[layout.MARKER] = source
            rows = views.marker_views(marker)
        else:
            physical, directories, rows = sources, set(), ()
        for p in physical:
            parent = Path(p).parent
            directories.update(str(d) for d in (parent, *parent.parents) if str(d) != '/')
        with image.open('wb') as f:
            f.truncate(64 << 20)
        run('mkfs.fat', '--invariant', '-F', '32', '-s', '1', image)
        for d in sorted(directories, key=lambda p: (p.count('/'), p)):
            run('mmd', '-i', image, '::' + d)
        for p, source in physical.items():
            run('mcopy', '-i', image, source, '::' + p)
        manifest = dict(schema_version=1, version='fixture', image='ciukios.img',
                        image_sha256=digest(image.read_bytes()), payloads=[
                            dict(path=p, sha256=digest(d), size=len(d), **({'private': True} if p in private else {}))
                            for p, d in files.items()])
        (folder / 'build-manifest.json').write_text(json.dumps(manifest))
        return image, rows

    def inventory(self, folder, files):
        listing = folder / 'inventory.txt'
        listing.write_text(''.join(f'{digest(d)} {len(d)} {p}\n' for p, d in files.items()))
        return listing

    def agent(self, image, native, operation, package, files):
        output = run(self.binary, image, int(native), operation, package, self.point,
                     self.inventory(image.parent, files))
        self.assertIn('PASS fx-updlayout', output)

    def raw_tree(self, image, rows, files, absent=()):
        for p, data in files.items():
            self.assertEqual(make.mcopy_physical(image, views.resolve(rows, p)), data, p)
        for p in absent:
            with self.assertRaises(subprocess.CalledProcessError):
                make.mcopy_physical(image, views.resolve(rows, p))
        # SFC lines must resolve to the same physical bytes; private stays out.
        for line in files['/System/SFC.LST'].decode().splitlines():
            if line.startswith(';') or not line:
                continue
            sha, size, p = line.split(' ', 2)
            data = make.mcopy_physical(image, views.resolve(rows, p))
            self.assertEqual((digest(data), len(data)), (sha, int(size)), p)
        paths = run('mdir', '-a', '-b', '-/', '-i', image, '::/').splitlines()
        for path in paths:
            if path.casefold().endswith('.cup'):
                self.assertEqual(path.rsplit('/', 1)[-1].casefold(), 'manifest.cup')
        self.assertFalse(any('/update/stage/' in p.casefold() for p in paths))
        if rows:
            self.assertFalse(any(p.casefold() in ('::/system/sfc.lst', '::/system/build.txt') for p in paths))
        run('fsck.fat', '-n', image)

    def apply_model(self, files, package):
        manifest, signature, payload = make.parse_package(package.read_bytes())
        header = dict(l.split('=', 1) for l in manifest.decode().splitlines() if not l.startswith('file '))
        self.assertTrue(make.verify(manifest, signature, self.pub))
        self.assertEqual(header['base_identity'], digest(files['/System/SFC.LST']))
        at, actions = 0, []
        for line in manifest.decode().splitlines():
            if not line.startswith('file '):
                continue
            fields = line.split(' ')
            action = fields[1]
            p = line.split(' ', 8 if action == 'patch' else 4)[-1]
            self.assertFalse(p.startswith('/CiukiOS/'))  # wire paths remain logical
            actions.append(action)
            if action == 'remove':
                files.pop(p)
                continue
            size, sha = int(fields[2]), fields[3]
            count = int(fields[6]) if action == 'patch' else size
            body = payload[at:at + count]
            at += count
            if action == 'patch':
                self.assertEqual((len(files[p]), digest(files[p])), (int(fields[4]), fields[5]))
                body = make.cdl_apply(files[p], body)
            self.assertEqual((len(body), digest(body)), (size, sha))
            files[p] = body
        self.assertEqual(at, len(payload))
        self.assertEqual(header['target_identity'], digest(files['/System/SFC.LST']))
        return actions

    def case(self, native, mode, target_native=None):
        folder = self.work / f'{native}-{mode}-{target_native}'
        folder.mkdir()
        rng = random.Random(42)
        unchanged = {'/System/BOOT.CFG': b'boot pinned\n', '/System/DOS/KERNEL.SYS': b'dos pinned',
                     '/Documents/keep.txt': b'personal data', '/System/Settings/keep.cfg': b'mutable'}
        private = {'/System/Assets/private/a.bin', '/System/Assets/private/old.bin', '/System/Assets/private/new.bin'}
        old = dict(unchanged, **{'/System/VMM.ELF': b'kernel old ' + make.CAPABILITY + make.STREAM_CAPABILITY,
            '/System/fatresz': b'\x7fELFsealed resize helper old',
            '/Programs/desktop/desktop': b'\x7fELFdesktop old', '/Programs/desktop/data/old.dat': b'remove me',
            '/WINDOWS/COMMAND/ciuki-update': b'\x7fELFcommand old', '/System/Win32/test.dll': b'old dll',
            '/System/Web/nested/index.htm': b'old web', '/System/DOS/COMMAND.COM': b'old dos command',
            '/System/fonts/large.cfn': rng.randbytes(90000), '/System/Assets/large.bin': rng.randbytes(90000),
            '/System/Assets/private/a.bin': b'private old', '/System/Assets/private/old.bin': b'private remove'})
        new = dict(old)
        del new['/Programs/desktop/data/old.dat'], new['/System/Assets/private/old.bin']
        new.update({'/System/VMM.ELF': b'kernel new ' + make.CAPABILITY + make.STREAM_CAPABILITY,
            '/System/fatresz': b'\x7fELFsealed resize helper new',
            '/Programs/desktop/desktop': b'\x7fELFdesktop new', '/Programs/desktop/data/new.dat': b'added file',
            '/WINDOWS/COMMAND/ciuki-update': b'\x7fELFcommand new', '/System/Win32/test.dll': b'new dll',
            '/System/Web/nested/index.htm': b'new web', '/System/DOS/COMMAND.COM': b'new dos command',
            '/System/Assets/private/a.bin': b'private new', '/System/Assets/private/new.bin': b'private add'})
        for p in ('/System/fonts/large.cfn', '/System/Assets/large.bin'):
            new[p] = new[p][:40000] + b'changed' + new[p][40007:]
        for files, version in ((old, 'old'), (new, 'new')):
            records = {p: (digest(d), len(d)) for p, d in files.items() if p.casefold().startswith(make.UPDATE_INCLUDE)}
            files['/System/SFC.LST'] = make.sfc_list_text(records, {p.casefold() for p in private}).encode()
            helper = files['/System/fatresz']
            self.assertIn(f'{digest(helper)} {len(helper)} /System/fatresz\n'.encode(), files['/System/SFC.LST'])
            files['/System/BUILD.TXT'] = f'fixture={version}\n'.encode()
        base, rows = self.image(folder / 'base', old, native, private)
        target, _ = self.image(folder / 'target', new, native if target_native is None else target_native, private)
        records, _ = make.base_files(base, with_private=mode == 'private')
        self.assertIn('/System/Web/nested/index.htm', records)
        self.assertIn('/system/dos/command.com', {p.casefold() for p in records})
        packages = make.build_packages(target, base, folder / 'update.cup', self.key, None, self.pub,
            delta='auto' if mode == 'delta' else 'never', with_private_payloads=mode == 'private',
            max_part_bytes=105000 if mode == 'split' else None)
        self.assertEqual(len(packages) > 1, mode == 'split')
        state = dict(old)
        all_actions = []
        for part, (package, _) in enumerate(packages):
            previous = dict(state)
            if part == 0:
                # fx-isofix1: the sealed helper is covered by the signed
                # payload hash, shares the kernel's part, and cannot arm an
                # update if only its payload bytes have been corrupted.
                manifest, signature, payload = make.parse_package(package.read_bytes())
                entries = [(l.split(), l.split(' ', 8 if l.startswith('file patch ') else 4)[-1])
                           for l in manifest.decode().splitlines() if l.startswith('file ')]
                paths = [p for _, p in entries]
                self.assertIn('/System/VMM.ELF', paths)
                self.assertIn('/System/fatresz', paths)
                self.assertEqual(paths[-2:], ['/System/BUILD.TXT', '/System/SFC.LST'])
                at = len(package.read_bytes()) - len(payload)
                for fields, path in entries:
                    if path == '/System/fatresz':
                        self.assertEqual(fields[1:4], ['replace', str(len(new[path])), digest(new[path])])
                        broken = bytearray(package.read_bytes())
                        broken[at] ^= 1
                        bad = folder / 'fatresz-tampered.cup'
                        bad.write_bytes(broken)
                        self.agent(base, native, 'reject', bad, previous)
                        self.raw_tree(base, rows, previous)
                        break
                    if fields[1] != 'remove':
                        at += int(fields[6] if fields[1] == 'patch' else fields[2])
            all_actions += self.apply_model(state, package)
            self.agent(base, native, 'stage', package, previous)
            self.agent(base, native, 'apply', package, state)
            self.raw_tree(base, rows, state, set(previous) - set(state))
            # The loader's fallback remains physically accessible.
            if previous['/System/VMM.ELF'] != state['/System/VMM.ELF']:
                self.assertEqual(make.mcopy_physical(base, '/System/Rollback/System/VMM.ELF'), previous['/System/VMM.ELF'])
                self.assertEqual(state['/System/fatresz'], new['/System/fatresz'])
                self.assertEqual(make.mcopy_physical(base, views.resolve(rows, '/System/fatresz')), new['/System/fatresz'])
            self.agent(base, native, 'rollback', package, previous)
            self.raw_tree(base, rows, previous, set(state) - set(previous))
            self.agent(base, native, 'stage', package, previous)
            self.agent(base, native, 'apply', package, state)
            self.agent(base, native, 'check', package, state)
        self.assertEqual('patch' in all_actions, mode == 'delta')
        if mode != 'private':
            for p in private:
                if p in old: new[p] = old[p]
                else: new.pop(p, None)
        self.assertEqual(state, new)
        self.raw_tree(base, rows, state)
        # Extraction cache must notice that stage/apply changed the same image.
        self.assertEqual(make.mcopy_out(base, '/System/SFC.LST'), state['/System/SFC.LST'])

    def test_fatresz_and_system_files_both_layouts_full_delta_private_and_split(self):
        for native in (False, True):
            for mode in ('full', 'delta', 'private', 'split'):
                with self.subTest(native=native, mode=mode):
                    self.case(native, mode)

    def test_layouts_detected_independently(self):
        for native in (False, True):
            with self.subTest(native=native):
                self.case(native, 'full', target_native=not native)

    def test_manual_defer_atomic_group_refusal_apply_and_rollback_both_layouts(self):
        for native in (False, True):
            with self.subTest(native=native):
                folder = self.work / f'manual-defer-{native}'
                folder.mkdir()
                old = {'/System/VMM.ELF': b'kernel old ' + make.STREAM_CAPABILITY,
                       '/System/fatresz': b'\x7fELFsealed resize helper old',
                       '/Programs/desktop/desktop': b'\x7fELFdesktop old'}
                new = {p: d.replace(b'old', b'new') for p, d in old.items()}
                for files, version in ((old, 'old'), (new, 'new')):
                    records = {p: (digest(d), len(d)) for p, d in files.items()}
                    files['/System/SFC.LST'] = make.sfc_list_text(records).encode()
                    files['/System/BUILD.TXT'] = f'fixture={version}\n'.encode()
                base, rows = self.image(folder / 'base', old, native, set())
                target, _ = self.image(folder / 'target', new, native, set())
                # Both directions must fail before producing signed packages or states,
                # including with the size-driven packaging option present.
                for i, defer in enumerate(('/SYSTEM/FATRESZ', '/system/vmm.elf')):
                    rejected, state_out = folder / f'refused-{i}.cup', folder / f'refused-{i}.json'
                    with self.assertRaisesRegex(SystemExit, 'defer all changed members or none'):
                        make.build_packages(target, base, rejected, self.key, None, self.pub,
                            defer=(defer,), state_out=state_out, max_part_bytes=4096, delta='never')
                    self.assertFalse(rejected.exists())
                    self.assertFalse(state_out.exists())
                intermediate = folder / 'intermediate.json'
                first = make.build_packages(target, base, folder / 'first.cup', self.key, None, self.pub,
                    defer=('/SYSTEM/VMM.ELF', '/System/Modules/', '/system/FATRESZ'),
                    state_out=intermediate, delta='never')
                second = make.build_packages(target, intermediate, folder / 'second.cup', self.key, None,
                    self.pub, base_image_file=base, delta='never')
                self.assertEqual(len(first), 1)
                self.assertEqual(len(second), 1)
                state = dict(old)
                group = ('/System/VMM.ELF', '/System/fatresz')
                for part, (package, _) in enumerate(first + second):
                    previous = dict(state)
                    manifest, _, _ = make.parse_package(package.read_bytes())
                    paths = [l.split(' ', 4)[-1] for l in manifest.decode().splitlines() if l.startswith('file ')]
                    for p in group:
                        self.assertEqual(p in paths, part == 1)
                    self.apply_model(state, package)
                    for p in group:
                        self.assertEqual(state[p], (old if part == 0 else new)[p])
                        self.assertEqual(previous[p], old[p])
                    self.agent(base, native, 'stage', package, previous)
                    self.agent(base, native, 'apply', package, state)
                    self.raw_tree(base, rows, state)
                    self.agent(base, native, 'rollback', package, previous)
                    self.raw_tree(base, rows, previous)
                    # In particular the later package rolls back to the full old
                    # group while preserving the first package's desktop update.
                    self.agent(base, native, 'stage', package, previous)
                    self.agent(base, native, 'apply', package, state)
                    self.agent(base, native, 'check', package, state)
                self.assertEqual(state, new)
                self.raw_tree(base, rows, state)

    def test_malformed_marker_never_falls_back_to_stale_legacy_files(self):
        image, _ = self.image(self.work / 'bad-marker', {'/System/SFC.LST': b'native baseline'}, True, set())
        marker = make.mcopy_physical(image, layout.MARKER)
        stale = image.parent / 'stale'
        stale.write_bytes(b'stale baseline')
        run('mcopy', '-i', image, stale, '::/System/SFC.LST')
        self.assertEqual(make.mcopy_out(image, '/System/SFC.LST'), b'native baseline')
        replacement = image.parent / 'replacement'
        replacement.write_bytes(b'CIUKI-NATIVE-LAYOUT 1\ninvalid\nend\n')
        run('mcopy', '-o', '-i', image, replacement, '::' + layout.MARKER)
        with self.assertRaisesRegex(SystemExit, 'invalid native layout marker row'):
            make.mcopy_out(image, '/System/SFC.LST')
        replacement.write_bytes(marker)
        run('mcopy', '-o', '-i', image, replacement, '::' + layout.MARKER)
        self.assertEqual(make.mcopy_out(image, '/System/SFC.LST'), b'native baseline')


if __name__ == '__main__':
    unittest.main()
