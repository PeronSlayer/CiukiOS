"""Native builder/Setup detached maps, no OS image build or activation.
SPDX-License-Identifier: GPL-2.0-only
"""
import importlib.util
import json
from pathlib import Path
import tempfile
import unittest
import sys

ROOT = Path(__file__).resolve().parents[2]


def load(name):
    spec = importlib.util.spec_from_file_location(name, ROOT/'scripts'/(name+'.py'))
    module = importlib.util.module_from_spec(spec); spec.loader.exec_module(module)
    return module


mapping = load('native_layout_payloads')
setup = load('setup_components')


class NativePayloadTests(unittest.TestCase):
    def test_complete_components_and_typed_destinations(self):
        examples = (
            ('/System/Assets/x', 53, '/CiukiOS/System/Assets/x'),
            ('/System/hwids/x', 61, '/CiukiOS/System/Hardware/x'),
            ('/Windows/SYSTEM/install.dll', 78, '/CiukiOS/System/Compat/Windows/SYSTEM/install.dll'),
            ('/Windows/new-app-dir/x.ini', 77, '/CiukiOS/System/Compat/Windows/new-app-dir/x.ini'),
            ('/Windows/COMMAND/COMMAND.COM', 84, '/CiukiOS/System/Compat/Windows/COMMAND/COMMAND.COM'),
            ('/Windows/Desktop/Shared.lnk', 34, '/CiukiOS/Shared/Desktop/Shared.lnk'),
            ('/Documents/Desktop/Shared.txt', 34, '/CiukiOS/Shared/Desktop/Shared.txt'),
            ('/Windows/Profiles/Default/USER.DAT', 76, '/CiukiOS/System/Profiles/Default/USER.DAT'),
            ('/Program Files/Game/save.dat', 85, '/Programs/Game/save.dat'),
            ('/System/Update/NLAY/SELECT.0', 65, '/System/Update/NLAY/SELECT.0'),
            ('/Programs/Game/save.dat', 85, '/Programs/Game/save.dat'),
            ('/WindowsOld/file', 89, '/WindowsOld/file'),
            ('/BOOT.CFG', 87, '/BOOT.CFG'), ('/CIUKILDR', 87, '/CIUKILDR'))
        for source, ident, target in examples:
            with self.subTest(source=source):
                self.assertEqual(mapping.destination(source), (ident, target))
        self.assertEqual(mapping.destination('/Windows/COMMAND/CAT.EXE', native_command=True),
                         (46, '/CiukiOS/System/Commands/CAT.EXE'))
        self.assertEqual(mapping.destination('/Programs/terminal', bundled=['/Programs/terminal']),
                         (47, '/CiukiOS/System/Applications/terminal'))
        self.assertEqual(mapping.destination('/Programs/terminal2', bundled=['/Programs/terminal']),
                         (85, '/Programs/terminal2'))
        for bad in ('/Windows/Profiles/u000003e8/file', '/CiukiOS/Users/Alice/file', '/Windows/../System/x', 'C:/Windows/x'):
            with self.assertRaises(ValueError): mapping.destination(bad)

    def test_staging_hashes_collisions_setup_and_no_activation(self):
        out=ROOT/'build/host/native-layout';out.mkdir(parents=True,exist_ok=True)
        with tempfile.TemporaryDirectory(dir=out) as folder:
            work=Path(folder); source=work/'program';source.write_bytes(b'fixture program')
            sources={'/Programs/terminal':source, '/Windows/SYSTEM/module.dll':source}
            first=mapping.manifest(sources,bundled=['/Programs/terminal'])
            self.assertEqual(first,mapping.manifest(sources,bundled=['/Programs/terminal']))
            record=mapping.stage(sources,work/'stage',bundled=['/Programs/terminal'])
            self.assertEqual(sources[mapping.STAGED].read_bytes(),first)
            self.assertFalse(record['migration_enabled']);self.assertEqual(record['active_layout'],0)
            self.assertIn('/Programs/terminal',sources)
            rows=json.loads(first)['files']
            config={'optional_components':[dict(id='terminal',title='Terminal',description='Fixture',paths=['/Programs/terminal'])]}
            data,_=setup.catalogue(config,[dict(path=r['source'],size=r['bytes'],sha256=r['sha256']) for r in rows])
            projected=setup.native_catalogue(data,first)
            self.assertIn(b'/CiukiOS/System/Applications/terminal',projected)
            setup.stage(config,sources,work/'catalogues')
            self.assertEqual(sources[setup.CATALOG].read_bytes(),data)
            self.assertEqual(sources[setup.NATIVE_CATALOG].read_bytes(),projected)
            with self.assertRaises(ValueError):setup.native_catalogue(data.replace(b'fixture',b'changed'),b'{}')
            with self.assertRaises(ValueError):setup.native_catalogue(data.replace(str(source.stat().st_size).encode(),b'999'),first)
            with self.assertRaises(ValueError):
                mapping.manifest({'/Windows/Desktop/shared.lnk':source,'/Documents/Desktop/SHARED.LNK':source})
            sources['/Programs/PrivateFixture']=source
            mapping.stage(sources,work/'public-map',exclude=['/PROGRAMS/PRIVATEFIXTURE'])
            self.assertNotIn(b'PrivateFixture',sources[mapping.STAGED].read_bytes())
            self.assertIn('/Programs/PrivateFixture',sources)

    def test_platform_shell_pe_exports(self):
        # Compile/link the actual platform shell DLL, never an OS image.
        # This catches stdcall/import/export errors hidden by host facades.
        sys.path.insert(0,str(ROOT))
        from scripts.win32 import shell,codecs,census
        out=ROOT/'build/host/native-layout';out.mkdir(parents=True,exist_ok=True)
        with tempfile.TemporaryDirectory(dir=out) as folder:
            work=Path(folder)
            shell.build(work,0x76000000,[*codecs.FLAGS,'-fno-omit-frame-pointer','-I'+str(ROOT/'src/kernel/include')])
            exports={name for row in census.PE((work/'ciukishell.dll').read_bytes()).exports() for name in row['names']}
            self.assertTrue({'SHGetKnownFolderPath','SHGetFolderPathA','SHGetFolderPathW'}<=exports)


if __name__=='__main__':unittest.main()
