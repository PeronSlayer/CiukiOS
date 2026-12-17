"""Build the independent GPL-3 utility, never a kernel object."""
from pathlib import Path
import runpy
import subprocess

ROOT = Path(__file__).resolve().parents[2]


def owned_run(*args, **kwargs):
    """Use runner ownership when imported for an in-process fixture build."""
    import sys
    lifetime = sys.modules.get('runner_lifetime') or sys.modules.get('scripts.test.runner_lifetime')
    return (lifetime.run if lifetime is not None else subprocess.run)(*args, **kwargs)


def build(output, compiler, host=False):
    output = Path(output)
    output.parent.mkdir(parents=True, exist_ok=True)
    recipe = runpy.run_path(str(ROOT / 'apps/fatresz/parted/build.py'))
    flags = ['-std=c17', '-O2', '-g', '-Wall', '-Wextra', '-Werror', '-ffunction-sections', '-fdata-sections']
    if host:
        flags += ['-fsanitize=address,undefined', '-fno-sanitize-recover=all']
    objects = []
    for source in recipe['sources']():
        obj = output.parent / ('fatresz_' + source.stem + '.o')
        owned_run([str(compiler), *flags, '-ffreestanding', *recipe['flags'](), *recipe['includes'](),
                        '-c', str(source), '-o', str(obj)], check=True)
        objects.append(obj)
    # Localize all vendored globals; libc names from the shim cannot collide
    # with the process runtime. There are no #included .c files in this port.
    combined = recipe['combine'](lambda cmd: owned_run(cmd, check=True), objects,
                                 output.parent / 'fatresz_parted.o',
                                 linker=('ld',) if host else ('ld.lld', '-m', 'elf_i386'),
                                 objcopy='objcopy' if host else 'llvm-objcopy')
    owned_run([str(compiler), *flags, '-Wno-macro-redefined', *(['-DFATRESZ_HOST'] if host else []),
                    '-idirafter' + str(ROOT / 'src/kernel/include'), str(ROOT / 'apps/fatresz/main.c'),
                    str(combined), '-Wl,--gc-sections', '-o', str(output)], check=True)
    for obj in [*objects, combined]:
        obj.unlink()
    return output


if __name__ == '__main__':
    import argparse
    p = argparse.ArgumentParser()
    p.add_argument('--host', action='store_true')
    p.add_argument('--output', type=Path, default=ROOT / 'build/apps/desktop/fatresz')
    a = p.parse_args()
    build(a.output, 'clang' if a.host else ROOT / 'build/tools/ciuki-sdk/bin/ciuki-cc', a.host)
