#!/usr/bin/env python3
"""Real driver/verifier host tests; sequential, default leak checking retained."""
from pathlib import Path
import importlib.util
import subprocess
import sys
import signal
ROOT=Path(__file__).resolve().parents[2]
def target_compile():
    import runpy
    flags=runpy.run_path(str(ROOT/'scripts/build_kernel.py'))['CFLAGS']
    out=ROOT/'build/host/mesa-unichrome-kernel';out.mkdir(parents=True,exist_ok=True)
    units=['drivers/video/unichrome/'+n+'.c' for n in
           ('mesa_drm','mesa_owner','unichrome3d_backend','unichrome3d_owner','engine','unichrome3d','unichrome3d_state')]
    units+=['drivers/video/drm/drm.c','drivers/video/s3savage/mesa_drm.c']
    seen={}
    for unit in units:
        obj=out/(unit.replace('/','_')+'.o')
        subprocess.run(['clang',*flags,'-fstack-usage','-I',str(ROOT/'src/kernel/include'),'-c',str(ROOT/'src/kernel'/unit),'-o',str(obj)],check=True)
        for row in subprocess.check_output(['nm','-g','--defined-only',str(obj)],text=True).splitlines():
            p=row.split()
            if len(p)==3 and p[1] in ('T','D','B','R','S','C'):
                assert p[2] not in seen,(p[2],seen.get(p[2]),obj)
                seen[p[2]]=str(obj)
    print('VIA port: nine canonical target objects, nm has no duplicate strong externals PASS',flush=True)
if '--compile-only' in sys.argv:
    target_compile();sys.exit(0)
san='undefined' if '--ubsan' in sys.argv else 'address,undefined'
out=ROOT/'build/host'/('mesa-savage-ubsan' if '--ubsan' in sys.argv else 'mesa-savage-sanitize')
if '--owner-only' not in sys.argv and '--owner-ring-only' not in sys.argv:
    spec=importlib.util.spec_from_file_location('mesa_build',ROOT/'sdk/mesa/build.py')
    mesa=importlib.util.module_from_spec(spec);spec.loader.exec_module(mesa)
    lib=mesa.build(out,sanitize=san)
    binary=out/'mesa_unichrome_test'
    cc,client_flags,client_env=mesa.compile_flags(sanitize=san)
    subprocess.run([cc,*client_flags,'-std=c17','-Wall','-Wextra','-Werror',
        '-I',str(ROOT),'-I',str(ROOT/'src/kernel/include'),
        str(ROOT/'tests/host/mesa_unichrome_test.c'),str(ROOT/'src/kernel/drivers/video/unichrome/mesa_drm.c'),
        str(lib),'-lm','-pthread','-o',str(binary)],check=True,env=client_env)
    failed=subprocess.run([str(binary),'0x3122','16','idle-failure'],capture_output=True,text=True,timeout=5)
    assert failed.returncode==-signal.SIGABRT and 'ERROR:' not in failed.stderr and 'runtime error:' not in failed.stderr,failed
    print('Mesa VIA copied idle failure aborts client instead of polling a dead lease PASS',flush=True)
    failed=subprocess.run([str(binary),'0x3122','16','recovery-abort'],capture_output=True,text=True,timeout=5)
    assert failed.returncode==-signal.SIGABRT and 'recovery terminal EIO after 2 SDK callbacks' in failed.stderr and 'ERROR:' not in failed.stderr and 'runtime error:' not in failed.stderr,failed
    print('Mesa VIA active EAGAIN is not cached; terminal EIO ends upstream fire_buffer after two SDK callbacks PASS',flush=True)
    for chipset in ('0x3122','0x7205','0x3108','0x3118'):
        for depth in ([],['16']):
            subprocess.run([str(binary),chipset,*depth],check=True,timeout=120)
sys.path.insert(0,str(ROOT/'tests/host'))
from via_drm_build import host_library
for ring in ([True] if '--owner-ring-only' in sys.argv else [False,True]):
    via_lib=host_library(out/('via-owner-ring' if ring else 'via-module'),san,master=ring,replay=ring,owner=ring)
    owner=out/('mesa_unichrome_owner_ring_test' if ring else 'mesa_unichrome_owner_test')
    units=['tests/host/mesa_unichrome_owner_test.c','src/kernel/drivers/video/drm/drm.c']
    units+=['src/kernel/drivers/video/unichrome/'+n+'.c' for n in
            ('mesa_drm','mesa_owner','engine','unichrome3d','unichrome3d_state','unichrome3d_backend','unichrome3d_probe')]
    units+=['src/kernel/drivers/video/'+n+'.c' for n in ('render3d','render3d_scalar','swdib')]
    subprocess.run(['clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror','-Wno-unused-function',
        *(['-DVIA_OWNER_RING'] if ring else []),
        '-fsanitize='+san,'-fno-sanitize-recover=undefined','-I',str(ROOT),'-I',str(ROOT/'src/kernel/include'),
        '-I',str(ROOT/'tests/host'),*[str(ROOT/u) for u in units],str(via_lib),'-lm','-o',str(owner)],check=True)
    subprocess.run([str(owner)],check=True,timeout=120)
