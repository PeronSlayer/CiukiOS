#!/usr/bin/env python3
"""fx-chromeh6 part 5 host tier (lead decision F3): the Mesa 26.2.2
nir_opt_shrink_vectors back-ported onto the CiukiOS Mesa 21.3.9 core as the
fourth libchrome9 NIR unit.

1. Sources: third_party/mesa-26.2.2-nir/src/compiler/nir/
   nir_opt_shrink_vectors.c is the archive member byte for byte (its SHA-256
   in the tree's UPSTREAM.json), and sdk/gallium/build.py compiles it into
   libchrome9 (CHROME9_NIR26), patched with --fuzz=0
   (sdk/gallium/chrome9/patches/nir26/nir_opt_shrink_vectors.c.patch).
2. Binding: in the Gallium module's libchrome9 archive the driver's two
   callers (chrome9_context.c chrome9_fs_prepare_semantic_nir,
   chrome9_fs_split.c) reference chrome9_nir_opt_shrink_vectors, which the
   ported unit defines, and no libchrome9 object references 21.3.9's
   nir_opt_shrink_vectors.
3. tests/host/chrome9_nir26_test.c: Mesa 26.2.2's own seven
   opt_shrink_vectors cases (src/compiler/nir/tests/
   opt_shrink_vectors_tests.cpp, translated to C) and the paths they do not
   reach, each beside 21.3.9's pass on the same shader. The test, the
   patched pass, sdk/gallium/chrome9/chrome9_nir26.c and 21.3.9's
   nir_validate.c are compiled with libchrome9's (and libnir's) flags
   without NDEBUG, so every shader is validated and the pass's assertions
   run; linked with the module's core archives; ASan, UBSan and LSan.

fx-chromeh6 part 6 (review r1 findings 1, 4, 7-11, 15; lead decision 3):
the binary now carries all four ported units, the 21.3.9 nir_opt_if copy
the driver's nir_opt_if(nir, 0) binds to (CHROME9_NIR21), and the cases of
part three of chrome9_nir26_test.c. The binding check covers every renamed
entry point. fx-chromeh6 part 7 (review r2 finding 2): the draw scan
wrapper and its nir_to_tgsi_info.c copy are gone (the shared core scans
every driver's NIR fragment shader, sdk/gallium/patches/0009); the binding
check requires that no libchrome9 object defines or references their names
or the core scan nir_tgsi_scan_shader (one scan, the core's). With --controls the suite also builds one binary per
control, each with one hunk of a patch (or of a part 6 change) reverted,
and requires the case named for it to fail (or, for a rename hunk, the
unit to stop compiling); each control's output goes to a file under
build/host/chrome9-nir26/controls/, of which only the last lines are kept,
and each run is bounded by a timeout; a passed control keeps only its logs.
"""
from pathlib import Path
import hashlib
import importlib.util
import json
import os
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
UNIT = 'src/compiler/nir/nir_opt_shrink_vectors.c'
UNITS = ('src/compiler/nir/nir_opt_loop.c', 'src/compiler/nir/nir_opt_peephole_select.c',
         'src/compiler/nir/nir_lower_tex_shadow.c', UNIT)
NIR21 = 'src/compiler/nir/nir_opt_if.c'
OUTPUT_KEEP = 4000
CONTROL_TIMEOUT = 300


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


def debug(cmd):
    """The same compile without NDEBUG."""
    assert '-DNDEBUG' in cmd, 'expected the module build to define NDEBUG'
    return [a for a in cmd if a != '-DNDEBUG']


def retarget(cmd, source, obj):
    """cmd with its source, object and dependency file replaced."""
    out = list(cmd)
    out[out.index('-c') + 1] = str(source)
    out[out.index('-o') + 1] = str(obj)
    out[out.index('-MF') + 1] = str(obj.with_suffix('.d'))
    return out


