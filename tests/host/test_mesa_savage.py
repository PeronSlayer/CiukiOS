#!/usr/bin/env python3
"""Sequential Mesa SDK/DRM host checks; ASan/UBSan with default leak checking."""
from pathlib import Path
import importlib.util
import subprocess
import sys
import runpy
ROOT=Path(__file__).resolve().parents[2]
def target_compile():
    flags=runpy.run_path(str(ROOT/'scripts/build_kernel.py'))['CFLAGS']
    target=ROOT/'build/host/mesa-kernel';target.mkdir(parents=True,exist_ok=True)
    units=['core/display_present.c','core/render3d_transport.c','drivers/video/render3d.c',
        'drivers/video/drm/drm.c','drivers/video/s3savage/mesa_drm.c','drivers/video/s3savage/owner.c',
        'drivers/video/s3savage/savage3d.c','drivers/video/s3savage/savage3d_owner.c',
        'proc/devnodes.c','proc/posixpath.c','proc/syscalls_file.c']
    objects=[]
    for unit in units:
        obj=target/(unit.replace('/','_')+'.o');objects.append(obj)
        subprocess.run(['clang',*flags,'-I',str(ROOT/'src/kernel/include'),'-I',str(ROOT/'src/kernel/fs'),
            '-c',str(ROOT/'src/kernel'/unit),'-o',str(obj)],check=True)
    # The verifier includes original .c files. Fail on duplicate strong
    # external symbols across its neighbouring production objects.
    seen={}
    for obj in objects:
        for line in subprocess.check_output(['nm','-g','--defined-only',str(obj)],text=True).splitlines():
            parts=line.split()
            if len(parts)==3 and parts[1] not in ('W','V'):
                if parts[2] in seen:raise RuntimeError('duplicate external '+parts[2]+' in '+str(obj)+' and '+str(seen[parts[2]]))
                seen[parts[2]]=obj
    print('Mesa port: 11 canonical kernel objects, no duplicate external symbols PASS',flush=True)
if '--compile-only' in sys.argv:
    target_compile();sys.exit(0)
spec=importlib.util.spec_from_file_location('mesa_build',ROOT/'sdk/mesa/build.py')
mesa=importlib.util.module_from_spec(spec); spec.loader.exec_module(mesa)
sanitizer='undefined' if '--ubsan' in sys.argv else 'address,undefined'
out=ROOT/'build/host'/('mesa-savage-ubsan' if '--ubsan' in sys.argv else 'mesa-savage-sanitize')
lib=mesa.build(out,sanitize=sanitizer)
binary=out/'mesa_savage_test'
subprocess.run(['clang','-std=c17','-D_GNU_SOURCE','-D__user=','-O1','-g','-Wall','-Wextra','-Werror',
    '-fsanitize='+sanitizer,'-fno-sanitize-recover=undefined',
    *[a for p in [str(ROOT),str(ROOT/'sdk/mesa'),str(ROOT/'src/kernel/include'),*mesa.includes()] for a in ('-I',p)],
    str(ROOT/'tests/host/mesa_savage_test.c'),str(ROOT/'src/kernel/drivers/video/s3savage/mesa_drm.c'),
    str(lib),'-lm','-pthread','-Wl,--wrap=malloc','-Wl,--wrap=drmGetLock',
    '-Wl,--wrap=driAllocateTextureOrdered','-o',str(binary)],check=True)
for mode,diagnostic in [('command','cmdbuf ioctl returned -13'),('allocation','Out of memory.'),
                        ('event','emit event returned -13'),('wait','wait event returned -13')]:
    result=subprocess.run([str(binary),mode],capture_output=True,text=True)
    assert result.returncode==1 and diagnostic in result.stderr and 'ERROR:' not in result.stderr,(mode,result)
    print('Mesa upstream fatal '+mode+' handling PASS',flush=True)
subprocess.run([str(binary)],check=True)
# fx-hllight: the GPU-ordered lightmap upload model (tests/host/mesa_hllight.inc),
# every Savage family through the real driver, verifier and ordering oracle.
subprocess.run([str(binary),'hllight'],check=True)
# fx-anim3d: the desktop's window-animation stream (sdk/mesa/compositor.c)
# through the real Mesa driver, drm.c and the pinned verifier.
anim3d=out/'mesa_anim3d_test'
subprocess.run(['clang','-std=c17','-D_GNU_SOURCE','-D__user=','-O1','-g','-Wall','-Wextra','-Werror','-Wno-unused-function',
    '-fsanitize='+sanitizer,'-fno-sanitize-recover=undefined',
    *[a for p in [str(ROOT),str(ROOT/'sdk/mesa'),str(ROOT/'tests/host'),str(ROOT/'src/kernel/include'),*mesa.includes()] for a in ('-I',p)],
    str(ROOT/'tests/host/mesa_anim3d_test.c'),str(ROOT/'src/kernel/drivers/video/drm/drm.c'),
    str(ROOT/'src/kernel/drivers/video/s3savage/mesa_drm.c'),str(lib),'-lm','-pthread','-o',str(anim3d)],check=True)
