"""fx-layout L4: layout-1 placement of the builder's payload map.

The plan is checked on its own and then end to end: a FAT32 volume populated
from it (mtools, as the builder does) is read by the production FAT/VFS code
after the production boot probe selected layout 1 from the marker.
"""
import importlib.util
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / 'build/host/native-layout'


def load(name):
    spec = importlib.util.spec_from_file_location('t_' + name, ROOT / 'scripts' / (name + '.py'))
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


image = load('native_layout_image')
views = load('native_layout_views')

LOGICAL = [
    '/system/VMM.ELF', '/system/BOOT.CFG', '/System/HWPROF.CFG', '/System/DOSBOOT.CFG', '/System/DOS/KERNEL.SYS',
    '/System/DOS/COMMAND.COM', '/system/SFC.LST', '/System/BUILD.TXT', '/system/settings/desktop.cfg',
    '/System/Settings/Hardware/display.cfg', '/system/fonts/ui.ttf', '/system/icons/computer.png',
    '/System/hwids/pci.ids', '/System/Win32/kernel32.dll', '/System/Win16/KRNL386.EXE', '/System/Security/seed.bin',
    '/System/Services/accounts', '/system/licenses/GPL-2.0.txt', '/system/boot/MBR.BIN',
    '/WINDOWS/SYSTEM/KERNEL32.DLL', '/WINDOWS/SYSTEM32/MSVCRT.DLL', '/WINDOWS/FONTS/arial.ttf', '/WINDOWS/WIN.INI',
    '/WINDOWS/USER.CRG', '/WINDOWS/SYSTEM.CRG', '/WINDOWS/COMMAND/EDIT.COM', '/WINDOWS/COMMAND/ls',
    '/WINDOWS/Start Menu/Programs/Games/Quake.lnk', '/WINDOWS/Desktop/Readme.lnk',
    '/Windows/Profiles/Default/Settings/desktop.cfg', '/Windows/Profiles/All Users/Start Menu/Programs/Tools.lnk',
    '/Programs/terminal/terminal', '/Programs/terminal/share/keys.cfg', '/Programs/files/files',
    '/Programs/setup/setup', '/Programs/ThirdParty/readme.txt', '/Program Files/Common Files/shared.dll',
    '/Program Files/Game/GAME.EXE', '/Documents/Readme.txt', '/Documents/Desktop/Welcome.lnk',
    '/Documents/Music/tune.mid', '/Documents/Pictures/ciuki.png', '/Documents/Updates/notes.txt',
    '/tmp/keep.txt', '/BOOT.CFG',
]
DIRECTORIES = {'/WINDOWS', '/WINDOWS/TEMP', '/WINDOWS/SPOOL', '/WINDOWS/COMMAND', '/WINDOWS/Application Data',
               '/WINDOWS/CRASH', '/Programs', '/Program Files', '/Program Files/Common Files', '/Documents',
               '/Documents/Music', '/tmp', '/System', '/system/settings', '/System/Update', '/System/Rollback',
               '/System/cache/wallpaper'}
BUNDLED = ['/Programs/terminal', '/Programs/files', '/Programs/setup']
NATIVE = {'/WINDOWS/COMMAND/ls'}


