import runpy
"""Win32 production GL/GDI model, ABI and stored render checksums."""
# SPDX-License-Identifier: MIT
import importlib.util
import os
import json
import re
import sys
from pathlib import Path
import subprocess
import tempfile
import unittest
from unittest.mock import patch
from scripts.win32 import gdi32
ROOT=Path(__file__).resolve().parents[4]
HERE=Path(__file__).resolve().parent
# Each family owns its backend sources and fixture; shared units stay here.
# The selector compiles through kernel_engine.c so family conditionals cannot
# accidentally run Savage's T23-only lease checks for another adapter.
KERNEL_FAMILIES = {
 'savage': dict(name='savage', define=None, engine='kernel_engine.c',
                sources=('s3savage/savage3d.c',), replaces=()),
 'tdfx': dict(name='tdfx', define='GL_KERNEL_FAMILY_TDFX', engine='kernel_engine.c',
                sources=('tdfx/tdfx3d.c','tdfx/tdfx3d_experiment.c','tdfx/tdfx3d_backend.c','tdfx/tdfx3d_probe.c'),
                support_sources=('tests/host/win32/gl/tdfx_nearest.c',),
                replaces=('s3savage/savage3d.c','render3d_native.c')),
 'i810': dict(name='i810', define='GL_KERNEL_FAMILY_I810', engine='kernel_engine.c',
                sources=('i810/i8103d.c','i810/i8103d_runtime.c','i810/i8103d_probe.c'),
                replaces=('s3savage/savage3d.c',)),
 'i830': dict(name='i830', define='GL_KERNEL_FAMILY_I830', engine='kernel_engine.c',
                sources=('intel2d/intel3d.c','intel2d/intel3d_probe.c'),
                replaces=('s3savage/savage3d.c','render3d_native.c')),
 'rage128': dict(name='rage128', define='GL_KERNEL_FAMILY_RAGE128', engine='kernel_engine.c',
                sources=('rage128/rage3d.c',),
                replaces=('s3savage/savage3d.c','render3d_native.c')),
 'radeon': dict(name='radeon', define='GL_KERNEL_FAMILY_RADEON', engine='kernel_engine.c',
                sources=('radeon2d/radeon3d.c','radeon2d/engine.c','radeon2d/cursor.c','swdib.c'),
                replaces=('s3savage/savage3d.c','render3d_native.c')),
 'matrox': dict(name='matrox', define='GL_KERNEL_FAMILY_MATROX', engine='kernel_engine.c',
                sources=('matrox/matrox3d.c','matrox/engine.c'),
                replaces=('s3savage/savage3d.c',)),
 'mach64': dict(name='mach64', define='GL_KERNEL_FAMILY_MACH64', engine='kernel_engine.c',
                sources=('mach64/mach64_3d.c','mach64/engine.c'),
                support_sources=('tests/host/mach64_3d_model.c',),
                replaces=('s3savage/savage3d.c',)),
 'sis300': dict(name='sis300', define='GL_KERNEL_FAMILY_SIS300', engine='kernel_engine.c',
                sources=('sis/sis3d.c','sis/engine.c','sis/cursor.c'),
                support_sources=('tests/host/sis3d_model.c',),
                replaces=('s3savage/savage3d.c',)),
 'vmwaresvga': dict(name='vmwaresvga', define='GL_KERNEL_FAMILY_VMWARE', engine='kernel_engine.c',
                sources=('vmwaresvga/vmwaresvga3d.c','vmwaresvga/engine.c'),
                support_sources=('tests/host/vmwaresvga3d_model.c',),
                extra_defines=('SVGA_H1_HOST=SVGA_HOST_VMWARE',),
                replaces=('s3savage/savage3d.c',)),
 'vmwaresvga-vbox': dict(name='vmwaresvga-vbox', define='GL_KERNEL_FAMILY_VMWARE', engine='kernel_engine.c',
                sources=('vmwaresvga/vmwaresvga3d.c','vmwaresvga/engine.c'),
                support_sources=('tests/host/vmwaresvga3d_model.c',),
                extra_defines=('SVGA_H1_HOST=SVGA_HOST_VBOX_GL',),
                replaces=('s3savage/savage3d.c',)),
 'virge': dict(name='virge', define='GL_KERNEL_FAMILY_VIRGE', engine='kernel_engine.c',
                sources=('s3virge/virge3d.c',),
                replaces=('s3savage/savage3d.c','render3d_native.c')),
 'unichrome': dict(name='unichrome', define='GL_KERNEL_FAMILY_UNICHROME', engine='kernel_engine.c',
                sources=('unichrome/engine.c','unichrome/unichrome3d.c','unichrome/unichrome3d_state.c',
                         'unichrome/unichrome3d_backend.c','unichrome/unichrome3d_probe.c','swdib.c'),
                replaces=('s3savage/savage3d.c',)),
}