subprocess.run([str(anim3d)],check=True)
framework=out/'drm_framework_test'
subprocess.run(['clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror',
    '-fsanitize='+sanitizer,'-fno-sanitize-recover=undefined','-I',str(ROOT),'-I',str(ROOT/'src/kernel/include'),
    str(ROOT/'tests/host/drm_framework_test.c'),str(ROOT/'src/kernel/drivers/video/drm/drm.c'),
    # fx-q3exit round 3: the OPEN transaction against the service teardown (render3d_close).
    str(ROOT/'src/kernel/drivers/video/render3d.c'),str(ROOT/'src/kernel/drivers/video/render3d_scalar.c'),
    '-lm','-o',str(framework)],check=True)
subprocess.run([str(framework)],check=True)
fixture=(ROOT/'tests/host/savage2d_test.c').read_text().replace('\nint main(void)\n','\nint frozen_2d_main(void)\n')
(out/'savage2d_fixture.inc').write_text(fixture)
fifo=out/'mesa_fifo_test'
subprocess.run(['clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror',
    '-fsanitize='+sanitizer,'-fno-sanitize-recover=undefined','-I',str(ROOT/'src/kernel/include'),
    '-I',str(ROOT/'tests/host'),'-I',str(out),str(ROOT/'tests/host/mesa_fifo_test.c'),
    str(ROOT/'src/kernel/lib/fmt.c'),*[str(p) for p in runpy.run_path(str(ROOT/'tests/host/test_savage_owner.py'))['sources']()],'-o',str(fifo)],check=True)
subprocess.run([str(fifo)],check=True)
# fx-savagefam: the per-class rules and the owner's Mesa transport per chip class.
family=out/'savage_family_transport_test'
subprocess.run(['clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror',
    '-fsanitize='+sanitizer,'-fno-sanitize-recover=undefined','-I',str(ROOT/'src/kernel/include'),
    '-I',str(ROOT/'tests/host'),'-I',str(out),str(ROOT/'tests/host/savage_family_transport_test.c'),
    str(ROOT/'src/kernel/lib/fmt.c'),*[str(p) for p in runpy.run_path(str(ROOT/'tests/host/test_savage_owner.py'))['sources']()],'-o',str(family)],check=True)
subprocess.run([str(family)],check=True)
# fx-savagecob: the same production owner with the upstream COB and a timed bus/GPU model.
cob=out/'savage_cob_test'
subprocess.run(['clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror',
    '-fsanitize='+sanitizer,'-fno-sanitize-recover=undefined','-I',str(ROOT/'src/kernel/include'),
    '-I',str(ROOT/'tests/host'),'-I',str(out),str(ROOT/'tests/host/savage_cob_test.c'),
    str(ROOT/'src/kernel/lib/fmt.c'),*[str(p) for p in runpy.run_path(str(ROOT/'tests/host/test_savage_owner.py'))['sources']()],'-o',str(cob)],check=True)
subprocess.run([str(cob)],check=True)
# fx-q3submit: the deferred submission queue (drm/submitq.h) alone, then the production owner with it on the timed model.
submitq=out/'drm_submitq_test'
subprocess.run(['clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror',
    '-fsanitize='+sanitizer,'-fno-sanitize-recover=undefined','-I',str(ROOT/'src/kernel/include'),'-I',str(ROOT),
    str(ROOT/'tests/host/drm_submitq_test.c'),'-o',str(submitq)],check=True)
subprocess.run([str(submitq)],check=True)
defer=out/'savage_submit_defer_test'
subprocess.run(['clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror',
    '-fsanitize='+sanitizer,'-fno-sanitize-recover=undefined','-I',str(ROOT/'src/kernel/include'),
    '-I',str(ROOT/'tests/host'),'-I',str(out),str(ROOT/'tests/host/savage_submit_defer_test.c'),
    str(ROOT/'src/kernel/lib/fmt.c'),*[str(p) for p in runpy.run_path(str(ROOT/'tests/host/test_savage_owner.py'))['sources']()],'-o',str(defer)],check=True)
subprocess.run([str(defer)],check=True)
# fx-q3cpu2: the bulk BCI store loop's safe point (hw_delay.h hw_poll_bulk_point): the production
# hw_write_bci, cut out of owner.c, on a counted clock; only the bus cost of a store is modeled.
import re
owner_text=(ROOT/'src/kernel/drivers/video/s3savage/owner.c').read_text()
bulk_at=re.search(r'^static void hw_write_bci\([^\n]*\)\n\{',owner_text,re.M)
assert bulk_at,'hw_write_bci'
bulk_end=owner_text.index('\n}\n',bulk_at.start())+3
bulk_body=owner_text[bulk_at.start():bulk_end]
assert bulk_body.count('bci[i] = words[i];')==1 and 'owner_wait_point' not in bulk_body,bulk_body
(out/'savage_bulk_point.inc').write_text(bulk_body.replace('bci[i] = words[i];','store(); bci[i] = words[i];'))
bulk=out/'savage_bulk_point_test'
subprocess.run(['clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror',
    '-fsanitize='+sanitizer,'-fno-sanitize-recover=undefined','-I',str(ROOT/'src/kernel/include'),
    '-I',str(out),str(ROOT/'tests/host/savage_bulk_point_test.c'),'-o',str(bulk)],check=True)
subprocess.run([str(bulk)],check=True)
events=out/'mesa_async_event_test'
subprocess.run(['clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror',
    '-fsanitize='+sanitizer,'-fno-sanitize-recover=undefined','-I',str(ROOT/'src/kernel/include'),
    str(ROOT/'tests/host/mesa_async_event_test.c'),'-o',str(events)],check=True)
subprocess.run([str(events)],check=True)
target_compile()