class NativeImageTests(unittest.TestCase):
    def plan(self, folder):
        sources = {}
        for i, logical in enumerate(LOGICAL):
            path = folder / f'f{i}'
            path.write_text(logical)
            sources[logical] = path
        native = {sources[p] for p in NATIVE}
        return sources, image.plan(sources, DIRECTORIES, bundled=BUNDLED, is_native=lambda s: s in native)

    def test_plan(self):
        with tempfile.TemporaryDirectory() as temporary:
            sources, (physical, directories, marker, report) = self.plan(Path(temporary))
        placed = report['placed']
        expect = {
            '/system/VMM.ELF': '/System/VMM.ELF', '/System/DOS/KERNEL.SYS': '/System/DOS/KERNEL.SYS',
            '/system/SFC.LST': '/CiukiOS/System/SFC.LST', '/system/settings/desktop.cfg': '/CiukiOS/System/Settings/desktop.cfg',
            '/System/hwids/pci.ids': '/CiukiOS/System/Hardware/pci.ids',
            '/WINDOWS/SYSTEM/KERNEL32.DLL': '/CiukiOS/System/Compat/Windows/SYSTEM/KERNEL32.DLL',
            '/WINDOWS/COMMAND/EDIT.COM': '/CiukiOS/System/Compat/Windows/COMMAND/EDIT.COM',
            '/WINDOWS/COMMAND/ls': '/CiukiOS/System/Commands/ls',
            '/WINDOWS/Desktop/Readme.lnk': '/CiukiOS/Shared/Desktop/Readme.lnk',
            '/Documents/Desktop/Welcome.lnk': '/CiukiOS/Shared/Desktop/Welcome.lnk',
            '/Windows/Profiles/All Users/Start Menu/Programs/Tools.lnk': '/CiukiOS/Shared/Start Menu/Programs/Tools.lnk',
            '/Programs/terminal/terminal': '/CiukiOS/System/Applications/terminal/terminal',
            '/Programs/ThirdParty/readme.txt': '/Programs/ThirdParty/readme.txt',
            '/Program Files/Game/GAME.EXE': '/Programs/Game/GAME.EXE',
            '/Documents/Music/tune.mid': '/CiukiOS/Shared/Music/tune.mid',
            '/Documents/Readme.txt': '/CiukiOS/Shared/Documents/Readme.txt',
            '/tmp/keep.txt': '/CiukiOS/System/Temp/keep.txt', '/BOOT.CFG': '/BOOT.CFG',
        }
        for logical, target in expect.items():
            self.assertEqual(placed[logical], target, logical)
        self.assertEqual(len(physical), len(LOGICAL))
        # Only pinned loader inputs stay in the anchor; nothing is left at a legacy root.
        for target in placed.values():
            top = target.split('/')[1]
            self.assertIn(top, ('CiukiOS', 'Programs', 'System', 'BOOT.CFG'), target)
            if top == 'System':
                self.assertIn(target.split('/')[2], views.PINNED, target)
        for required in image.REQUIRED:
            self.assertIn(required, directories)
        text = marker.decode('ascii')
        self.assertTrue(text.startswith('CIUKI-NATIVE-LAYOUT 1\n') and text.endswith('end\n'))
        self.assertIn('view\t/Programs/terminal\t/CiukiOS/System/Applications/terminal\n', text)
        self.assertIn('view\t/Windows/COMMAND/ls\t/CiukiOS/System/Commands/ls\n', text)
        self.assertIn('view\t/PROGRA~1\t/Programs\n', text)
        self.assertEqual(report['active_layout'], 1)
        # The kernel rule (Python twin) resolves every logical path to its file.
        rows = [tuple(r) for r in views.views()] + [
            (line.split('\t')[1], line.split('\t')[2], views.MACHINE) for line in text.splitlines() if line.startswith('view\t')]
        for logical, target in placed.items():
            self.assertEqual(views.resolve(rows, image._canonical_case(logical)).casefold(), target.casefold(), logical)

    def test_builder_provisioning_directories(self):
        # img53L: the canonical builder always stages its provisioning set
        # (build_image PROVISION_DIRECTORIES) and the native-layout assets.
        # /WINDOWS/Profiles is the profiles container, not a personal payload:
        # before the fix plan() refused it ("personal payload requires
        # committed allocation"), so no layout-1 image could be built.
        with tempfile.TemporaryDirectory() as temporary:
            a = Path(temporary) / 'a'
            a.write_text('x')
            directories = {'/System', '/System/Security', '/WINDOWS', '/WINDOWS/Profiles',
                           '/System/Assets', '/System/Assets/native-layout'}
            _, physical, marker, report = image.plan({'/System/Security/provision.seed': a}, directories)
            self.assertIn('/CiukiOS/Users', physical)
            self.assertNotIn('/WINDOWS/Profiles', physical)
            rows = [tuple(r) for r in views.views()] + [
                (line.split('\t')[1], line.split('\t')[2], views.MACHINE)
                for line in marker.decode().splitlines() if line.startswith('view\t')]
            for logical in directories:
                self.assertIn(views.resolve(rows, image._canonical_case(logical)), physical, logical)

    def test_refusals(self):
        with tempfile.TemporaryDirectory() as temporary:
            a = Path(temporary) / 'a'
            a.write_text('x')
            with self.assertRaises(ValueError):  # personal payloads need a committed allocation
                image.plan({'/Windows/Profiles/u000003e8/x': a}, set())
            with self.assertRaises(ValueError):  # two logical files, one physical place
                image.plan({'/Documents/Desktop/a.lnk': a, '/WINDOWS/Desktop/a.lnk': a}, set())
            with self.assertRaises(ValueError):
                image.plan({'/CiukiOS/Users/x/y': a}, set())

    def test_setup_helper_matches_image_planner(self):
        cd = load('build_cd')
        with tempfile.TemporaryDirectory() as temporary:
            work = Path(temporary)
            sources, _ = self.plan(work)
            # Exercise the CD helper's real ELF detection, including a native
            # command, a directory bundle and the CD-only Setup executable.
            for logical, source in sources.items():
                if logical in NATIVE or any(logical.startswith(p + '/') for p in BUNDLED):
                    source.write_bytes(b'\x7fELF' + logical.encode())
            sources.pop('/Programs/setup/setup')
            sources['/Programs/setup'] = work / 'setup'
            sources['/Programs/setup'].write_bytes(b'\x7fELFsetup')
            logical_dirs = DIRECTORIES | {'/WINDOWS/Profiles', '/System/Rollback'}
            physical, directories, marker, report = image.plan(
                sources, logical_dirs, bundled=BUNDLED,
                is_native=lambda p: p.read_bytes().startswith(b'\x7fELF'))
            # The helper consumes logical file names even when mtools supplies
            # an already-native directory inventory from the source image.
            for inventory in (logical_dirs, directories):
                with self.subTest(native_inventory=inventory is directories):
                    files = dict(sources)
                    planned, placed = cd.native_boot_payloads(files, inventory, work, 1234567890)
                    self.assertEqual({d.casefold() for d in planned}, {d.casefold() for d in directories})
                    self.assertEqual(placed, dict(report['placed'], **{image.MARKER: image.MARKER}))
                    self.assertEqual(files[image.MARKER].read_bytes(), marker)
                    self.assertEqual({placed[p]: s for p, s in files.items() if p != image.MARKER}, physical)
                    assignment = dict.fromkeys(files, 'system')
                    records, folders = cd.boot_manifest_records(
                        files, planned, {'/System': {'H', 'S'}}, assignment, placed)
                    self.assertEqual({r['path']: r['physical_path'] for r in records}, placed)
                    self.assertEqual(next(r['attributes'] for r in folders if r['path'] == '/System') & 6, 6)
                    # Logical names remain usable through the exact marker
                    # the fresh Setup transaction publishes on the destination.
                    self.assertIn(b'view\t/Programs/setup\t/CiukiOS/System/Applications/setup\n', marker)
                    self.assertNotIn('/WINDOWS', planned)
                    self.assertNotIn('/Documents', planned)

    def test_setup_helper_does_not_migrate_installed_profiles(self):
        cd = load('build_cd')
        with tempfile.TemporaryDirectory() as temporary:
            work = Path(temporary)
            source = work / 'personal'
            source.write_bytes(b'existing user data')
            files = {'/Windows/Profiles/u000003e8/Documents/save.dat': source}
            with self.assertRaisesRegex(ValueError, 'personal payload requires committed allocation'):
                cd.native_boot_payloads(files, set(), work, 1234567890)
            self.assertFalse((work / 'NATIVE.LAY').exists())
            self.assertEqual(source.read_bytes(), b'existing user data')
            self.assertEqual(len(files), 1)

    def test_configuration_selects_the_image_layout(self):
        value = json.loads((ROOT / 'config/native-layout-image.json').read_text())
        self.assertEqual(set(value), {'schema', 'image_layout'})
        self.assertIn(image.config_layout(), (0, 1))
        builder = next((ROOT / 'scripts').glob('build_imag*.py')).read_text()
        self.assertIn('if layout_image.config_layout() == 1:', builder)
        self.assertIn('populate_payloads(volume, sources, disk_directories, placed)', builder)
        self.assertIn('check_payloads(candidate, disk_payloads, disk_directories)', builder)

    @unittest.skipUnless(shutil.which('mkfs.fat') and shutil.which('mcopy'), 'requires dosfstools and mtools')
    def test_kernel_reads_the_placed_tree(self):
        OUT.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=OUT) as temporary:
            work = Path(temporary)
            sources, (_, directories, marker, report) = self.plan(work)
            volume = work / 'native.img'
            with volume.open('wb') as stream:
                stream.truncate(64 * 1024 * 1024)
            quiet = dict(check=True, stdout=subprocess.DEVNULL)
            subprocess.run(['mkfs.fat', '--invariant', '-F', '32', '-S', '512', '-s', '1', '-f', '2', '-n', 'CIUKIOS', str(volume)], **quiet)
            made = set()
            for directory in sorted(directories, key=lambda p: (p.count('/'), p)):
                if directory.casefold() not in made:
                    made.add(directory.casefold())
                    subprocess.run(['mmd', '-i', str(volume), '::' + directory], **quiet)
            for logical, source in sources.items():
                subprocess.run(['mcopy', '-i', str(volume), str(source), '::' + report['placed'][logical]], **quiet)
            (work / 'NATIVE.LAY').write_bytes(marker)
            subprocess.run(['mcopy', '-i', str(volume), str(work / 'NATIVE.LAY'), '::' + image.MARKER], **quiet)
            subprocess.run(['mattrib', '-i', str(volume), '+h', '+s', '::' + image.ANCHOR], **quiet)
            listing = work / 'logical.txt'
            # Each file holds its own logical name.
            listing.write_text(''.join(p + '\n' for p in LOGICAL))
            program = work / 'native_image_test'
            kernel = [ROOT / 'src/kernel/fs' / name for name in (
                'fs_port.c', 'blkreq.c', 'cache.c', 'path.c', 'fat.c', 'vfs.c', 'fs_ro.c', 'iso9660.c',
                'native_namespace.c', 'native_activation.c')]
            subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                            '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections',
                            '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                            '-DFS_HOST', '-D_POSIX_C_SOURCE=200809L', '-pthread',
                            '-I', str(ROOT / 'src/kernel/include'), '-I', str(ROOT / 'src/kernel/fs'),
                            '-I', str(ROOT / 'tests/host/fs'),
                            str(ROOT / 'tests/host/fs/native_image_test.c'), str(ROOT / 'tests/host/fs/fake.c'),
                            str(ROOT / 'src/kernel/lib/sha256.c'), *map(str, kernel), '-o', str(program)], check=True)
            result = subprocess.run([str(program), str(volume), str(listing)], capture_output=True, text=True,
                                    timeout=300, env=dict(os.environ, TMPDIR=str(work)))
            print(result.stdout, end='')
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn('L4 native image:', result.stdout)


if __name__ == '__main__':
    unittest.main()