def check_sources():
    record = json.loads((ROOT / 'third_party/mesa-26.2.2-nir/UPSTREAM.json').read_text())
    gallium = load('gallium_build', ROOT / 'sdk/gallium/build.py')
    if tuple(gallium.CHROME9_NIR26) != UNITS or tuple(gallium.CHROME9_NIR21) != (NIR21,):
        raise SystemExit(f'libchrome9 NIR units {gallium.CHROME9_NIR26} + {gallium.CHROME9_NIR21}')
    for unit in UNITS:
        pristine = ROOT / 'third_party/mesa-26.2.2-nir' / unit
        digest = hashlib.sha256(pristine.read_bytes()).hexdigest()
        if record['files'].get(unit) != digest:
            raise SystemExit(f'{unit}: SHA-256 {digest} is not the UPSTREAM.json record {record["files"].get(unit)}')
        print(f'PASS sources: {unit} is the Mesa 26.2.2 archive member (SHA-256 {digest[:16]}...)', flush=True)
    core = json.loads((ROOT / 'third_party/mesa-21.3.9/UPSTREAM.json').read_text())
    for unit in (NIR21,):
        digest = hashlib.sha256((ROOT / 'third_party/mesa-21.3.9' / unit).read_bytes()).hexdigest()
        recorded = core['files'].get(unit)
        if recorded != digest:
            raise SystemExit(f'{unit}: SHA-256 {digest} is not the 21.3.9 UPSTREAM.json record {recorded}')
        print(f'PASS sources: libchrome9 compiles the 21.3.9 {unit} again (SHA-256 {digest[:16]}..., the '
              f'UPSTREAM.json record) with sdk/gallium/chrome9/patches/nir21/{Path(unit).name}.patch', flush=True)
    return gallium


# Every renamed entry point: the member that defines it and the driver
# members that call it; the 21.3.9 (or Mesa-namespace) name beside it must
# not appear in libchrome9 at all, except nir_shader_clone, which only the
# clone wrapper calls.
BINDINGS = {
    'chrome9_nir_opt_shrink_vectors': ('nir26_nir_opt_shrink_vectors.c.o',
                                       ['chrome9_chrome9_context.c.o', 'chrome9_chrome9_fs_split.c.o']),
    'chrome9_nir_opt_loop': ('nir26_nir_opt_loop.c.o', None),
    'chrome9_nir_opt_peephole_select': ('nir26_nir_opt_peephole_select.c.o', None),
    'chrome9_nir_lower_tex_shadow': ('nir26_nir_lower_tex_shadow.c.o', None),
    'chrome9_nir_opt_if': ('nir21_nir_opt_if.c.o', ['chrome9_chrome9_tcl.c.o']),
    'chrome9_nir_shader_clone': ('compat_chrome9_nir26.c.o', None),
    'chrome9_nir_block_contains_work': ('compat_chrome9_nir26.c.o', ['nir26_nir_opt_loop.c.o']),
    'chrome9_nir_cf_node_cf_tree_prev': ('compat_chrome9_nir26.c.o', ['nir26_nir_opt_loop.c.o']),
    'chrome9_nir_remove_single_src_phis_block': ('compat_chrome9_nir26.c.o', ['nir26_nir_opt_loop.c.o']),
    'chrome9_nir_add_io_offset': ('compat_chrome9_nir26.c.o', ['nir26_nir_opt_shrink_vectors.c.o']),
}
UNPREFIXED = ('nir_opt_shrink_vectors', 'nir_opt_loop', 'nir_opt_peephole_select', 'nir_lower_tex_shadow',
              'nir_opt_if', 'nir_block_contains_work', 'nir_cf_node_cf_tree_prev',
              'nir_remove_single_src_phis_block', 'nir_add_io_offset', 'nir_tgsi_scan_shader')
# Part 7 (review r2 finding 2): the removed draw scan wrapper and scanner.
REMOVED = ('chrome9_nir_tgsi_scan_shader', 'chrome9_draw_create_fragment_shader')
# Core entry points only a wrapper may call: {name: [(member, nm kind)]}.
WRAPPED = {'nir_shader_clone': [('compat_chrome9_nir26.c.o', 'U')]}
# Core entry points the driver calls directly: {name: [(member, nm kind)]}
# (part 7: draw_create_fragment_shader, whose core definition scans a NIR
# fragment shader, upstream chrome9_context.c chrome9_create_fs_state).
DIRECT = {'draw_create_fragment_shader': [('chrome9_chrome9_context.c.o', 'U')]}


