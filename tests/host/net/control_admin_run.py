#!/usr/bin/env python3
"""Real MPR/SMB administration fixtures and kernel i686 compile, no guests."""
from pathlib import Path
import os,runpy,subprocess,sys
ROOT=Path(__file__).resolve().parents[3];OUT=ROOT/'build/host/control-network';OUT.mkdir(parents=True,exist_ok=True)
if sys.argv[1:] not in ([],['--router'],['--target-only']):raise SystemExit('usage: control_admin_run.py [--router|--target-only]')
flags=['-std=c17','-D_POSIX_C_SOURCE=200809L','-DFS_HOST','-O1','-g','-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-fno-sanitize-recover=all','-pthread','-ffunction-sections','-fdata-sections','-Wl,--gc-sections','-I'+str(ROOT/'src/kernel/include')]
for name,sources in [('policy',['tests/host/net/network_policy_test.c','src/kernel/fs/network_provider.c','src/kernel/fs/vfs_network.c']),('name',['tests/host/net/network_name_test.c']),('router',['tests/host/net/network_admin_test.c','src/kernel/fs/network_provider.c','src/kernel/fs/vfs_network.c']),('password',['tests/host/net/smb_password_test.c','apps/files/smb_client.c']),('smb-router',['tests/host/net/network_smb_test.c','src/kernel/fs/network_provider.c','src/kernel/fs/network_smb.c','src/kernel/fs/vfs_network.c','apps/files/smb_client.c'])]:
 if '--target-only' in sys.argv or ('--router' in sys.argv and name!='router'):continue
 binary=OUT/name
 subprocess.run(['clang',*flags,*[str(ROOT/p) for p in sources],'-o',binary],check=True)
 subprocess.run([binary],check=True,env=os.environ,timeout=45)
r=runpy.run_path(str(ROOT/'src/kernel/net/lwip/build.py'));src=r['source']()
k=runpy.run_path(str(ROOT/'scripts/build_kernel.py'))
files=['fs/'+n for n in ('network_provider.c','network_runtime.c','network_smb.c','vfs_network.c','vfs.c','path.c')]+['net/'+n for n in ('network_tcp.c','smb_protocol.c')]+['proc/'+n for n in ('posixpath.c','fdtable.c')]+['drivers/net_dev.c']
objects=[]
for n in files:
 obj=OUT/(n.replace('/','_')+'.o');objects.append(obj)
 subprocess.run(['clang',*k['CFLAGS'],*r['includes'](src),'-I'+str(ROOT/'src/kernel/net/lwip/libc'),'-I'+str(ROOT/'src/kernel/include'),'-c',ROOT/'src/kernel'/n,'-o',obj],check=True)
subprocess.run(['ld.lld','-r',*map(str,objects),'-o',str(OUT/'network.o')],check=True)
owners={}
for obj in objects:
 for line in subprocess.check_output(['nm','-g','--defined-only',obj],text=True).splitlines():
  f=line.split()
  if len(f)==3 and f[1] in 'ABCDGRST':
   if f[2] in owners:raise RuntimeError('duplicate external symbol '+f[2])
   owners[f[2]]=str(obj)
print('PASS target network administration:',len(objects),'i686 objects,',len(owners),'unique external definitions; included SMB engine has no duplicate')
