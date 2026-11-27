"""Native VIA module object, with the production uc_via_* symbol boundary."""
from pathlib import Path
import runpy
import subprocess
ROOT = Path(__file__).resolve().parents[2]
VIA = ROOT / 'src/kernel/drivers/video/unichrome/via_drm'
def host_library(out, sanitize='address,undefined', master=False, replay=False, owner=False):
    out = Path(out); out.mkdir(parents=True, exist_ok=True)
    flags = ['-std=gnu17', '-O1', '-g', '-ffunction-sections', '-fdata-sections',
             '-fsanitize='+sanitize, '-fno-sanitize-recover=undefined', '-fno-omit-frame-pointer']
    # Relocatable symbol localization needs ASan's per-module arrays,
    # as in test_linuxdrm.py. Bounds, global and leak checking stay on.
    if 'address' in sanitize: flags += ['-mllvm', '-asan-globals-live-support=0']
    objects=[]
    for name in ('module', 'services'):
        obj=out/(name+'.o')
        source=ROOT/'tests/host/via_drm_replay.c' if replay and name=='module' else VIA/(name+'.c')
        subprocess.run(['clang', *flags, '-I', str(VIA/'include'), '-I', str(ROOT), '-I', str(ROOT/'src/kernel/include'), '-c', str(source), '-o', str(obj)],check=True)
        objects.append(obj)
    if master:
        r=runpy.run_path(str(VIA/'ddx_build.py')); obj=out/'ddx.o'
        subprocess.run(['clang', *flags, *r['flags'](), *r['includes'](False), '-c', str(VIA/'ddx.c'), '-o', str(obj)],check=True)
        kept=out/'ddx-kept.o'
        r['combine'](lambda a:subprocess.run(a,check=True),[obj],kept,linker=('ld.lld',),objcopy='llvm-objcopy')
        objects.append(kept)
    r=runpy.run_path(str(VIA/'build.py')); obj=out/'via-host.o'
    if replay: r['combine'].__globals__['EXPORTS']=('uc_replay_*','uc_via_*') if owner else ('uc_replay_*',)
    r['combine'](lambda a:subprocess.run(a,check=True),objects,obj,linker=('ld.lld',),objcopy='llvm-objcopy')
    return obj
