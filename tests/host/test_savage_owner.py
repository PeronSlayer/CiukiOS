#!/usr/bin/env python3
"""Production accel_ops with the imported DDX and existing resource owner."""
from pathlib import Path
import subprocess,sys
ROOT=Path(__file__).resolve().parents[2]
OUT=ROOT/'build/host/savage-owner'
def sources():
    base=ROOT/'src/kernel/drivers/video'
    return [base/'s3savage/ddx.c',base/'s3savage/engine_ddx.c',
            *[base/'xddx'/p for p in ('services.c','vga_mode.c','vgahw.c','dri1.c')],
            ROOT/'src/kernel/vm/vga_hardware.c',ROOT/'src/kernel/vm/virtual_vga.c']
def main():
    OUT.mkdir(parents=True,exist_ok=True)
    flags=['-std=c17','-O1','-g','-Wall','-Wextra','-Werror','-Wno-unused-function','-Wno-unused-parameter',
           '-fsanitize='+('undefined' if '--ubsan' in sys.argv else 'address,undefined'),
           '-fno-sanitize-recover=undefined','-ffunction-sections','-fdata-sections','-Wl,--gc-sections',
           '-I',ROOT,'-I',ROOT/'src/kernel/include']
    binary=OUT/'savage_owner_test'
    subprocess.run([str(x) for x in ['clang',*flags,ROOT/'tests/host/savage2d_test.c',*sources(),ROOT/'src/kernel/lib/fmt.c','-o',binary]],check=True)
    subprocess.run([str(binary)],check=True)
if __name__=='__main__':main()
