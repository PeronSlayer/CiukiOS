#!/usr/bin/env python3
"""Host compile/link check of ACPICA and OSL with canonical i686 flags.

Produces relocatable objects only: no kernel/image build or target execution.
"""
# SPDX-License-Identifier: GPL-2.0-only
from pathlib import Path
import os
import runpy
import subprocess

ROOT = Path(__file__).resolve().parents[3]
OUT = ROOT / 'build/host/acpi-i686'

def main():
    OUT.mkdir(parents=True, exist_ok=True)
    build = runpy.run_path(str(ROOT / 'scripts/build_kernel.py'))
    recipe = runpy.run_path(str(ROOT / 'src/kernel/acpi/build.py'))
    sources = recipe['prepare'](OUT)
    env = {**os.environ, 'TMPDIR': str(OUT)}
    objects = []
    for p in [*sources, *sorted((ROOT / 'src/kernel/acpi').glob('*.c'))]:
        obj = OUT / (p.stem + '.o')
        subprocess.run(['clang', *build['CFLAGS'], *recipe['flags'](OUT), '-c', str(p), '-o', str(obj)], env=env, check=True)
        objects.append(obj)
    combined = OUT / 'acpica-osl.o'
    subprocess.run(['ld.lld', '-m', 'elf_i386', '-r', *(str(p) for p in objects), '-o', str(combined)], check=True, env=env)
    for rel in ('tests/host/acpi/abi.c', 'src/kernel/core/devices.c', 'src/kernel/core/init.c',
                'src/kernel/core/power.c', 'src/kernel/core/display.c', 'src/kernel/vm/biosvm.c', 'src/kernel/drivers/ata.c', 'src/kernel/drivers/ata_addin.c', 'src/kernel/core/fpu.c', 'src/kernel/arch/sleep.c', 'src/kernel/core/power_quiesce.c', 'src/kernel/core/syscall.c',
                'src/kernel/drivers/i8042.c', 'src/kernel/drivers/thinkpad_ec.c', 'src/kernel/core/backlight.c', 'src/kernel/core/backlight_model.c', 'src/kernel/core/apm_ports.c', 'src/kernel/core/apm_platform.c', 'src/kernel/audio/audio_dev.c', 'src/kernel/usb/usb_core.c', 'src/kernel/drivers/net.c'):
        subprocess.run(['clang', *build['CFLAGS'], '-I', str(ROOT / 'src/kernel/include'), '-c', str(ROOT / rel),
                        '-o', str(OUT / (Path(rel).stem + '-integration.o'))], env=env, check=True)
    subprocess.run(['clang', *build['CFLAGS'], '-I', str(ROOT / 'sdk/sysroot-overlay/include'),
                    '-I', str(ROOT / 'src/kernel/include'), '-c', str(ROOT / 'tests/host/acpi/sdk.c'),
                    '-o', str(OUT / 'sdk-client.o')], env=env, check=True)
    subprocess.run(['nasm','-f','elf32',str(ROOT/'src/kernel/arch/wake_entry.asm'),'-o',str(OUT/'sleep-arch.o')],check=True)
    # Match the canonical builder's distinct C/assembly object names and
    # resolve the wake labels together, without building the kernel/image.
    subprocess.run(['ld.lld','-m','elf_i386','-r',str(OUT/'sleep-integration.o'),str(OUT/'sleep-arch.o'),
                    str(OUT/'fpu-integration.o'),'-o',str(OUT/'wake-context.o')],check=True,env=env)
    unresolved=subprocess.check_output(['nm','-u',str(OUT/'wake-context.o')],text=True)
    if any(name in unresolved.split() for name in ('acpi_arch_checkpoint','acpi_wake_blob','acpi_wake_blob_end','acpi_wake_pd_offset','acpi_arch_did_reset','fpu_power_save')):
        raise SystemExit('unresolved private wake context symbol')
    subprocess.run(['size', str(combined)], check=True, env=env)
    result = subprocess.run(['nm', '-u', str(combined)], check=True, text=True, capture_output=True)
    (OUT / 'undefined.txt').write_text(result.stdout)
    print(result.stdout, end='')
    if any(' Acpi' in line for line in result.stdout.splitlines()):
        raise SystemExit('unresolved ACPICA symbol')
    print('PASS i686: canonical flags, 4-KiB frame bound, relocatable link, v1/v2 ABI and integration units')

if __name__ == '__main__': main()
