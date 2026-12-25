#!/usr/bin/env python3
"""Original i915 BO VM plus the kernel native fault scope (CPU PTE model).

The production VMM is separately exercised by kernel_pde_test.c. No H1,
QEMU, image or privileged CPU instruction is used by this test.
"""
from pathlib import Path
import importlib.util
import subprocess
import runpy

ROOT = Path(__file__).resolve().parents[2]
spec = importlib.util.spec_from_file_location('i915_port', ROOT / 'tests/host/test_i915_port.py')
port = importlib.util.module_from_spec(spec)
spec.loader.exec_module(port)
out = ROOT / 'build/host/i915-native-vm'
module, library, common, link = port.kernel_side('address,undefined', out)
objects = []
for source in ('tests/host/i915_native_vm_test.c',
               'src/kernel/drivers/video/linuxdrm/native_vm_kernel.c',
               'src/kernel/drivers/video/linuxdrm/native_ddx.c'):
    obj = out / (Path(source).stem + '.o')
    port.run(['clang', *common, '-std=gnu11', '-D_GNU_SOURCE', '-D__user=',
              '-ffunction-sections', '-fdata-sections', '-fno-pie', '-Wall', '-Wextra', '-Werror',
              '-Wno-unused-parameter', '-Wno-unused-function', '-I', ROOT / 'src/kernel/include',
              '-I', port.LINUX / 'include/uapi', '-c', ROOT / source, '-o', obj])
    objects.append(obj)
video = ROOT / 'src/kernel/drivers/video'
bo = runpy.run_path(str(video / 'intelddx/bufmgr_build.py'))
x = runpy.run_path(str(video / 'xddx/build.py'))
for i, source in enumerate([*bo['sources'](), *x['server_sources'](), ROOT / 'tests/host/i915_native_xddx_test.c']):
    is_bo = source in bo['sources']()
    obj = out / f'library-{i}.o'
    original = 'third_party' in source.parts or 'upstream' in source.parts or 'gen' in source.parts
    port.run(['clang', *common, *(['-fno-sanitize=undefined'] if original else []), '-fno-pie',
              *(bo['flags'](32768) if is_bo else x['server_flags'](32768)),
              *(bo['includes'](False) if is_bo else [*x['server_includes'](False), '-I', bo['DRM'] / 'intel']),
              '-c', source, '-o', obj])
    objects.append(obj)
audit = runpy.run_path(str(ROOT / 'tests/host/test_intel_bufmgr.py'))
audit['definitions']([*objects, module, library])
binary = out / 'i915_native_vm_test'
port.run(['clang', *link, '-no-pie', *objects, module, library, '-pthread', '-Wl,--gc-sections', '-lm', '-o', binary])
for scenario in ('main', 'insert', 'inner', 'protection', 'library-fatal', 'library-read'):
    port.run([binary, scenario], env=port.ENV)
print('PASS native kernel CPU/GTT mapper and full five-unit BO library, original exec/AUB and five contained fault cases, ten Intel chips; host CPU transport only')
