"""Existing H1 Quake III replay through real GL/wire and decoded SiS MMIO.

UBSan default. CIUKI_DISPLAY_ASAN=1 adds ASan/LSan without altering options.
Run separately from other host suites.
"""
from pathlib import Path
import importlib.util
import os
import re
import subprocess
import sys
import unittest
ROOT=Path(__file__).resolve().parents[2]
sys.path.insert(0,str(ROOT))
class SisH1Tests(unittest.TestCase):
 def test_replay(self):
  spec=importlib.util.spec_from_file_location('sis_h1_gl',ROOT/'tests/host/win32/gl/test_gl.py')
  gl=importlib.util.module_from_spec(spec);spec.loader.exec_module(gl)
  sanitizer='address,undefined' if os.environ.get('CIUKI_DISPLAY_ASAN') else 'undefined'
  gl.GLTests.build(sanitize=True,family='sis300',sanitizer=sanitizer)
  result=subprocess.run([str(gl.GLTests.binary),'--hardware-quake3'],capture_output=True,text=True,timeout=900)
  print(result.stdout,end='');self.assertEqual(result.returncode,0,result.stdout+result.stderr)
  rows=re.findall(r'^GL_SIS300_H1 scope=(\S+) width=(\d+) height=(\d+) frame=(\d+) gpu_draws=(\d+) gpu_fragments=(\d+) cpu_draws=(\d+) cpu_fragments=(\d+)',result.stdout,re.M)
  self.assertEqual(len(rows),18)
  for scope,w,h,frame,gpu,fragments,cpu,unused in rows:
   self.assertIn((w,h),(('640','480'),('1024','768')))
   # ADD is explicitly absent from the audited SiS capability set. One such
   # state retires the whole GL context, including its buffered draws.
   if scope=='prefix':
    self.assertEqual(int(gpu),2202);self.assertGreater(int(fragments),0);self.assertEqual(int(cpu),0)
   else:
    self.assertEqual(int(gpu),0);self.assertEqual(int(fragments),0)
    self.assertEqual(int(cpu),4600 if scope=='complete-multipass' else 3000)
if __name__=='__main__':unittest.main()
