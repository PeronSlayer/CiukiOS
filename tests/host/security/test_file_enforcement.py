"""H04: every file, handle and mapping entry point enforces the retained subject.

Links the production native syscalls/fd table/POSIX namespace, the legacy
VFS tables, the Win32 drive service, executable snapshots and the
managed-volume policy/OWNER code on the real FAT/VFS (fake block device,
in-memory OWNER blobs, stub Win32 handle table). A source census checks
that no user frontend calls the kernel-internal (PX_KERNEL) entry points.
"""
import os
import runpy
from pathlib import Path
import re
import subprocess
import unittest

ROOT = Path(__file__).resolve().parents[3]
OUT = ROOT / 'build/host/security'
FAT = OUT / 'fat-file-enforcement'   # fx-redssys: a private set; fake.c writes the images in place
OWNER = [f'src/kernel/fs/{name}.c' for name in (
    'owner', 'owner_wire', 'owner_store', 'owner_checkpoint', 'owner_roots', 'owner_vfs',
    'security_policy', 'security_path')]


class FileEnforcementTests(unittest.TestCase):
    def test_production_enforcement(self):
        self.run_enforcement('address,undefined')

    def test_production_enforcement_ubsan(self):
        self.run_enforcement('undefined')

    def test_desktop_operations(self):
        """fx-deskbasics: a standard user's and an administrator's desktop
        session through the merged view, the Files model and the policy."""
        self.run_desktop_operations('address,undefined')

    def test_desktop_operations_ubsan(self):
        self.run_desktop_operations('undefined')

    def run_desktop_operations(self, sanitizers):
        program = self.build(sanitizers, 'file_enforcement_desktop')
        locale = OUT / 'desktop-locale'
        subprocess.run(['python3', '-B', str(ROOT / 'scripts/l10n.py'), 'compile', '--out', str(locale)], check=True, capture_output=True)
        for mode in ('--desktop-standard', '--desktop-administrator'):
            for language in ('en_US', 'it_IT.UTF-8'):
                with self.subTest(mode=mode, language=language):
                    # A failed assertion can precede the device's undo tail.
                    # Each session therefore starts with fresh host fixtures.
                    subprocess.run(['python3', '-B', str(ROOT / 'tests/host/fs/fixtures.py'), '--out', str(FAT)], check=True, capture_output=True)
                    env = {k:v for k,v in os.environ.items() if k not in ('LC_ALL', 'LANG')}
                    env.update(TMPDIR=str(OUT), LC_MESSAGES=language, CIUKI_LOCALE_DIR=str(locale))
                    result = subprocess.run([str(program), str(FAT / 'fat32.img'),
                                             str(FAT / 'fat16.img'), mode],
                                            env=env, capture_output=True, text=True, timeout=300)
                    print(result.stdout, end='')
                    self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                    self.assertIn('PASS production shell/policy', result.stdout)

    def build(self, sanitizers, name='file_enforcement'):
        OUT.mkdir(parents=True, exist_ok=True)
        env = dict(os.environ, TMPDIR=str(OUT))
        subprocess.run(['python3', '-B', str(ROOT / 'tests/host/fs/fixtures.py'), '--out', str(FAT)], check=True, env=env)
        sources = ['tests/host/security/file_enforcement_test.c', 'tests/host/proc/signal_legacy.c',
                   'tests/host/proc/media_legacy.c', 'tests/host/proc/desktop_legacy.c',
                   'src/kernel/fs/fs_port.c', 'src/kernel/fs/blkreq.c', 'src/kernel/fs/cache.c',
                   'src/kernel/fs/path.c', 'src/kernel/fs/fat.c', 'src/kernel/fs/vfs.c',
                   'src/kernel/fs/fs_ro.c', 'src/kernel/fs/iso9660.c', 'tests/host/fs/fake.c',
                   'src/kernel/probes/f2_probes_files.c', 'src/kernel/lib/sha256.c',
                   'apps/files/model.c', 'apps/files/transfer.c', *OWNER]
        shell_sources = ['tests/host/security/desktop_shell_test.c', 'tests/host/desktop/fake.c',
                         *(f'apps/desktop/{n}.c' for n in ('client', 'protocol', 'input', 'compositor', 'theme', 'shell', 'autoplay', 'autoplay_content', 'settings', 'power_policy', 'wallpaper', 'keymap', 'folder')),
                         *(f'apps/libdeskui/{n}.c' for n in ('draw', 'widgets', 'list', 'menu', 'dialog', 'controls', 'commdlg', 'textarea', 'icons', 'icon_map', 'iconx', 'fileicon'))]
        objects = []
        if 'desktop' not in name:
            shell_sources = []
        icon_flags = runpy.run_path(str(ROOT / 'tests/host/desktop/icon_assets.py'))['defines']()
        for i, source in enumerate(shell_sources):
            obj = OUT / f'{name}-shell-{i}.o'
            subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                            '-ffunction-sections', '-fdata-sections', '-D_POSIX_C_SOURCE=200809L',
                            f'-fsanitize={sanitizers}', '-fno-sanitize-recover=all', *icon_flags,
                            *(['-Dfake_reset=shell_fake_reset'] if source in ('tests/host/security/desktop_shell_test.c', 'tests/host/desktop/fake.c') else []),
                            '-include', str(ROOT / 'tests/host/desktop/replay_base.h'),
                            '-I', str(ROOT / 'apps/desktop'), '-I', str(ROOT / 'src/kernel/include'),
                            '-c', str(ROOT / source), '-o', str(obj)], check=True, env=env)
            objects.append(str(obj))
        program = OUT / name
        subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                        '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections',
                        f'-fsanitize={sanitizers}', '-fno-sanitize-recover=all',
                        '-DFS_HOST', '-D_POSIX_C_SOURCE=200809L', '-pthread',
                        *(['-DCIUKI_SHELL_POLICY'] if shell_sources else []),
                        '-I', str(ROOT / 'src/kernel/include'), '-I', str(ROOT / 'src/kernel/fs'),
                        *[str(ROOT / s) for s in sources], *objects, '-o', str(program)], check=True, env=env)
        return program

    def run_enforcement(self, sanitizers):
        env = dict(os.environ, TMPDIR=str(OUT))
        program = self.build(sanitizers)
        result = subprocess.run([str(program), str(FAT / 'fat32.img'),
                                 str(FAT / 'fat16.img')],
                                env=env, capture_output=True, text=True, timeout=300)
        print(result.stdout, end='')
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn('H04 file enforcement', result.stdout)
        self.assertIn('fx-ota ssh H04 remote administrator token:', result.stdout)
        self.assertIn('fx-sshfix H04 REMOTE session member:', result.stdout)
        self.assertIn('H04 fx-instacc round 6 restart pins:', result.stdout)   # third review, items 1 and 3
        self.assertIn('H04 fx-inuse:', result.stdout)   # folder moves refused only by real holders
        self.assertIn('H04 fx-inuse round 3 restart pins:', result.stdout)   # defrag skips pins, migration carries them

    def test_frontend_census(self):
        """User frontends reach files only through subject-attributed calls."""
        kernel_only = re.compile(r'\bpx_(open|mkdir|remove|rename|file_info_set)_locked\(')
        frontends = ['src/kernel/proc/syscalls_file.c', 'src/kernel/proc/win32/files.c',
                     'src/kernel/proc/win32/loader.c', 'src/kernel/proc/win32/process.c',
                     'src/kernel/proc/win32/sections.c', 'src/kernel/proc/win32/personality.c']
        for name in frontends:
            text = (ROOT / name).read_text()
            self.assertIsNone(kernel_only.search(text), name)
            self.assertNotIn('px_resolve_locked(', text, name)
        fdtable = (ROOT / 'src/kernel/proc/fdtable.c').read_text()
        self.assertIn('px_open_as_locked(cwd->space, cwd, path, flags, d, px_process_subject(p))', fdtable)
        for symbol in ('int file_description_authorize_locked(', 'int security_exec_open(',
                       'int file_image_open_as(', 'int file_image_authorize('):
            self.assertIn(symbol, fdtable)
        sections = (ROOT / 'src/kernel/proc/win32/sections.c').read_text()
        self.assertEqual(sections.count('section_authorize('), 3)
        loader = (ROOT / 'src/kernel/proc/win32/loader.c').read_text()
        self.assertIn('file_image_authorize(p->cwd, p->subject, native)', loader)
        vfs = (ROOT / 'src/kernel/fs/vfs.c').read_text()
        # fx-lfn: both public open entry points delegate to open_claim(), which authorizes.
        for function in ('int vfs_open_claim(', 'int vfs_open_lfn_claim('):
            body = vfs[vfs.index(function):]
            body = body[:body.index('\n}\n')]
            self.assertIn('return open_claim(', body, function)
        # img53L: vfs_rename and vfs_rename_relocate delegate to rename_entry().
        for function in ('int vfs_rename(', 'int vfs_rename_relocate('):
            line = vfs[vfs.index(function):].split('\n', 1)[0]
            self.assertIn('return rename_entry(', line, function)
        # fx-lfn: vfs_find_first delegates to the scan, which authorizes. fx-bigfolders: vfs_find_first,
        # vfs_find_first_at (a Win32 find handle's retained walk position) and vfs_find_first_scan all delegate to
        # find_first_scan(), which authorizes.
        for function in ('int vfs_find_first(', 'int vfs_find_first_at(', 'int vfs_find_first_scan('):
            body = vfs[vfs.index(function):]
            self.assertIn('return find_first_scan(', body[:body.index('}\n') + 1], function)
        # fx-ntfsreparse: an entry may first rewrite its path through NTFS junctions and symbolic links
        # (reparse_rewrite); it then hands the rewritten path only to these functions, and each authorizes.
        delegates = {'static int open_claim(': ('open_claim_path(',), 'int vfs_stat(': ('stat_path(',),
                     'static int metadata(': ('metadata_path(',), 'int find_first_scan(': ('find_first_path(',),
                     'static int remove_path(': ('remove_link_path(',), 'int vfs_mkdir(': ('mkdir_path(',),
                     'static int rename_entry(': ('rename_path(',), 'int vfs_chdir(': ('chdir_link(', 'chdir_path(')}

        def authorizes(body):
            return 'table_authorize(' in body or 'px_table_rename_locked' in body

        for function, inner in delegates.items():
            body = vfs[vfs.index(function):]
            body = body[:body.index('\n}\n')]
            if 'reparse_rewrite(' not in body:
                self.assertTrue(authorizes(body), function)
                continue
            calls = set(re.findall(r'\b(\w+_path|chdir_link)\(', body.split('\n', 1)[1]))
            self.assertEqual(calls, {name[:-1] for name in inner}, function)
            for name in inner:
                found = re.search(r'^static (?:__attribute__\(\(noinline\)\) )?int ' + re.escape(name) + r'[^;{]*\{',
                                  vfs, re.M)
                self.assertIsNotNone(found, name)
                definition = vfs[found.start():]
                self.assertTrue(authorizes(definition[:definition.index('\n}\n')]), name)


if __name__ == '__main__':
    unittest.main()
