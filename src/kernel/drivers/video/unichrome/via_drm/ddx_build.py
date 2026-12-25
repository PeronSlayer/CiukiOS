"""OpenChrome DRI1 master, compiled whole and bound at libdrm only.

The native copied-device owner replaces X protocol/GLX screen registration;
those entry points are compiled but not roots of the kernel relocatable link.
Only uc_via_master_* escapes. All Linux/Xorg/libdrm names remain private.
"""
from pathlib import Path
import runpy
HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[5]
DDX = ROOT / 'third_party/xf86-video-openchrome-0.6.0'
XDDX = runpy.run_path(str(HERE.parent.parent / 'xddx/build.py'))
def sources():
    return [HERE / 'ddx.c']
def includes(freestanding=True):
    return XDDX['includes']([ROOT / 'third_party/libdrm-2.4.110', ROOT / 'third_party/libdrm-2.4.110/include/drm',
        DDX / 'ciuki', DDX / 'ciuki/gen', DDX / 'upstream/src', ROOT / 'third_party/mesa-7.11.2/include'], freestanding)
def flags():
    return XDDX['flags'](4096) + ['-DHAVE_DRI', '-DNDEBUG', '-DCIUKI_NO_FPU', '-ffunction-sections', '-fdata-sections',
                                 '-Werror=implicit-function-declaration']
def combine(run, objects, output, linker=('ld.lld', '-m', 'elf_i386'), objcopy='llvm-objcopy'):
    whole = output.with_suffix('.whole.o')
    run([*linker, '-r', '--gc-sections', '-u', 'uc_via_master_start', '-u', 'uc_via_master_stop',
         '-u', 'uc_via_master_device', '-u', 'uc_via_master_sarea_offset',
         '-u', 'uc_via_master_transport_bind', '-u', 'uc_via_master_transport_unbind',
         '-u', 'uc_via_master_drm_ops', '-u', 'uc_via_master_ddx_attach',
         '-u', 'uc_via_master_ddx_retire', '-u', 'uc_via_master_ddx_vt',
         '-u', 'uc_via_master_transport_rebind',
         '-o', str(whole), *map(str, objects)])
    run([objcopy, '--wildcard', '--keep-global-symbol=uc_via_master_*', str(whole), str(output)])
    whole.unlink()
    return output