def check_binding(gout):
    lib = gout / 'lib/libchrome9.a'
    nm = subprocess.run(['nm', '-A', str(lib)], check=True, capture_output=True, text=True).stdout
    refs = {}
    for line in nm.splitlines():
        parts = line.split()
        if len(parts) >= 3:
            member = parts[0].rsplit(':', 1)[0].rsplit(':', 1)[-1]
            refs.setdefault(parts[-1], []).append((member, parts[-2]))
    problems = []
    for name, (definer, callers) in BINDINGS.items():
        defs = [m for m, kind in refs.get(name, []) if kind == 'T']
        users = sorted(m for m, kind in refs.get(name, []) if kind == 'U')
        if defs != [definer] or not users or (callers is not None and users != callers):
            problems.append(f'{name}: defined in {defs}, called from {users}')
    for name in UNPREFIXED + REMOVED:
        if refs.get(name):
            problems.append(f'{name}: {refs[name]}')
    for name, want in {**WRAPPED, **DIRECT}.items():
        if refs.get(name, []) != want:
            problems.append(f'{name}: {refs.get(name, [])}')
    if problems:
        raise SystemExit('binding: ' + '; '.join(problems))
    print(f'PASS binding: {len(BINDINGS)} chrome9_ entry points defined once and called by the driver or the '
          'ported passes; no libchrome9 object references a 21.3.9 pass of the same name or defines a '
          'Mesa-namespace name; only the wrapper calls the core nir_shader_clone; the driver calls the core '
          'draw_create_fragment_shader directly, and no libchrome9 object defines or references a second '
          'fragment scan (nir_tgsi_scan_shader, the removed part 6 wrapper and scanner)', flush=True)


# --controls: one hunk reverted at a time. (slug, unit, text in the patched
# unit, its replacement, case that must fail, 'run' or 'build'.)
GUARD = """         /* CiukiOS (21.3.9 core): an earlier peel in this run leaves
          * nir_register sources (a lowered LCSSA phi reads its register
          * through a mov) until nir_lower_regs_to_ssa_impl at the end of
          * the pass; 21.3.9's nir_ssa_scalar_chase_alu_src requires an SSA
          * source (nir.h:2790).  In 26.2.2 the same value is a load_reg
          * intrinsic, which this function answers false. */
         if (!nir_def_as_alu(scalar.def)->src[i].src.is_ssa)
            return false;
"""
FDDX = """            switch (nir_instr_as_alu(instr)->op) {
            case nir_op_fddx:
            case nir_op_fddy:
            case nir_op_fddx_fine:
            case nir_op_fddy_fine:
            case nir_op_fddx_coarse:
            case nir_op_fddy_coarse:
               return false;
            default:
               break;
            }
"""
CONTROLS = (
    ('f1-register-guard', 'nir_opt_loop.c', GUARD, '', 'loop-register_chase', 'run'),
    ('f4-exit-phi-order', 'nir_opt_loop.c',
     '   nir_lower_phis_to_regs_block(exit_block, false);\n   nir_lower_ssa_defs_to_regs_block(header_block);\n',
     '   nir_lower_ssa_defs_to_regs_block(header_block);\n   nir_lower_phis_to_regs_block(exit_block, false);\n',
     'loop-peel_exit_phi', 'run'),
    ('f4-do-while-mark', 'nir_opt_loop.c', '   chrome9_nir_loop_set_do_while(loop);\n', '', 'loop-peel_exit_phi',
     'run'),
    ('f4-do-while-read', 'nir_opt_loop.c', '   if (chrome9_nir_loop_do_while(loop))\n', '   if (loop->do_while)\n',
     'clone-do_while', 'build'),
    ('f9-flatten-derivatives', 'nir_opt_peephole_select.c', FDDX, '', 'select-discard_fddx', 'run'),
    ('f4-select-expensive', 'nir_opt_peephole_select.c', 'if (!alu_ok || !options->expensive_alu_ok)',
     'if (!alu_ok)', 'select-expensive_alu_tex', 'run'),
    ('f4-select-rename', 'nir_opt_peephole_select.c', 'nir_foreach_use_including_if(use, &alu->dest.dest.ssa) {',
     'nir_foreach_use_including_if(use, &alu->def) {', 'select-expensive_alu_tex', 'build'),
    ('f4-shadow-rename', 'nir_lower_tex_shadow.c', 'nir_def *tex_r = nir_channel(b, &tex->dest.ssa, 0);',
     'nir_def *tex_r = nir_channel(b, &tex->def, 0);', 'shadow-compare', 'build'),
    ('f4-shadow-compare-operands', 'nir_lower_tex_shadow.c', '                       cmp, tex_r);',
     '                       tex_r, cmp);', 'shadow-compare', 'run'),
    ('f11-loop-terminator', 'nir_opt_if.c',
     "         /* CiukiOS: 26.2.2's list has no loop terminator rewrite. */\n",
     '         progress |= opt_if_loop_terminator(nif);\n', 'if-scope', 'run'),
    ('f11-last-continue', 'nir_opt_if.c',
     "         /* CiukiOS: 26.2.2's list has no last-continue rewrite. */\n",
     '         progress |= opt_if_loop_last_continue(loop, aggressive_last_continue);\n', 'if-scope', 'run'),
    ('f10-clone-marks', 'chrome9_nir26.c',
     '         chrome9_copy_do_while_cf_list(&function->impl->body, &copy->impl->body);\n', '', 'clone-do_while',
     'run'),
    ('f7-phi-block', 'mesa26.h',
     '   if (nir_src_use_instr(src)->type == nir_instr_type_phi)\n'
     '      return exec_node_data(nir_phi_src, src, src)->pred;\n', '', 'deref-phi_src', 'run'),
    ('f8-register-source', 'mesa26.h',
     '   return src->src.is_ssa && src->src.ssa->num_components == num_components &&\n',
     '   return src->src.ssa->num_components == num_components &&\n', 'restated-helpers', 'run'),
    ('f15-single-loop', 'mesa26.h',
     '   for (nir_function_impl *impl =                                                         \\\n'
     '           chrome9_function_impl_with_impl(exec_list_get_head_const(&(shader)->functions)); \\\n'
     '        impl != NULL;                                                                     \\\n'
     '        impl = chrome9_function_impl_with_impl(impl->function->node.next))\n',
     '   for (nir_function *chrome9_fn_##impl =                                                 \\\n'
     '           chrome9_function_with_impl(exec_list_get_head_const(&(shader)->functions));    \\\n'
     '        chrome9_fn_##impl != NULL;                                                        \\\n'
     '        chrome9_fn_##impl = chrome9_function_with_impl(chrome9_fn_##impl->node.next))     \\\n'
     '      for (nir_function_impl *impl = chrome9_fn_##impl->impl; impl != NULL; impl = NULL)\n',
     'restated-helpers', 'run'),
)
# A mesa26.h control recompiles the unit that uses the reverted text: chrome9_nir26.c, or the test itself
# for the helpers it calls directly (restated-helpers).
MESA26_TARGET = {'restated-helpers': 'chrome9_nir26_test.c'}


