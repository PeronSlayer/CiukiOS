#!/usr/bin/env python3
"""XF-6 production ZIP listing and extraction, synthetic installer corpus."""
import errno
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]
sys.path.insert(0, str(HERE))
import zipfixtures as zf


class Consumers(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        (ROOT / 'build/host').mkdir(parents=True, exist_ok=True)
        cls.tmp = tempfile.TemporaryDirectory(prefix='xf6-', dir=ROOT / 'build/host')
        cls.folder = Path(cls.tmp.name)
        cls.tool = cls.folder / 'consumer'
        cls.env = {**os.environ, 'ASAN_OPTIONS': os.environ.get('ASAN_OPTIONS', 'detect_leaks=1')}
        sources = [HERE / 'consumer_tool.c', ROOT / 'apps/files/zip.c', ROOT / 'apps/files/model.c',
                   ROOT / 'tests/host/desktop/fake_vfs.c', *sorted((ROOT / 'sdk/libzip').glob('*.c'))]
        mode = os.environ.get('ZIP_SANITIZE', '')
        sanitize = ['-fsanitize=' + ('address,undefined' if mode=='1' else mode), '-fno-sanitize-recover=undefined'] if mode else []
        subprocess.run(['nice', '-n', '19', 'clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                        '-I', str(ROOT / 'src/kernel/include'), '-DUSE_FILE32API', '-D_POSIX_C_SOURCE=200809L', '-ffunction-sections', '-fdata-sections',
                        *sanitize, '-Wl,--gc-sections', '-Wl,--wrap=malloc', *map(str, sources), '-o', str(cls.tool)], check=True)

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def run_zip(self, data, mode='extract'):
        path = self.folder / 'installer.zip'
        path.write_bytes(data)
        p = subprocess.run([str(self.tool), str(path), mode], env=self.env, capture_output=True, text=True)
        self.assertEqual(p.returncode, 0, p.stdout + p.stderr)
        return p.stdout

    def archive(self, *entries, **kw):
        return zf.build(list(entries), **{'zip64_eocd' if k=='zip64' else k: v for k,v in kw.items()})

    def refused(self, data, error):
        text = self.run_zip(data)
        self.assertIn(f'EXTRACT {-error}\n', text)
        self.assertNotIn('/stage', text)

    def test_stored_deflated_installer_and_short_writes(self):
        data = self.archive(zf.Entry('SETUP.EXE', b'installer', method=0),
                            zf.Entry('DATA/payload.txt', b'deflated bytes', method=8), zf.Entry('EMPTY/', is_dir=True))
        for mode in ('extract', 'short'):
            text = self.run_zip(data, mode)
            self.assertIn('EXTRACT 0', text)
            self.assertIn('ITEM 1 DATA', text)
            self.assertIn('ITEM 0 SETUP.EXE', text)
            self.assertIn('/stage/SETUP.EXE ' + b'installer'.hex(), text)
            self.assertIn('/stage/DATA/payload.txt ' + b'deflated bytes'.hex(), text)

    def test_area_staging_payload(self):
        from scripts.win32 import rtfm_fixture as runtime
        image, _ = runtime.build_one('stage', self.folder)
        data = runtime.stage_zip(self.folder).read_bytes()
        text = self.run_zip(data)
        self.assertIn('EXTRACT 0\n', text)
        self.assertIn('ITEM 0 stage.exe', text)
        self.assertIn('/stage/stage.exe ' + image.read_bytes().hex(), text)
        self.assertIn('/stage/README.txt ' + b'Stage42'.hex(), text)
        self.assertNotIn('/stage/ran.txt', text)
        refused = self.run_zip(data, 'exists')
        self.assertIn('EXTRACT -17\n', refused)
        self.assertNotIn('/stage/stage.exe', refused)

    def test_zip64(self):
        text = self.run_zip(self.archive(zf.Entry('SETUP.EXE', b'zip64', zip64=True), zip64=True))
        self.assertIn('EXTRACT 0', text)
        self.assertIn('/stage/SETUP.EXE ' + b'zip64'.hex(), text)

    def test_empty_and_subfolders(self):
        self.assertIn('EXTRACT 0', self.run_zip(self.archive()))
        data = self.archive(zf.Entry('dir/file', b'x'), zf.Entry('empty/', is_dir=True))
        self.assertIn('ITEM 0 file', self.run_zip(data, 'list=dir/'))
        self.assertIn('LIST 0', self.run_zip(data, 'list=empty/'))
        self.assertIn(f'LIST {-errno.ENOENT}', self.run_zip(data, 'list=missing/'))

    def test_traversal_aliases_and_symlinks(self):
        for name in ('../escape', '/absolute', 'C:/escape', 'folder/../../escape', 'a./b', 'a /b', 'a//b', './b'):
            with self.subTest(name=name): self.refused(self.archive(zf.Entry(name, b'x')), errno.EPERM)
        self.refused(self.archive(zf.Entry('link', b'elsewhere', attr=0o120777 << 16)), errno.EPERM)
        self.refused(self.archive(zf.Entry('L' * 2000, b'x')), errno.ENAMETOOLONG)

    def test_encrypted_refused(self):
        self.refused(self.archive(zf.Entry('secret', b'x', password=b'password')), errno.EACCES)

    def test_truncated_and_corrupt_rollback(self):
        data = self.archive(zf.Entry('first', b'ok'), zf.Entry('broken', b'bad', crc=0))
        self.refused(data, errno.EILSEQ)
        self.refused(data[:-5], errno.EILSEQ)

    def test_conflicting_names(self):
        for names in (('a', 'A'), ('a', 'a-b', 'a/b'), ('a\\b', 'a/b')):
            self.refused(self.archive(*(zf.Entry(n, b'x') for n in names)), errno.EPERM)

    def test_unsupported_and_short_stream(self):
        self.refused(self.archive(zf.Entry('old', b'x', method=6)), errno.ENOTSUP)
        self.refused(self.archive(zf.Entry('huge', b'x', usize=256 * 1024 * 1024 + 1)), errno.EILSEQ)

    def test_listing_uses_metadata_not_expansion(self):
        for size in ((1 << 32) + 1, (1 << 64) - 1):
            text = self.run_zip(self.archive(zf.Entry('huge', b'x', usize=size, zip64=True)), 'list=')
            self.assertIn('LIST 0', text)
            self.assertIn('ITEM 0 huge', text)

    def test_real_resource_errors_rollback(self):
        data = self.archive(zf.Entry('dir/file', b'bytes'))
        for mode, error in (('memfail', errno.ENOMEM), ('nospace', errno.ENOSPC), ('filebig', errno.EFBIG)):
            text = self.run_zip(data, mode)
            self.assertIn(f'EXTRACT {-error}', text)
            self.assertNotIn('/stage', text)

    def test_large_expansion_streamed(self):
        path = self.folder / 'large.zip'
        sizes = zf.write_large(path)
        p = subprocess.run([str(self.tool), str(path), 'large'], env=self.env,
                           capture_output=True, text=True, timeout=300)
        self.assertEqual(p.returncode, 0, p.stdout + p.stderr)
        self.assertIn('LIST 0', p.stdout)
        self.assertEqual(p.stdout.count('ITEM 0 large'), 4)
        self.assertIn('EXTRACT 0', p.stdout)
        self.assertIn(f'STREAMED {sum(sizes)}', p.stdout)

    def test_existing_destination_untouched(self):
        text = self.run_zip(self.archive(zf.Entry('first', b'x')), 'exists')
        self.assertIn(f'EXTRACT {-errno.EEXIST}', text)
        self.assertIn('/stage/keep', text)
        self.assertNotIn('/stage/first', text)

    def test_output_io_failure_rollback(self):
        data = self.archive(zf.Entry('dir/first', b'one'), zf.Entry('dir/second', b'two'))
        for index in range(1, 14):
            text = self.run_zip(data, f'fault={index}')
            if 'EXTRACT 0' not in text: self.assertNotIn('/stage', text, f'fault {index}')


if __name__ == '__main__':
    unittest.main(verbosity=2)
