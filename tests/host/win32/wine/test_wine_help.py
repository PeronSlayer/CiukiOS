"""Whole-module Wine help candidate checks; never rebuild or execute a PE.

Build once with scripts/win32/wine_help.py build before these artifact checks.
Functional HLP/CHM viewer tests remain in tests.host.desktop.test_help_formats.
"""
# SPDX-License-Identifier: LGPL-2.1-or-later
import json
from pathlib import Path
import subprocess
import shutil
import tarfile
import tempfile
import unittest

from scripts.win32 import census, wine_help as wh, wine_upper as wu


class WineHelpTests(unittest.TestCase):
    def test_symlinked_cache_roots_and_ancestors_are_protected(self):
        from unittest.mock import patch
        parent=wh.ROOT/'build/host'; parent.mkdir(parents=True,exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='help-paths-',dir=parent) as name:
            root=Path(name)
            aliases=(root/'aliases/upper',root/'aliases/core',root/'build/external/wine-10.0')
            targets=tuple(root/'targets'/n for n in ('upper','core','source'))
            for alias,target in zip(aliases,targets):
                target.mkdir(parents=True)
                alias.parent.mkdir(parents=True,exist_ok=True)
                alias.symlink_to(target,target_is_directory=True)
            with patch.object(wu,'CACHE',aliases[0]), patch.object(wu,'CORE_DIR',aliases[1]), patch.object(wh,'ROOT',root):
                for alias,target in zip(aliases,targets):
                    for path in (alias,alias/'child',alias.parent,target,target/'child',target.parent):
                        with self.subTest(path=path),self.assertRaises(ValueError):
                            wh.candidate_output(path)
                self.assertEqual(wh.candidate_output(root/'candidate'),(root/'candidate').resolve())

    def test_production_caches_are_protected(self):
        for path in (wu.CACHE, wu.CACHE / 'child', wu.CACHE.parent,
                     wu.CORE_DIR, wu.CORE_DIR / 'child',
                     wh.ROOT / 'build/external/wine-10.0'):
            with self.subTest(path=path), self.assertRaises(ValueError):
                wh.candidate_output(path)

    def require_build(self):
        path = wh.OUTPUT / 'build.json'
        if not path.is_file():
            self.skipTest('complete Wine help candidates not built; tests do not rebuild')
        record = json.loads(path.read_text())
        pin = json.loads((wh.ROOT / 'config/wine-pin.json').read_text())
        wu.verify_archive(wu.ARCHIVE, pin)
        self.assertEqual(record['archive_sha256'], pin['archive_sha256'])
        self.assertEqual(record['wine_commit'], pin['commit'])
        self.assertEqual(set(record['dlls']), {wu.module_filename(n) for n in wh.MODULES})
        self.assertEqual(set(record['programs']), {'winhlp32.exe', 'hh.exe'})
        self.assertEqual(record['patches'], {name: wu.sha(wh.ROOT / 'third_party/wine/patches' / name)
                                           for name in wh.PATCHES})
        return record

    def test_whole_upstream_units_and_exports(self):
        record = self.require_build()
        directories = (*('dlls/' + n for n in wh.MODULES), *('programs/' + n for n in wh.PROGRAMS))
        count = 0
        parent=wh.ROOT/'build/host'; parent.mkdir(parents=True,exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='help-reference-',dir=parent) as tmp, tarfile.open(wu.ARCHIVE, 'r:xz') as archive:
            reference=Path(tmp)
            # Reconstruct the specified CiukiOS changes from the verified
            # archive. Never bless arbitrary edits to generated sources.
            for member in archive:
                relative=member.name.removeprefix('wine-10.0/')
                if member.isfile() and any(relative.startswith(d+'/') for d in (*directories, 'dlls/oledlg')):
                    target=reference/relative; target.parent.mkdir(parents=True,exist_ok=True)
                    with archive.extractfile(member) as stream, target.open('wb') as out:
                        shutil.copyfileobj(stream,out)
            # WININET's system-CRT/TLS adaptation is a base upper patch and
            # is also part of the complete Help dependency build.
            for patch in ('0016-wininet-no-tls.patch', *wh.PATCHES[len(wu.PATCHES):]):
                subprocess.run(['patch','--batch','--fuzz=0','-p1','-i',str(wh.ROOT/'third_party/wine/patches'/patch)],
                               cwd=reference,check=True,capture_output=True)
            for destination,original in wh.OVERLAYS.items():
                (reference/destination).parent.mkdir(parents=True,exist_ok=True)
                shutil.copyfile(original,reference/destination)
            for name in directories:
                source = wh.OUTPUT / 'source' / name
                # Every implementation unit is retained and compiled; the
                # reference includes only the recorded patches and overlays.
                for path in source.iterdir():
                    if path.suffix not in ('.c', '.l', '.h'):
                        continue
                    self.assertEqual(path.read_bytes(),(reference/name/path.name).read_bytes(),str(path))
                    if path.suffix in ('.c', '.l'):
                        stem = path.stem + ('.yy' if path.suffix == '.l' else '')
                        obj = wh.OUTPUT / 'objects' / name / 'i386-windows' / (stem + '.o')
                        self.assertTrue(obj.is_file(), str(obj))
                        count += 1
        self.assertGreater(count, 21)
        for name, row in {**record['dlls'], **record['programs']}.items():
            image = wh.OUTPUT / 'pe' / name
            self.assertEqual(wu.sha(image), row['sha256'])
            pe = census.PE(image.read_bytes())
            self.assertEqual((pe.base, pe.size), (row['base'], row['size_of_image']))
            self.assertFalse(row.get('qualified', False))
            for delayed in (False, True):
                self.assertNotIn('ucrtbase.dll', {i['dll'].lower() for i in pe.imports(delayed)})
        pe = census.PE((wh.OUTPUT / 'pe/hhctrl.ocx').read_bytes())
        exports = {name: row for row in pe.exports() for name in row['names']}
        for name, ordinal in (('doWinMain', 13), ('HtmlHelpA', 14), ('HtmlHelpW', 15)):
            self.assertEqual(exports[name]['ordinal'], ordinal)
            self.assertIsNone(exports[name]['forwarder'])
        for stem, symbol in (('hlpfile', '_HLPFILE_ReadHlpFile'), ('macro.lex.yy', '_MACRO_ExecuteMacro')):
            obj = wh.OUTPUT / 'objects/programs/winhlp32/i386-windows' / (stem + '.o')
            defined = subprocess.check_output(['llvm-nm', '--defined-only', '--extern-only', '-j', str(obj)], text=True)
            self.assertIn(symbol, defined.split())
        print(f'PASS complete Wine help modules: {count} retained implementation units, recorded CiukiOS changes, real HtmlHelp exports and system CRT')

    def test_production_remote_receiver(self):
        source=wh.OUTPUT/'source'
        self.assertTrue((source/'programs/winhlp32/winhelp.h').is_file(), 'build help modules first')
        out=wh.ROOT/'build/host/win32/winhelp-remote'; out.mkdir(parents=True,exist_ok=True)
        binary=out/'receiver'
        subprocess.run(['clang','-std=c17','-D_GNU_SOURCE','-D__WINESRC__','-DWINE_NO_TRACE_MSGS','-DWINE_NO_DEBUG_MSGS','-O1','-g',
                        '-Wall','-Wextra','-Werror','-Wno-unused-parameter','-Wno-pragma-pack',
                        '-fsanitize=address,undefined','-fno-sanitize=function','-fno-sanitize-recover=all',
                        '-Wno-sign-compare','-Wno-unused-function','-Wno-unused-const-variable',
                        '-Wno-cast-function-type-mismatch',
                        '-I'+str(source/'include'),'-I'+str(wh.OUTPUT/'objects/include'),
                        '-I'+str(source/'programs/winhlp32'),'-I'+str(wh.ROOT/'sdk/win32/help'),
                        str(wh.ROOT/'sdk/win32/help/winhelp_remote.c'),
                        str(wh.OUTPUT/'objects/programs/winhlp32/macro.lex.yy.c'),
                        str(Path(__file__).with_name('winhelp_remote_test.c')),'-o',str(binary)],check=True)
        result=subprocess.run([str(binary)],capture_output=True,text=True,timeout=30)
        self.assertEqual(result.returncode,0,result.stdout+result.stderr)
        self.assertIn('PASS Wine WinHelp copied commands',result.stdout)
        print(result.stdout,end='')

    def test_binary_index_and_transport(self):
        from tests.host.win32.wine.help_fixtures import binary_index
        out=wh.ROOT/'build/host/win32/help-glue';out.mkdir(parents=True,exist_ok=True)
        fixture=out/'keywords.btree';fixture.write_bytes(binary_index())
        binary=out/'glue'
        subprocess.run(['clang','-std=c17','-D_GNU_SOURCE','-DW32_HOST_MODEL','-O1','-g','-Wall','-Wextra','-Werror',
                        '-fno-builtin','-ffunction-sections','-fdata-sections','-Wl,--gc-sections',
                        '-fsanitize=address,undefined','-fno-sanitize-recover=all',
                        '-I'+str(wh.ROOT/'src/kernel/include'),'-I'+str(wh.ROOT/'sdk/win32/include'),
                        '-I'+str(wh.ROOT/'sdk/win32/help'),'-include',str(wh.ROOT/'tests/host/desktop/replay_base.h'),
                        str(Path(__file__).with_name('help_glue_test.c')),
                        str(wh.ROOT/'sdk/win32/help/chm_binary.c'),
                        *(str(wh.ROOT/'sdk/win32/ntdll'/name) for name in ('ipv6.c','printf.c','strings.c')),
                        '-o',str(binary)],check=True)
        result=subprocess.run([str(binary),str(fixture)],capture_output=True,text=True,timeout=30)
        self.assertEqual(result.returncode,0,result.stdout+result.stderr)
        self.assertIn('PASS binary CHM',result.stdout)
        print(result.stdout,end='')

    def test_production_hlp_reader(self):
        from tests.host.desktop.help_fixtures import hlp
        source=wh.OUTPUT/'source'
        out=wh.ROOT/'build/host/win32/wine-hlp';out.mkdir(parents=True,exist_ok=True)
        fixture=out/'authored.hlp';fixture.write_bytes(hlp(rich=True,keywords=True))
        binary=out/'reader'
        subprocess.run(['clang','-std=c17','-D_GNU_SOURCE','-D__WINESRC__',
                        '-O1','-g',
                        '-Wall','-Wextra','-Werror','-Wno-unused-parameter','-Wno-pragma-pack',
                        '-Wno-sign-compare','-Wno-unused-function','-Wno-unused-const-variable','-Wno-format',
                        '-ffunction-sections','-fdata-sections','-Wl,--gc-sections',
                        '-fsanitize=address,undefined','-fno-sanitize-recover=all',
                        '-I'+str(source/'include'),'-I'+str(wh.OUTPUT/'objects/include'),
                        '-I'+str(source/'programs/winhlp32'),
                        str(source/'programs/winhlp32/hlpfile.c'),
                        str(Path(__file__).with_name('hlp_reader_test.c')),'-o',str(binary)],check=True)
        result=subprocess.run([str(binary),str(fixture)],capture_output=True,text=True,timeout=30)
        self.assertEqual(result.returncode,0,result.stdout+result.stderr)
        self.assertIn('PASS production Wine HLP reader',result.stdout)
        print(result.stdout,end='')

    def test_missing_control_cannot_fall_back_to_native_forwarder(self):
        record = self.require_build()
        parent = wh.ROOT / 'build/host'
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='help-audit-', dir=parent) as tmp:
            output = Path(tmp)
            (output / 'build.json').write_text(json.dumps(record))
            (output / 'pe').mkdir()
            for name in {**record['dlls'], **record['programs']}:
                if name != 'hhctrl.ocx':
                    (output / 'pe' / name).symlink_to(wh.OUTPUT / 'pe' / name)
            with self.assertRaisesRegex(ValueError, 'missing or changed help candidate: hhctrl.ocx'):
                wh.audit(output)


if __name__ == '__main__':
    unittest.main()
