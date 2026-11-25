#!/usr/bin/env python3
"""Real Mesa and original Linux PM4 replay. Default leak detection is retained."""
from pathlib import Path
import importlib.util
import subprocess
import sys
import runpy
import hashlib
ROOT=Path(__file__).resolve().parents[2]
assert hashlib.sha256((ROOT/'third_party/linux-firmware/r128/r128_cce.bin').read_bytes()).hexdigest()=='13a9e203bd49387926088448d2dc45d1e442bfc0646bf2255da5c17c959e3f63'
spec=importlib.util.spec_from_file_location('mesa_build',ROOT/'sdk/mesa/build.py')
mesa=importlib.util.module_from_spec(spec);spec.loader.exec_module(mesa)
san='undefined' if '--ubsan' in sys.argv else 'address,undefined'
out=ROOT/'build/host'/('mesa-r128-ubsan' if '--ubsan' in sys.argv else 'mesa-r128-sanitize')
out.mkdir(parents=True,exist_ok=True)
units=['drivers/video/rage128/mesa_drm.c','drivers/video/rage128/mesa_owner.c',
       'drivers/video/rage128/rage3d.c','drivers/video/drm/drm.c']
def target_compile():
    flags=runpy.run_path(str(ROOT/'scripts/build_kernel.py'))['CFLAGS']
    objects=[]
    for unit in units+['drivers/video/rage128/driver.c','drivers/video/rage128/engine.c','drivers/video/rage128/ddx.c',
                       'drivers/video/s3savage/mesa_drm.c','drivers/video/rage128/mesa_cce.c',
                       'drivers/video/rage128/mesa_platform.c',
                       # fx-legacydrm: the shared DRI1 interrupt and vblank core and its kernel platform.
                       'drivers/video/drm/dri1_irq.c','drivers/video/drm/dri1_irq_kernel.c']:
        obj=out/(unit.replace('/','_')+'.o');objects.append(obj)
        subprocess.run(['clang',*flags,'-I',str(ROOT/'src/kernel/include'),'-c',str(ROOT/'src/kernel'/unit),'-o',str(obj)],check=True)
    seen={}
    for obj in objects:
        for line in subprocess.check_output(['nm','-g','--defined-only',str(obj)],text=True).splitlines():
            p=line.split()
            if len(p)==3 and p[1] not in ('W','V'):
                if p[2] in seen:raise RuntimeError('duplicate external '+p[2])
                seen[p[2]]=obj
    print('r128: canonical kernel objects and nm duplicate-symbol check PASS',flush=True)
if '--compile-only' in sys.argv:
    target_compile();sys.exit(0)
flags=['-std=c17','-D_GNU_SOURCE','-D__user=','-O1','-g','-Wall','-Wextra','-Werror',
    '-fsanitize='+san,'-fno-sanitize-recover=undefined',
    *[a for p in [str(ROOT),str(ROOT/'tests/host'),*mesa.includes()] for a in ('-I',p)]]
selection=next((x for x in ('platform','cce','owner','gl') if '--'+x+'-only' in sys.argv),None)
if selection in (None,'platform'):
    platform=out/'mesa_r128_platform_test'
    subprocess.run(['clang',*flags,'-Wno-unused-function',str(ROOT/'tests/host/mesa_r128_platform_test.c'),
        *[str(ROOT/'src/kernel'/u) for u in units if not u.endswith('rage3d.c')],
        str(ROOT/'src/kernel/drivers/video/rage128/mesa_cce.c'),str(ROOT/'src/kernel/drivers/video/drm/dri1_irq.c'),
        '-o',str(platform)],check=True)
    subprocess.run([str(platform)],check=True,cwd=ROOT)
if selection in (None,'cce'):
    cce=out/'mesa_r128_cce_test'
    subprocess.run(['clang',*flags,str(ROOT/'tests/host/mesa_r128_cce_test.c'),
        str(ROOT/'src/kernel/drivers/video/rage128/mesa_cce.c'),str(ROOT/'src/kernel/drivers/video/drm/dri1_irq.c'),
        '-o',str(cce)],check=True)
    subprocess.run([str(cce)],check=True,cwd=ROOT)
if selection in (None,'gl'):
    lib=mesa.build(out,sanitize=san)
    binary=out/'mesa_r128_test'
    subprocess.run(['clang',*flags,str(ROOT/'tests/host/mesa_r128_test.c'),
        str(ROOT/'src/kernel/drivers/video/rage128/mesa_drm.c'),str(lib),'-lm','-pthread','-o',str(binary)],check=True)
    subprocess.run([str(binary)],check=True,cwd=ROOT)
if selection in (None,'owner'):
    owner=out/'mesa_r128_owner_test'
    subprocess.run(['clang',*flags,'-Wno-unused-function',str(ROOT/'tests/host/mesa_r128_owner_test.c'),
        *[str(ROOT/'src/kernel'/u) for u in units if not u.endswith('rage3d.c')],'-o',str(owner)],check=True)
    subprocess.run([str(owner)],check=True,cwd=ROOT)
target_compile()
