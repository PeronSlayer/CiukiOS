#!/usr/bin/env python3
"""fx-mesanv: production WGL front end over the shared device adapter, the
nouveau wire and drm.c, with the Linux v3.3 nouveau DRM stand-in as the
kernel driver (the kernel port is not done). ASan/UBSan or --ubsan."""
from pathlib import Path
import importlib.util
import subprocess
import sys
ROOT=Path(__file__).resolve().parents[2]
sys.path.insert(0,str(ROOT))
def module(name,path):
 spec=importlib.util.spec_from_file_location(name,ROOT/path);m=importlib.util.module_from_spec(spec);spec.loader.exec_module(m);return m
mesa=module('mesa_build','sdk/mesa/build.py');tiny=module('tinygl_build','sdk/libgl/build.py')
from scripts.win32 import gdi32
san='undefined' if '--ubsan' in sys.argv else 'address,undefined'
out=ROOT/'build/host'/('mesa-nouveau-wgl-ubsan' if '--ubsan' in sys.argv else 'mesa-nouveau-wgl-sanitize');out.mkdir(parents=True,exist_ok=True)
lib=mesa.build(ROOT/'build/host'/('mesa-r128-ubsan' if '--ubsan' in sys.argv else 'mesa-r128-sanitize'),sanitize=san)
small=tiny.host_tinygl(sanitize='--ubsan' not in sys.argv)
flags=['-std=c17','-O1','-g','-D_GNU_SOURCE','-D__user=','-DW32_HOST_MODEL','-DCIUKI_MESA_HOST',
 '-Wall','-Wextra','-Werror','-Wno-unused-function','-fsanitize='+san,'-fno-sanitize-recover=undefined',
 '-I'+str(ROOT),'-I'+str(ROOT/'src/kernel/include'),'-I'+str(ROOT/'sdk/win32/include'),
 '-I'+str(ROOT/'sdk/libgl/vendor/include'),'-I'+str(ROOT/'sdk/mesa'),'-I'+str(ROOT/'tests/host'),
 '-I'+str(ROOT/'third_party/libdrm-headers'),'-I'+str(ROOT/'third_party/libdrm-nouveau/include/drm')]
units=[ROOT/'tests/host/mesa_nouveau_wgl_test.c',ROOT/'src/kernel/drivers/video/drm/drm.c']
units += list((ROOT/'sdk/win32/opengl32').glob('*.c'))
units += [ROOT/'sdk/win32/gdi32'/n for n in gdi32.SOURCES if n not in ('compiler.c','compiler.S')]
units += [ROOT/'sdk/win32/services/bytes.c',ROOT/'tests/host/win32/gdi32/support.c',ROOT/'tests/host/win32/no_environment.c',ROOT/'sdk/libgl/software/renderer.c']
binary=out/'mesa_nouveau_wgl_test'
subprocess.run(['clang',*flags,*map(str,units),str(lib),str(small),'-lm','-pthread','-o',str(binary)],check=True)
subprocess.run([str(binary)],check=True)