class GLTests(unittest.TestCase):
 @classmethod
 def setUpClass(cls):
  cls.build(sanitize=True)
 @classmethod
 def build(cls,sanitize,profile=True,gamma_hooks=True,kernel_family="savage",ubsan=False,
           extra_sources=(),extra_flags=(),extra_link_flags=()):
  family=KERNEL_FAMILIES[kernel_family]
  out=ROOT/'build/host/win32/gl';out.mkdir(parents=True,exist_ok=True);cls.out=out
  spec=importlib.util.spec_from_file_location('glbuild',ROOT/'sdk/libgl/build.py');gl=importlib.util.module_from_spec(spec);spec.loader.exec_module(gl)
  lib=gl.host_tinygl(sanitize=sanitize)
  units=[ROOT/'sdk/win32/gdi32'/n for n in gdi32.SOURCES if n not in ('compiler.c','compiler.S')]
  units += [ROOT/'sdk/win32/services/bytes.c',ROOT/'tests/host/win32/gdi32/support.c',ROOT/'tests/host/win32/no_environment.c',HERE/'engine.c',HERE/'census.c',HERE/'amendment.c',HERE/'review.c',HERE/'amendment2.c',HERE/'transport.c',HERE/'fixture.c',HERE/'quake3.c',HERE/'raster.c',HERE/'raster_reference.c',HERE/'q3savage.c']
  units += list((ROOT/'sdk/win32/opengl32').glob('*.c'))+[ROOT/'sdk/libgl/software/renderer.c']
  units += [HERE/'perfgl.c']
  fixture_source=(ROOT/'tests/host/savage3d_backend_test.c').read_text()
  (out/'savage3d_backend_fixture.inc').write_text(fixture_source.replace('int main(int argc,char **argv)','int frozen_3d_main(int argc,char **argv)'))
  fixture_source=(ROOT/'tests/host/savage2d_test.c').read_text()
  (out/'savage2d_fixture.inc').write_text(fixture_source.replace('\nint main(void)\n','\nint frozen_2d_main(void)\n'))
  if kernel_family=='i830':
   fixture_source=(ROOT/'tests/host/intel3d_test.c').read_text()
   (out/'intel3d_fixture.inc').write_text(fixture_source.replace('int main(int argc,char **argv)','int intel3d_fixture_main(int argc,char **argv)'))
  units += [HERE/'hardware.c',HERE/family['engine'],HERE/'kernel_replay.c']
  video_units=('render3d.c','render3d_scalar.c','render3d_native.c','render3d_transport.c',
               *KERNEL_FAMILIES['savage']['sources'])
  video_units=[n for n in video_units if n not in family['replaces']]
  video_units += [n for n in family['sources'] if n not in video_units]
  units += [ROOT/'src/kernel/drivers/video'/n for n in video_units]
  units += [ROOT/n for n in family.get('support_sources',())]
  units += [ROOT/'src/kernel/lib/fmt.c']
  units += runpy.run_path(str(ROOT/'tests/host/test_savage_owner.py'))['sources']()
  units += [Path(p) for p in extra_sources]
  cls.binary=out/(('engine' if sanitize else 'benchmark')+('' if gamma_hooks else '-no-gamma')+('' if kernel_family=='savage' else '-'+family['name']))
  flags=['-std=c17','-D_GNU_SOURCE','-DW32_HOST_MODEL','-O2','-g','-ffp-contract=off','-Wall','-Wextra','-Werror','-Wno-unused-function','-fno-vectorize','-fno-slp-vectorize','-I'+str(ROOT/'sdk/win32/include'),'-I'+str(ROOT/'sdk/libgl/vendor/include')]
  flags+=['-I'+str(ROOT/'src/kernel/include'),'-I'+str(ROOT/'tests/host'),'-I'+str(out)]
  if family['define']:flags+=['-D'+family['define']]
  flags+=['-D'+define for define in family.get('extra_defines',())]
  flags+=list(extra_flags)
  if sanitize or ubsan:flags+=['-fsanitize='+('address,undefined' if sanitize else 'undefined'),'-fno-sanitize-recover=all']
  if profile:flags+=['-DSW_PROFILE']
  if not gamma_hooks:flags+=['-DGL_TEST_NO_GAMMA']
  fixture=out/('fixture-sanitize.o' if sanitize else 'fixture.o')
  subprocess.run(['clang',*flags,'-include',str(HERE/'aliases.h'),'-Dentry=gl_fixture_entry',
    '-DwglUseFontBitmapsA=gl_fixture_font','-c',str(ROOT/'src/probes/win32_gl/exercise.c'),'-o',str(fixture)],check=True)
  units+=[fixture]
  units += [ROOT/'src/probes/win32_gl/scenes.c']
  from scripts.win32 import glu32
  units += glu32.host_objects(out,flags,production_gl=True)
  units += [ROOT/'tests/host/win32/glu/heap.c']
  glu_fixture=out/'glu-fixture.o'
  subprocess.run(['clang',*flags,'-include',str(HERE/'aliases.h'),'-c',
    str(ROOT/'src/probes/win32_gl/glu.c'),'-o',str(glu_fixture)],check=True)
  units += [glu_fixture]
  subprocess.run(['clang',*flags,*map(str,units),str(lib),'-lm','-pthread',*extra_link_flags,'-o',str(cls.binary)],check=True)
  # The differential oracle includes the authored scalar backend, with every
  # external definition renamed. Audit the linked symbol table for collisions.
  nm=subprocess.check_output(['nm','--defined-only',str(cls.binary)],text=True)
  external=[m[1] for m in re.finditer(r'^[0-9a-fA-F]+ [A-Z] (\S+)$',nm,re.M)]
  assert len(external)==len(set(external)), 'duplicate external GL symbol'
  if kernel_family in ('i830','rage128','tdfx','sis300','virge','unichrome'):
   assert not any(n.startswith('savage3d_') for n in external), 'unexpected Savage backend'
   assert {'i830':'intel3d_backend','rage128':'r1283d_backend','tdfx':'tdfx3d_backend','sis300':'sis3d_backend','virge':'virge3d_backend','unichrome':'uc3d_backend'}[kernel_family] in external
  cls.present=out/('present' if sanitize else 'present-benchmark')
  subprocess.run(['clang',*flags,'-include',str(ROOT/'tests/host/desktop/replay_base.h'),str(HERE/'present_test.c'),str(ROOT/'apps/desktop/gl_present.c'),str(ROOT/'apps/desktop/protocol.c'),str(ROOT/'apps/libdeskui/v3.c'),'-o',str(cls.present)],check=True)
 def test_export_surface_and_probe_registration(self):
  from scripts.win32 import census,opengl32
  opengl32.build(self.out/'builtin')
  rows=json.loads((ROOT/'sdk/win32/opengl32/abi.json').read_text())['functions']+json.loads((ROOT/'sdk/win32/opengl32/extensions.json').read_text())
  self.assertEqual(len(rows[:336]),336)
  info=census.inspect((self.out/'builtin/opengl32.dll').read_bytes())
  names={name for row in info['exports'] for name in row['names']}
  self.assertFalse({row['name'] for row in rows}-names)
  self.assertTrue({'wglCreateContext','wglDeleteContext','wglMakeCurrent','wglGetCurrentContext','wglGetCurrentDC','wglGetProcAddress','wglShareLists','wglUseFontBitmapsA','wglUseFontBitmapsW'}<=names)
  self.assertTrue({'wglChoosePixelFormat','wglDescribePixelFormat','wglGetPixelFormat','wglSetPixelFormat','wglSwapBuffers'}<=names)
  selector=(ROOT/'src/kernel/probes/selector.c').read_text()
  loader=(ROOT/'src/boot/ciukldr/menu.inc').read_text()
  model=(ROOT/'scripts/test/loader_model.py').read_text()
  self.assertEqual(selector.count('"w32-gl"'),1);self.assertEqual(loader.count("'w32-gl'"),1);self.assertEqual(model.count("'w32-gl'"),1)
  case=next(c for c in json.loads((ROOT/'tests/suites/f5-core.json').read_text())['cases'] if c['id']=='w32-gl-qemu-t23')
  self.assertIn('unrun',case['integration_pending'])
  self.assertIn('0x100e0000',case['integration_pending'])
  self.assertEqual(case['selector'],'f5:w32-gl run={run_id}')
  goldens=json.loads((HERE/'goldens.json').read_text())
  scenes=[p for p in case['expected']['predicates'] if p['where']['case']=='scene']
  self.assertEqual({str(p['where']['scene']):p['fields']['checksum']['eq'] for p in scenes},goldens)
 def test_present_completion(self):
  p=subprocess.run([str(self.present)],capture_output=True,text=True,timeout=60)
  print(p.stdout,end='');self.assertEqual(p.returncode,0,p.stdout+p.stderr)
 def test_guest_content_and_completion_predicates(self):
  with patch.object(sys,'path',[str(ROOT/'scripts/test'),*sys.path]):
   from evidence import evaluate_predicates,EvidenceError
  case=next(c for c in json.loads((ROOT/'tests/suites/f5-core.json').read_text())['cases'] if c['id']=='w32-gl-qemu-t23')
  records=[]
  for p in case['expected']['predicates']:
   records.append({k:str(v) for k,v in {**p['where'],**{k:r.get('eq',r.get('ge',1)) for k,r in p['fields'].items()}}.items()})
  self.assertEqual(evaluate_predicates(records,case['expected']),[])
  for field,value in (('checksum','1'),('frames','6')):
   bad=[dict(r) for r in records];bad[0][field]=value
   with self.assertRaises(EvidenceError):evaluate_predicates(bad,case['expected'])
  bad=[dict(r) for r in records];next(r for r in bad if r.get('case')=='capabilities')['display_width']='0'
  with self.assertRaises(EvidenceError):evaluate_predicates(bad,case['expected'])
  for field in ('completed','coverage','presented'):
   bad=[dict(r) for r in records];next(r for r in bad if r.get('case')=='glu')[field]='0'
   with self.assertRaises(EvidenceError):evaluate_predicates(bad,case['expected'])
 @classmethod
 def build_compositor(cls,sanitize=True,ubsan=False):
  from tests.host.desktop.test_desktop import SHELL_SOURCES
  sources=[ROOT/'apps/desktop'/n for n in ('protocol.c','client.c','input.c','compositor.c','theme.c','gl_present.c')]
  sources+=SHELL_SOURCES+[ROOT/'apps/libdeskui'/n for n in ('icons.c','icon_map.c','iconx.c','fileicon.c','v3.c')]
  sources+=[ROOT/'tests/host/desktop'/n for n in ('fake.c','v3_test.c')]
  bridge=cls.out/'play-observer.o'
  subprocess.run(['clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror',
    *(['-fsanitize='+('address,undefined' if sanitize else 'undefined'),'-fno-sanitize-recover=all'] if sanitize or ubsan else []),
    '-I'+str(ROOT/'src/kernel/include'),'-c',str(ROOT/'tests/host/play_observer_bridge.c'),'-o',str(bridge)],check=True)
  sources+=[bridge,ROOT/'src/kernel/lib/fmt.c']
  binary=cls.out/('compositor' if sanitize else 'compositor-benchmark')
  subprocess.run(['clang','-std=c17','-D_POSIX_C_SOURCE=200809L','-O1','-g','-Wall','-Wextra','-Werror',
    *(['-fsanitize='+('address,undefined' if sanitize else 'undefined'),'-fno-sanitize-recover=all'] if sanitize or ubsan else []),'-include',str(ROOT/'tests/host/desktop/replay_base.h'),
    '-I'+str(ROOT/'apps/desktop'),'-I'+str(ROOT/'src/kernel/include'),*map(str,sources),'-o',str(binary)],check=True)
  return binary
 def test_production_compositor_completion(self):
  binary=self.build_compositor()
  p=subprocess.run([str(binary),'--gl-present-only'],capture_output=True,text=True,timeout=60)
  print(p.stdout,end='');self.assertEqual(p.returncode,0,p.stdout+p.stderr)
  self.assertIn('PASS fx-playobs production GL compositor-to-observer',p.stdout)
 def test_scenes(self):
  p=subprocess.run([str(self.binary)],capture_output=True,text=True,timeout=60)
  print(p.stdout,end='');self.assertEqual(p.returncode,0,p.stdout+p.stderr)
  actual={m[1]:int(m[2]) for m in re.finditer(r'GL_SCENE scene=(\d+) checksum=(\d+)',p.stdout)}
  self.assertEqual(actual,json.loads((HERE/'goldens.json').read_text()))
  amendment={m[1]:int(m[2]) for m in re.finditer(r'GL_AMENDMENT name=(\S+) checksum=(\d+)',p.stdout)}
  self.assertEqual(amendment,json.loads((HERE/'amendment-goldens.json').read_text()))
 def test_quake3_replay(self):
  p=subprocess.run([str(self.binary),'--quake3'],capture_output=True,text=True,timeout=120)
  print(p.stdout,end='');self.assertEqual(p.returncode,0,p.stdout+p.stderr)
  check_quake3(p.stdout,sanitize=True)
 def test_perfgl_present(self):
  p=subprocess.run([str(self.binary),'--perfgl'],capture_output=True,text=True,timeout=60)
  print(p.stdout,end='');self.assertEqual(p.returncode,0,p.stdout+p.stderr)
 def test_kernel_transport(self):
  p=subprocess.run([str(self.binary),'--kernel-transport'],capture_output=True,text=True,timeout=600)
  print(p.stdout,end='');self.assertEqual(p.returncode,0,p.stdout+p.stderr)
 def test_census(self):
  p=subprocess.run([str(self.binary),'--census'],capture_output=True,text=True,timeout=60)
  print(p.stdout,end='');self.assertEqual(p.returncode,0,p.stdout+p.stderr)
  self.assertIn('PASS census:',p.stdout)
 def test_census_exit_after_abandoned_lock_release(self):
  p=subprocess.run([str(self.binary),'--census-exit'],capture_output=True,text=True,timeout=60)
  print(p.stdout,end='');self.assertEqual(p.returncode,0,p.stdout+p.stderr)
  self.assertIn('PASS census exit:',p.stdout)
 def test_hardware_adapter(self):
  p=subprocess.run([str(self.binary),'--hardware'],capture_output=True,text=True,timeout=60)
  print(p.stdout,end='');self.assertEqual(p.returncode,0,p.stdout+p.stderr)
  self.assertRegex(p.stdout,r'\[gl\] path=(?:scalar|mmx-sse1) phase=select reason=qualification_timeout')
  self.assertRegex(p.stdout,r'\[gl\] path=(?:scalar|mmx-sse1) phase=select reason=qualification_busy')
 def test_render3d_minimum(self):
  binary=self.out/'minimum'
  subprocess.run(['clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror',
    '-fsanitize=address,undefined','-fno-sanitize-recover=all',
    '-I'+str(ROOT/'src/kernel/include'),str(HERE/'minimum_test.c'),
    str(ROOT/'sdk/win32/opengl32/minimum.c'),str(ROOT/'sdk/libgl/software/renderer.c'),
    str(ROOT/'src/kernel/drivers/video/render3d_scalar.c'),'-o',str(binary)],check=True)
  p=subprocess.run([str(binary)],capture_output=True,text=True,timeout=60)
  print(p.stdout,end='');self.assertEqual(p.returncode,0,p.stdout+p.stderr)
 def test_hardware_quake3_replay(self):
  p=subprocess.run([str(self.binary),'--hardware-quake3'],capture_output=True,text=True,timeout=900)
  print(p.stdout,end='');self.assertEqual(p.returncode,0,p.stdout+p.stderr)
  check_quake3(p.stdout,sanitize=True)
  row=re.search(r'GL_HW_MODEL submissions=(\d+) vertices=(\d+)',p.stdout)
  self.assertIsNotNone(row);self.assertGreater(int(row[2]),10000)
  self.assertLess(int(row[1])*3,int(row[2]))
  self.assertEqual(len(re.findall(r'^GL_HW_REPLAY .* frames=4 ',p.stdout,re.M)),4)
  self.assertRegex(p.stdout,r"\[gl\] path=render3d phase=select reason=qualified")
  check_savage_h1(p.stdout)
  self.assertEqual(len(re.findall(r'^GL_T23_LEASE .* retained_targets=1 minimum_recheck=1 PASS$',p.stdout,re.M)),2)
  check_lease_flow(p.stdout,16)
 def test_hardware_mixed_fallback(self):
  # fx-gl-fallback: refused states are drawn on the CPU per draw, the
  # context stays on render3d; one log line per distinct refused state and
  # a per-second draw record; a real fault still retires hardware for good.
  p=subprocess.run([str(self.binary),'--hardware-mixed'],capture_output=True,text=True,timeout=900)
  print(p.stdout,end='');self.assertEqual(p.returncode,0,p.stdout+p.stderr)
  self.assertIn('PASS fx-gl-fallback Quake III state mix',p.stdout)
  self.assertEqual(len(re.findall(r'^GL_MIXED frame=',p.stdout,re.M)),10)
  states=re.findall(r'^\[gl\] refused state c=(\d+) n=(\d+) reason=(\S+) (draw|clear) flags=([0-9a-f]+)(.*)$',p.stdout,re.M)
  self.assertTrue(states,p.stdout)
  for c,n,reason,kind,flags,rest in states:
   self.assertRegex(rest,r' w=640 h=480$')
  reasons={r for _,_,r,_,_,_ in states}
  self.assertIn('fog',reasons)
  self.assertTrue(any('t0=1024x1024' in rest for *_,rest in states),states)
  # distinct per context: no signature line repeats
  self.assertEqual(len({(c,flags,rest,reason) for c,n,reason,kind,flags,rest in states}),len(states))
  draws=re.findall(r'^\[gl\] draws c=\d+ ms=(\d+) frames=(\d+) hw=(\d+) cpu=(\d+) refused=(\d+) switches=(\d+) cpu_frames=(\d+) states=(\d+) hardware=(\d) failed=(\d) losses=\d+ waits=\d+$',p.stdout,re.M)
  self.assertGreaterEqual(len(draws),3,p.stdout)
  self.assertTrue(all(int(ms)>=1000 for ms,*_ in draws))
  self.assertTrue(any(int(hw)>0 and int(cpu)>0 and fail=='0' and hwon=='1' for ms,fr,hw,cpu,ref,sw,cf,st,hwon,fail in draws))
  self.assertTrue(any(int(cf)>0 for ms,fr,hw,cpu,ref,sw,cf,st,hwon,fail in draws))
  self.assertRegex(p.stdout,r'(?m)^\[gl\] cpu frames c=\d+ frames=1 ')
  # Only the real fault is permanent.
  lost=re.findall(r'^\[gl\] hardware lost .* permanent=(\d)',p.stdout,re.M)
  self.assertEqual(lost,['1'])
  self.assertRegex(p.stdout,r'\[gl\] path=(?:scalar|mmx-sse1) phase=select reason=context_failed')
 def test_q3_savage_refused_states(self):
  # fx-q3-savage (T23 982b2c54): the eight refused Quake III states on the
  # fake Savage with the T23 heap and transfer costs, a timed-out submit
  # that reopens (permanent=0) and a hang retired after eight losses.
  p=subprocess.run([str(self.binary),'--q3-savage'],capture_output=True,text=True,timeout=900)
  print(p.stdout[-6000:],end='');self.assertEqual(p.returncode,0,p.stdout[-6000:]+p.stderr[-6000:])
  self.assertIn('PASS fx-q3-savage',p.stdout)
  row=re.search(r'^GL_Q3_SAVAGE states=8 triangles=\d+ clipped_triangles=(\d+) gpu_draws=(\d+) cpu_draws=0 refused_states=0 ',p.stdout,re.M)
  self.assertTrue(row and row[1]==row[2],p.stdout[-4000:])
  self.assertNotRegex(p.stdout,r'(?m)^\[gl\] refused state .* reason=(scissor|texture-layout|sampler) ')
  # Back-pressure codes only (ETIMEDOUT, then EAGAIN behind the job the
  # never-completing device keeps queued): nine reopened losses, then the hang.
  lost=re.findall(r'^\[gl\] hardware lost .* code=(-110|-11|-16) permanent=(\d)',p.stdout,re.M)
  self.assertEqual([k for _,k in lost],['0']*9+['1'])
  self.assertEqual(lost[0][0],'-110')
 def test_hardware_quake3_default_format_replay(self):
  p=subprocess.run([str(self.binary),'--hardware-quake3-default'],capture_output=True,text=True,timeout=900)
  print(p.stdout,end='');self.assertEqual(p.returncode,0,p.stdout+p.stderr)
  check_quake3(p.stdout,sanitize=True,default_format=True)
  self.assertRegex(p.stdout,r"\[gl\] path=render3d phase=select reason=qualified")
  check_savage_h1(p.stdout)
  self.assertEqual(len(re.findall(r'^GL_T23_LEASE .* retained_targets=1 minimum_recheck=1 PASS$',p.stdout,re.M)),2)
  check_lease_flow(p.stdout,24)
  formats=re.findall(r'^GL_SAVAGE_FORMAT width=(\d+) height=(\d+) request=24/8 selected=(\d+) depth=(\d+) stencil=(\d+)',p.stdout,re.M)
  self.assertEqual(len(formats),4)
  self.assertEqual(sorted(w for w,h,selected,depth,stencil in formats),['1024','1024','640','640'])
  for w,h,selected,depth,stencil in formats:
   self.assertEqual((selected,depth,stencil),('9','24','8'))
 def test_quake3_default_format_replay(self):
  p=subprocess.run([str(self.binary),'--quake3-default'],capture_output=True,text=True,timeout=120)
  print(p.stdout,end='');self.assertEqual(p.returncode,0,p.stdout+p.stderr)
  check_quake3(p.stdout,sanitize=True,default_format=True)
 def test_swgl_dispatch_replay(self):
  for scalar in (True,False):
   env={k:v for k,v in os.environ.items() if k!='CIUKI_GL_TEST_SCALAR'}
   if scalar:env['CIUKI_GL_TEST_SCALAR']='1'
   p=subprocess.run([str(self.binary),'--quake3'],capture_output=True,text=True,env=env,timeout=120)
   print(p.stdout,end='');self.assertEqual(p.returncode,0,p.stdout+p.stderr)
   check_quake3(p.stdout,sanitize=True)
   opened=re.findall(r'^\[gl\] path=(\S+) phase=select reason=\S+ c=(\d+) caps=(\d+) width=\d+ height=\d+ depth=\d+ stencil=\d+\s*$',p.stdout,re.M)
   closed=re.findall(r'GL_SW phase=close c=(\d+) caps=(\d+) worker=(\S+)',p.stdout)
   self.assertTrue(opened,p.stdout)
   self.assertEqual([(c,caps,path) for path,c,caps in opened],closed)
   self.assertTrue(all(path==('scalar' if scalar else 'mmx-sse1') for path,_,_ in opened))
   rows=re.findall(r'GL_SW phase=close c=\d+ caps=(\d+) worker=\S+ packed_draws=(\d+) scalar_draws=(\d+)',p.stdout)
   self.assertTrue(rows,p.stdout)
   self.assertTrue(all(int(caps)==(0 if scalar else 7) for caps,_,_ in rows))
   self.assertTrue(all(int(packed)==0 if scalar else int(packed)>0 for _,packed,_ in rows))
   self.assertTrue(all(int(draws)>0 if scalar else int(draws)==0 for _,_,draws in rows))
 def test_optional_gamma_seam(self):
  original=self.binary
  try:
   self.build(sanitize=True,gamma_hooks=False)
   p=subprocess.run([str(self.binary),'--amendment2','gamma'],capture_output=True,text=True,timeout=60)
   print(p.stdout,end='');self.assertEqual(p.returncode,0,p.stdout+p.stderr)
  finally:
   type(self).binary=original
 def test_i686_hot_math_has_no_wide_division(self):
  from scripts.win32 import opengl32
  with tempfile.TemporaryDirectory(dir=self.out) as folder:
   source=Path(folder)/'hot.c';ir=source.with_suffix('.ll')
   source.write_text('#include "'+str(ROOT/'sdk/libgl/software/renderer.c')+'"\n'
     'int audit_repeat(int64_t uv) { return coordinate(uv, GL_REPEAT); }\n'
     'uint64_t audit_reciprocal(unsigned q) { return reciprocal48(q); }\n')
   subprocess.run(['clang',*opengl32.FLAGS,'-S','-emit-llvm',str(source),'-o',str(ir)],check=True)
   bodies=dict(re.findall(r'^define [^\n]*@([\w.]+)\([^\n]*\).*?\{(.*?)^}',ir.read_text(),re.M|re.S))
   pending=['audit_repeat','audit_reciprocal'];seen=set()
   while pending:
    name=pending.pop()
    if name in seen:continue
    seen.add(name);body=bodies[name]
    self.assertNotRegex(body,r'\b(?:sdiv|udiv|srem|urem) i64\b',name)
    pending += [n for n in re.findall(r'\bcall\b[^\n]*@([\w.]+)\(',body) if n in bodies]

