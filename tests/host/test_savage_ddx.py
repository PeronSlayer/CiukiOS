#!/usr/bin/env python3
"""Sequential DDX register model and target-object gate. Default leak checks."""
from pathlib import Path
import re
import runpy
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / 'build/host/savage-ddx'
SOURCE = ROOT / 'src/kernel/drivers/video/s3savage/ddx.c'
HEADER = SOURCE.with_suffix('.h')


def run(args):
    subprocess.run([str(a) for a in args], cwd=ROOT, check=True)


def main():
    OUT.mkdir(parents=True, exist_ok=True)
    run(['python3', 'third_party/xf86-video-savage-2.3.9/ciuki/generate.py', '--check'])
    run(['python3', 'third_party/xorg-server-headers/ciuki/generate.py', '--check'])
    flags = ['-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-DSAVAGE_DDX_HOST_TEST',
             '-Wno-unused-parameter', '-Wno-unused-function', '-Wno-unused-but-set-variable',
             '-fsanitize=' + ('undefined' if '--ubsan' in sys.argv else 'address,undefined'),
             '-fno-sanitize-recover=undefined',
             '-I', ROOT, '-I', ROOT / 'src/kernel/include']
    run(['clang', *flags, '-c', SOURCE, '-o', OUT / 'port.o'])
    # Same selected upstream routines with the original floating-point PLL.
    # Compile in a separate namespace; no mutable globals are shared.
    exports = sorted(set(re.findall(r'\b(savage_ddx_\w+)\s*\(', HEADER.read_text())))
    rename = ['-D' + name + '=reference_' + name for name in exports]
    # The enum tag and function have the same name; the fixture uses an alias
    # for its reference declaration rather than exposing X server types.
    run(['clang', *flags, '-Wno-sign-compare', '-DCIUKI_DDX_REFERENCE', *rename,
         '-c', SOURCE, '-o', OUT / 'reference.o'])
    binary = OUT / 'savage_ddx_test'
    run(['clang', *flags, 'tests/host/savage_ddx_test.c', OUT / 'port.o',
         OUT / 'reference.o', ROOT / 'src/kernel/drivers/video/xddx/services.c', ROOT / 'src/kernel/drivers/video/xddx/vga_mode.c', '-o', binary])
    run([binary])
    shared=OUT/'xddx_services_test'
    run(['clang', *flags, 'tests/host/xddx_services_test.c',
         ROOT/'src/kernel/drivers/video/xddx/vgahw.c', ROOT/'src/kernel/drivers/video/xddx/dri1.c',
         ROOT/'src/kernel/vm/vga_hardware.c', ROOT/'src/kernel/vm/virtual_vga.c', '-o', shared])
    run([shared])
    platform=OUT/'savage_platform_test'
    run(['clang', *flags, '-ffunction-sections','-fdata-sections','-Wl,--gc-sections',
         '-Wl,--wrap=savage2d_lease_end',  # fx-modeset round 2: the end's LeaveVT result to owner.c
         'tests/host/savage_platform_test.c', OUT/'port.o', OUT/'reference.o',
         ROOT/'src/kernel/drivers/video/s3savage/owner.c',
         ROOT/'src/kernel/drivers/video/s3savage/engine_ddx.c',  # fx-modeset round 3: the owner end to end
         *[ROOT/'src/kernel/drivers/video/xddx'/p for p in ('services.c','vga_mode.c','vgahw.c','resources.c')],
         ROOT/'src/kernel/vm/vga_hardware.c',ROOT/'src/kernel/vm/virtual_vga.c',ROOT/'src/kernel/lib/fmt.c','-o',platform])
    run([platform])
    broker_source=(ROOT/'src/kernel/vm/biosvm.c').read_text()
    first=broker_source.index('/* Kernel display driver firmware calls')
    last=broker_source.index('\nint biosvm_video_fullscreen_end',first)
    (OUT/'xddx_broker.inc').write_text(broker_source[first:last])
    pages = re.search(r'^#define DDX_PAGES [^\n]+', broker_source, re.M).group()
    first = broker_source.index('static void *ddx_real_alloc(')
    last = broker_source.index('/* Under the firmware-video leases', first)
    (OUT/'xddx_real.inc').write_text(pages + '\nstatic uint8_t ddx_pages;\n' + broker_source[first:last])
    first=broker_source.index('#define VIDEO_METER_INTS')
    last=broker_source.index('/* fx-e500vid:',first)
    meter=broker_source[first:last]
    first=broker_source.index('/* fx-biosfast: the software interrupts')
    last=broker_source.index('/* The kernel owns IRQ0',first)
    (OUT/'xddx_meter.inc').write_text(meter+broker_source[first:last])
    broker=OUT/'xddx_broker_test'
    run(['clang',*flags,'-I',OUT,'tests/host/xddx_broker_test.c','-o',broker])
    run([broker])
    canonical = runpy.run_path(str(ROOT / 'scripts/build_kernel.py'))['CFLAGS']
    run(['clang', *canonical,
         '-I', ROOT / 'src/kernel/include', '-c', SOURCE, '-o', OUT / 'ddx-kernel.o'])
    dis = subprocess.check_output(['objdump', '-d', '--no-show-raw-insn', OUT / 'ddx-kernel.o'], text=True)
    audit = runpy.run_path(str(ROOT / 'scripts/build_kernel.py'))['audit_disassembly']
    assert not audit(dis, {}), audit(dis, {})
    # A .c compilation view is included: audit neighbours for symbol collisions.
    objects = [OUT / 'ddx-kernel.o']
    for name in ('register.c', 'owner.c', 'savage3d.c', 'savage3d_owner.c',
                 'mesa_drm.c', 'platform.c', 'engine_ddx.c'):
        obj = OUT / (name + '.o')
        run(['clang', *canonical, '-I', ROOT / 'src/kernel/include', '-c', SOURCE.parent / name, '-o', obj])
        objects.append(obj)
    # fx-q3lease: driver-lifetime DDX/VGA storage comes from permanent page
    # runs at driver start, never from the kernel image's boot map.
    for name in ('platform.c', 'engine_ddx.c'):
        row = subprocess.check_output(['size', OUT / (name + '.o')], text=True).splitlines()[1].split()
        assert int(row[2]) < 64 * 1024, (name, 'bss', row[2])
    for name in ('services.c','vga_mode.c','vgahw.c','resources.c','dri1.c'):
        obj=OUT/('xddx-'+name+'.o')
        run(['clang', *canonical, '-I', ROOT/'src/kernel/include', '-c', SOURCE.parent.parent/'xddx'/name, '-o', obj])
        objects.append(obj)
    for source in ('vm/biosvm.c','core/display.c'):
        run(['clang', *canonical, '-I', ROOT/'src/kernel/include', '-c', ROOT/'src/kernel'/source, '-o', OUT/(source.replace('/','-')+'.o')])
    vesa=OUT/'vesa-kernel.o'
    run(['clang',*canonical,'-I',ROOT/'src/kernel/include','-c',SOURCE.parent.parent/'vesa/ddx.c','-o',vesa])
    objects.append(vesa)
    seen = {}
    for obj in objects:
        symbols = subprocess.check_output(['nm', '-g', '--defined-only', obj], text=True)
        for row in symbols.splitlines():
            fields = row.split()
            if len(fields) == 3 and fields[1] not in ('W', 'V'):
                assert fields[2] not in seen, (fields[2], obj, seen.get(fields[2]))
                seen[fields[2]] = obj
    undefined = subprocess.check_output(['nm', '-u', OUT / 'ddx-kernel.o'], text=True)
    assert not re.search(r'__(?:add|sub|mul|div|float|fix|extend|trunc|cmp|eq|ne|lt|le|gt|ge)\w*(?:df|sf)', undefined), undefined
    print('Savage DDX: i686 target, FPU audit, nm duplicate-symbol audit, provider/engine .bss below 64 KiB PASS', flush=True)


if __name__ == '__main__':
    main()
