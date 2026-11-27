"""SiS 300: UBSan by default, CIUKI_DISPLAY_ASAN=1 also enables ASan/LSan.

No sanitizer or leak-detection option is disabled, matching test_render3d.py.
"""
from pathlib import Path
import os
import runpy
import subprocess
import unittest
ROOT=Path(__file__).resolve().parents[2]
OUT=ROOT/'build/host/sis3d'
SOURCES=['tests/host/sis3d_backend_test.c','tests/host/sis3d_model.c',
 'src/kernel/drivers/video/sis/sis3d.c','src/kernel/drivers/video/sis/engine.c',
 'src/kernel/drivers/video/sis/cursor.c','src/kernel/drivers/video/render3d.c',
 'src/kernel/drivers/video/render3d_scalar.c']
class Sis3DTests(unittest.TestCase):
 @classmethod
 def setUpClass(cls):
  OUT.mkdir(parents=True,exist_ok=True)
  cls.binary=OUT/'backend'
  subprocess.run(['clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror',
   '-fsanitize='+('address,undefined' if os.environ.get('CIUKI_DISPLAY_ASAN') else 'undefined'),
   '-fno-sanitize-recover=all','-I',str(ROOT/'src/kernel/include'),
   *[str(ROOT/s) for s in SOURCES],'-lm','-o',str(cls.binary)],check=True)
 def test_differential(self):subprocess.run([str(self.binary)],check=True)
 def test_qualification(self):subprocess.run([str(self.binary),'qualification'],check=True)
 def test_budget(self):subprocess.run([str(self.binary),'budget'],check=True)
 def test_fuzz(self):subprocess.run([str(self.binary),'fuzz'],check=True)
 def test_layouts(self):subprocess.run([str(self.binary),'layouts'],check=True)
 def test_eviction(self):subprocess.run([str(self.binary),'eviction'],check=True)
 def test_service(self):subprocess.run([str(self.binary),'service'],check=True)
 # fx-trust-hw, owner decision 2026-11-10: diagnostics; real faults still refuse.
 def test_precision_not_gated(self):subprocess.run([str(self.binary),'nogate'],check=True)
 def test_faults(self):
  for variant in range(6):subprocess.run([str(self.binary),'fault',str(variant)],check=True)
 def test_owner(self):
  sources=[p for p in SOURCES if not p.endswith('sis3d_backend_test.c')]
  sources+=['tests/host/sis3d_owner_test.c','src/kernel/drivers/video/sis/sis3d_owner.c',
   'src/kernel/drivers/video/attempt.c','src/kernel/lib/fmt.c']
  binary=OUT/'owner'
  sanitizer='address,undefined' if os.environ.get('CIUKI_DISPLAY_ASAN') else 'undefined'
  subprocess.run(['clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror',
   '-fsanitize='+sanitizer,'-fno-sanitize-recover=all','-I',str(ROOT/'src/kernel/include'),
   *[str(ROOT/s) for s in sources],'-lm','-o',str(binary)],check=True)
  for variant in range(15):subprocess.run([str(binary),str(variant)],check=True)
  for scenario in ('phase','q2','q3','total','late','stale'):
   subprocess.run([str(binary),'14'],check=True,env={**os.environ,'CIUKI_BGQUAL_TEST':scenario})
 def test_target(self):
  flags=runpy.run_path(str(ROOT/'scripts/build_kernel.py'))['CFLAGS']
  symbols=set()
  for name in ('engine.c','cursor.c','register.c','sis3d.c','sis3d_owner.c'):
   obj=OUT/(name+'.o')
   subprocess.run(['clang',*flags,'-I',str(ROOT/'src/kernel/include'),'-c',str(ROOT/'src/kernel/drivers/video/sis'/name),'-o',str(obj)],check=True)
   for line in subprocess.check_output(['nm','--defined-only','--extern-only',str(obj)],text=True).splitlines():
    symbol=line.split()[-1];self.assertNotIn(symbol,symbols);symbols.add(symbol)
   dis=subprocess.check_output(['objdump','-d',str(obj)],text=True)
   self.assertNotRegex(dis,r'\b(?:xmm\d|mm[0-7]|fld|fst|fadd|fmul|fdiv)\b')
  print(f'PASS SiS i686: five objects, {len(symbols)} unique symbols, frame limit, no FPU/SIMD')
if __name__=='__main__':unittest.main()