class TdfxGLTests(unittest.TestCase):
 build=classmethod(GLTests.build.__func__)
 @classmethod
 def setUpClass(cls):
  cls.build(sanitize=True,kernel_family='tdfx')
 def test_h1(self):
  for chip in ('5','9'):
   with self.subTest(chip=chip):
    p=subprocess.run([str(self.binary),'--hardware-quake3'],
      env={**os.environ,'CIUKI_TDFX_CHIP':chip},capture_output=True,text=True,timeout=900)
    print(p.stdout,end='',flush=True)
    rows=re.findall(r'^GL_TDFX_H1 chip=(\S+) scope=(\S+) width=(\d+) height=(\d+) frame=(\d+) gpu_draws=(\d+) gpu_fragments=(\d+) cpu_draws=(\d+) cpu_fragments=(\d+)',p.stdout,re.M)
    self.assertEqual(len(rows),12,p.stdout+p.stderr)
    self.assertEqual({(r[1],r[2],r[3],r[4]) for r in rows},
      {(scope,w,h,str(f)) for scope in ('complete','complete-multipass')
       for w,h in (('640','480'),('1024','768')) for f in range(3)})
    for model,scope,w,h,frame,gpu,fragments,cpu,cpu_fragments in rows:
     self.assertEqual(model,'Voodoo3' if chip=='5' else 'VSA100')
     self.assertEqual((gpu,fragments),('0','0'))
     self.assertEqual(int(cpu),3000 if scope=='complete' else 4600)
     self.assertGreater(int(cpu_fragments),0)
    smoke=re.findall(r'^GL_TDFX_NEAREST .*gpu_draws=(\d+) cpu_draws=(\d+)',p.stdout,re.M)
    self.assertEqual(smoke,[('0','1') if chip=='5' else ('1','0')]*2)
    # Audit authored C inclusions as well as linked libraries.
    nm=subprocess.check_output(['nm','--defined-only','--extern-only',str(self.binary)],text=True)
    names=[line.split()[-1] for line in nm.splitlines()]
    self.assertEqual(len(names),len(set(names)))
    self.assertEqual(p.returncode,0,p.stdout+p.stderr)

