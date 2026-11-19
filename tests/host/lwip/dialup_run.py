#!/usr/bin/env python3
"""Actual lwIP PPP serial regression; run sequentially with nice -n 19."""
from pathlib import Path
import os,runpy,subprocess
ROOT=Path(__file__).resolve().parents[3]
r=runpy.run_path(str(ROOT/'src/kernel/net/lwip/build.py'));source=r['source']();out=ROOT/'build/host/dialup';out.mkdir(parents=True,exist_ok=True)
flags=['clang','-std=c17','-D_DEFAULT_SOURCE','-DLWIP_HOST','-O1','-g','-Wall','-Wextra','-Werror','-Wno-unused-parameter','-fsanitize=address,undefined','-fno-sanitize-recover=all','-pthread',*r['includes'](source),'-I'+str(ROOT/'src/kernel/include')]
files=[source/'src'/n for n in r['SOURCES']]+[ROOT/'src/kernel/net/lwip/sys_arch.c',ROOT/'src/kernel/net/lwip/workspace.c',ROOT/'src/kernel/net/lwip/dialup.c',ROOT/'src/kernel/net/lwip/pptp.c',ROOT/'src/kernel/net/lwip/ppp_libc.c',ROOT/'src/kernel/net/lwip/mppc.c',ROOT/'tests/host/lwip/dialup_test.c']
objects=[]
for i,p in enumerate(files):
 obj=out/f'{i}.o';subprocess.run([*flags,'-c',str(p),'-o',str(obj)],check=True);objects.append(obj)
subprocess.run([*flags,*map(str,objects),'-lcrypto','-o',str(out/'test')],check=True)
subprocess.run([out/'test'],check=True,timeout=45,env=os.environ)
owners={}
for obj in objects:
 for line in subprocess.check_output(['nm','-g','--defined-only',obj],text=True).splitlines():
  f=line.split()
  if len(f)==3 and f[1] in 'ABCDGRST' and not f[2].startswith(('___asan','__odr_asan')):
   if f[2] in owners:raise RuntimeError('duplicate external symbol '+f[2])
   owners[f[2]]=str(obj)
print('PASS nm: real PPP + built-in crypto,',len(owners),'unique strong external symbols')
