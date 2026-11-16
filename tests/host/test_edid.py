"""fx-edid production decoder/panel host tests; no image or guest boot."""
from pathlib import Path
import argparse
import os
import subprocess
import runpy

ROOT = Path(__file__).resolve().parents[2]

if __name__ == '__main__':
    parser = argparse.ArgumentParser()
    parser.add_argument('--sanitizer', choices=('address,undefined', 'undefined'), default='address,undefined')
    mode=parser.add_mutually_exclusive_group()
    mode.add_argument('--loader',action='store_true')
    mode.add_argument('--target',action='store_true')
    mode.add_argument('--indexed',action='store_true')
    mode.add_argument('--v86',action='store_true')
    mode.add_argument('--native',action='store_true')
    args = parser.parse_args()
    out = ROOT / 'build/host/edid'
    out.mkdir(parents=True, exist_ok=True)
    env = {**os.environ, 'TMPDIR': str(out)}
    if args.target:
        flags=runpy.run_path(str(ROOT/'scripts/build_kernel.py'))['CFLAGS']
        for name in ('drivers/video/panelprobe/panel_detect.c','core/bootinfo.c','core/display.c','core/task.c','core/main.c',
                     'core/selftest_checks.c','core/display_present.c','drivers/fbdev.c','drivers/video/swdib.c',
                     'vm/dosvm_vga_vbe.c','vm/vga_presenter.c','vm/biosvm.c','drivers/video/vesa/ddx.c','vm/dosvm_fullscreen.c',
                     'vm/dosvm_vga.c','vm/dpmi.c','vm/dpmi_dos.c','vm/virtual_vga.c','vm/virtual_vga_bios.c','vm/vga_hardware.c',
                     'drivers/video/s3savage/supersavage_mode.c','drivers/video/s3savage/supersavage_display.c'):
            subprocess.run(['clang',*flags,'-I',str(ROOT/'src/kernel/include'),'-c',str(ROOT/'src/kernel'/name),
                            '-o',str(out/(name.replace('/','-')+'.o'))],check=True,env=env)
            print('PASS canonical i686 flags:',name,flush=True)
        raise SystemExit(0)
    if args.native:
        for source in ('supersavage_mode_test.c','supersavage_display_test.c'):
            binary=out/(source[:-2]+'-'+args.sanitizer.replace(',','-'))
            subprocess.run(['clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror',
                            '-fsanitize='+args.sanitizer,'-fno-sanitize-recover=all',
                            '-I',str(ROOT/'src/kernel/include'),str(ROOT/'tests/host'/source),
                            str(ROOT/'src/kernel/drivers/video/s3savage/supersavage_mode.c'),
                            str(ROOT/'src/kernel/vm/vga_hardware.c'),str(ROOT/'src/kernel/vm/virtual_vga.c'),
                            '-o',str(binary)],check=True,env=env)
            subprocess.run([str(binary)],check=True,env=env)
        raise SystemExit(0)
    suffix='loader-' if args.loader else ''
    binary = out / ('test-' + suffix + args.sanitizer.replace(',', '-'))
    source='edid_loader_test.c' if args.loader else 'edid_test.c'
    libraries=['-lx86emu'] if args.loader else []
    if args.indexed:
        source='indexed_display_test.c'
        libraries=['-ffunction-sections','-fdata-sections','-Wl,--gc-sections',
                   str(ROOT/'src/kernel/drivers/video/swdib.c'),str(ROOT/'src/kernel/vm/vga_presenter.c')]
        binary=out/('indexed-'+args.sanitizer.replace(',','-'))
    if args.v86:
        source='v86_test.c'
        libraries=[str(ROOT/'src/kernel/core/apm.c'),str(ROOT/'src/kernel/drivers/video/vesa/ddx.c')]
        binary=out/('v86-'+args.sanitizer.replace(',','-'))
    run_args=[]
    if args.loader:
        wrapper=out/'loader.asm'
        wrapper.write_text('%include "src/boot/ciukldr.asm"\nsection .edid_symbols\ndw display_ddc_read, display_panel_read, boot_info, display_palette_set\ndw mode_validate, display_mode_copy, mode_buffer, validate_windowed, candidate_mode, video_select\n')
        loader=out/'loader.bin'
        subprocess.run(['nasm','-f','bin',str(wrapper),'-o',str(loader)],cwd=ROOT,env=env,check=True)
        run_args=[str(loader)]
    subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                    '-fsanitize=' + args.sanitizer, '-fno-sanitize-recover=all',
                    '-I', str(ROOT / 'src/kernel/include'), str(ROOT / 'tests/host'/source),*libraries,
                    '-o', str(binary)], cwd=ROOT, env=env, check=True)
    subprocess.run([str(binary),*run_args], cwd=ROOT, env=env, check=True)