class Sis300GLTests(unittest.TestCase):
 build=classmethod(GLTests.build.__func__)
 @classmethod
 def setUpClass(cls):
  cls.build(sanitize=bool(os.environ.get('CIUKI_DISPLAY_ASAN')),
            ubsan=True,kernel_family='sis300')
 def test_h1(self):
  p=subprocess.run([str(self.binary),'--hardware-quake3'],capture_output=True,text=True,timeout=900)
  print(p.stdout,end='');self.assertEqual(p.returncode,0,p.stdout+p.stderr)
  rows=re.findall(r'^GL_SIS300_H1 scope=(\S+) width=(\d+) height=(\d+) frame=(\d+) gpu_draws=(\d+) gpu_fragments=(\d+) cpu_draws=(\d+) cpu_fragments=(\d+)',p.stdout,re.M)
  self.assertEqual(len(rows),18)
  self.assertEqual({(r[0],r[1],r[2],r[3]) for r in rows},
    {(scope,w,h,str(f)) for scope in ('prefix','complete','complete-multipass')
     for w,h in (('640','480'),('1024','768')) for f in range(3)})
  for scope,w,h,frame,gpu,fragments,cpu,cpu_fragments in rows:
   # ADD is outside the source-audited capability set: fx-gl-fallback draws
   # only the 398 ADD HUD triangles on the CPU, the context stays on the engine.
   if scope=='prefix':
    self.assertEqual(int(gpu),2202);self.assertGreater(int(fragments),0)
    self.assertEqual((int(cpu),int(cpu_fragments)),(0,0))
   else:
    self.assertEqual(int(gpu),4202 if scope=='complete-multipass' else 2602)
    self.assertGreater(int(fragments),0)
    self.assertEqual(int(cpu),398)
    self.assertGreater(int(cpu_fragments),0)

