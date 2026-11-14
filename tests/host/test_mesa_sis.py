#!/usr/bin/env python3
"""Sequential complete Mesa SiS, copied verifier and target compile checks."""
from pathlib import Path
import importlib.util
import subprocess
import sys
import runpy
ROOT=Path(__file__).resolve().parents[2]
spec=importlib.util.spec_from_file_location('mesa_build',ROOT/'sdk/mesa/build.py')
mesa=importlib.util.module_from_spec(spec);spec.loader.exec_module(mesa)
san='undefined' if '--ubsan' in sys.argv else 'address,undefined'
out=ROOT/'build/host'/('mesa-savage-ubsan' if '--ubsan' in sys.argv else 'mesa-savage-sanitize')
out.mkdir(parents=True,exist_ok=True)
flags=['-std=gnu17','-D_GNU_SOURCE','-O1','-g','-Wall','-Wextra','-Werror','-fsanitize='+san,'-fno-sanitize-recover=undefined']
flags += [a for p in [str(ROOT),str(ROOT/'sdk/mesa'),str(ROOT/'tests/host'),*mesa.includes()] for a in ('-I',p)]
if '--owner-only' not in sys.argv:
    lib=mesa.build(out,sanitize=san)
    binary=out/'mesa_sis_test'
    subprocess.run(['clang',*flags,str(ROOT/'tests/host/mesa_sis_test.c'),str(ROOT/'src/kernel/drivers/video/sis/mesa_drm.c'),str(lib),'-lm','-pthread','-o',str(binary)],check=True)
    subprocess.run([str(binary)],check=True)
owner=out/'mesa_sis_owner_test'
units=['tests/host/mesa_sis_owner_test.c','src/kernel/drivers/video/drm/drm.c',
    'src/kernel/drivers/video/sis/mesa_drm.c','src/kernel/drivers/video/sis/mesa_owner.c',
    'src/kernel/drivers/video/sis/sis3d.c','src/kernel/drivers/video/sis/engine.c',
    'src/kernel/drivers/video/sis/cursor.c','src/kernel/drivers/video/render3d.c','src/kernel/drivers/video/render3d_scalar.c']
subprocess.run(['clang',*flags,*[str(ROOT/u) for u in units],'-o',str(owner)],check=True)
subprocess.run([str(owner)],check=True)
flags=runpy.run_path(str(ROOT/'scripts/build_kernel.py'))['CFLAGS']
seen={}
for name in ('mesa_drm.c','mesa_owner.c','sis3d.c','sis3d_owner.c','engine.c','cursor.c','register.c'):
    obj=out/('sis_'+name+'.o')
    subprocess.run(['clang',*flags,'-I',str(ROOT/'src/kernel/include'),'-c',str(ROOT/'src/kernel/drivers/video/sis'/name),'-o',str(obj)],check=True)
    for line in subprocess.check_output(['nm','-g','--defined-only',str(obj)],text=True).splitlines():
        fields=line.split()
        if len(fields)==3 and fields[1] not in ('W','V'):
            assert fields[2] not in seen,('duplicate symbol',fields[2],name,seen.get(fields[2]))
            seen[fields[2]]=name
print('SiS canonical i686: seven production objects, no duplicate external symbols PASS',flush=True)
