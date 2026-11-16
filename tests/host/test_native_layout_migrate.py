"""fx-layout L6 (host): layout-0 installed systems migrate to layout 1.

Fixture: a real FAT32 system volume shaped like an installed image (three
accounts with desktop files, Start menu entries, saves, application data and
settings; bundled and third-party programs; games on C: and on a separate E:
volume). The planner's moves are executed with mtools; a cut is injected after
every step, the run is resumed by planning again, and a rollback is taken from
every cut. The migrated volume is then read by the production boot probe and
table resolver: every pre-migration path still reaches its file.
The kernel executor (journalled relocation, lane L2) is not exercised here.
"""
import hashlib
import importlib.util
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
    spec = importlib.util.spec_from_file_location('m_' + name, ROOT / 'scripts' / (name + '.py'))
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


migrate = load('native_layout_migrate')
image = migrate.image

ACCOUNTS = {'/Windows/Profiles/u000003e8': (1000, 'CiukiAdministrator'),
            '/Windows/Profiles/u000003e9': (1001, 'CiukiUser'),
            '/Windows/Profiles/u000001f5': (501, 'Guest')}
BUNDLED = ['/Programs/terminal', '/Programs/files', '/Programs/desktop']
PERSONAL = ['Documents/notes.txt', 'Documents/recent.lst', 'Documents/Desktop/Quake III.lnk', 'Documents/Desktop/Readme.txt',
            'Documents/Saves/DOOM/DOOMSAV0.DSG', 'Documents/Pictures/ciuki.png', 'Documents/Music/song.mid',
            'Documents/weird name (1).txt', 'Application Data/Telegram Desktop/tdata/key_datas',
            'Application Data/Telegram Desktop/tdata/D877F783D5D3EF8C/map0',
            'Local Settings/Application Data/CiukiOS/Logs/desktop.log', 'Local Settings/Temp/setup.tmp',
            'Temporary Internet Files/index.dat', 'Cookies/site.txt', 'History/history.dat',
            'Settings/desktop.cfg', 'Settings/Registry/USER.CRG', 'Settings/DOS/DOOM/DEFAULT.CFG',
            'Start Menu/Programs/My Game.lnk', 'Favorites/CiukiOS.url', 'USER.CRG']
SYSTEM = ['/System/VMM.ELF', '/System/BOOT.CFG', '/System/HWPROF.CFG', '/System/DOSBOOT.CFG', '/System/DOS/KERNEL.SYS',
          '/System/DOS/COMMAND.COM', '/System/Rollback/System/VMM.ELF', '/System/SFC.LST', '/System/BUILD.TXT',
          '/System/Settings/desktop.cfg', '/System/Settings/Hardware/display.cfg', '/System/Settings/users.dat',
          '/System/Security/accounts.db', '/System/Security/Owner/commit.0', '/System/Registry/SYSTEM.CRG',
          '/System/Logs/BOOT.LOG', '/System/Fonts/ui.ttf', '/System/hwids/pci.ids', '/System/Win32/kernel32.dll',
          '/System/Win16/KRNL386.EXE', '/System/Drivers/display.drv', '/System/Assets/native-layout/payload-map.json',
          '/Windows/SYSTEM/KERNEL32.DLL', '/Windows/SYSTEM/DDRAW.DLL', '/Windows/FONTS/arial.ttf', '/Windows/WIN.INI',
          '/Windows/SYSTEM.INI', '/Windows/USER.CRG', '/Windows/COMMAND/EDIT.COM', '/Windows/GAME.INI',
          '/Windows/Start Menu/Programs/Games/Quake III Arena.lnk', '/Windows/Desktop/Shared Readme.lnk',
          '/Windows/Profiles/Default/Settings/desktop.cfg', '/Windows/Profiles/All Users/Start Menu/Programs/Tools.lnk',
          '/Programs/terminal/terminal', '/Programs/files/files', '/Programs/desktop/desktop', '/Programs/desktop/theme.cfg',
          '/Programs/NetSurfExtra/readme.txt', '/Program Files/Quake III Arena/quake3.exe',
          '/Program Files/Quake III Arena/baseq3/pak0.pk3', '/Program Files/Common Files/InstallShield/engine.dll',
          '/Documents/Updates/notes.txt', '/Documents/Desktop/Welcome.lnk', '/Documents/Music/tune.mid',
          '/GAMES/DOOM/DOOM.EXE', '/GAMES/DOOM/DOOM1.WAD', '/GAMES/DOOM/DEFAULT.CFG', '/tmp/keep.txt',
          '/RECYCLER/u000003e9/INFO2', '/BOOT.CFG']
