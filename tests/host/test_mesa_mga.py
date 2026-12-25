#!/usr/bin/env python3
"""Sequential complete Mesa MGA + original Linux verifier, leak checks enabled."""
from pathlib import Path
import importlib.util
import subprocess
import sys
import re
import hashlib
import json
ROOT=Path(__file__).resolve().parents[2]
spec=importlib.util.spec_from_file_location('mesa_build',ROOT/'sdk/mesa/build.py')
mesa=importlib.util.module_from_spec(spec);spec.loader.exec_module(mesa)
def target_compile():
    import runpy
    flags=runpy.run_path(str(ROOT/'scripts/build_kernel.py'))['CFLAGS']
    out=ROOT/'build/host/mesa-mga-kernel';out.mkdir(parents=True,exist_ok=True)
    objects=[]
    for name in ('driver','engine','ddx','matrox3d','matrox3d_owner','mesa_drm','mesa_dma','mesa_owner'):
        obj=out/(name+'.o');objects.append(obj)
        subprocess.run(['clang',*flags,'-I',str(ROOT/'src/kernel/include'),'-c',
            str(ROOT/'src/kernel/drivers/video/matrox'/f'{name}.c'),'-o',str(obj)],check=True)
        dis=subprocess.check_output(['objdump','-d',str(obj)],text=True)
        import re
        assert not re.search(r'\b(?:xmm\d|mm[0-7]|fld|fst|fadd|fmul|fdiv)\b',dis),name
    for relative in ('s3savage/mesa_drm.c','drm/drm.c','drm/dri1_irq.c','drm/dri1_irq_kernel.c'):
        obj=out/(relative.replace('/','_')+'.o');objects.append(obj)
        subprocess.run(['clang',*flags,'-I',str(ROOT/'src/kernel/include'),'-c',
            str(ROOT/'src/kernel/drivers/video'/relative),'-o',str(obj)],check=True)
    seen={}
    for obj in objects:
        for line in subprocess.check_output(['nm','-g','--defined-only',str(obj)],text=True).splitlines():
            parts=line.split()
            if len(parts)==3 and parts[1] not in ('W','V'):
                if parts[2] in seen: raise RuntimeError('duplicate external '+parts[2])
                seen[parts[2]]=obj
    print('Twelve canonical i686 Matrox/Savage/framework/DRI1 objects: frame <=4096, no Matrox FP/SIMD, unique symbols across both included DRM libraries PASS',flush=True)
if '--compile-only' in sys.argv:
    target_compile();sys.exit(0)
firmware=(ROOT/'src/kernel/drivers/video/matrox/warp_firmware.h').read_text()
pins=json.loads((ROOT/'third_party/linux-firmware/matrox/UPSTREAM.json').read_text())['files']
for chip in ('g200','g400'):
    name=chip+'_warp.fw';blob=(ROOT/'third_party/linux-firmware/matrox'/name).read_bytes()
    array=re.search('mga_'+chip+r'_firmware\[\] = \{(.*?)\};',firmware,re.S)[1]
    assert bytes(int(x,16) for x in re.findall(r'0x([0-9a-f]{2})',array))==blob
    assert hashlib.sha256(blob).hexdigest()==pins[name]
print('Pinned firmware and embedded byte conversions PASS',flush=True)
san='undefined' if '--ubsan' in sys.argv else 'address,undefined'
out=ROOT/'build/host'/('mesa-mga-ubsan' if '--ubsan' in sys.argv else 'mesa-mga-sanitize')
if '--owner-only' not in sys.argv:
    lib=mesa.build(out,sanitize=san)
    binary=out/'mesa_mga_test'
    subprocess.run(['clang','-std=c17','-D_GNU_SOURCE','-D__user=','-O1','-g','-Wall','-Wextra','-Werror',
        '-fsanitize='+san,'-fno-sanitize-recover=undefined',
        *[a for p in [str(ROOT),str(ROOT/'sdk/mesa'),str(ROOT/'src/kernel/include'),*mesa.includes()] for a in ('-I',p)],
        str(ROOT/'tests/host/mesa_mga_test.c'),str(ROOT/'src/kernel/drivers/video/matrox/mesa_drm.c'),
        str(ROOT/'src/kernel/drivers/video/drm/dri1_irq.c'),
        str(lib),'-lm','-pthread','-o',str(binary)],check=True)
    subprocess.run([str(binary)],check=True)

    # Both complete upstream DRI families coexist in the same archive. Reject
    # duplicate strong definitions, including included verifier C translation units.
    seen={}
    for line in subprocess.check_output(['nm','-A','-g','--defined-only',str(lib)],text=True).splitlines():
        parts=line.split()
        if len(parts)>=3 and parts[-2] not in ('W','V'):
            name=parts[-1]
            # AddressSanitizer emits one common (C) ___asan_globals_registered
            # guard in every instrumented object; the linker merges commons.
            # Sources build with clang's default -fno-common, so no program
            # symbol is exempt.
            if parts[-2]=='C' and name.startswith(('___asan_','__asan_','__odr_asan')): continue
            if name in seen: raise RuntimeError('duplicate library symbol '+name+' in '+line+' and '+seen[name])
            seen[name]=line
    print('Complete shared Mesa archive: unique external symbols PASS',flush=True)

owner=out/'mesa_mga_owner_test'
subprocess.run(['clang','-std=c17','-D_GNU_SOURCE','-D__user=','-O1','-g','-Wall','-Wextra','-Werror',
    '-Wno-unused-function','-fsanitize='+san,'-fno-sanitize-recover=undefined',
    '-I',str(ROOT),'-I',str(ROOT/'src/kernel/include'),'-I',str(ROOT/'third_party/linux-dri1-drm/mga'),
    '-I',str(ROOT/'third_party/libdrm-headers'),str(ROOT/'tests/host/mesa_mga_owner_test.c'),
    *[str(ROOT/'src/kernel/drivers/video'/p) for p in ('matrox/mesa_drm.c','matrox/mesa_dma.c','matrox/matrox3d.c','matrox/engine.c','render3d.c','render3d_scalar.c','drm/dri1_irq.c',
        'drm/drm.c')],   # fx-gpuhist round 24: present_window's shared box admission (drm_window_boxes_check, drm_window_rects)
    '-lm','-o',str(owner)],check=True)
subprocess.run([str(owner)],check=True)
# fx-legacydrm round 2: the original mga_irq.c and fences on the shared DRI1 core.
irq=out/'mesa_mga_irq_test'
subprocess.run(['clang','-std=c17','-D_GNU_SOURCE','-D__user=','-O1','-g','-Wall','-Wextra','-Werror',
    '-fsanitize='+san,'-fno-sanitize-recover=undefined',
    '-I',str(ROOT),'-I',str(ROOT/'src/kernel/include'),'-I',str(ROOT/'third_party/linux-dri1-drm/mga'),
    '-I',str(ROOT/'third_party/libdrm-headers'),str(ROOT/'tests/host/mesa_mga_irq_test.c'),
    str(ROOT/'src/kernel/drivers/video/matrox/mesa_drm.c'),str(ROOT/'src/kernel/drivers/video/drm/dri1_irq.c'),
    '-o',str(irq)],check=True)
subprocess.run([str(irq)],check=True)
target_compile()
