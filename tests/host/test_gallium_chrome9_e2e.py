#!/usr/bin/env python3
"""fx-chromeh6 part 4 host tier: the Chrome9 Gallium client end to end.

The CiukiOS Gallium module (sdk/gallium/build.py, sanitizer tier: Mesa 21.3.9
st/mesa with the VIA Chrome9 Gallium driver of third_party/via-chrome9-f27a5925
back-ported onto it, family CG_FAMILY_CHROME9, the module's libdrm
personality) is linked with the host build of the Chrome9 kernel module on
the shared linuxdrm layer, the CiukiOS display owner that binds it, the
adapter and DRM framework it registers with, and the VX900 model
(tests/host/test_chrome9_owner.py host_build), by
tests/host/gallium_chrome9_e2e_test.c (the owner test's fixture included),
whose cm_display.ioctl channel is the kernel transport for one client:
DRM requests to linuxdrm_ioctl, CG_DRM_IOCTL_MAP to the module's mmap and
fault handler (linuxdrm_map, linuxdrm_map_pages) with real page aliasing of
the guest memfd, CG_DRM_IOCTL_PRESENT to the owner's present_bo with the
lease from its layout. The model verifies every 3D command stream but
rasterizes nothing; the pixels come from the reference evaluator
(tests/host/chrome9_fragment_ref.h, fx-chromeh6 part 6, review r1 finding 2),
which executes each accepted DRAW_FRAGMENT_PROGRAM from its decoded record,
vertices, program, constants and texture state when the model reaches the
job, writing the destination through the GART as the GPU does; every
presented pixel is compared with the value GL defines and with the client's
colour object. Scenarios: a clear and a triangle (the clear's fragment
program constant checked), a 1:1 nearest textured quad drawn with glamor's
copy program (its decoded TEX/MOV program and texture state checked, the
presented pixels the texels), the same with a kernel without PRESENT (the
driver's transfer readback into the client plane), the quad with
fixed-function REPLACE (a projected TEX), the window present of the held
object, control flow (a varying-selected texture sample under an `if` and a
uniform-bounded loop: the decoded program's flattened branch, unrolled loop
and varyings checked, and one-step mutants of it refused by the same check), (part 5) a uniform vec4 read as .zw, the program's
constant read checked by value, and (part 6, review r1 finding 4) a wide
point, a point sprite, a width-1 line, a user clip plane changed between
draws, sin/cos of constants and depth proxy queries, the streams and answers
of core patches 0002-0007; (part 7, review r2 findings 1 and 5) sin of a
constant the GLSL path hands 0005's rule ("sincos-glsl") and a texture
coordinate built from two varyings, regrouped by the driver's varying packer
("pack").
--controls (part 6, review r1 findings 3 and 4): each check fails with its
core patch hunk reverted or its pass skipped (CONTROLS below).
ASan/UBSan/LSan on every part, the Gallium module included. Host evidence
only (no VX900)."""
from pathlib import Path
import importlib.util
import json
import os
import re
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
SCENARIOS = ('clear', 'texture', 'texture-readback', 'texture-ff', 'window', 'flow', 'uniform-zw',
             'point', 'sprite', 'line', 'clip', 'sincos', 'proxy', 'sincos-glsl', 'pack')
GOUT = ROOT / 'build/host/gallium-core-sanitize'
OUT = ROOT / 'build/host/chrome9-gallium-e2e'
CORE = ROOT / 'build/external/mesa-21.3.9-ciuki'

