#!/usr/bin/env python3
"""Sequential real-core i810 checks with default LeakSanitizer policy."""
from pathlib import Path
import importlib.util
import subprocess
import sys
import runpy
ROOT=Path(__file__).resolve().parents[2]
def target_compile():
    flags=runpy.run_path(str(ROOT/'scripts/build_kernel.py'))['CFLAGS']
    out=ROOT/'build/host/mesa-i810-kernel';out.mkdir(parents=True,exist_ok=True)
    seen={}
    for name in ('driver','memory','i8103d','i8103d_runtime','i8103d_probe','i8103d_owner','mesa_drm'):
        obj=out/(name+'.o')
        subprocess.run(['clang',*flags,'-I',str(ROOT/'src/kernel/include'),'-c',str(ROOT/'src/kernel/drivers/video/i810'/(name+'.c')),'-o',str(obj)],check=True)
        for line in subprocess.check_output(['nm','-g','--defined-only',str(obj)],text=True).splitlines():
            p=line.split()
            if len(p)==3 and p[1] not in ('W','V'):
                assert p[2] not in seen,(p[2],seen[p[2]],obj)
                seen[p[2]]=obj
    print('Seven canonical i810 kernel objects: no duplicate strong external symbols PASS')
if '--compile-only' in sys.argv:
    target_compile();sys.exit(0)
spec=importlib.util.spec_from_file_location('mesa_build',ROOT/'sdk/mesa/build.py')
mesa=importlib.util.module_from_spec(spec);spec.loader.exec_module(mesa)
san='undefined' if '--ubsan' in sys.argv else 'address,undefined'
out=ROOT/'build/host'/('mesa-i810-ubsan' if '--ubsan' in sys.argv else 'mesa-i810-sanitize')
lib=mesa.build(out,sanitize=san)
flags=['-std=c17','-D_GNU_SOURCE','-DPTHREADS','-DHAVE_PTHREAD','-DIN_DRI_DRIVER','-D__user=','-DCIUKI_MESA_VERIFIER_ONLY','-O1','-g','-Wall','-Wextra','-Werror','-fsanitize='+san,'-fno-sanitize-recover=undefined']
flags += [a for p in [str(ROOT),str(ROOT/'sdk/mesa'),*mesa.includes()] for a in ('-I',p)]
binary=out/'mesa_i810_test'
subprocess.run(['clang',*flags,str(ROOT/'tests/host/mesa_i810_test.c'),str(ROOT/'src/kernel/drivers/video/i810/mesa_drm.c'),str(lib),'-lm','-pthread','-o',str(binary)],check=True)

# Exercise the actual low-ring owner with the existing independent MMIO
# fixture, removing only its layout stub so the real baseline encoder runs.
fixture=(ROOT/'tests/host/i8103d_owner_test.c').read_text()
fixture=fixture.replace('bool i8103d_precision_gate;','')
fixture=fixture.replace('void render3d_device_lost(struct render3d_service *s) { s->admission=false; }','')
fixture=fixture.replace('int i8103d_image_layout(const struct render3d_resource *r,struct i8103d_image *image)\n{ assert(r); *image=(struct i8103d_image){.reserved=65536}; return 0; }','')
(out/'mesa_i810_owner_fixture.inc').write_text(fixture)
owner=out/'mesa_i810_owner_test'
subprocess.run(['clang','-std=c17','-D__user=','-DCIUKI_MESA_VERIFIER_ONLY','-O1','-g','-Wall','-Wextra','-Werror',
    '-ffunction-sections','-fdata-sections','-Wl,--gc-sections','-fsanitize='+san,'-fno-sanitize-recover=undefined',
    '-I',str(ROOT/'src/kernel/include'),'-I',str(ROOT/'tests/host'),'-I',str(out),
    str(ROOT/'tests/host/mesa_i810_owner_test.c'),str(ROOT/'src/kernel/drivers/video/i810/mesa_drm.c'),
    str(ROOT/'src/kernel/drivers/video/i810/i8103d.c'),str(ROOT/'src/kernel/drivers/video/render3d.c'),str(ROOT/'src/kernel/drivers/video/render3d_transport.c'),'-lm','-o',str(owner)],check=True)
failed=[]
for program in (binary,owner):
    result=subprocess.run([str(program)])
    if result.returncode:failed.append((program.name,result.returncode))
if failed:
    print("Failed host binaries:",failed,flush=True);sys.exit(1)