def tail(path):
    data = path.read_bytes()[-OUTPUT_KEEP:].decode(errors='replace')
    return data


def run_bounded(argv, log, env=None, timeout=CONTROL_TIMEOUT):
    """Run argv with its output in `log` (a file, never kept in memory) and a
    time bound; returns the exit status (124 on timeout)."""
    with open(log, 'wb') as f:
        try:
            return subprocess.run(argv, stdout=f, stderr=subprocess.STDOUT, env=env, timeout=timeout).returncode
        except subprocess.TimeoutExpired:
            return 124


def run_controls(jobs, link, env, out, gallium):
    """Each control: the unit (or mesa26.h, for the compat unit) with one
    text replaced, compiled into its own object, linked into its own binary
    and run on its case. A control passes when the case fails (or, for a
    'build' control, when the unit no longer compiles)."""
    by_name = {Path(src).name: (cmd, src, obj) for cmd, src, obj in jobs}
    failures = 0
    for slug, unit, old, new, case, kind in CONTROLS:
        folder = out / 'controls' / slug
        folder.mkdir(parents=True, exist_ok=True)
        if unit == 'mesa26.h':
            target = MESA26_TARGET.get(case, 'chrome9_nir26.c')
            text = (gallium.CHROME9_SDK / 'mesa26.h').read_text()
        else:
            target = unit
            text = Path(by_name[unit][1]).read_text()
        if text.count(old) != 1:
            raise SystemExit(f'control {slug}: the text to revert occurs {text.count(old)} times in {unit}')
        mutated = folder / unit
        mutated.write_text(text.replace(old, new))
        cmd, src, obj = by_name[target]
        source = Path(src) if unit == 'mesa26.h' else mutated
        argv = retarget(cmd, source, folder / (Path(target).stem + '.o'))
        if unit == 'mesa26.h':
            argv = [str(mutated) if a == str(gallium.CHROME9_SDK / 'mesa26.h') else a for a in argv]
        build_log = folder / 'build.log'
        status = run_bounded(argv, build_log)
        if kind == 'build':
            ok = status != 0
            detail = next((l for l in tail(build_log).splitlines() if 'error:' in l), f'exit {status}')
        elif status:
            raise SystemExit(f'control {slug}: the mutated unit does not compile:\n{tail(build_log)}')
        else:
            objects = [str(folder / (Path(target).stem + '.o')) if Path(o).name == Path(by_name[target][2]).name
                       else o for o in link['objects']]
            binary = folder / 'chrome9_nir26_test'
            status = run_bounded(['clang++', '-o', str(binary), *objects, *link['tail']], folder / 'link.log')
            if status:
                raise SystemExit(f'control {slug}: link failed:\n{tail(folder / "link.log")}')
            run_log = folder / 'run.log'
            status = run_bounded([str(binary), case], run_log, env=env)
            ok = status != 0 and f'PASS chrome9 nir26' not in tail(run_log)
            lines = tail(run_log).splitlines()
            detail = next((l for l in lines if l.startswith('FAIL') or 'Assertion' in l or 'ERROR: ' in l
                           or 'runtime error' in l or 'error:' in l), f'exit {status}')
            detail = f'exit {status}: {detail.strip()[:200]}'
        print(f'{"PASS" if ok else "FAIL"} control {slug} ({unit}, {kind}): case {case} '
              f'{"fails as required" if ok else "still passes"} -- {detail}', flush=True)
        failures += not ok
        if ok:   # a passed control keeps only its logs (no objects or binary under build/host)
            for item in folder.iterdir():
                if item.suffix != '.log':
                    item.unlink()
    if failures:
        raise SystemExit(f'{failures} control(s) did not make their case fail')