# --controls (fx-chromeh6 part 6, review r1 findings 3 and 4, lead decision
# 3): every check a scenario makes of a core patch hunk or a ported pass
# fails with that hunk reverted or that pass skipped. A control is a copy of
# the sanitizer tier's module in build/host/chrome9-gallium-e2e/control/<slug>
# (build.link_module on the same archives) with one member compiled again
# from a reverted source by its recorded command ('revert', 'chrome9'), the
# 0005 generator run on its reverted script ('generate'), or a pass bound by
# -Wl,--wrap to a hook that does nothing ('wrap': a test-only hook of this
# harness, no build variant of the image); 'env' sets the driver's runtime
# switch instead. The e2e binary is relinked against the copy (its recorded
# link command, test_chrome9_owner.host_build). A control holds when its
# scenario stops at a CHECK with no sanitizer report, unless EXPECT names
# another outcome: 'pass' ('none' relinks without a change; the inert
# controls record a hunk or pass that leaves its scenario's result unchanged
# in this core; the control run fails as soon as it changes that result, and
# the scenario then needs a real control (part 7, review r2 finding 4)) or
# the sanitizer report the reverted hunk produces (and a frame of its
# stacks). Each run is bounded (300 s, its output to control/<slug>/run.log,
# at most 64 KiB kept).
WIDE = 'src/gallium/auxiliary/draw/draw_pipe_wide_point.c'
SNAP = """   if (wide->gl && !sprite) {
      const float w = MAX2(1.0f, floorf(2.0f * half_size + 0.5f));
      const float snap = ((int)w & 1) ? 0.5f : 0.0f;

      half_size = 0.5f * w;
      for (unsigned i = 0; i < 2; i++) {
         const float c = floorf(pos0[i] + 0.5f - snap) + snap;

         pos0[i] = pos1[i] = pos2[i] = pos3[i] = c;
      }
   }
"""
CONTROLS = (
    ('none', 'flow', 'none', None),
    ('0002-point-snap', 'point', 'revert', ('libgallium', WIDE, SNAP, '')),
    ('0002-bias', 'point', 'revert', ('libgallium', WIDE, '   if (rast->half_pixel_center && !wide->gl) {',
                                      '   if (rast->half_pixel_center) {')),
    ('0002-sprite-bias', 'sprite', 'revert', ('libgallium', WIDE, '   if (rast->half_pixel_center && !wide->gl) {',
                                              '   if (rast->half_pixel_center) {')),
    ('0003-line', 'line', 'revert', ('libgallium', 'src/gallium/auxiliary/draw/draw_pipe_validate.c',
                                     '   wide_lines = (rast->line_width != 1.0f ||\n'
                                     '                 !draw->pipeline.wide_line_threshold) &&\n',
                                     '   wide_lines = rast->line_width != 1.0f &&\n')),
    # 0005 on the GLSL path (part 7, review r2 finding 1): the ARB "sincos"
    # program folds before NIR, "sincos-glsl" hands lower_sincos a constant.
    ('0005-sincos', 'sincos-glsl', 'generate', ("   (('fsin', 'a(is_not_const)'), lowered_sincos(0.5), 'options->lower_sincos'),\n"
                                          "   (('fcos', 'a(is_not_const)'), lowered_sincos(0.75), 'options->lower_sincos'),\n",
                                          "   (('fsin', a), lowered_sincos(0.5), 'options->lower_sincos'),\n"
                                          "   (('fcos', a), lowered_sincos(0.75), 'options->lower_sincos'),\n")),
    ('0006-clip', 'clip', 'revert', ('libmesa_gallium', 'src/mesa/state_tracker/st_context.c',
                                     '      f->NewClipPlaneEnable |= ST_NEW_VS_CONSTANTS | ST_NEW_GS_CONSTANTS;\n', '')),
    # The draw module's fragment scan, in the core since part 7 (review r2
    # finding 2, core patch 0009): skipped, as upstream's build without
    # draw LLVM (the vendored header's empty inline); and draw_fs.c with
    # 0004 reverted (nir_to_tgsi_info's TEXCOORD names, upstream draw_fs.c
    # before patches/mesa-draw-fs-texcoord.patch).
    ('scan-skipped', 'sprite', 'wrap', ['nir_tgsi_scan_shader']),
    ('scan-texcoord', 'sprite', 'revert', ('libgallium', 'src/gallium/auxiliary/draw/draw_fs.c',
                                           '         /* Name the inputs as nir_to_tgsi names the VS outputs, so the\n'
                                           '          * sprite stage matches sprite_coord_enable (GENERIC n for TEXn\n'
                                           '          * without tgsi_texcoord) and finds the coordinate slot. */\n'
                                           '         nir_tgsi_scan_shader(shader->ir.nir, &dfs->info,\n'
                                           '                              draw->pipe->screen->get_param(draw->pipe->screen,\n'
                                           '                                                            PIPE_CAP_TGSI_TEXCOORD));\n',
                                           '         nir_tgsi_scan_shader(shader->ir.nir, &dfs->info, true);\n')),
    # The flow program's decode (review r1 finding 3). Without the select or
    # the unroll the backend cannot compile the shader (straight-line only,
    # upstream chrome9_context.c 6563-6569 and 791), so the scenario stops at
    # "0 draws"; the scenario itself also checks that the shape check refuses
    # eight one-step mutants of the decoded program (e2e_flow_mutants).
    ('flow-select', 'flow', 'wrap', ['chrome9_nir_opt_peephole_select']),
    ('flow-peel', 'flow', 'wrap', ['chrome9_nir_opt_loop']),
    ('flow-unroll', 'flow', 'wrap', ['nir_opt_loop_unroll']),
    # The varying packer (part 7, review r2 finding 5; flow-pack retired:
    # the flow shader has no straddling operand): without it the "pack"
    # coordinate is built from two varyings, or the backend refuses it.
    ('pack-off', 'pack', 'env', {'CHROME9_PACK_VARYINGS': '0'}),
)
EXPECT = {
    'none': 'pass',
    # Without 0006 the first draw after glClipPlane enables a plane runs the
    # lowered VS on the constant storage lower_ucp reallocated while adding
    # the plane parameters (st_program.c:742, prog_parameter.c:227).
    '0006-clip': ('heap-use-after-free', 'in lower_ucp'),
    # The flow program is the same without the 26.2.2 initial-break peel
    # (21.3.9's unroll handles the loop); chrome9_nir26_test.c covers
    # nir_opt_loop.
    'flow-peel': 'pass',
}


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


