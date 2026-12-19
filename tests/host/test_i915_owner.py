#!/usr/bin/env python3
"""Round 12 production i915 KMS owner; host models only."""
from pathlib import Path
import importlib.util
import subprocess

ROOT = Path(__file__).resolve().parents[2]
spec = importlib.util.spec_from_file_location('port', ROOT / 'tests/host/test_i915_port.py')
port = importlib.util.module_from_spec(spec)
spec.loader.exec_module(port)
out = ROOT / 'build/host/i915-owner'
module, library, common, link = port.kernel_side('address,undefined', out)
objects = []
for rel in ('tests/host/i915_owner_test.c', 'tests/host/i915_admission_stubs.c',
            'src/kernel/drivers/video/intel2d/engine.c',
            'src/kernel/drivers/video/intel2d/i915_platform.c', 'src/kernel/drivers/video/linuxdrm/adapter.c',
            'src/kernel/drivers/video/linuxdrm/native_ddx.c',
            'src/kernel/drivers/video/linuxdrm/native_vm_kernel.c',
            'src/kernel/drivers/video/drm/drm.c',
            'tests/host/display_driver_stubs.c'):
    obj = out / (Path(rel).stem + '.o')
    subprocess.run(['clang', *common, '-std=gnu11', '-Wall', '-Wextra', '-Werror', '-Wno-unused-parameter',
                    '-Wno-unused-function', '-ffunction-sections', '-fdata-sections', '-D__user=', '-I', str(ROOT), '-I', str(ROOT / 'src/kernel/include'),
                    '-I', str(port.LINUX / 'include/uapi'), '-c', str(ROOT / rel), '-o', str(obj)], check=True)
    objects.append(obj)
binary = out / 'i915_owner_test'
subprocess.run(['clang', *link, *map(str, objects), str(module), str(library), '-pthread',
                '-Wl,--gc-sections,--wrap=i915_port_console_retire,--wrap=i915_port_create', '-o', str(binary)], check=True)
scenarios = ('main', 'attempt-history', 'attempt-storage', 'late-failure', 'hold-cached-frame', 'hold-cached-fault', 'hold-no-revoke',
             'bind-publish-failure', 'mode-publish-failure', 'mode-retire-failure', 'firmware-withdraw-failure',
             'firmware-publish-failure', 'firmware-retire-failure',
             'native-ddx', 'native-ddx-drop-failure', 'native-ddx-close-failure', 'native-kernel',
             'native-kernel-publish-failure',
             'gpu-error-gen2', 'gpu-error-gen3', 'gpu-error-failure',
             'owner-stop-client')   # fx-intelops round 2 addendum: intel2d's stop with a render client
for scenario in scenarios:
    subprocess.run([str(binary), scenario], env=port.ENV, check=True)