def main():
    gallium = check_sources()
    gout = ROOT / 'build/host/gallium-core-sanitize'
    gallium.build(gout, sanitize=True, jobs=int(os.environ.get('GALLIUM_JOBS', '2')))
    check_binding(gout)

    out = ROOT / 'build/host/chrome9-nir26'
    out.mkdir(parents=True, exist_ok=True)
    m = gallium.manifest()
    chrome9 = {Path(src).name: (cmd, src) for _, _, cmd, src in gallium.chrome9_commands(gout, sanitize=True, m=m)}
    validate = [(cmd, src) for lib, _, cmd, src in gallium.unit_commands(gout, sanitize=True, m=m)
                if lib == 'libnir' and Path(src).name == 'nir_validate.c']
    assert len(validate) == 1
    _, patched = gallium.chrome9_tree()
    nir21 = gallium.chrome9_nir21_tree()
    units = [Path(u).name for u in UNITS]
    jobs = [(debug(chrome9[u][0]), patched / u, out / (Path(u).stem + '.o')) for u in units]
    jobs.append((debug(chrome9[Path(NIR21).name][0]), nir21[NIR21], out / 'nir21_nir_opt_if.o'))
    assert chrome9[Path(NIR21).name][1] == nir21[NIR21]
    jobs += [
        (debug(chrome9['chrome9_nir26.c'][0]), gallium.CHROME9_SDK / 'chrome9_nir26.c', out / 'chrome9_nir26.o'),
        (debug(validate[0][0]), validate[0][1], out / 'nir_validate.o'),
        (debug(chrome9[Path(UNIT).name][0]) + ['-Wextra', '-Wno-unused-parameter', '-Wno-sign-compare',
                                                '-Wno-missing-field-initializers', '-Werror'],
         ROOT / 'tests/host/chrome9_nir26_test.c', out / 'chrome9_nir26_test.o'),
    ]
    for cmd, source, obj in jobs:
        subprocess.run(retarget(cmd, source, obj), check=True)
    binary = out / 'chrome9_nir26_test'
    libdir = gout / 'lib'
    link = {'objects': [str(o) for _, _, o in jobs],
            'tail': ['-Wl,--start-group', *[str(libdir / (lib + '.a')) for lib in gallium.LINK_ORDER],
                     '-Wl,--end-group', '-lm', '-pthread', '-ldl', '-fsanitize=address,undefined']}
    subprocess.run(['clang++', '-o', str(binary), *link['objects'], *link['tail']], check=True)
    env = dict(os.environ, ASAN_OPTIONS='detect_leaks=1', UBSAN_OPTIONS='print_stacktrace=1:halt_on_error=1',
               NIR_VALIDATE='1')
    only = [a for a in sys.argv[1:] if not a.startswith('-')]
    log = out / 'run.log'
    status = run_bounded([str(binary), *only], log, env=env, timeout=600)
    sys.stdout.write(tail(log) if status else log.read_text(errors='replace')[-20000:])
    if status:
        raise SystemExit(f'chrome9_nir26_test: exit {status}')
    if '--controls' in sys.argv[1:]:
        run_controls([(cmd, str(src), str(obj)) for cmd, src, obj in jobs], link, env, out, gallium)


if __name__ == '__main__':
    main()
