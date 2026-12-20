#!/usr/bin/env python3
"""Real WGL/DRM mock, sequential; ASan/UBSan or the independent UBSan tier."""
from pathlib import Path
import importlib.util
import os
import subprocess
import sys
ROOT=Path(__file__).resolve().parents[2]
sys.path.insert(0,str(ROOT))
def module(name,path):
 spec=importlib.util.spec_from_file_location(name,ROOT/path);m=importlib.util.module_from_spec(spec);spec.loader.exec_module(m);return m
mesa=module('mesa_build','sdk/mesa/build.py');tiny=module('tinygl_build','sdk/libgl/build.py')
from scripts.win32 import gdi32
# fx-hlcd2: mesa_extensions.c and the namespace table match their generator.
subprocess.run([sys.executable,'-B',str(ROOT/'sdk/mesa/generate_wgl_extensions.py'),'--check'],check=True)
san='undefined' if '--ubsan' in sys.argv else 'address,undefined'
out=ROOT/'build/host'/('mesa-wgl-ubsan' if '--ubsan' in sys.argv else 'mesa-wgl-sanitize');out.mkdir(parents=True,exist_ok=True)
# Independent capability matrix before the real Mesa/DRM/Half-Life cases.
lookup=out/'mesa_wgl_lookup_test'
subprocess.run(['clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror',
 '-Wno-unused-function','-DW32_HOST_MODEL','-DCIUKI_MESA_HOST','-fsanitize='+san,'-fno-sanitize-recover=all',
 '-ffunction-sections','-fdata-sections','-Wl,--gc-sections',
 '-I'+str(ROOT),'-I'+str(ROOT/'src/kernel/include'),'-I'+str(ROOT/'sdk/win32/include'),
 str(ROOT/'tests/host/mesa_wgl_lookup_test.c'),str(ROOT/'sdk/win32/opengl32/mesa_extensions.c'),
 str(ROOT/'sdk/win32/services/bytes.c'),'-o',str(lookup)],check=True)
subprocess.run([str(lookup)],check=True)
lib=mesa.build(ROOT/'build/host'/('mesa-savage-ubsan' if '--ubsan' in sys.argv else 'mesa-savage-sanitize'),sanitize=san)
small=tiny.host_tinygl(sanitize='--ubsan' not in sys.argv)
flags=['-std=c17','-O1','-g','-D_GNU_SOURCE','-D__user=','-DW32_HOST_MODEL','-DCIUKI_MESA_HOST',
 '-Wall','-Wextra','-Werror','-Wno-unused-function','-fsanitize='+san,'-fno-sanitize-recover=undefined',
 '-I'+str(ROOT),'-I'+str(ROOT/'src/kernel/include'),'-I'+str(ROOT/'sdk/win32/include'),
 '-I'+str(ROOT/'sdk/libgl/vendor/include'),'-I'+str(ROOT/'sdk/mesa'),'-I'+str(ROOT/'tests/host'),
 '-I'+str(ROOT/'third_party/linux-savage-drm'),'-I'+str(ROOT/'third_party/libdrm-headers')]
units=[ROOT/'tests/host/mesa_wgl_test.c',ROOT/'src/kernel/drivers/video/drm/drm.c',ROOT/'src/kernel/drivers/video/s3savage/mesa_drm.c']
units += [ROOT/'src/kernel/vm'/n for n in ('vga_presenter.c','virtual_vga.c')]
units += list((ROOT/'sdk/win32/opengl32').glob('*.c'))
units += [ROOT/'sdk/win32/gdi32'/n for n in gdi32.SOURCES if n not in ('compiler.c','compiler.S')]
units += [ROOT/'sdk/win32/services/bytes.c',ROOT/'tests/host/win32/gdi32/support.c',ROOT/'tests/host/win32/no_environment.c',ROOT/'sdk/libgl/software/renderer.c']
binary=out/'mesa_wgl_test'
presenter=out/'presenter.o'
subprocess.run(['clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror',
 '-fsanitize='+san,'-ffunction-sections','-fdata-sections','-DMESA_PRESENT_FIXTURE',
 '-Dmain=presenter_baseline_main','-I'+str(ROOT/'src/kernel/include'),
 '-c',str(ROOT/'tests/host/display_present_test.c'),'-o',str(presenter)],check=True)
subprocess.run(['clang',*flags,*map(str,units),str(lib),str(small),str(presenter),'-Wl,--gc-sections','-lm','-pthread','-ldl','-o',str(binary)],check=True)
classic_env=dict(os.environ)
classic_env.pop('CIUKI_GL_SOFTWARE',None)
classic_env.pop('MESA_WGL_SOFTPIPE',None)
subprocess.run([str(binary)],env=classic_env,check=True)
# A separate process keeps the provider choice independent of the classic
# context. Exercise the real Mesa 21.3.9 module through production WGL.
gallium=module('gallium_build','sdk/gallium/build.py')
checked='--ubsan' not in sys.argv
provider=gallium.build(ROOT/'build/host'/('gallium-core-sanitize' if checked else 'gallium-core'),
                       sanitize=checked,jobs=2)
env=dict(classic_env,CIUKI_GL_SOFTWARE='softpipe',MESA_WGL_SOFTPIPE=str(provider))
env.pop('GALLIUM_DRIVER',None)
subprocess.run([str(binary),'--extensions-softpipe'],env=env,check=True)
