"""K2 historical DRI packaging. No second server/core, no runtime admission.

The kernel owns the shared server and DMA services; each CKM owns only its
original family DDX/DMA adapter. Matching Mesa clients remain user libraries.
All original definitions survive the relocatable link (no section GC).
"""
from pathlib import Path
import runpy
import subprocess

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[4]


def prepare(out):
    generator = runpy.run_path(str(HERE / 'dri_server.py'))
    view = generator['generate'](out, native_backend=True)
    generator['generate_trident'](view)
    generator['generate_s3v'](view)
    return view


def includes(view):
    xddx = runpy.run_path(str(HERE.parent / 'xddx/build.py'))
    return ['-I', str(view), '-I', str(HERE), '-I', str(ROOT / 'src/kernel/include'),
            *xddx['includes']([], True)]


def shared_sources(view):
    return [*[view / name for name in ('dri.c', 'xf86dri.c', 'drimodule.c')],
            HERE / 'dri_frontend.c', HERE / 'dri_backend.c',
            HERE / 'dma_pool.c', HERE / 'dri_transport.c', HERE / 'dri_owner.c', HERE / 'dri_alias.c',
            HERE.parent / 'drm/dri1_dma.c', HERE.parent / 'drm/dri1_server.c']


def family_sources(view, family):
    if family not in ('s3v', 'trident'):
        raise ValueError(('unrecovered historical family', family))
    return [view / (family + '_dri.c'), HERE / (family + '_ddx.c')]


def build(out, cflags, *, family=None, run=None):
    """One shared object or one family's original units, using kernel flags.

    s3v_dma.c includes the original .c once through its existing audited
    recipe. Its common core is compiled only in the shared object.
    """
    run = run or (lambda command: subprocess.run(command, check=True))
    out.mkdir(parents=True, exist_ok=True)
    view = prepare(out)
    objects = []
    files = family_sources(view, family) if family else shared_sources(view)
    for index, source in enumerate(files):
        obj = out / f'unit-{index}.o'
        diagnostics = ['-Wno-everything'] if source.parent == view else []
        run(['clang', *cflags, *diagnostics, *includes(view), '-c', str(source), '-o', str(obj)])
        objects.append(obj)
    if family == 's3v':
        dma = runpy.run_path(str(HERE / 'build.py'))
        dma_out = out / 'dma'
        dma_out.mkdir(exist_ok=True)
        objects.append(dma['build'](dma_out, cflags, target=True, include_core=False)[0])
    # Refuse strong external duplicates before linking: in particular a .c
    # include must never acquire a separately compiled or shared-core copy.
    names = set()
    for obj in objects:
        exported = {f[-1] for line in subprocess.check_output(
            ['nm', '-g', '--defined-only', str(obj)], text=True).splitlines()
                    if len(f := line.split()) == 3 and f[1].upper() not in ('W', 'V')}
        if names & exported:
            raise ValueError(('historical module duplicate definitions', sorted(names & exported)))
        names |= exported
    output = out / ('historical-' + (family or 'shared') + '.o')
    run(['ld.lld', '-m', 'elf_i386', '-r', '-o', str(output), *map(str, objects)])
    return output