class VirgeGLTests(unittest.TestCase):
 build=classmethod(GLTests.build.__func__)
 @classmethod
 def setUpClass(cls):
  cls.build(sanitize=True,kernel_family='virge')
 def test_virge_h1_fallback(self):
  p=subprocess.run([str(self.binary),'--virge-quake3'],capture_output=True,text=True,timeout=900)
  print(p.stdout,end='');self.assertEqual(p.returncode,0,p.stdout+p.stderr)
  rows=re.findall(r'^GL_VIRGE_H1 scope=(\S+) width=(\d+) height=(\d+) frame=(\d+) gpu_draws=(\d+) gpu_fragments=(\d+) cpu_draws=(\d+) cpu_fragments=(\d+) writes=(\d+) qualified=0$',p.stdout,re.M)
  self.assertEqual(len(rows),12)
  self.assertEqual({r[:4] for r in rows},
    {(scope,w,h,str(f)) for scope in ('complete','complete-multipass')
     for w,h in (('640','480'),('1024','768')) for f in range(3)})
  for scope,w,h,frame,gpu,fragments,cpu,cpu_fragments,writes in rows:
   self.assertEqual((gpu,fragments,writes),('0','0','0'))
   self.assertEqual(int(cpu),4600 if scope=='complete-multipass' else 3000)
   self.assertGreater(int(cpu_fragments),0)

