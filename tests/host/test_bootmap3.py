"""fx-bootmap3 production backing and the affected host-kernel sections."""
from pathlib import Path
import argparse
import runpy
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / 'build/host/bm3'


def run(args):
    print('+', ' '.join(map(str, args)), flush=True)
    subprocess.run(list(map(str, args)), cwd=ROOT, check=True)


def reservations():
    source = (ROOT / 'src/kernel/core/main.c').read_text()
    assert source.index('kheap_init();') < source.index('residents[i].reserve()') < source.index('sti();')
    recipe = runpy.run_path(str(ROOT / 'src/kernel/net/lwip/build.py'))
    includes = recipe['includes'](recipe['source']())
    cases = (
        ('bootinfo_probe_buffers', 'probes/bootinfo_buffers', 1),
        ('hungtask_buffers', 'core/hungtask', 1),
        ('at_buffers', 'drivers/audiotrident/port', 1),
        ('lwip_buffers', 'net/lwip/sys_arch', 2),
        ('fbdev_buffers', 'drivers/fbdev', 1),
        ('voodoo_buffers', 'drivers/video/voodoo/driver', 1),
        ('i8042_buffers', 'drivers/i8042', 2),
        ('process_snapshot_buffers', 'proc/syscalls_proc', 2),
        ('dos_image_buffers', 'vm/dosvm_image', 1),
        ('audio_aux_buffers', 'audio/backend', 1),
        ('socket_buffers', 'net/lwip/sockets', 1),
    )
    flags = ['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
             '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
             '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections',
             # Match bootmap2: discard cold hardware callback tables, keeping
             # the full unit's heap/stack ASan and UBSan instrumentation.
             '-mllvm', '-asan-globals=0', '-pthread', '-D_POSIX_C_SOURCE=200809L',
             '-DLWIP_HOST', '-DFS_HOST', '-include', 'ciuki/abi.h',
             '-include', 'tests/host/bootmap2_cpu_shim.h',
             '-I', 'src/kernel/include', *includes,
             '-I', 'src/kernel/drivers/audiotrident/compat',
             '-Wl,--wrap=calloc']
    with tempfile.TemporaryDirectory(prefix='residents-', dir=OUT) as tmp:
        for name, unit, count in cases:
            if name == 'voodoo_buffers':
                # fx-kmod (64942a04c): VOODOO.CKM allocates its owner at module init and frees it at exit
                # (kernel-modules.md, VOODOO.CKM), so the boot table no longer reserves it (nor the
                # neutral addin3d name of 30c7eca9f); the module's init is this reservation.
                module = (ROOT / 'src/kernel/drivers/video/voodoo/module.c').read_text()
                assert '.init=voodoo_buffers_reserve,' in module
                assert 'voodoo_buffers_reserve' not in source and 'addin3d_buffers_reserve' not in source
            else:
                assert '{'+name+'_reserve,' in source
            binary = Path(tmp) / name
            run(flags + [f'-DBOOT_RESERVE={name}_reserve', f'-DEXPECTED_ALLOCS={count}',
                         *(['-DTEST_LWIP'] if name == 'lwip_buffers' else []),
                         # 30c7eca9f (DM12): the declaration moved from
                         # ciuki/boot_buffers.h to the binding's own header.
                         *(['-DVOODOO_BINDING_HOST', '-include', 'src/kernel/drivers/video/voodoo/voodoo_binding.h']
                           if name == 'voodoo_buffers' else []),
                         'tests/host/bootmap3_state_test.c', f'src/kernel/{unit}.c', '-o', binary])
            run([binary])


def section(start, end):
    """Execute the actual canonical host section, including its adapter generation."""
    source = (ROOT / 'scripts/test/host_kernel_tests.sh').read_text()
    a = source.index(start)
    b = source.index(end, a) + len(end)
    run(['bash', '-eu', '-c', 'root="$PWD"\nout="$PWD/build/host"\n' + source[a:b]])


def core():
    section('clang -std=c17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=undefined \\\n    -D_GNU_SOURCE', '\n"$out/hungtask_test"\n')
    section('python3 - "$root" "$out" <<\'PY\'\n', '"$out/i8042_test" power-resume')
    section('clang -std=c17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \\\n    -I "$root/src/kernel/include" "$root/tests/host/fbdev_test.c"', '\n"$out/fbdev_revokebusy_test"\n')
    section('clang -std=c17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \\\n    -I "$root/src/kernel/include" "$root/tests/host/proc/proc_test.c"', '\n"$out/proc_test"\n')


if __name__ == '__main__':
    parser = argparse.ArgumentParser()
    parser.add_argument('--core', action='store_true')
    args = parser.parse_args()
    OUT.mkdir(parents=True, exist_ok=True)
    if args.core:
        core()
    else:
        reservations()
