"""fx-joliet83: Joliet CD entries expose their ECMA-119 primary names as 8.3 aliases."""
import os
import re
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
BLOCK = 2048
SHORT = re.compile(r'^[A-Z0-9_$~!#%&()@^`{}-]{1,8}(\.[A-Z0-9_$~!#%&()@^`{}-]{1,3})?$')
FILES = {
    'Long Directory Name/A very long file name.text': b'alpha\n',
    'Long Directory Name/Another Deep Folder/Second long file name.dat': b'beta\n',
    'Long Directory Name/Another Deep Folder/Third.long.name.here': b'gamma\n',
    'Docs/readme.txt': b'readme\n',
    'Docs/Readme Two.txt': b'readme two\n',
    'Docs/empty file with long name.txt': b'',
    'Setup.exe': b'MZ setup\n',
    'Café/Grüße nach lange.txt': b'umlaut\n',
}


def pvd_tree(data):
    """Independent walk of the primary hierarchy: {extent: path} of files and the dir paths."""
    pvd = None
    for lba in range(16, 40):
        d = data[lba * BLOCK:(lba + 1) * BLOCK]
        if d[1:6] == b'CD001' and d[0] == 1: pvd = lba * BLOCK
        if d[0] == 255: break
    files, dirs = {}, set()

    def walk(rec, path):
        base = int.from_bytes(data[rec + 2:rec + 6], 'little') * BLOCK
        size = int.from_bytes(data[rec + 10:rec + 14], 'little')
        off = 0
        while off < size:
            at = base + off; n = data[at]
            if not n: off = (off // BLOCK + 1) * BLOCK; continue
            off += n
            idl = data[at + 32]; ident = data[at + 33:at + 33 + idl]
            if idl == 1 and ident[0] <= 1: continue
            name = ident.decode('ascii'); isdir = bool(data[at + 25] & 2)
            if not isdir:
                name = name.split(';')[0]
                name = name[:-1] if name.endswith('.') else name
            full = path + '/' + name
            if isdir: dirs.add(full); walk(at, full)
            else: files[int.from_bytes(data[at + 2:at + 6], 'little')] = full
    walk(pvd + 156, '')
    return files, dirs


def joliet_files(data):
    """{extent: long path} of the Joliet hierarchy."""
    svd = None
    for lba in range(16, 40):
        d = data[lba * BLOCK:(lba + 1) * BLOCK]
        if d[0] == 2 and d[88:91] == b'%/E': svd = lba * BLOCK
        if d[0] == 255: break
    out = {}

    def walk(rec, path):
        base = int.from_bytes(data[rec + 2:rec + 6], 'little') * BLOCK
        size = int.from_bytes(data[rec + 10:rec + 14], 'little')
        off = 0
        while off < size:
            at = base + off; n = data[at]
            if not n: off = (off // BLOCK + 1) * BLOCK; continue
            off += n
            idl = data[at + 32]; ident = data[at + 33:at + 33 + idl]
            if idl == 1 and ident[0] <= 1: continue
            name = ident.decode('utf-16-be')
            if data[at + 25] & 2: walk(at, path + '/' + name)
            else: out[int.from_bytes(data[at + 2:at + 6], 'little')] = path + '/' + name.split(';')[0]
    walk(svd + 156, '')
    return out


class Joliet83(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        if not shutil.which('clang') or not shutil.which('xorriso'):
            raise unittest.SkipTest('clang or xorriso absent')
        out = ROOT / 'build/host/joliet83'
        out.mkdir(parents=True, exist_ok=True)
        cls.temp = tempfile.TemporaryDirectory(dir=out, prefix='fixtures-')
        cls.dir = Path(cls.temp.name)
        cls.binary = out / 'test_iso_alias'
        sources = ['tests/host/fs/test_iso_alias.c', 'src/kernel/fs/fs_port.c', 'src/kernel/fs/blkreq.c',
                   'src/kernel/fs/cache.c', 'src/kernel/fs/path.c', 'src/kernel/fs/fat.c', 'src/kernel/fs/vfs.c',
                   'src/kernel/fs/fs_ro.c', 'src/kernel/fs/iso9660.c', 'src/kernel/lib/sha256.c']
        subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                        '-fsanitize=address,undefined', '-DFS_HOST', '-D_POSIX_C_SOURCE=200809L', '-pthread',
                        '-Isrc/kernel/include', '-Isrc/kernel/fs', *sources, '-o', str(cls.binary)],
                       cwd=ROOT, check=True, capture_output=True)

    @classmethod
    def tearDownClass(cls): cls.temp.cleanup()

    def image(self, name, level, files=FILES, joliet=True):
        src = self.dir / f'src-{name}'
        for path, data in files.items():
            p = src / path; p.parent.mkdir(parents=True, exist_ok=True); p.write_bytes(data)
        iso = self.dir / f'{name}.iso'
        args = ['xorriso', '-as', 'mkisofs', '-iso-level', str(level), '--norock']
        if joliet: args.append('-J')
        subprocess.run(args + ['-o', str(iso), str(src)], check=True, capture_output=True)
        return iso

    def aliases(self, iso):
        r = subprocess.run([str(self.binary), str(iso)], capture_output=True, text=True,
                           env={**os.environ, 'ASAN_OPTIONS': 'detect_leaks=0', 'UBSAN_OPTIONS': 'halt_on_error=1'})
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        rows = [l.split('\t') for l in r.stdout.splitlines() if l.startswith('A\t')]
        return {row[1]: row[2] for row in rows}, r.stdout

    def check_level(self, level):
        iso = self.image(f'l{level}', level)
        data = iso.read_bytes()
        got, out = self.aliases(iso)
        self.assertIn('MODE\tjoliet', out)
        pfiles, pdirs = pvd_tree(data)
        jfiles = joliet_files(data)
        paired = 0
        for extent, jpath in jfiles.items():
            if extent not in pfiles: continue
            short = pfiles[extent]
            if SHORT.match(short.rsplit('/', 1)[1]):
                self.assertEqual(got[jpath], short, jpath)
                paired += 1
            else:                                      # level 2/3 name: not 8.3, generated alias
                self.assertIn('~', got[jpath], jpath)
        self.assertGreaterEqual(paired, 6 if level == 1 else 2)
        return got, pfiles, pdirs

    def test_level1_aliases_are_primary_names(self):
        got, pfiles, pdirs = self.check_level(1)
        # Every directory alias is the primary directory name (level 1: 8 d-characters).
        self.assertEqual({got[k] for k in got if k.count('/') == 1 and '.' not in got[k]} & {p for p in pdirs}, {p for p in pdirs if p.count('/') == 1} & set(got.values()))
        for long_dir in ('/Long Directory Name', '/Docs', '/Café'):
            self.assertIn(got[long_dir], pdirs)
        self.assertNotIn('~', ''.join(got.values()))

    def test_level3_long_primary_names_fall_back_to_generated(self):
        got, pfiles, pdirs = self.check_level(3)
        # A level 3 primary name is not 8.3: the VFS generates NAME~n, never a long alias.
        for alias in got.values():
            base, _, ext = alias.rpartition('/')[2].partition('.')
            self.assertTrue(len(base) <= 8 and len(ext) <= 3, alias)

    def test_aliases_are_unique_and_stable(self):
        iso = self.image('stable', 1)
        a, _ = self.aliases(iso); b, _ = self.aliases(iso)
        self.assertEqual(a, b)
        self.assertEqual(len(set(a.values())), len(a))

    def test_plain_iso9660_unchanged(self):
        iso = self.image('plain', 1, joliet=False)
        got, out = self.aliases(iso)
        self.assertIn('MODE\tiso9660', out)
        self.assertEqual(len(set(got.values())), len(got))

    def test_level3_installer_long_name_preserves_spaces_and_parentheses(self):
        name = 'Setup Generator.ver.2000.2.6.Multi (eng).exe'
        iso = self.image('installer-name', 3, {name: b'authored fixture\n'})
        got, out = self.aliases(iso)
        self.assertIn('MODE\tjoliet', out)
        self.assertEqual(set(got), {'/' + name})
        primary, _ = pvd_tree(iso.read_bytes())
        self.assertNotIn('/' + name, primary.values())


if __name__ == '__main__':
    unittest.main()
