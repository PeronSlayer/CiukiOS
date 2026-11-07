#!/usr/bin/env python3
"""Control Panel completion fixtures; no image build, no original-media dependency."""
from pathlib import Path
import importlib.util,os,subprocess,tempfile,unittest,sys,struct
ROOT=Path(__file__).resolve().parents[3]
class Extensions(unittest.TestCase):
 def test_phonebook(self):
  out=ROOT/'build/host/control-extensions';out.mkdir(parents=True,exist_ok=True)
  with tempfile.TemporaryDirectory(dir=out) as directory:
   d=Path(directory)
   flags=['clang','-std=c17','-D_DEFAULT_SOURCE','-D_POSIX_C_SOURCE=200809L','-O1','-g','-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-fno-sanitize-recover=all','-I'+str(ROOT/'src/kernel/include'),'-include',str(ROOT/'tests/host/desktop/replay_base.h')]
   subprocess.run([*flags,ROOT/'apps/control/dialup.c',ROOT/'tests/host/desktop/dialup_storage_test.c','-o',d/'phonebook'],check=True)
   subprocess.run([d/'phonebook',d],check=True,env=os.environ)
 def test_driver_lifetime(self):
  out=ROOT/'build/host/control-extensions';out.mkdir(parents=True,exist_ok=True)
  with tempfile.TemporaryDirectory(dir=out) as directory:
   d=Path(directory)
   flags=['clang','-std=c17','-D_DEFAULT_SOURCE','-D_POSIX_C_SOURCE=200809L','-O1','-g','-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-fno-sanitize-recover=all','-I'+str(ROOT/'src/kernel/include'),'-include',str(ROOT/'tests/host/desktop/replay_base.h')]
   system=d/'WINDOWS/SYSTEM';system.mkdir(parents=True)
   (d/'fixture.c').write_text('typedef unsigned int U; __declspec(dllexport) int __stdcall DriverProc(U a,U b,U c,U x,U y) {(void)a;(void)b;(void)c;(void)x;(void)y;return 1;}')
   subprocess.run(['clang','--target=i686-pc-windows-msvc','-ffreestanding','-fno-builtin','-fno-stack-protector','-c',d/'fixture.c','-o',d/'fixture.obj'],check=True)
   subprocess.run(['lld-link','/dll','/noentry','/nodefaultlib','/safeseh:no','/export:DriverProc=_DriverProc@20','/out:'+str(system/'fixture.acm'),d/'fixture.obj'],check=True)
   # Independently damage the actual linked export ordinal/address, while
   # retaining a name string that alone would fool the old admission.
   original=(system/'fixture.acm').read_bytes();pe=struct.unpack_from('<I',original,60)[0];sections=struct.unpack_from('<H',original,pe+6)[0];optional=pe+24
   section_table=optional+struct.unpack_from('<H',original,pe+20)[0]
   def offset(rva):
    for i in range(sections):
     virtual,size,raw=struct.unpack_from('<III',original,section_table+40*i+12)
     if virtual<=rva<virtual+size:return raw+rva-virtual
    raise AssertionError('fixture RVA missing')
   exports=offset(struct.unpack_from('<I',original,optional+96)[0]);ordinal=offset(struct.unpack_from('<I',original,exports+36)[0]);address=offset(struct.unpack_from('<I',original,exports+28)[0])
   for filename,at,fmt,value in [('badordinal.acm',ordinal,'<H',65535),('nullfunction.acm',address,'<I',0)]:
    bad=bytearray(original);struct.pack_into(fmt,bad,at,value);(system/filename).write_bytes(bad)
   (system/'malformed.dll').write_bytes(b'MZ'+bytes(1024))
   baseline=os.environ.get('CIUKI_CP_REVIEW_BASELINE')
   driver_source=Path(baseline)/'drivers.c' if baseline else ROOT/'sdk/win32/audio/drivers.c'
   subprocess.run([*flags,ROOT/'apps/control/multimedia.c',ROOT/'sdk/pe/pe.c',driver_source,'-DW32_HOST_MODEL','-pthread','-I'+str(ROOT/'sdk/win32/include'),ROOT/'tests/host/desktop/multimedia_catalog_test.c','-o',d/'multimedia'],check=True)
   if baseline:
    result=subprocess.run([d/'multimedia',d],capture_output=True,text=True,env=os.environ)
    self.assertNotEqual(result.returncode,0);self.assertIn('disabled==1 && freed==1 && !modules',result.stderr)
    print('PASS review baseline: two concurrent closes omit DISABLE/FREE');return
   subprocess.run([d/'multimedia',d],check=True,env=os.environ)
   sys.path.insert(0,str(ROOT))
   from scripts.win32.codecs import properties_helper
   path=properties_helper(d/'pe-helper');self.assertTrue(path.is_file())
   print('PASS original-installer/codec PE fixture and production properties helper target link')
 def test_toolkit(self):
  spec=importlib.util.spec_from_file_location('cp_completion',ROOT/'tests/host/desktop/test_control_completion.py');m=importlib.util.module_from_spec(spec);spec.loader.exec_module(m)
  m.RECORD=os.environ.get('CIUKI_RECORD_EXTENSION_GOLDENS')=='1'
  m.ControlCompletionTests().harness('extensions','tests/host/desktop/control_extensions_test.c',['apps/control/dialup.c'])
if __name__=='__main__':unittest.main()