class UnichromeGLTests(unittest.TestCase):
 # Production GL/GDI/copied wire to the independent VIA PCI engine model,
 # after the real Q1-Q4 probe on that model (f7-30). ASan+UBSan and default
 # leak checking, as for the other families.
 build=classmethod(GLTests.build.__func__)
 @classmethod
 def setUpClass(cls):
  cls.build(sanitize=True,kernel_family='unichrome')
 def test_unichrome_h1(self):
  p=subprocess.run([str(self.binary),'--unichrome-quake3'],capture_output=True,text=True,timeout=900)
  print(p.stdout,end='');self.assertEqual(p.returncode,0,p.stdout+p.stderr)
  check_unichrome_h1(p.stdout)

def check_unichrome_h1(output):
 rows=re.findall(r'^GL_UNICHROME_H1 scope=(\S+) width=(\d+) height=(\d+) frame=(\d+) gpu_draws=(\d+) gpu_fragments=(\d+) cpu_draws=(\d+) cpu_fragments=(\d+) .* queued_gpu=(\d+) .* refused_fog=(\d+) .* context_software=(\d+) downloads=(\d+)$',output,re.M)
 assert len(rows)==18,rows
 assert {r[:4] for r in rows}=={(scope,w,h,str(f)) for scope in ('complete','complete-multipass','refusal')
  for w,h in (('640','480'),('1024','768')) for f in range(3)}
 for scope,w,h,frame,gpu,fragments,cpu,cpu_fragments,queued,fog,software,downloads in rows:
  if scope=='refusal':
   # fx-gl-fallback: opengl32 draws only the 600 fogged model triangles on
   # the CPU over a downloaded copy; the other 2400 stay on the engine in
   # every frame and no draw is counted against a software context.
   assert int(gpu)==int(queued)==2400 and int(fragments)>0 and int(cpu)==600 and int(cpu_fragments)>0
   assert int(fog)==600 and software=='0' and int(downloads)>0
  else:
   assert int(gpu)==(4600 if scope=='complete-multipass' else 3000) and int(fragments)>0
   assert cpu==cpu_fragments==fog==software=='0'
   # GPU-resident attachments: one on-demand colour+depth read per frame
   # (opengl32's frame-end sync), not a readback after every job.
   assert int(downloads)<=2

