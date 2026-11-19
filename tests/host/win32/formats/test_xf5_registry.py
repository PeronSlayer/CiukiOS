"""XF-5: REGEDIT4 / Windows Registry Editor 5.00 import and export and Windows
9x CREG hive interchange through libreg, with authored files and independent
python readers. SPDX-License-Identifier: MIT"""
import shutil, subprocess, tempfile, unittest
from pathlib import Path
from tests.host.win32.formats import regfixtures as F

ROOT = Path(__file__).resolve().parents[4]


class Registry(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.dir = Path(tempfile.mkdtemp(prefix='xf5-', dir=str(ROOT / 'build')))
        inc = cls.dir / 'inc'; inc.mkdir()
        (inc / 'ciuki').symlink_to(ROOT / 'sdk/sysroot-overlay/include/ciuki', target_is_directory=True)
        cls.tool = cls.dir / 'winreg_tool'
        subprocess.run(['nice', '-n', '19', 'clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-Wno-macro-redefined',
                        '-fsanitize=address,undefined', '-fno-sanitize-recover=undefined',
                        '-I', str(inc), '-I', str(ROOT / 'src/kernel/include'),
                        str(ROOT / 'tests/host/win32/formats/winreg_tool.c'),
                        *map(str, sorted((ROOT / 'sdk/libreg').glob('*.c'))), '-o', str(cls.tool)], check=True)
        cls.count = 0

    @classmethod
    def tearDownClass(cls): shutil.rmtree(cls.dir, ignore_errors=True)

    def root(self):
        Registry.count += 1
        d = self.dir / f'root{Registry.count}'; d.mkdir(); return d

    def run_tool(self, *args, check=True):
        import os
        env = dict(os.environ, ASAN_OPTIONS='detect_leaks=0')
        r = subprocess.run([str(self.tool), *map(str, args)], capture_output=True, text=True, env=env)
        if check: self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        return r

    def dump(self, d): return self.run_tool('dump', d).stdout.splitlines()

    def file(self, name, data):
        p = self.dir / name; p.write_bytes(data); return p

    # --- import ---------------------------------------------------------
    def test_regedit4_import(self):
        d = self.root()
        r = self.run_tool('import', d, self.file('a.reg', F.regedit4()))
        self.assertIn('kind=1', r.stdout)
        self.assertEqual(self.dump(d), F.expected_text_dump(4))

    def test_regedit5_unicode_import(self):
        d = self.root()
        r = self.run_tool('import', d, self.file('b.reg', F.regedit5()))
        self.assertIn('kind=2', r.stdout)
        self.assertEqual(self.dump(d), F.expected_text_dump(5))

    def test_deletions_apply(self):
        d = self.root()
        self.run_tool('import', d, self.file('a.reg', F.regedit4()))
        keys = [l for l in self.dump(d) if l.startswith('K ')]
        self.assertFalse(any(k.endswith('Remove') for k in keys))
        self.assertFalse(any(l.startswith('V Old|') for l in self.dump(d)))

    def test_bad_text_is_atomic(self):
        d = self.root()
        self.run_tool('import', d, self.file('a.reg', F.regedit4()))
        before = self.dump(d)
        for i, bad in enumerate([b'REGEDIT4\r\n[HKEY_LOCAL_MACHINE\\x]\r\n"a"=dword:zz\r\n',
                                 b'REGEDIT4\r\n"a"="no key"\r\n',
                                 b'REGEDIT4\r\n[HKEY_LOCAL_MACHINE\\x]\r\n"a"="open\r\n',
                                 b'REGEDIT4\r\n[HKEY_LOCAL_MACHINE\\x]\r\n"ok"="1"\r\n"b"=hex:0g\r\n',
                                 b'REGEDIT4\r\n[HKEY_LOCAL_MACHINE\\a\\\\b]\r\n',
                                 b'REGEDIT4\r\n[HKEY_LOCAL_MACHINE\\x]\r\n"big"=hex:' + b'00,' * 5000 + b'00\r\n']):
            r = self.run_tool('import', d, self.file(f'bad{i}.reg', bad), check=False)
            self.assertEqual(r.returncode, 1, (i, r.stdout))
            self.assertEqual(self.dump(d), before, i)

    def test_every_truncation_of_both_formats(self):
        for data in (F.regedit4(), F.regedit5(), F.creg_build(F.CREG_TREE)):
            for n in range(0, len(data), 5):
                d = self.root()
                r = self.run_tool('import', d, self.file('t.bin', data[:n]), check=False)
                self.assertIn(r.returncode, (0, 1), r.stderr)
                self.assertNotIn('Sanitizer', r.stderr)

    # --- CREG import -------------------------------------------------------------
    def test_creg_import_at_root_and_at_key(self):
        data = F.creg_build(F.CREG_TREE)
        d = self.root()
        r = self.run_tool('import', d, self.file('system.dat', data))
        self.assertIn('kind=3', r.stdout)
        self.assertEqual(self.dump(d), F.creg_expected_dump('System'))
        d = self.root()
        self.run_tool('import', d, self.file('user.dat', data), 'System\\Hive')
        self.assertEqual(self.dump(d), ['K System'] + F.creg_expected_dump('System\\Hive'))

    def test_creg_unterminated_strings_and_single_block(self):
        d = self.root()
        self.run_tool('import', d, self.file('one.dat', F.creg_build(F.CREG_TREE, split_after=100)))
        self.assertEqual(self.dump(d), F.creg_expected_dump('System'))

    # --- export ----------------------------------------------------------------------
    def seed(self, d):
        self.run_tool('set', d, 'System\\Prefs', 'Name', '"Caff\u00e8 \\"quoted\\" \u20ac \u03a9"')
        self.run_tool('set', d, 'System\\Prefs', 'Count', '-5')
        self.run_tool('set', d, 'System\\Prefs', 'Blob', 'hex:00ff10' + '20' * 40)
        self.run_tool('set', d, 'System\\Prefs', '', '"default text"')
        self.run_tool('set', d, 'System\\Prefs\\Child', 'Flag', 'true')
        self.run_tool('set', d, 'System\\Prefs\\Child', 'Tab', '"a\\tb"')

    def test_export_text_formats_read_by_an_independent_parser(self):
        d = self.root(); self.seed(d)
        for fmt, name in ((1, 'e4.reg'), (2, 'e5.reg')):
            out = self.dir / name; self.run_tool('export', d, 'System\\Prefs', fmt, out)
            data = out.read_bytes()
            self.assertEqual(data[:2] == b'\xff\xfe', fmt == 2)
            model = F.parse_text(data)
            k = 'HKEY_LOCAL_MACHINE\\SOFTWARE\\CiukiOS\\System\\Prefs'
            values = {n: (t, b) for n, t, b in model[k]}
            name_text = 'Caff\u00e8 "quoted" \u20ac \u03a9' if fmt == 2 else 'Caff\u00e8 "quoted" \u20ac ?'
            self.assertEqual(values['Name'], ('S', name_text.encode()))
            self.assertEqual(values['Count'], ('I', (-5 & 0xffffffff).to_bytes(4, 'little')))
            self.assertEqual(values['Blob'], ('B', bytes.fromhex('00ff10' + '20' * 40)))
            self.assertEqual(values[''], ('S', b'default text'))
            child = model[k + '\\Child']
            self.assertEqual(dict((n, (t, b)) for n, t, b in child)['Flag'], ('I', b'\x01\0\0\0'))
            self.assertEqual(dict((n, (t, b)) for n, t, b in child)['Tab'], ('S', b'a\tb'))
            for line in data.decode('utf-16-le' if fmt == 2 else 'cp1252').splitlines():
                self.assertLessEqual(len(line), 80)

    def test_text_round_trip_is_lossless(self):
        d = self.root(); self.seed(d)
        out = self.dir / 'rt.reg'
        self.run_tool('export', d, 'System\\Prefs', 2, out)
        e = self.root(); self.run_tool('import', e, out)
        want = [l for l in self.dump(d) if not l.startswith('K System') or l.startswith('K System\\Prefs')]
        got = [l for l in self.dump(e) if l.startswith('K ') or l.startswith('V ')]
        self.assertEqual([l.replace('Flag|L|', 'Flag|I|') for l in want if l != 'K System'], [l for l in got if l != 'K System'])

    def test_native_import_still_works(self):
        d = self.root(); self.seed(d)
        out = self.dir / 'native.reg'; self.run_tool('export', d, 'System\\Prefs', 0, out)
        e = self.root(); r = self.run_tool('import', e, out); self.assertIn('kind=0', r.stdout)
        self.assertEqual([l for l in self.dump(e)], [l for l in self.dump(d)])

    def test_creg_export_read_by_independent_reader_and_round_trip(self):
        d = self.root()
        self.run_tool('import', d, self.file('s.dat', F.creg_build(F.CREG_TREE)))
        out = self.dir / 'out.dat'; self.run_tool('export', d, 'System', 3, out)
        got = F.creg_read(out.read_bytes())
        want = F.creg_read(F.creg_build(F.CREG_TREE))
        norm = lambda m: {k: sorted((n, t, b.rstrip(b'\0') if t == 1 else b) for n, t, b in v) for k, v in m.items()}
        self.assertEqual(norm(got), norm(want))
        e = self.root(); self.run_tool('import', e, out)
        self.assertEqual(self.dump(e), self.dump(d))
        # a sub-branch becomes the hive root
        sub = self.dir / 'sub.dat'; self.run_tool('export', d, 'System\\Software\\Acme', 3, sub)
        model = F.creg_read(sub.read_bytes())
        self.assertEqual({n: (t, b) for n, t, b in model['']}, {'Path': (1, b'C:\\Acme\0'), 'Blob': (3, bytes(range(5)))})
        self.assertIn('Sub\u00e8', model)

    def test_large_hive_is_split_in_blocks(self):
        d = self.root()
        for i in range(30): self.run_tool('set', d, f'System\\K{i}', 'v', 'hex:' + '41' * 3000)
        out = self.dir / 'big.dat'; self.run_tool('export', d, 'System', 3, out)
        data = out.read_bytes()
        self.assertGreater(int.from_bytes(data[16:18], 'little'), 1)
        model = F.creg_read(data)
        self.assertEqual(len(model), 31)
        e = self.root(); self.run_tool('import', e, out); self.assertEqual(self.dump(e), self.dump(d))


if __name__ == '__main__': unittest.main()
