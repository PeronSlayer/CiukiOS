"""Pentium III software spans: exact scalar replay and instruction audit."""
import json
import os
import re
import shutil
import signal
import statistics
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from scripts.win32 import opengl32
ROOT=Path(__file__).resolve().parents[4]
HERE=Path(__file__).resolve().parent

class PackedTests(unittest.TestCase):
 @classmethod
 def setUpClass(cls):
  cls.out=ROOT/'build/host/win32/swgl';cls.out.mkdir(parents=True,exist_ok=True)
 def test_exact_replay(self):
  binary=self.out/'packed'
  sanitizer='undefined' if '--ubsan' in sys.argv else 'address,undefined'
  subprocess.run(['clang','-std=c17','-D_POSIX_C_SOURCE=200809L','-DSW_PROFILE','-O2',
    '-Wall','-Wextra','-Werror','-Wno-unused-function','-fno-vectorize','-fno-slp-vectorize',
    '-fsanitize='+sanitizer,'-fno-sanitize-recover=all',str(HERE/'swgl_packed.c'),'-o',str(binary)],check=True)
  nm=subprocess.check_output(['nm','--defined-only',str(binary)],text=True)
  symbols=re.findall(r'^[0-9a-fA-F]+ [A-Z] (\S+)$',nm,re.M)
  self.assertEqual(len(symbols),len(set(symbols)))
  p=subprocess.run([str(binary)],capture_output=True,text=True,timeout=120)
  print(p.stdout,end='');self.assertEqual(p.returncode,0,p.stdout+p.stderr)
  self.assertIn('PASS dispatch executed packed=',p.stdout)
 def test_target_and_audit(self):
  info=opengl32.build(self.out/'builtin')
  audit=json.loads((self.out/'builtin/opengl32-audit.json').read_text())
  self.assertTrue(info['sha256']);self.assertTrue(audit['packed_worker'])
  self.assertFalse(audit['simd_instructions'])
  for bad in ('0000 <_triangle_scalar>:\n  0: pmullw %mm1, %mm0\n',
              '0000 <_triangle_packed>:\n  0: paddw %xmm1, %xmm0\n',
              '0000 <_triangle_packed>:\n  0: pmulhuw %mm1, %mm0\n'):
   with self.assertRaises(ValueError):opengl32.audit_object(bad,True)
  print('PASS production i686 PE/DLL build; MMX confined to worker, SSE1 PSHUFW, EMMS; no SSE2/AVX')
 def test_isa_allowlist(self):
  tail='  8: pmulhuw %mm1, %mm0\n  c: emms\n'
  allowed='0000 <_triangle_packed>:\n  0: paddw %mm1, %mm0\n'+tail
  self.assertTrue(opengl32.audit_object(allowed,True))
  for instruction in ('paddq %mm1, %mm0','pmuludq %mm1, %mm0',
      'pshufb %mm1, %mm0','vzeroupper','vzeroall','mfence','lfence',
      'pause','lddqu (%eax), %xmm0','movq %xmm1, %xmm0',
      'crc32l %eax, %ebx','andnl %eax, %ebx, %ecx','made_up_opcode'):
   source='0000 <_triangle_packed>:\n  0: '+instruction+'\n'+tail
   for linked in (False,True):
    with self.subTest(instruction=instruction,linked=linked):
     with self.assertRaises(ValueError):opengl32.audit_object(source,True,linked=linked)
  for instruction in ('pmulhuw %mm1, %mm0','xorps %xmm0, %xmm0','emms','sfence'):
   with self.assertRaises(ValueError):
    opengl32.audit_object('0000 <_triangle_scalar>:\n  0: '+instruction+'\n'+tail,True)
  print('PASS ISA opcode allowlist rejects post-SSE1 MMX and operand-free instructions, objects and DLL')
 def test_xmm_scheduler_preservation(self):
  binary=self.out/'xmm-state'
  subprocess.run(['clang','-std=c17','-O2','-Wall','-Wextra','-Werror','-pthread',
    '-fsanitize=undefined','-fno-sanitize-recover=all',str(HERE/'xmm_state.c'),'-o',str(binary)],check=True)
  p=subprocess.run([str(binary)],capture_output=True,text=True,timeout=60)
  print(p.stdout,end='');self.assertEqual(p.returncode,0,p.stdout+p.stderr)
 def test_installed_sdk_compilation(self):
  sdk=Path(os.environ.get('CIUKI_SDK_ROOT',ROOT/'build/tools/ciuki-sdk'))
  if not (sdk/'manifest.json').is_file():sdk=ROOT.parent/'CiukiOS/build/tools/ciuki-sdk'
  self.assertTrue((sdk/'manifest.json').is_file(),'installed SDK prerequisite missing')
  # The installed wrapper writes work/temp. Copy only its small manifest and
  # wrapper, with a read-only sysroot link, so the shared SDK stays untouched.
  with tempfile.TemporaryDirectory(dir=self.out) as temp:
   local=Path(temp);(local/'bin').mkdir()
   shutil.copy2(sdk/'manifest.json',local/'manifest.json')
   shutil.copy2(sdk/'bin/ciuki-cc',local/'bin/ciuki-cc')
   (local/'sysroot').symlink_to((sdk/'sysroot').resolve(),target_is_directory=True)
   obj=self.out/'sdk-native.o'
   subprocess.run([str(local/'bin/ciuki-cc'),'-DCIUKI_GL_NATIVE','-O2',
     '-Wall','-Wextra','-Werror','-Wno-unused-function','-c',
     str(ROOT/'sdk/libgl/software/renderer.c'),'-o',str(obj)],check=True)
  dis=subprocess.check_output(['llvm-objdump','-d','--no-show-raw-insn',str(obj)],text=True)
  opengl32.audit_object(dis)
  print('PASS pinned installed i686 SDK compilation; native object retains scalar ABI')
 def test_i686_stack_and_attachment_alignment(self):
  binary=self.out/'i686-stack'
  subprocess.run(['clang','--target=i686-linux-gnu','-march=pentiumpro','-O2',
    '-mno-sse','-mno-sse2','-mno-mmx','-ffreestanding','-fno-builtin',
    '-fno-stack-protector','-fno-vectorize','-fno-slp-vectorize','-nostdlib',
    '-static','-fuse-ld=lld','-Wall','-Wextra','-Werror','-Wno-unused-function',
    str(HERE/'i686_stack.c'),str(HERE/'i686_stack.S'),'-o',str(binary)],check=True)
  dis=subprocess.check_output(['llvm-objdump','-d','--no-show-raw-insn',str(binary)],text=True)
  prologue=dis.split('<triangle_packed>:',1)[1].splitlines()[:10]
  self.assertRegex('\n'.join(prologue),r'andl\s+\$-0x10, %esp')
  opengl32.audit_object(dis.replace('<triangle_packed>:','<_triangle_packed>:'),True)
  p=subprocess.run([str(binary)],timeout=30)
  if p.returncode==-signal.SIGSYS:
   self.skipTest('i686 compilation/alignment/ISA audits pass; sandbox denies 32-bit exit syscall, runtime result unqualified')
  self.assertEqual(p.returncode,0)
  print('PASS executed i686 worker: ESP mod 16 = 0,4,8,12; naturally aligned, non-SIMD-aligned color/D24; exact scalar equality')