class I810GLTests(unittest.TestCase):
 # Select the same production build path as every family, with independent
 # fake silicon and no Savage/T23 lease or scanout claims.
 build=classmethod(GLTests.build.__func__)
 @classmethod
 def setUpClass(cls):
  cls.build(sanitize=True,kernel_family='i810')
 def test_i810_quake3_refusal(self):
  p=subprocess.run([str(self.binary),'--i810-quake3'],capture_output=True,text=True,timeout=180)
  print(p.stdout,end='');self.assertEqual(p.returncode,0,p.stdout+p.stderr)
  rows=re.findall(r'^GL_I810_H1 width=(\d+) height=(\d+) frame=(\d+) passes=(\d+) gpu_draws=(\d+) gpu_fragments=(\d+) cpu_draws=(\d+) cpu_fragments=(\d+) writes=(\d+) checksum=(\d+) reference=(\d+)',p.stdout,re.M)
  self.assertEqual(len(rows),12)
  for w,h,frame,passes,gpu,gpu_fragments,cpu,cpu_fragments,writes,checksum,reference in rows:
   self.assertIn((w,h),(('640','480'),('1024','768')))
   self.assertEqual((gpu,gpu_fragments,writes),('0','0','0'))
   self.assertEqual(int(cpu),4600 if passes=='2' else 3000)
   self.assertGreater(int(cpu_fragments),0)
   self.assertEqual(checksum,reference)
 def test_i810_positive(self):
  p=subprocess.run([str(self.binary),'--i810-positive'],capture_output=True,text=True,timeout=120)
  print(p.stdout,end='');self.assertEqual(p.returncode,0,p.stdout+p.stderr)
  self.assertIn('RGB565 production GL positive PASS',p.stdout)
 def test_i810_rgb565_replay(self):
  p=subprocess.run([str(self.binary),'--i810-rgb565-quake3'],capture_output=True,text=True,timeout=900)
  print(p.stdout,end='');self.assertEqual(p.returncode,0,p.stdout+p.stderr)
  rows=re.findall(r'^GL_I810_RGB565_H1 .*gpu_draws=(\d+) gpu_fragments=(\d+) cpu_draws=(\d+) cpu_fragments=(\d+).*checksum=(\d+) reference=(\d+)',p.stdout,re.M)
  self.assertEqual(len(rows),12)
  for gpu,frags,cpu,cpufrags,checksum,reference in rows:
   self.assertEqual((gpu,frags),('0','0'))
   self.assertIn(int(cpu),(3000,4600));self.assertGreater(int(cpufrags),0)
   self.assertEqual(checksum,reference)

class I830GLTests(unittest.TestCase):
 build=classmethod(GLTests.build.__func__)
 @classmethod
 def setUpClass(cls):
  cls.build(sanitize=True,kernel_family='i830')
 def run_h1(self,synthetic):
  p=subprocess.run([str(self.binary),'--i830-synthetic' if synthetic else '--i830-unqualified'],capture_output=True,text=True,timeout=600)
  print(p.stdout,end='');self.assertEqual(p.returncode,0,p.stdout+p.stderr)
  check_i830_h1(p.stdout,synthetic)
 def test_i830_unqualified(self):
  self.run_h1(False)
 def test_i830_synthetic(self):
  self.run_h1(True)

def check_i830_h1(output,synthetic):
 rows=re.findall(r'^GL_INTEL_H1 owner=(\S+) scope=(\S+) width=(\d+) height=(\d+) frame=(\d+) gpu_draws=(\d+) gpu_fragments=(\d+) cpu_draws=(\d+) cpu_fragments=(\d+) queued_gpu=(\d+) direct_cpu=(\d+) world_gpu=(\d+)/(\d+) entities_gpu=(\d+)/(\d+) switches=(\d+)$',output,re.M)
 assert len(rows)==12,rows
 assert {(r[1],r[2],r[3],r[4]) for r in rows}=={(scope,w,h,str(f)) for scope in ('single-pass','multipass') for w,h in (('640','480'),('1024','768')) for f in range(3)}
 for owner,scope,w,h,frame,gpu,fragments,cpu,cpu_fragments,queued,direct,wgpu,world,egpu,entities,switches in rows:
  count=4600 if scope=='multipass' else 3000
  assert owner==('synthetic' if synthetic else 'unqualified')
  assert int(world)>0 and int(entities)>0 and switches=='0'
  if synthetic:
   assert int(gpu)==int(queued)==count and int(fragments)>0
   assert cpu==cpu_fragments==direct=='0' and wgpu==world and egpu==entities
  else:
   assert gpu==fragments==queued==wgpu==egpu=='0'
   assert int(cpu)==int(direct)==count and int(cpu_fragments)>0
 if synthetic:
  assert 'PASS Intel GL context: engine draw, unsupported fog drawn on the CPU for that pass, engine draw again after fog is disabled' in output
 assert 'PASS Intel H1 production GL/GDI/wire' in output

class Rage128GLTests(unittest.TestCase):
 build=classmethod(GLTests.build.__func__)
 @classmethod
 def setUpClass(cls):
  cls.build(sanitize=True,kernel_family='rage128')
 def test_rage128_software_fallback_replay(self):
  p=subprocess.run([str(self.binary),'--rage128-fallback'],capture_output=True,text=True,timeout=300)
  print(p.stdout,end='');self.assertEqual(p.returncode,0,p.stdout+p.stderr)
  check_rage128_h1(p.stdout)

def check_rage128_h1(output):
 rows=re.findall(r'^GL_R128_H1 status=(\S+) width=(\d+) height=(\d+) scope=(\S+) frame=(\d+) gpu_draws=(\d+) gpu_fragments=(\d+) cpu_draws=(\d+) cpu_fragments=(\d+) writes=(\d+) checksum=(\d+)',output,re.M)
 assert len(rows)==24,rows
 assert {(r[0],r[1],r[2],r[3],r[4]) for r in rows}=={(status,w,h,scope,str(f)) for status in ('not-implemented','unqualified') for w,h in (('640','480'),('1024','768')) for scope in ('complete','complete-multipass') for f in range(3)}
 checksums={}
 for status,w,h,scope,frame,gpu,fragments,cpu,cpu_fragments,writes,checksum in rows:
  assert gpu==fragments==writes=='0'
  assert int(cpu)==(4600 if scope=='complete-multipass' else 3000)
  assert int(cpu_fragments)>0 and int(checksum)>0
  key=(w,h,scope)
  assert checksums.setdefault(key,checksum)==checksum

