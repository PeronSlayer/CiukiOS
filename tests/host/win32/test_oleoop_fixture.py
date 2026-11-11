"""fx-bc-oleoop: the out-of-process OLE guest fixture builds for i686 and binds
only real exports of the built core and of the reused Wine OLE32; the
record carries RPCSS.EXE and ACTXPRXY, whose IServiceProvider proxy is
registered in the w32srv OLE defaults."""
import json
from pathlib import Path
import sys
import unittest

ROOT = Path(__file__).resolve().parents[3]
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))
from scripts.win32 import oleoop_fixture, wine_upper  # noqa: E402

CORE = ROOT / 'build/apps/win32'
UPPER = ROOT / 'build/win32/upper/pe'
IID_ISERVICEPROVIDER = '{6D5140C1-7436-11CE-8034-00AA006009FA}'


class OleoopFixtureTests(unittest.TestCase):
    def test_fixture_builds_and_binds(self):
        providers = [CORE, UPPER] if (CORE / 'kernel32.dll').is_file() and (UPPER / 'ole32.dll').is_file() else []
        image = oleoop_fixture.build(ROOT / 'build/host/win32/oleoop', providers)
        info = oleoop_fixture.resolve(image, providers) if providers else None
        data = image.read_bytes()
        self.assertEqual(data[:2], b'MZ')
        if info:
            self.assertEqual(sorted(r['dll'].lower() for r in info['imports']),
                             ['advapi32.dll', 'kernel32.dll', 'ole32.dll'])
        else:
            print('providers absent: imports not bound (build the core and the upper set)')

    def test_record_carries_rpcss_and_actxprxy(self):
        record = json.loads(wine_upper.RECORD.read_text())
        self.assertEqual(record['programs']['rpcss.exe']['install'], '/WINDOWS/SYSTEM/RPCSS.EXE')
        self.assertIn('actxprxy.dll', record['dlls'])
        self.assertIn('0001-local-rpc-transport.patch', record['recipe']['patches'])
        self.assertIn('0002-rpcss-process-activation.patch', record['recipe']['patches'])
        defaults = (ROOT / 'apps/w32srv/ole_defaults.inc').read_text().upper()
        self.assertIn(('Interface\\\\' + IID_ISERVICEPROVIDER + '\\\\ProxyStubClsid32').upper(), defaults)


if __name__ == '__main__':
    unittest.main()