def bounded(argv, log, env=None, cwd=None, timeout=600, stdout=None):
    """Run argv with its output in `log` (at most 64 KiB kept); (exit, tail)."""
    with open(log, 'wb') as f:
        try:
            r = subprocess.run(argv, stdout=stdout or f, stderr=f, env=env, cwd=cwd, timeout=timeout)
            code = r.returncode
        except subprocess.TimeoutExpired:
            code = 'timeout'
    data = Path(log).read_bytes()
    if len(data) > 65536:
        data = data[-65536:]
        Path(log).write_bytes(data)
    return code, data.decode(errors='replace')


def recompile(cmd_file, source, folder):
    """The unit of `cmd_file` (build.py's recorded command) compiled again
    from `source` into `folder`, with the original directory searched for
    its quoted includes; the object keeps its archive member name."""
    cmd = json.loads(Path(cmd_file).read_text())
    original = Path(cmd[cmd.index('-c') + 1])
    obj = folder / Path(cmd[cmd.index('-o') + 1]).name
    cmd[cmd.index('-c') + 1] = str(source)
    cmd[cmd.index('-o') + 1] = str(obj)
    cmd[cmd.index('-MF') + 1] = str(obj.with_suffix('.d'))
    cmd[1:1] = ['-iquote', str(original.parent)]
    code, tail = bounded(cmd, folder / 'compile.log')
    if code:
        raise SystemExit(f'control compile {source}: exit {code}\n{tail[-4000:]}')
    return obj


def reverted(text, old, new, label):
    if text.count(old) != 1:
        raise SystemExit(f'control {label}: the hunk text occurs {text.count(old)} times')
    return text.replace(old, new)