def benchmark():
 from tests.host.win32.gl.test_gl import GLTests,check_quake3
 GLTests.build(sanitize=False,profile=False)
 times={};routine_times={}
 for trial in range(5):
  for scalar in ((True,False) if trial%2 else (False,True)):
   env={k:v for k,v in os.environ.items() if k!='CIUKI_GL_TEST_SCALAR'}
   if scalar:env['CIUKI_GL_TEST_SCALAR']='1'
   for depth in (16,24):
    p=subprocess.run([str(GLTests.binary),'--quake3' if depth==16 else '--quake3-default'],
      capture_output=True,text=True,env=env,timeout=120)
    assert not p.returncode,p.stdout+p.stderr
    check_quake3(p.stdout,default_format=depth==24)
    for passes,checksum,ns in re.findall(r'GL_Q3 width=640 height=480 passes=(\d+).*checksum=(\d+) ns_frame=(\d+)',p.stdout):
     key=(depth,int(passes),'scalar' if scalar else 'packed')
     times.setdefault(key,[]).append(int(ns))
     print(f'SWGL_AB trial={trial} depth={depth} passes={passes} mode={key[2]} checksum={checksum} ns={ns}',flush=True)
 out=ROOT/'build/host/win32/swgl';out.mkdir(parents=True,exist_ok=True)
 binary=out/'routines'
 subprocess.run(['clang','-std=c17','-D_POSIX_C_SOURCE=200809L','-O2','-Wall','-Wextra',
   '-Werror','-Wno-unused-function','-fno-vectorize','-fno-slp-vectorize',
   str(HERE/'swgl_packed.c'),'-o',str(binary)],check=True)
 for trial in range(5):
  p=subprocess.run([str(binary),'--benchmark'],capture_output=True,text=True,timeout=120)
  assert not p.returncode,p.stdout+p.stderr
  for name,mode,checksum,ns in re.findall(r'SWGL_ROUTINE routine=(\S+) mode=(\S+).*checksum=(\d+) ns=(\d+)',p.stdout):
   routine_times.setdefault((name,mode),[]).append(int(ns))
   print(f'SWGL_ROUTINE_AB trial={trial} routine={name} mode={mode} checksum={checksum} ns={ns}',flush=True)
 for depth in (16,24):
  for passes in (1,2):
   scalar=statistics.median(times[(depth,passes,'scalar')]);packed=statistics.median(times[(depth,passes,'packed')])
   print(f'SWGL_GAIN depth={depth} passes={passes} scalar_ns={scalar} packed_ns={packed} speedup={scalar/packed:.3f} target_met={int(scalar>=2*packed)}')
 for name in sorted({k[0] for k in routine_times}):
  scalar=statistics.median(routine_times[(name,'scalar')]);packed=statistics.median(routine_times[(name,'packed')])
  print(f'SWGL_ROUTINE_GAIN routine={name} scalar_ns={scalar} packed_ns={packed} speedup={scalar/packed:.3f}')

if __name__=='__main__':
 if '--benchmark' in sys.argv:benchmark();raise SystemExit(0)
 if '--ubsan' in sys.argv:
  # Retain the choice for the test; unittest itself does not accept this flag.
  unittest.main(argv=[x for x in sys.argv if x!='--ubsan'])
 else:unittest.main()
