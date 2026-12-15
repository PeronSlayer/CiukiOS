#!/usr/bin/env python3
"""Physical NICs and production stack handoff on the pinned lwIP recipe."""
from pathlib import Path
import runpy
import subprocess
ROOT=Path(__file__).resolve().parents[3]
OUT=ROOT/'build/host/isodevices/net-stack'
OUT.mkdir(parents=True,exist_ok=True)
recipe=runpy.run_path(str(ROOT/'src/kernel/net/lwip/build.py'))
source=recipe['source']()
flags=['-std=c17','-O1','-g','-Wall','-Wextra','-Werror','-Wno-unused-parameter','-Wno-macro-redefined','-Wno-unused-but-set-variable',
       '-fsanitize=address,undefined','-fno-sanitize-recover=undefined',
       '-ffunction-sections','-fdata-sections','-DLWIP_HOST','-D_POSIX_C_SOURCE=200809L','-pthread']
includes=recipe['includes'](source)+['-I',str(ROOT/'src/kernel/include')]
files=[source/'src'/n for n in recipe['SOURCES']]+[ROOT/'src/kernel/net/lwip'/n for n in ('sys_arch.c','workspace.c','stack.c','ppp_libc.c','mppc.c')]
files += [ROOT/n for n in ('src/kernel/net/config.c','src/kernel/lib/fmt.c',
          'tests/host/isodevices/net_handoff.c','tests/host/isodevices/stack_peer.c',
          'tests/host/security/subject_fixture.c')]
objects=[]
for i,path in enumerate(files):
    obj=OUT/f'{i}.o'
    subprocess.run(['clang',*flags,*includes,'-c',str(path),'-o',str(obj)],check=True)
    objects.append(obj)
binary=OUT/'matrix'
subprocess.run(['clang',*flags,'-DCIUKI_ISO_STACK',*includes,str(ROOT/'tests/host/net/net_test.c'),
                *map(str,objects),'-Wl,--gc-sections','-o',str(binary)],check=True)
for row in range(6):
    subprocess.run([str(binary),'--iso-stack',str(row)],check=True,timeout=60)