def check_lease_flow(output,depth):
 # f7-15 review: context in the desktop generation, the first SwapBuffers'
 # lease switches mode; hardware is regained and frames stay GPU-resident.
 assert len(re.findall(r'^GL_T23_SWITCH desktop=1024x768 lease=640x480 generation=42->43 .* PASS$',output,re.M))==1
 rows=re.findall(r'^GL_T23_SWAP depth=(\d+) frame=(\d+) generation=(\d+) gpu_draws=(\d+) reads=(\d+) uploads=(\d+) direct=(\d+) vram_accesses=(\d+)$',output,re.M)
 assert [int(r[1]) for r in rows]==[0,1,2,3],rows
 for d,frame,generation,gpu,reads,uploads,direct,vram in rows:
  assert int(d)==depth and generation=='43' and gpu==('3003' if frame=='0' else '3000')
  if frame=='0': assert (reads,uploads,direct)==('2','2' if depth==24 else '0','0')
  else:
   assert reads=='0' and direct=='1'
   assert uploads==('2' if frame=='1' and depth==24 else '0')
   if int(frame)>1: assert int(vram)<4096
 assert len(re.findall(r'^GL_T23_LEASE_FLOW depth=%d .* PASS$'%depth,output,re.M))==1

def check_savage_h1(output):
 rows=re.findall(r'^GL_SAVAGE_H1 scope=(\S+) width=(\d+) height=(\d+) frame=(\d+) gpu_draws=(\d+) gpu_fragments=(\d+) cpu_draws=(\d+) cpu_fragments=(\d+) eligible_world=(\d+)/(\d+) eligible_entities=(\d+)/(\d+).* switches=(\d+) ',output,re.M)
 assert len(rows)==12,rows
 assert {(r[0],r[1],r[2],r[3]) for r in rows} == {
  (scope,w,h,str(frame)) for scope in ('complete','complete-multipass')
  for w,h in (('640','480'),('1024','768')) for frame in range(3)}
 for scope,w,h,frame,gpu,fragments,cpu,cpu_fragments,world,total_world,entities,total_entities,switches in rows:
  assert (w,h) in (('640','480'),('1024','768'))
  assert int(total_world)>0 and int(total_entities)>0
  assert int(world)*100>=int(total_world)*95 and int(entities)*100>=int(total_entities)*95
  assert scope in ('complete','complete-multipass')
  assert int(gpu)==(4600 if scope=='complete-multipass' else 3000)
  assert int(cpu)==0 and int(cpu_fragments)==0 and int(switches)==0 and int(fragments)>0

def check_quake3(output,sanitize=False,default_format=False):
 expected=json.loads((HERE/'quake3-goldens.json').read_text())
 rows=re.findall(r'GL_Q3 width=(\d+) height=(\d+) passes=(\d+) triangles=(\d+) frames=(\d+) checksum=(\d+) ns_frame=(\d+) ns_pixel=([\d.]+)',output)
 assert len(rows)==4,output
 assert {(r[0],r[1],r[2]) for r in rows} == {
  (w,h,str(passes)) for w,h in (('320','240'),('640','480')) for passes in (1,2)}
 attachments=re.findall(r'GL_Q3 .* depth=(\d+) stencil=(\d+)',output)
 assert attachments==([('24','8')]*4 if default_format else [('16','0')]*4),attachments
 for w,h,passes,triangles,frames,checksum,ns_frame,ns_pixel in rows:
  key=f'{w}x{h}/{passes}'
  assert int(checksum)==expected[key],(key,checksum)
  assert int(triangles)==(3000 if passes=='1' else 4600)
  assert int(frames)>0 and int(ns_frame)>0
  # Deliberately broad wall-time guard for loaded/sanitized CI; differential
  # traversal also has a same-process relative early-depth regression bound.
  assert float(ns_pixel)<(15000 if sanitize else 3000),(key,ns_pixel)
 models=[dict(re.findall(r'(\w+)=([\d.]+)',line)) for line in output.splitlines() if line.startswith('GL_Q3_MODEL ')]
 if models:
  assert len(models)==4,models
  for row in models:
   # Deterministic work bounds catch restoration of per-pixel divisions on
   # the replay even when host speed or scheduler load changes. Sliver and
   # trilinear division fallbacks are checked separately by the LOD oracle.
   assert int(row['wide_div'])==0,row
   assert int(row['perspective_div'])*2<int(row['covered']),row
   if int(row['width'])==640:
    assert int(row['lod'])<200000,row
    # The scalar cache skips short spans; the packed worker also certifies
    # them to cache its filter selection. Keep each worker's work contract,
    # exercised by the forced-scalar and detected-CPU dispatch replays.
    if not int(row.get('packed_pixel',0)):
     assert int(row['lod_bound'])<60000,row
   if int(row.get('packed_pixel',0)):
    assert int(row['packed_pixel'])==int(row['shaded']),row
    assert int(row['lod'])<2000,row
    assert int(row['attribute_step'])<2*int(row['covered']),row

if __name__=='__main__':
 if any(arg in sys.argv for arg in ('--quake3-benchmark','--quake3-profile','--quake3-default-benchmark','--quake3-default-profile')):
  profile='--quake3-profile' in sys.argv or '--quake3-default-profile' in sys.argv
  default_format='--quake3-default-benchmark' in sys.argv or '--quake3-default-profile' in sys.argv
  GLTests.build(sanitize=False,profile=profile)
  p=subprocess.run([str(GLTests.binary),'--quake3-default' if default_format else '--quake3'],capture_output=True,text=True,timeout=120)
  print(p.stdout,end='');assert p.returncode==0,p.stderr
  check_quake3(p.stdout,default_format=default_format)
 elif '--benchmark' in sys.argv:
  GLTests.build(sanitize=False)
  subprocess.run([str(GLTests.present)],check=True)
  subprocess.run([str(GLTests.build_compositor(sanitize=False)),'--gl-present-only'],check=True)
  p=subprocess.run([str(GLTests.binary),'--benchmark'],capture_output=True,text=True);print(p.stdout,end='');assert p.returncode==0,p.stderr
  actual={m[1]:int(m[2]) for m in re.finditer(r'GL_SCENE scene=(\d+) checksum=(\d+)',p.stdout)}
  assert actual==json.loads((HERE/'goldens.json').read_text()),actual
  amendment={m[1]:int(m[2]) for m in re.finditer(r'GL_AMENDMENT name=(\S+) checksum=(\d+)',p.stdout)}
  assert amendment==json.loads((HERE/'amendment-goldens.json').read_text()),amendment
 else:unittest.main()