FILES = SYSTEM + [root + '/' + leaf for root in ACCOUNTS for leaf in PERSONAL]
EMPTY = ['/Windows/TEMP', '/Windows/Application Data', '/Windows/SPOOL', '/System/Update',
         '/Windows/Profiles/u000001f5/Documents/Desktop/Empty Folder']


def run(*command):
    subprocess.run([str(c) for c in command], check=True, stdout=subprocess.DEVNULL)


@unittest.skipUnless(shutil.which('mkfs.fat') and shutil.which('mmove'), 'requires dosfstools and mtools')
class MigrationTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        OUT.mkdir(parents=True, exist_ok=True)
        cls.temporary = tempfile.TemporaryDirectory(dir=OUT)
        cls.work = Path(cls.temporary.name)
        cls.base = cls.work / 'installed.img'
        with cls.base.open('wb') as stream:
            stream.truncate(getattr(cls, 'fixture_mib', 40) * 1024 * 1024)
        run('mkfs.fat', '--invariant', '-F', '32', '-S', '512', '-s', '1', '-f', '2', '-n', 'CIUKIOS', cls.base)
        made = set()

        def directory(path):
            parts = path.split('/')
            for i in range(2, len(parts) + 1):
                d = '/'.join(parts[:i])
                if d.casefold() not in made:
                    made.add(d.casefold())
                    run('mmd', '-i', cls.base, '::' + d)

        source = cls.work / 'payload'
        for path in FILES:
            directory(path.rsplit('/', 1)[0]) if path.count('/') > 1 else None
            source.write_text(path)
            run('mcopy', '-i', cls.base, source, '::' + path)
        for path in EMPTY:
            directory(path)
        cls.other = cls.work / 'games-e.img'  # E:, never touched
        with cls.other.open('wb') as stream:
            stream.truncate(32 * 1024 * 1024)
        run('mkfs.fat', '--invariant', '-F', '16', '-n', 'GAMES', cls.other)
        run('mmd', '-i', cls.other, '::/DUKE3D')
        source.write_text('E:/DUKE3D/DUKE3D.EXE')
        run('mcopy', '-i', cls.other, source, '::/DUKE3D/DUKE3D.EXE')
        cls.other_sha = hashlib.sha256(cls.other.read_bytes()).hexdigest()
        cls.original = sorted(migrate.scan(cls.base))

    @classmethod
    def tearDownClass(cls):
        cls.temporary.cleanup()

    def copy(self, name='volume.img'):
        target = self.work / name
        subprocess.run(['cp', '--sparse=always', str(self.base), str(target)], check=True)
        return target

    def test_plan_is_deterministic_typed_and_complete(self):
        plan = migrate.plan_volume(self.base, ACCOUNTS, BUNDLED)
        self.assertEqual(plan.blockers, [])
        again = migrate.plan_volume(self.base, ACCOUNTS, BUNDLED)
        self.assertEqual(migrate.report(plan), migrate.report(again))
        moves = {source: target for kind, source, *rest in plan.operations if kind == 'move' for target in rest}
        expect = {
            '/Windows/Profiles/u000003e9/Documents/recent.lst': '/CiukiOS/Users/CiukiUser/Recent/recent.lst',
            '/Windows/Profiles/u000003e9/Documents/Desktop': '/CiukiOS/Users/CiukiUser/Desktop',
            '/Windows/Profiles/u000003e9/Application Data': '/CiukiOS/Users/CiukiUser/AppData/Roaming',
            '/Windows/Profiles/u000003e9/Local Settings/Temp': '/CiukiOS/Users/CiukiUser/AppData/Local/Temp',
            '/Windows/Profiles/u000003e9/Settings': '/CiukiOS/Users/CiukiUser/Settings',
            '/Windows/Profiles/u000003e8/Start Menu': '/CiukiOS/Users/CiukiAdministrator/Start Menu',
            '/Windows/Profiles/u000001f5/Documents/Pictures': '/CiukiOS/Users/Guest/Pictures',
            '/Windows/Profiles/All Users/Start Menu': '/CiukiOS/Shared/Start Menu',
            '/Windows/Profiles/Default': '/CiukiOS/System/Profiles/Default',
            '/Windows/SYSTEM': '/CiukiOS/System/Compat/Windows/SYSTEM',
            '/Programs/terminal': '/CiukiOS/System/Applications/terminal',
            '/Program Files/Quake III Arena': '/Programs/Quake III Arena',
            '/System/Security': '/CiukiOS/System/Security',
            '/Documents/Desktop/Welcome.lnk': '/CiukiOS/Shared/Desktop/Welcome.lnk',  # merged into the shared Desktop
        }
        for source, target in expect.items():
            self.assertEqual(moves.get(source), target, source)
        # Games outside managed roots, third-party programs, the recycler and loader inputs do not move.
        for kind, source, *rest in plan.operations:
            self.assertFalse(source.casefold().startswith(('/games', '/recycler', '/system/dos', '/system/rollback',
                                                           '/programs/netsurfextra')), (kind, source))
            self.assertNotIn(source.casefold(), ('/system/vmm.elf', '/system/boot.cfg', '/boot.cfg'))
        rows = dict(plan.rows)
        self.assertEqual(rows['/Windows/Profiles/u000003e9'], '/CiukiOS/Users/CiukiUser')
        self.assertEqual(rows['/Windows/Profiles/u000003e9/Documents/Desktop'], '/CiukiOS/Users/CiukiUser/Desktop')
        self.assertEqual(rows['/Programs/desktop'], '/CiukiOS/System/Applications/desktop')
        # A dry run changes nothing.
        self.assertEqual(sorted(migrate.scan(self.base)), self.original)

    def test_blockers_stop_before_any_move(self):
        entries = list(self.original)
        unowned = migrate.Plan(entries + [('/Windows/Profiles/u000003ea', True), ('/Windows/Profiles/u000003ea/x.txt', False)],
                               ACCOUNTS, BUNDLED).run()
        self.assertEqual([b['code'] for b in unowned.blockers], ['unowned-profile'])
        self.assertEqual(unowned.operations, [])
        # Two different shared Desktop objects with one name: neither is overwritten.
        occupied = migrate.Plan(entries + [('/Windows/Desktop/Welcome.lnk', False)], ACCOUNTS, BUNDLED).run()
        self.assertEqual([(b['code'], b['target']) for b in occupied.blockers], [('occupied', '/CiukiOS/Shared/Desktop/Welcome.lnk')])
        self.assertEqual(occupied.operations, [])
        recent = migrate.Plan(entries + [('/Windows/Profiles/u000003e9/Recent', True),
                                         ('/Windows/Profiles/u000003e9/Recent/recent.lst', False)],
                              ACCOUNTS, BUNDLED).run()
        self.assertTrue(any(b['code'] == 'occupied' and b['target'] ==
                            '/CiukiOS/Users/CiukiUser/Recent/recent.lst' for b in recent.blockers))
        self.assertEqual(recent.operations, [])
        # A directory called recent.lst is ordinary user data, not the index.
        folder = migrate.Plan([('/Windows/Profiles/u000003e9/Documents/recent.lst', True),
                               ('/Windows/Profiles/u000003e9/Documents/recent.lst/keep.txt', False)], ACCOUNTS, BUNDLED)
        self.assertEqual(folder.target('/Windows/Profiles/u000003e9/Documents/recent.lst'),
                         '/CiukiOS/Users/CiukiUser/Documents/recent.lst')
        # A third-party program named like a bundled one would be merged into the system's: refused.
        collision = migrate.Plan(entries + [('/Program Files/NetSurfExtra', True), ('/Program Files/NetSurfExtra/readme.txt', False)],
                                 ACCOUNTS, BUNDLED).run()
        self.assertEqual([b['code'] for b in collision.blockers], ['occupied'])

    def test_every_cut_resumes_to_the_same_volume_and_rolls_back(self):
        scratch = self.work / 'marker.tmp'
        reference = self.copy('reference.img')
        journal = []
        self.assertTrue(migrate.migrate(reference, ACCOUNTS, BUNDLED, scratch, journal=journal))
        final = sorted(migrate.scan(reference))
        marker = migrate._read(reference, image.MARKER)
        steps = len(journal) + 1  # the staged views, then each tree operation
        self.assertGreater(steps, 60)
        self.assertEqual(migrate.plan_volume(reference, ACCOUNTS, BUNDLED).operations, [])  # idempotent
        self.assertTrue(migrate.migrate(reference, ACCOUNTS, BUNDLED, scratch))
        # Full rollback of the committed volume.
        migrate.rollback(reference, journal)
        self.assertEqual(sorted(migrate.scan(reference)), self.original)
        resumed = rolled = 0
        for cut in range(steps + 1):
            volume = self.copy()
            partial = []
            self.assertFalse(migrate.migrate(volume, ACCOUNTS, BUNDLED, scratch, stop_after=cut, journal=partial))
            self.assertIsNone(migrate._read(volume, image.MARKER))  # never committed by a cut run
            again = []
            self.assertTrue(migrate.migrate(volume, ACCOUNTS, BUNDLED, scratch, journal=again), cut)
            self.assertEqual(sorted(migrate.scan(volume)), final, cut)
            self.assertEqual(migrate._read(volume, image.MARKER), marker, cut)
            resumed += 1
            # A second cut during the resumed run, then the inverse of everything executed.
            volume = self.copy()
            partial = []
            migrate.migrate(volume, ACCOUNTS, BUNDLED, scratch, stop_after=cut, journal=partial)
            migrate.migrate(volume, ACCOUNTS, BUNDLED, scratch, stop_after=max(1, cut // 2), journal=partial)
            migrate.rollback(volume, partial)
            self.assertEqual(sorted(migrate.scan(volume)), self.original, cut)
            for path in ('/Windows/Profiles/u000003e9/Application Data/Telegram Desktop/tdata/key_datas', '/GAMES/DOOM/DOOM1.WAD'):
                self.assertEqual(migrate._read(volume, path), path.encode(), cut)
            rolled += 1
        self.assertEqual(hashlib.sha256(self.other.read_bytes()).hexdigest(), self.other_sha)
        print(f'L6 host migration: {steps} steps; {resumed} cuts resumed to the reference volume; {rolled} cut-and-recut runs rolled back to the installed tree')

    def test_files_created_after_the_trial_survive_the_rollback(self):
        scratch = self.work / 'marker2.tmp'
        volume = self.copy('trial.img')
        journal = []
        self.assertTrue(migrate.migrate(volume, ACCOUNTS, BUNDLED, scratch, journal=journal))
        source = self.work / 'new'
        source.write_text('saved after the trial')
        run('mcopy', '-i', volume, source, '::/CiukiOS/Users/CiukiUser/Documents/Saves/DOOM/DOOMSAV1.DSG')
        run('mcopy', '-i', volume, source, '::/CiukiOS/Users/CiukiUser/Desktop/New after trial.txt')
        migrate.rollback(volume, journal)
        self.assertEqual(migrate._read(volume, '/Windows/Profiles/u000003e9/Documents/Saves/DOOM/DOOMSAV1.DSG'), b'saved after the trial')
        self.assertEqual(migrate._read(volume, '/Windows/Profiles/u000003e9/Documents/Desktop/New after trial.txt'), b'saved after the trial')
        listing = sorted(migrate.scan(volume))
        self.assertEqual([e for e in listing if e not in self.original],
                         [('/Windows/Profiles/u000003e9/Documents/Desktop/New after trial.txt', False),
                          ('/Windows/Profiles/u000003e9/Documents/Saves/DOOM/DOOMSAV1.DSG', False)])
        self.assertEqual([e for e in self.original if e not in listing], [])

    KERNEL = ('fs_port.c', 'blkreq.c', 'cache.c', 'path.c', 'fat.c', 'vfs.c', 'fs_ro.c', 'iso9660.c',
              'native_namespace.c', 'native_activation.c', 'native_plan.c')

    def build(self, name):
        program = self.work / name
        if not program.exists():
            subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                            '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections',
                            '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                            '-DFS_HOST', '-D_POSIX_C_SOURCE=200809L', '-pthread',
                            '-I', str(ROOT / 'src/kernel/include'), '-I', str(ROOT / 'src/kernel/fs'),
                            '-I', str(ROOT / 'tests/host/fs'),
                            str(ROOT / 'tests/host/fs' / (name + '.c')), str(ROOT / 'tests/host/fs/fake.c'),
                            str(ROOT / 'src/kernel/lib/sha256.c'),
                            *[str(ROOT / 'src/kernel/fs' / k) for k in self.KERNEL], '-o', str(program)], check=True)
        return program

    def kernel_plan(self, volume, mode):
        program = self.build('native_plan_test')
        accounts = self.work / 'accounts.txt'
        accounts.write_text(''.join(f'{uid} {old} {migrate.USERS}/{folder}\n' for old, (uid, folder) in ACCOUNTS.items()))
        bundled = self.work / 'bundled.txt'
        bundled.write_text(''.join(entry + '\n' for entry in BUNDLED))
        result = subprocess.run([str(program), str(volume), str(accounts), str(bundled), mode], capture_output=True,
                                text=True, timeout=300, env=dict(os.environ, TMPDIR=str(self.work)))
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        return [tuple(line.split('\t')) for line in result.stdout.splitlines()]

    def test_kernel_planner_is_the_host_planner(self):
        """The kernel's next operation equals the host plan's first one on every intermediate tree."""
        subprocess.run([sys.executable, '-B', str(ROOT / 'scripts/native_layout_migrate.py'), '--check'], check=True)
        fold = lambda row: tuple(x.casefold() for x in row)
        # Dry run: no blocker, and the same view rows.
        rows = self.kernel_plan(self.base, 'check')
        host = migrate.plan_volume(self.base, ACCOUNTS, BUNDLED)
        self.assertEqual(sorted(fold(r[1:]) for r in rows if r[0] == 'ROW'), sorted(fold(r) for r in host.rows))
        self.assertEqual([r for r in rows if r[0] != 'ROW'], [])
        volume = self.copy('oracle.img')
        steps = 0
        while True:
            operations = migrate.plan_volume(volume, ACCOUNTS, BUNDLED).operations
            kernel = self.kernel_plan(volume, 'next')
            self.assertEqual(len(kernel), 1, kernel)
            if not operations:
                self.assertEqual(kernel[0], ('DONE',))
                break
            self.assertEqual(fold(kernel[0]), fold(operations[0]), steps)
            migrate.apply(volume, operations[0])
            steps += 1
        self.assertGreater(steps, 100)
        print(f'L6 kernel planner: {steps} operations, each equal to the host plan on the current tree')

    def test_kernel_planner_reports_the_host_blockers(self):
        cases = (('/Windows/Profiles/u000003ea/x.txt', 3, '/windows/profiles/u000003ea'),
                 ('/Windows/Desktop/Welcome.lnk', 1, None),
                 ('/Program Files/NetSurfExtra/readme.txt', 1, None))
        source = self.work / 'extra'
        source.write_text('x')
        for path, code, where in cases:
            volume = self.copy('blocked.img')
            parent = path.rsplit('/', 1)[0]
            if not any(p.casefold() == parent.casefold() for p, _ in self.original):
                run('mmd', '-i', volume, '::' + parent)
            run('mcopy', '-i', volume, source, '::' + path)
            self.assertNotEqual(migrate.plan_volume(volume, ACCOUNTS, BUNDLED).blockers, [])
            rows = self.kernel_plan(volume, 'check')
            self.assertEqual([r[0] for r in rows], ['BLOCK'], path)
            self.assertEqual(int(rows[0][1]), code, path)
            if where:
                self.assertEqual(rows[0][2].casefold(), where)

    def test_kernel_reads_the_migrated_volume_by_its_old_names(self):
        scratch = self.work / 'marker3.tmp'
        volume = self.copy('kernel.img')
        self.assertTrue(migrate.migrate(volume, ACCOUNTS, BUNDLED, scratch))
        listing = self.work / 'logical.txt'
        listing.write_text(''.join(path + '\n' for path in FILES))
        program = self.work / 'native_image_test'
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
                                timeout=300, env=dict(os.environ, TMPDIR=str(self.work)))
        print(result.stdout, end='')
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn(f'{len(FILES)} logical builder paths reach their placed files', result.stdout)


if __name__ == '__main__':
    unittest.main()
