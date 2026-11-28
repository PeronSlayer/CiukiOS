"""Host build of the Intel740 renderer inside Mesa 6.5.3 (CiukiOS addition).

Uses the pinned historical archive and the flags of sdk/mesa-historical/build.py;
the upstream files are never modified. Probe-only sanitizer exceptions for
upstream undefined behaviour are listed in PATCHES.md (section 'Host probe')."""
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import runpy
import subprocess

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]
HISTORICAL = runpy.run_path(str(HERE.parent / 'build.py'))
SOURCES = [HERE / 'i740_context.c']


def unit_exceptions(source):
    """Upstream Mesa 6.5.3 units whose idioms abort a UBSan run (PATCHES.md)."""
    if source.parent.name == 'swrast':
        return ['-fno-sanitize=shift']          # s_blend.c:150, s_span.c:834 signed shifts
    if source.name == 'ss_context.c':
        return ['-fno-sanitize=undefined']      # SWOffset(): offsetof through a null SWvertex
    return []


def build_core(out, mesa, jobs=4):
    flags = HISTORICAL['flags'](mesa)
    core = HISTORICAL['core_sources'](mesa)
    common = HISTORICAL['common_sources'](mesa)
    work = []
    for index, source in enumerate(core + common):
        extra = ['-UIN_DRI_DRIVER'] if source in core else []
        if source in common:
            source = mesa / 'src/mesa/drivers/dri/s3v' / source.relative_to(mesa / 'src/mesa/drivers/dri')
        work.append((out / f'core-{index}.o', source, extra + unit_exceptions(source)))

    def compile_one(item):
        obj, source, extra = item
        done = subprocess.run(['nice', '-n', '19', 'clang', *flags, *extra, '-c', str(source), '-o', str(obj)],
                              capture_output=True, text=True)
        if done.returncode:
            raise RuntimeError(done.stderr[-4000:])
        return obj

    with ThreadPoolExecutor(jobs) as pool:
        objects = list(pool.map(compile_one, work))
    archive = out / 'core.a'
    subprocess.run(['ar', 'rcs', str(archive), *map(str, objects)], check=True)
    return archive, len(objects)


def build_driver(out, mesa):
    flags = HISTORICAL['flags'](mesa)
    objects = []
    for source in SOURCES:
        obj = out / (source.stem + '.o')
        subprocess.run(['clang', *flags, '-Wall', '-Wextra', '-Werror', '-Wno-unused-parameter',
                        '-Wno-sign-compare', '-I', str(HERE), '-c', str(source), '-o', str(obj)], check=True)
        objects.append(obj)
    return objects


def build_probe(out, mesa, core, driver):
    flags = HISTORICAL['flags'](mesa)
    probe = out / 'i740_mesa_probe.o'
    verify = out / 'i740_3d_verify.o'
    subprocess.run(['clang', *flags, '-Wall', '-Wno-unused-function', '-I', str(HERE), '-I',
                    str(ROOT / 'src/kernel/include'), '-I', str(ROOT / 'tests/host'), '-c',
                    str(ROOT / 'tests/host/i740_mesa_probe.c'), '-o', str(probe)], check=True)
    subprocess.run(['clang', '-std=c17', '-O1', '-g', '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                    '-I', str(ROOT / 'src/kernel/include'), '-c',
                    str(ROOT / 'src/kernel/drivers/video/i740/i740_3d_verify.c'), '-o', str(verify)], check=True)
    binary = out / 'i740_mesa_probe'
    subprocess.run(['clang', '-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-fuse-ld=lld',
                    str(probe), *map(str, driver), str(verify), str(core), '-lm', '-lpthread', '-o', str(binary)],
                   check=True)
    return binary