def control(gallium, slug, scenario, kind, arg, env):
    folder = OUT / 'control' / slug
    if folder.exists():
        shutil.rmtree(folder)
    folder.mkdir(parents=True)
    members, extra, run_env = {}, [], dict(env, ASAN_OPTIONS='detect_leaks=0')
    if kind == 'revert':
        lib, rel, old, new = arg
        source = folder / Path(rel).name
        source.write_text(reverted((CORE / rel).read_text(), old, new, slug))
        member = rel.replace('/', '_') + '.o'
        members[lib] = recompile(GOUT / 'obj' / lib / (member[:-2] + '.cmd'), source, folder)
    elif kind == 'chrome9':
        member, old, new = arg
        cmd_file = GOUT / 'obj/libchrome9' / (member[:-2] + '.cmd')
        original = Path(json.loads(cmd_file.read_text())[json.loads(cmd_file.read_text()).index('-c') + 1])
        source = folder / original.name
        source.write_text(reverted(original.read_text(), old, new, slug))
        members['libchrome9'] = recompile(cmd_file, source, folder)
    elif kind == 'generate':
        old, new = arg
        script = folder / 'nir_opt_algebraic.py'
        script.write_text(reverted((CORE / 'src/compiler/nir/nir_opt_algebraic.py').read_text(), old, new, slug))
        genv = gallium._generator_env()
        genv['PYTHONPATH'] = os.pathsep.join((str(gallium.MESA / 'src/compiler/nir'), genv['PYTHONPATH']))
        source = folder / 'nir_opt_algebraic.c'
        with open(source, 'wb') as f:
            code, tail = bounded([sys.executable, str(script)], folder / 'generate.log', env=genv,
                                 cwd=GOUT / 'gen', stdout=f)
        if code:
            raise SystemExit(f'control {slug}: generator exit {code}\n{tail[-4000:]}')
        members['libnir'] = recompile(GOUT / 'obj/libnir/src_compiler_nir_nir_opt_algebraic.c.cmd', source, folder)
    elif kind == 'wrap':
        hook = folder / 'hooks.c'
        hook.write_text(''.join(f'_Bool __wrap_{s}(void);\n_Bool __wrap_{s}(void) {{ return 0; }}\n' for s in arg))
        code, tail = bounded(['clang', '-O1', '-fPIC', '-c', str(hook), '-o', str(folder / 'hooks.o')],
                             folder / 'compile.log')
        if code:
            raise SystemExit(f'control {slug}: hook compile exit {code}\n{tail[-4000:]}')
        extra = [*(f'-Wl,--wrap={s}' for s in arg), folder / 'hooks.o']
    elif kind == 'env':
        run_env.update(arg)
    libraries = []
    for archive in gallium.archives(GOUT):
        lib = archive.stem
        if lib in members:
            copy = folder / archive.name
            shutil.copyfile(archive, copy)
            code, tail = bounded(['ar', 'r', str(copy), str(members[lib])], folder / 'ar.log')
            if code:
                raise SystemExit(f'control {slug}: ar exit {code}\n{tail[-4000:]}')
            archive = copy
        libraries.append(archive)
    if len(set(members) - {a.stem for a in gallium.archives(GOUT)}):
        raise SystemExit(f'control {slug}: no archive for {sorted(members)}')
    module = gallium.link_module(folder, sanitize=True, libraries=libraries, extra=extra)
    link = json.loads((OUT / 'gallium_chrome9_e2e.link.json').read_text())
    canonical = str(GOUT / 'libciuki-gallium.so')
    if link.count(canonical) != 1 or link.count(f'-Wl,-rpath,{GOUT}') != 1:
        raise SystemExit(f'control {slug}: the recorded e2e link does not name the module once')
    link = [str(module) if a == canonical else f'-Wl,-rpath,{folder}' if a == f'-Wl,-rpath,{GOUT}' else a
            for a in link]
    binary = folder / 'gallium_chrome9_e2e'
    link[link.index('-o') + 1] = str(binary)
    code, tail = bounded(link, folder / 'link.log')
    if code:
        raise SystemExit(f'control {slug}: e2e link exit {code}\n{tail[-4000:]}')
    needed = subprocess.run(['readelf', '-dW', str(binary)], capture_output=True, text=True, check=True).stdout
    if str(module) not in needed or canonical in needed:
        raise SystemExit(f'control {slug}: the relinked binary does not load the control module')
    code, tail = bounded([str(binary), scenario], folder / 'run.log', env=run_env, timeout=300)
    sanitizer = 'ERROR: AddressSanitizer' in tail or 'runtime error:' in tail or 'LeakSanitizer' in tail
    expect = EXPECT.get(slug, 'check')
    # CHECK and CHECK_EQ (chrome9_port_test.c) report "<file>:<line>: ...".
    checks = [line for line in tail.splitlines()
              if re.match(r'\S+\.[ch]:\d+: ', line) and ('CHECK failed' in line or ', expected ' in line)]
    if expect == 'pass':
        if code != 0:
            raise SystemExit(f'control {slug}: {scenario} exit {code} where it must pass\n{tail[-4000:]}')
        what = 'the module relinked unchanged' if kind == 'none' else f'{kind} control, inert in this core:'
        print(f'PASS control {slug}: {what} {scenario} passes', flush=True)
    elif expect != 'check':
        report = next((line for line in tail.splitlines() if 'ERROR: AddressSanitizer' in line), '')
        if code in (0, 'timeout') or expect[0] not in report or expect[1] not in tail:
            raise SystemExit(f'control {slug}: {scenario} exit {code}, expected {expect}\n{tail[-4000:]}')
        print(f'PASS control {slug} ({kind}): {scenario} stops at {report.split("ERROR: ")[1][:80]}', flush=True)
    elif code in (0, 'timeout') or sanitizer or not checks:
        raise SystemExit(f'control {slug}: {scenario} exit {code}, sanitizer {sanitizer}, checks {checks[:2]}'
                         f'\n{tail[-4000:]}')
    else:
        # the scenario's own diagnosis before the CHECK (the evaluator's refusal or the flow shape)
        why = next((line.strip() for line in tail.splitlines()
                    if line.startswith(('evaluator: ', 'flow program: ', 'uniform-zw: ', 'sincos-glsl: ',
                                        'pack: '))), '')
        print(f'PASS control {slug} ({kind}): {scenario} fails at {checks[0].strip()[:200]}'
              + (f' ({why[:160]})' if why else ''), flush=True)
    shutil.rmtree(folder)


def main():
    gallium = load('gallium_build', ROOT / 'sdk/gallium/build.py')
    owner = load('test_chrome9_owner', ROOT / 'tests/host/test_chrome9_owner.py')
    gout = ROOT / 'build/host/gallium-core-sanitize'
    gallium.build(gout, sanitize=True, jobs=int(os.environ.get('GALLIUM_JOBS', '2')))
    out = ROOT / 'build/host/chrome9-gallium-e2e'
    binary = owner.host_build('address,undefined', out, False, harness=ROOT / 'tests/host/gallium_chrome9_e2e_test.c',
                              harness_flags=('-Wno-unused-function', '-I', ROOT / 'sdk/gallium',
                                             '-I', ROOT / 'sdk/mesa'),
                              libraries=(gout / 'libciuki-gallium.so', f'-Wl,-rpath,{gout}'),
                              name='gallium_chrome9_e2e')
    env = dict(os.environ, ASAN_OPTIONS='detect_leaks=1', UBSAN_OPTIONS='print_stacktrace=1:halt_on_error=1')
    for key in [k for k in env if k.startswith('CHROME9_')] + ['GALLIUM_DRIVER']:
        env.pop(key, None)
    only = [a for a in sys.argv[1:] if not a.startswith('-')]
    if '--controls' in sys.argv:
        for slug, scenario, kind, arg in CONTROLS:
            if not only or slug in only:
                control(gallium, slug, scenario, kind, arg, env)
        print(f'PASS gallium chrome9 end to end controls: {len(only) if only else len(CONTROLS)}', flush=True)
        return
    for scenario in SCENARIOS:
        if only and scenario not in only:
            continue
        r = subprocess.run([str(binary), scenario], capture_output=True, text=True, env=env, timeout=600)
        sys.stdout.write(r.stdout[-20000:])
        if r.returncode:
            sys.stdout.write(r.stderr[-20000:])
            raise SystemExit(f'scenario {scenario}: exit {r.returncode}')
    print(f'PASS gallium chrome9 end to end: {len(only) if only else len(SCENARIOS)} scenarios', flush=True)


if __name__ == '__main__':
    main()
