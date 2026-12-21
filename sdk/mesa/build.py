#!/usr/bin/env python3
"""Offline, sequential build of the complete Mesa 7.11.2 Savage DRI driver.

No configure probes, host headers/libraries or target executables are run by
--sdk. The upstream make source lists select translation units, not globs.
"""
from pathlib import Path
import argparse
import json
import os
import re
import subprocess
import shlex
import runpy
import fcntl

ROOT = Path(__file__).resolve().parents[2]
MESA = ROOT / 'third_party/mesa-7.11.2'
HERE = Path(__file__).resolve().parent
FAMILIES = [runpy.run_path(str(HERE / 'drivers' / name / 'recipe.py')) for name in ('r128', 'radeon', 'tdfx', 'mach64', 'nouveau', 'i915')]


def variables(path):
    text = path.read_text().replace('\\\n', ' ')
    values = dict(re.findall(r'^([\w-]+)\s*=\s*(.*)$', text, re.M))
    def expand(key):
        return re.sub(r'\$\(([^)]+)\)', lambda m: expand(m[1]), values[key])
    return lambda key: expand(key).split()


# Listed changes to the shared classic core (third_party/mesa-7.11.2/
# CORE-PATCHES.md): unified diffs against the vendored tree, applied exactly
# (--fuzz=0) to a copy in build/external/mesa-7.11.2-core-ciuki, which every
# classic driver, profile and tier compiles in place of the vendored file;
# the vendored files stay byte-identical to the release archive (as the i915
# recipe's PATCHES, drivers/i915/recipe.py).
# fx-i915 round 7 (lead directive): the backport of upstream Mesa commit
# c4629ad3f944 (Chris Forbes, 2013-04-01, "mesa: don't memcmp() off the end
# of a cache key."): _mesa_search_program_cache compared a cached key with
# memcmp(.., keysize) of the caller's size, reading past a shorter cached
# key (tests/host/test_mesa_prog_cache.py).
# fx-d3dbeta: tnl_dd/t_dd_vbtmp.h, the fake projective-texture clip
# interpolation of the drivers without projective vertices (mga, i810): a
# CiukiOS change, not a backport (CORE-PATCHES.md). A listed header is
# found through includes(), whose patched roots precede MESA/src/mesa.
# fx-d3dbeta round 2: main/texstate.c, matrix.c and get.c (0005-0007, one
# change): no texture matrix stack, and INVALID_OPERATION from the matrix
# commands and CURRENT_MATRIX queries, at a unit >= MaxTextureCoordUnits
# (OpenGL 2.1 sections 2.11.2 and 6.1.2); a CiukiOS change (CORE-PATCHES.md).
# fx-d3dbeta round 2: glsl/opt_copy_propagation.cpp,
# opt_copy_propagation_elements.cpp and opt_constant_propagation.cpp
# (0008-0010): the visitors' killed_all is initialised in the constructor,
# as upstream Mesa does (21.3.9 opt_copy_propagation_elements.cpp,
# opt_constant_propagation.cpp); sources() substitutes listed src/glsl units
# as it does src/mesa ones.
CORE_PATCHES = {'src/mesa/program/prog_cache.c': ('0001-mesa-dont-memcmp-off-the-end-of-a-cache-key.patch',),
                'src/mesa/swrast_setup/ss_context.c': ('0002-swsetup-defined-member-offset.patch',),
                'src/mesa/swrast/s_span.c': ('0003-swrast-clip-defined-interpolants.patch',),
                'src/mesa/tnl_dd/t_dd_vbtmp.h': ('0004-tnl_dd-fake-projective-texture-clip-interpolation.patch',),
                'src/mesa/main/texstate.c': ('0005-mesa-texture-matrix-stack-texstate.patch',),
                'src/mesa/main/matrix.c': ('0006-mesa-texture-matrix-stack-matrix.patch',),
                'src/mesa/main/get.c': ('0007-mesa-texture-matrix-stack-get.patch', '0013-mesa-bgra-array-size.patch'),
                'src/mesa/main/api_arrayelt.c': ('0012-mesa-bgra-array-element.patch',),
                'src/mesa/drivers/dri/savage/savagetex.c': ('0018-savage-active-mips.patch','0021-savage-dirty-texture-upload.patch'),
                'src/mesa/drivers/dri/common/texmem.c': ('0019-dri-texture-eviction.patch',),
                'src/mesa/drivers/dri/common/texmem.h': ('0019-dri-texture-eviction-header.patch',),
                'src/mesa/main/texstore.c': ('0015-mesa-compressed-mip-rows.patch',),
                'src/mesa/main/varray.c': ('0014-mesa-bgra-attribute.patch',),
                'src/mesa/tnl/t_vb_light.c': ('0011-tnl-validate-changing-shininess.patch',),
                'src/mesa/tnl/t_draw.c': ('0016-tnl-draw-scratch.patch',),
                'src/mesa/tnl/t_context.c': ('0017-tnl-destroy-scratch.patch',),
                'src/mesa/vbo/vbo_split_copy.c': ('0020-vbo-split-copy-keep-bgra.patch',),
                'src/glsl/opt_copy_propagation.cpp': ('0008-glsl-copy-propagation-killed-all-initialized.patch',),
                'src/glsl/opt_copy_propagation_elements.cpp':
                    ('0009-glsl-copy-propagation-elements-killed-all-initialized.patch',),
                'src/glsl/opt_constant_propagation.cpp': ('0010-glsl-constant-propagation-killed-all-initialized.patch',)}
# A worktree may share a read-only build/external cache. Host checks can
# generate new content-addressed views in their own writable cache instead.
# Keep the logical worktree path: _build names objects relative to ROOT,
# even when the shared cache is a symlink into another checkout.
CORE_PATCHED = Path(os.environ.get('CIUKI_MESA_PATCHED_ROOT') or ROOT / 'build/external/mesa-7.11.2-core-ciuki').absolute()
# normpath: a lexical check would accept $PWD/build/../../x; the symlink-preserving path stays.
assert Path(os.path.normpath(CORE_PATCHED)).is_relative_to(ROOT)


def core_patched(rel):
    """The patched copy of a vendored core unit (CORE_PATCHES), content-addressed:
    one directory per exact content of the vendored file and its patches, so a
    path never changes content and worktrees sharing build/external never see
    each other's copies (fx-d3dbeta review r1 finding 1)."""
    import hashlib
    import shutil
    src = MESA / rel
    patches = [HERE / 'patches' / n for n in CORE_PATCHES[rel]]
    key = hashlib.sha256(src.read_bytes() + b''.join(p.read_bytes() for p in patches)).hexdigest()
    out = CORE_PATCHED / key[:16] / rel
    if out.is_file():
        return out
    out.parent.mkdir(parents=True, exist_ok=True)
    # Builders of different archive folders may create the same copy.
    staging = out.with_name(f'{out.name}.{os.getpid()}.new')
    shutil.copyfile(src, staging)
    for patch in patches:
        subprocess.run(['patch', '--batch', '--fuzz=0', '--no-backup-if-mismatch', '-i', str(patch), str(staging)],
                       check=True, stdout=subprocess.DEVNULL)
    os.replace(staging, out)
    return out


def sources():
    mesa = variables(MESA / 'src/mesa/sources.mak')
    # fx-d3dsav: main/dlopen.c is replaced by dxtn.c, which links libtxc_dxtn
    # (third_party/libtxc_dxtn) as the "libtxc_dxtn.so" texcompress_s3tc.c opens.
    result = [core_patched('src/mesa/' + p) if 'src/mesa/' + p in CORE_PATCHES else MESA / 'src/mesa' / p
              for key in ('MESA_SOURCES', 'MESA_CXX_SOURCES') for p in mesa(key) if p != 'main/dlopen.c']
    glsl = variables(MESA / 'src/glsl/Makefile')
    result += [core_patched('src/glsl/' + p) if 'src/glsl/' + p in CORE_PATCHES else MESA / 'src/glsl' / p
               for key in ('C_SOURCES', 'CXX_SOURCES') for p in glsl(key)]
    result += [MESA / 'src/glsl/builtin_function.cpp']
    api = variables(MESA / 'src/mapi/glapi/sources.mak')
    result += [MESA / 'src/mapi/glapi' / p for p in api('GLAPI_SOURCES') if p != 'glapi_gentable.c']  # dlopen-only API table
    util = variables(MESA / 'src/mapi/mapi/sources.mak')
    result += [MESA / 'src/mapi/mapi' / p for p in util('MAPI_UTIL_SOURCES')]
    result += [core_patched(str(p.relative_to(MESA))) if str(p.relative_to(MESA)) in CORE_PATCHES else p
               for p in sorted((MESA / 'src/mesa/drivers/dri/savage').glob('*.c'))]
    result += [MESA / 'src/mesa/drivers/dri/mga' / p for p in variables(MESA / 'src/mesa/drivers/dri/mga/Makefile')('DRIVER_SOURCES')]
    result += [HERE / 'drivers/mga/mga.c', HERE / 'drivers/mga/mga_wire.c']
    result += sorted((MESA / 'src/mesa/drivers/dri/sis').glob('*.c'))
    result += [HERE / "drivers/sis/sis.c"]
    result += sorted((MESA / 'src/mesa/drivers/dri/i810').glob('*.c'))
    result += [HERE / "drivers/i810/i810.c", HERE / "drivers/i810/i810_wire.c"]
    result += [MESA / 'src/mesa/drivers/dri/unichrome' / p for p in variables(MESA / 'src/mesa/drivers/dri/unichrome/Makefile')('DRIVER_SOURCES')]
    result += [HERE / 'drivers/unichrome/unichrome.c', HERE / 'drivers/unichrome/unichrome_wire.c']
    result += [MESA / 'src/mesa/drivers/dri/common' / p for p in ('utils.c','vblank.c','dri_util.c','drirenderbuffer.c')]
    result.append(core_patched('src/mesa/drivers/dri/common/texmem.c'))
    return result + [s for f in FAMILIES for s in f['sources'](ROOT, variables)] + [HERE / "options.c", HERE / "dxtn.c", HERE / "cxx_runtime.cpp", HERE / "loader.c", HERE / "drivers/savage/savage.c", HERE / "drivers.c", HERE / "dri_platform.c", HERE / "device.c", HERE / "drivers/savage/savage_wire.c", HERE / "compositor.c"]


# fx-q3cpu: Mesa 7.11.2's own x86 assembly, as its configure.ac (426-462)
# builds it on i?86 Linux: ASM_FLAGS, MESA_ASM_SOURCES=$(X86_SOURCES) and
# GLAPI_ASM_SOURCES=$(X86_API). The C side (common_x86.c) selects the x87,
# MMX, 3DNow! or SSE paths at run time from CPUID, so one image still runs
# on every baseline CPU (docs/design/hardware-baseline.md).
X86_ASM_FLAGS = ['-DUSE_X86_ASM', '-DUSE_MMX_ASM', '-DUSE_3DNOW_ASM', '-DUSE_SSE_ASM']


def x86_sources():
    mesa = variables(MESA / 'src/mesa/sources.mak')
    api = variables(MESA / 'src/mapi/glapi/sources.mak')
    return [MESA / 'src/mesa' / p for p in mesa('X86_SOURCES')] + [MESA / 'src/mapi/glapi' / p for p in api('X86_API')]


def _c_string(text):
    """Value of adjacent C string literals (gen_matypes.c uses only simple escapes)."""
    parts = re.findall(r'"((?:[^"\\]|\\.)*)"', text)
    return ''.join(p.encode('ascii').decode('unicode_escape') for p in parts)


_MATYPES_CALL = re.compile(r'\b(printf|OFFSET_HEADER|DEFINE_HEADER|OFFSET|SIZEOF|DEFINE)\s*\(\s*'
                           r'((?:"(?:[^"\\]|\\.)*"\s*)+)(?:,\s*([^;]*?))?\s*\)\s*;', re.S)


def _matypes_macro(source, name):
    """The printf calls of one gen_matypes.c macro: [(format, has_argument)]."""
    body = re.search(r'#define\s+' + name + r'\s*\([^)]*\)((?:.*\\\n)*.*)', source)
    if not body:
        raise ValueError('gen_matypes.c macro not found: ' + name)
    text = body[1].replace('\\\n', '\n')
    return [(_c_string(m[1]), bool(m[2])) for m in re.finditer(r'printf\s*\(\s*((?:"(?:[^"\\]|\\.)*"\s*)+)(,[^;]*)?\)', text)]


def matypes_plan(source):
    """gen_matypes.c main() as data: its statements in order. Fails closed when
    main() holds anything besides the macro and printf calls it uses today."""
    body = source[source.index('int main'):]
    body = body[body.index('{') + 1:body.rindex('}')]
    calls = [(m[1], _c_string(m[2]), (m[3] or '').strip()) for m in _MATYPES_CALL.finditer(body)]
    rest = re.sub(r'/\*.*?\*/', '', _MATYPES_CALL.sub('', body), flags=re.S)
    if re.sub(r'\s+', ' ', rest).strip() != 'return 0;':
        raise ValueError('gen_matypes.c main() changed: ' + rest.strip()[:200])
    return calls


def matypes_expressions(calls):
    out = []
    for kind, _, args in calls:
        if kind == 'OFFSET':
            t, m = (a.strip() for a in args.split(',', 1))
            out.append(f'(unsigned long) offsetof( {t}, {m} )')
        elif kind == 'SIZEOF':
            out.append(f'(unsigned long) sizeof({args})')
        elif kind == 'DEFINE':
            out.append(f'(unsigned long) (unsigned int) ({args})')
    return out


def matypes_render(source, calls, values):
    """What gen_matypes.c prints, given the values of its OFFSET/SIZEOF/DEFINE."""
    headers = {name: _matypes_macro(source, name) for name in ('OFFSET_HEADER', 'DEFINE_HEADER')}
    formats = {name: _matypes_macro(source, name)[0][0] for name in ('OFFSET', 'SIZEOF', 'DEFINE')}
    values = iter(values); text = []
    for kind, string, args in calls:
        if kind == 'printf':
            if args:
                raise ValueError('gen_matypes.c printf with arguments')
            text.append(string)
        elif kind in headers:
            text += [f % string if arg else f for f, arg in headers[kind]]
        else:
            value = next(values)
            text.append(formats[kind].replace('%lu', '%d') % (string, value))
    if next(values, None) is not None:
        raise ValueError('gen_matypes.c value count mismatch')
    return ''.join(text)


def matypes(folder, cc, flags, env):
    """matypes.h for Mesa's x86 assembly without running a target program.

    Upstream runs gen_matypes (src/mesa/x86/Makefile; configure.ac 416-423
    turns the assembly off when cross compiling only for that reason). Here
    the target compiler evaluates exactly the values gen_matypes.c prints,
    with this library's own flags (the struct layouts of the i686 PE or host
    target), and they are read back from its assembly; the text around them
    is what gen_matypes.c's printf calls write. tests/host/test_mesa_x86asm.py
    checks the result against a host-run gen_matypes."""
    source = (MESA / 'src/mesa/x86/gen_matypes.c').read_text()
    calls = matypes_plan(source)
    expressions = matypes_expressions(calls)
    unit = folder / 'gen_matypes_values.c'
    prelude = source[:source.index('int main')]
    program = prelude + '\nconst unsigned long cm_matypes_values[] = {\n   ' + ',\n   '.join(expressions) + '\n};\n'
    if not unit.exists() or unit.read_text() != program:
        unit.write_text(program)
    assembly = subprocess.run([cc, *flags, '-std=gnu99', '-fno-function-sections', '-fno-data-sections',
                               '-g0', '-S', '-o', '-', str(unit)],
                              check=True, env=env, capture_output=True, text=True).stdout
    lines = assembly.splitlines()
    start = next(i for i, l in enumerate(lines) if re.match(r'^_?cm_matypes_values:', l))
    values = []
    for line in lines[start + 1:]:
        m = re.match(r'^\s*\.(long|quad)\s+(-?\d+)\s*(?:#.*)?$', line)
        if not m:
            break
        values.append(int(m[2]) & (0xffffffff if m[1] == 'long' else 0xffffffffffffffff))
    if len(values) != len(expressions):
        raise ValueError(f'matypes: {len(values)} values for {len(expressions)} expressions')
    header = folder / 'matypes' / 'matypes.h'
    header.parent.mkdir(exist_ok=True)
    text = matypes_render(source, calls, values)
    if not header.exists() or header.read_text() != text:
        header.write_text(text)
    return header.parent


READ_SPAN_GUARD = '#if !defined(__DJGPP__) && !defined(__MINGW32__) && !defined(__APPLE__) /* this one cries for assyntax.h */'


def adapt_asm(folder, src):
    """COFF spelling of the one x86 file that does not use assyntax.h.

    read_rgba_span_x86.S writes ELF directives and C names directly and
    upstream leaves it out under __MINGW32__ (its line 34), while
    spantmp2.h still calls it there. The vendored bytes stay pristine; the
    copy drops .hidden/.type/.size (ELF only) and gives the four C names
    the COFF underscore, as GLNAME does in the other files. Instructions,
    labels and order are unchanged; a mismatch with the expected upstream
    text fails the build."""
    if src.name != 'read_rgba_span_x86.S':
        return src
    original = src.read_text()
    if original.count(READ_SPAN_GUARD) != 1:
        raise ValueError('read_rgba_span_x86.S guard no longer matches')
    adapted = original.replace(READ_SPAN_GUARD, '#if !defined(__DJGPP__) && !defined(__APPLE__) /* fx-q3cpu: COFF copy */')
    adapted, dropped = re.subn(r'(?m)^[ \t]*\.(?:hidden|type|size)[ \t]+_generic_read_RGBA_span_\w+.*\n', '', adapted)
    adapted, renamed = re.subn(r'\b_generic_read_RGBA_span_', '__generic_read_RGBA_span_', adapted)
    if (dropped, renamed) != (11, 8):
        raise ValueError(f'read_rgba_span_x86.S adaptation changed: dropped={dropped} renamed={renamed}')
    copy = folder / 'read_rgba_span_x86-coff.S'
    if not copy.exists() or copy.read_text() != adapted:
        copy.write_text(adapted)
    return copy


def core_headers():
    """One root per listed core header (CORE_PATCHES), holding only that
    header's patched copy. A unit's quoted include such as "tnl_dd/t_dd_vbtmp.h"
    is not beside the unit, so the -I order decides: these roots precede
    MESA/src/mesa in includes()."""
    return [CORE_PATCHED / core_patched(rel).relative_to(CORE_PATCHED).parts[0] / 'src/mesa'
            for rel in CORE_PATCHES if rel.endswith('.h')]


def includes():
    return [str(p) for p in (HERE, HERE / 'compat', ROOT / 'third_party/libdrm-headers',
            ROOT / 'third_party/linux-savage-drm', ROOT / 'third_party/linux-dri1-drm/mga', MESA / 'src/mesa/drivers/dri/mga', MESA / 'src/mesa/drivers/dri/mga/server', MESA / 'include', MESA / 'src/mapi',
            *core_headers(), MESA / 'src/mesa', MESA / 'src/glsl',
            core_patched('src/mesa/drivers/dri/common/texmem.h').parent, MESA / 'src/mesa/drivers/dri/common',
            MESA / 'src/mesa/drivers/dri/sis', MESA / 'src/mesa/drivers/dri/sis/server',
            MESA / 'src/mesa/drivers/dri/savage', MESA / 'src/mesa/drivers/dri/savage/server',
            MESA / 'src/mesa/drivers/dri/i810', MESA / 'src/mesa/drivers/dri/i810/server',
            HERE / 'drivers/i810',
            MESA / 'src/mesa/drivers/dri/unichrome', MESA / 'src/mesa/drivers/dri/unichrome/server', ROOT / 'third_party/linux-dri1-drm/via', HERE / 'drivers/unichrome',
            MESA / 'src/gallium/include', MESA / 'src/gallium/auxiliary', ROOT / 'src/kernel/include')] + [i for f in FAMILIES for i in f['includes'](ROOT)]


def build(folder, sdk=None, sanitize=False, pe=False, extra_flags=(), x86_asm=None):
    """x86_asm: Mesa's x86 assembly (X86_ASM_FLAGS, x86_sources()). It is the
    canonical PE build's default (opengl32.dll runs in Win32 tasks, which the
    kernel gives CR4.OSFXSR on SSE CPUs, core/fpu.c). Native SDK and host
    builds leave it off unless asked: native tasks run with SSE disabled."""
    folder = Path(folder); folder.mkdir(parents=True, exist_ok=True)
    # Several family tests share one archive folder. Serialize builders of a
    # folder; each object is reused only when its exact command signature and
    # dependency times match, so objects compiled with other flags rebuild.
    with open(folder/'.build.lock','w') as lock:
        fcntl.flock(lock, fcntl.LOCK_EX)
        return _build(folder, sdk, sanitize, pe, tuple(extra_flags), pe if x86_asm is None else bool(x86_asm))


def compile_flags(sdk=None, sanitize=False, pe=False, extra_flags=(), x86_asm=False):
    """(cc, C flags, environment) of a library build."""
    env = dict(os.environ)
    for key in ('CPATH', 'C_INCLUDE_PATH', 'CPLUS_INCLUDE_PATH', 'LIBRARY_PATH'):
        env.pop(key, None)
    cc = 'clang'
    # fx-relaudit round 2: -ffile-prefix-map keeps build-host paths out of
    # __FILE__ (assert, _mesa_problem) and debug info; also for assembly.
    flags = ['-O2','-g',f'-ffile-prefix-map={ROOT}=.','-ffunction-sections','-fdata-sections','-fno-strict-aliasing',
             '-ffp-contract=off','-DIN_DRI_DRIVER','-D__user=','-DUSE_MGL_NAMESPACE','-DMAPI_MODE_UTIL','-D_POSIX_C_SOURCE=200809L',
             '-D_DEFAULT_SOURCE','-D_XOPEN_SOURCE=700',
             '-DGLX_DIRECT_RENDERING','-DUSE_EXTERNAL_DXTN_LIB=1']
    if pe:
        flags += ['--target=i686-pc-windows-msvc','-march=pentiumpro','-fgnuc-version=4.2.1',
                  '-ffreestanding','-fno-builtin','-fno-stack-protector','-mno-sse','-mno-sse2','-mno-mmx',
                  '-fno-vectorize','-fno-slp-vectorize','-fno-jump-tables','-U_WIN32','-U__WIN32__','-UWIN32','-DCIUKI_MESA_PE=1','-D__CIUKIOS__=1',
                  # fx-glfast: Mesa's own thread support (u_thread.h PTHREADS:
                  # per-thread current context and dispatch once a second
                  # thread appears), on compat-pe/threads/pthread.h. No source
                  # change.
                  '-DPTHREADS','-I',str(HERE/'compat-pe/threads'),
                  '-I',str(HERE/'compat-pe'),'-include',str(HERE/'compat-pe/pe_config.h'),'-nostdinc','-isystem',str(ROOT/'third_party/wine/mesa-headers'),
                  '-isystem',subprocess.check_output([cc,'-print-resource-dir'],text=True).strip()+'/include']
    else:
        flags += ['-DPTHREADS','-DHAVE_PTHREAD','-DHAVE_POSIX_MEMALIGN']
    if sdk:
        sdk = Path(sdk).resolve()
        m = json.loads((sdk/'manifest.json').read_text()); cc = m['tools']['clang']['path']
        flags += [x for x in m['flags'] if x not in ('-std=c17','-Werror')]
        flags += ['-fstack-usage']
        flags += ['-nostdinc','--sysroot='+str(sdk/'sysroot'),'-isystem',str(sdk/'sysroot/include'),
                  '-isystem',subprocess.check_output([cc,'-print-resource-dir'],text=True).strip()+'/include']
        # fx-d3dsav round 5: native threads have 1 MiB stacks; Mesa's Windows
        # limits (main/config.h) bound swrast's frames (compat/sdk_limits.h).
        if not pe:
            flags += ['-include',str(HERE/'compat/sdk_limits.h')]
    elif not pe:
        flags += ['-fPIC','-D_GNU_SOURCE']
    # fx-q3mesa host microbenchmark only: i686 code generation for the host
    # library (tests/host/q3mesa_bench.py). Canonical builds pass nothing.
    flags += list(extra_flags)
    if sanitize:
        flags += ['-fsanitize='+(sanitize if isinstance(sanitize,str) else 'address,undefined'),'-fno-sanitize-recover=undefined',
                  # fx-q3mesa2: upstream Mesa 7.11.2 sets bit 31 with `1 << 31`
                  # (vbo_exec_array.c:462 const_inputs, reached by every
                  # glDrawElements with client arrays); the unchanged source
                  # and t_draw.c:361 adds a client-array address to a null
                  # buffer base (ADD_POINTERS). The unchanged source stays;
                  # the host tier does not trap on those two idioms.
                  '-fno-sanitize=shift,pointer-overflow']
    if x86_asm:
        flags += X86_ASM_FLAGS
    flags += [a for p in includes() for a in ('-I',p)]
    flags += ['-Wno-deprecated-register','-Wno-unused-parameter','-Wno-unused-variable',
              '-Wno-unused-function','-Wno-sign-compare','-Wno-constant-conversion',
              '-Wno-implicit-const-int-float-conversion','-Wno-tautological-constant-out-of-range-compare']
    return cc, flags, env


def asm_flags(pe, flags, extra_flags, matypes_dir):
    """Flags that assemble Mesa's x86 .S files beside the C flags FLAGS.

    Upstream assembles .S files with its CFLAGS (all DEFINES: the C and
    assembly sides must agree, e.g. PTHREADS sets glapi_x86.S's stub variant
    and glapi_priv.h's DISPATCH_FUNCTION_SIZE). Assembly takes the -D/-U
    flags and include paths, not the C-only flags (no forced pe_config.h
    include). PE objects are COFF: __MINGW32__ selects upstream's own COFF
    conventions in assyntax.h (GLNAME with the C underscore, 258-262; HIDDEN
    empty, 1738-1744) and glapi_x86.S (GLOBL_FN without the ELF .type)."""
    result = (['--target=i686-pc-windows-msvc', '-D__MINGW32__=1'] if pe
              else [f for f in extra_flags if f.startswith(('-m', '--target'))])
    result += [f for f in flags if f.startswith(('-D', '-U'))]
    # GCC's preprocessor defines __STDC__ for .S files and clang's does not;
    # without it assyntax.h (80-86) pastes names with x/**/y.
    result += ['-D__STDC__=1', '-Wno-builtin-macro-redefined', f'-ffile-prefix-map={ROOT}=.', '-I', str(matypes_dir)]
    return result + [a for p in includes() for a in ('-I', p)]


def _build(folder, sdk, sanitize, pe, extra_flags=(), x86_asm=False):
    cc, flags, env = compile_flags(sdk, sanitize, pe, extra_flags, x86_asm)
    objs = []
    selected = sources()
    # fx-glfast round 2: pe_threads.c (the PTHREADS platform side) is this
    # recipe's alone; sdk/mesa-historical/target.py compiles pe_runtime.c for
    # Mesa cores without thread support.
    if pe: selected += [HERE / "pe_runtime.c", HERE / "pe_threads.c"]
    if x86_asm:
        assembler = asm_flags(pe, flags, extra_flags, matypes(folder, cc, flags + ['-std=gnu99'], env))
        selected += x86_sources()
    for src in selected:
        obj = folder / ('_'.join(src.relative_to(ROOT).parts)+'.o')
        language = ['-std=gnu++98','-fno-exceptions','-fno-rtti','-fno-threadsafe-statics'] if src.suffix=='.cpp' else ['-std=gnu99']
        dep = obj.with_suffix('.d')
        extra = [a for f in FAMILIES for a in f['flags'](ROOT, src)]
        if src.is_relative_to(CORE_PATCHED):
            # the content-addressed copy lives under CORE_PATCHED/<key>/<rel> (core_patched)
            extra += ['-I', str((MESA.joinpath(*src.relative_to(CORE_PATCHED).parts[1:])).parent)]
        if 'mga' in src.parts: extra += ['-DdriDriverAPI=cm_mga_DriverAPI', '-D__driConfigOptions=cm_mga_ConfigOptions', '-D__driDriverExtensions=cm_mga_DriverExtensions']
        if "sis" in src.parts and src.is_relative_to(MESA):
            extra += ["-DdriDriverAPI=cm_sis_driDriverAPI", "-D__driDriverExtensions=cm_sis_driDriverExtensions",
                      "-D__driConfigOptions=cm_sis_driConfigOptions", "-DdrmAgpBase=cm_sis_agp_base",
                      "-I", str(MESA / "src/mesa/drivers/dri/sis/server")]
        if pe and src.name in ('program_parse.tab.c','glcpp-parse.c'): extra += ['-Dmalloc=cm_parser_malloc','-Dfree=cm_parser_free']
        if pe and src.name in ('context.c','ralloc.c'): extra += ['-Datexit=cm_atexit']
        # fx-d3d89 round 2: host sanitizer tier only. radeon_bo_legacy.c
        # bo_free (412) passes &bo_legacy->tobj->base for a VRAM buffer never
        # placed in a texture heap (tobj NULL; WineD3D's buffer probe frees
        # one): base is the first member, so the address is NULL, and
        # driDestroyTextureObject (texmem.c 326) ignores NULL. The unchanged
        # upstream source stays; as with shift/pointer-overflow above, the
        # host tier does not trap on that idiom in this one file.
        if sanitize and src.name=='radeon_bo_legacy.c': extra += ['-fno-sanitize=null']
        # fx-d3dbeta round 2: host sanitizer tier only. glsl_symbol_table.h
        # registers its C++ destructor, which takes a glsl_symbol_table *,
        # with ralloc_set_destructor through a cast to void (*)(void *), and
        # ralloc.c unsafe_free calls it through that type (the one ralloc
        # destructor of Mesa 7.11.2; reached when a GLSL shader compiles, as
        # WineD3D's vertex pipe does on Intel gen2). The two pointer types
        # share one representation on every target. Upstream later gave the
        # destructor a void * parameter (Mesa 21.3.9 util/ralloc.h 491-496,
        # DECLARE_ALLOC_CXX_OPERATORS_TEMPLATE). A patched copy of the
        # header cannot take effect: src/glsl includes it by quote from its
        # own directory. The unchanged source stays; the host tier does not
        # trap on that call in this one file.
        if sanitize and src==MESA/'src/glsl/ralloc.c': extra += ['-fno-sanitize=function']
        compile_src=src
        if src==MESA/'src/mesa/main/enums.c':
            # Keep vendored bytes pristine. C bsearch callbacks must have the
            # actual const-void signature; a function-pointer cast is UB.
            original=src.read_text()
            adapted=original.replace('compar_name( const char *a, const enum_elt *b )',
                'compar_name( const void *key, const void *element )').replace(
                'return strcmp( a, & enum_string_table[ b->offset ] );',
                'const char *a=key; const enum_elt *b=element;\n   return strcmp( a, & enum_string_table[ b->offset ] );').replace(
                'compar_nr( const int *a, const unsigned *b )',
                'compar_nr( const void *key, const void *element )').replace(
                'return a[0] - all_enums[*b].n;',
                'const int *a=key; const unsigned *b=element;\n   return a[0] - all_enums[*b].n;')
            if adapted==original: raise ValueError('Mesa enum callback adaptation no longer matches')
            compile_src=folder/'mesa-enums.c'
            if not compile_src.exists() or compile_src.read_text()!=adapted: compile_src.write_text(adapted)
        if src.suffix=='.S':
            compile_src=adapt_asm(folder,src) if pe else src
            cmd = [cc,*assembler,'-MMD','-MF',str(dep),'-c',str(compile_src),'-o',str(obj)]
        else:
            cmd = [cc,*flags,*extra,*language,'-MMD','-MF',str(dep),'-c',str(compile_src),'-o',str(obj)]
        stamp = obj.with_suffix('.cmd')
        sig = json.dumps(cmd)+(':baseline-bsf-v2' if pe else '')
        dependencies = shlex.split(dep.read_text().replace('\\\n', ' ').split(':',1)[1]) if dep.exists() else []
        fresh = dependencies and obj.exists() and all(Path(p).exists() and Path(p).stat().st_mtime<=obj.stat().st_mtime for p in dependencies)
        if not (fresh and stamp.exists() and stamp.read_text()==sig):
            if pe and src.suffix!='.S':
                # LLVM spells its baseline-compatible REP BSF optimization
                # explicitly in assembly. Remove only that redundant prefix
                # so strict i686 auditing does not see the TZCNT alias. An
                # actual TZCNT mnemonic remains forbidden by the DLL audit.
                assembly=obj.with_suffix('.s')
                asm_cmd=cmd.copy(); asm_cmd[asm_cmd.index('-c')]='-S'
                asm_cmd[asm_cmd.index('-o')+1]=str(assembly)
                subprocess.run(asm_cmd,check=True,env=env)
                assembly.write_text(re.sub(r'(?m)^(\s*)rep\s+(bsfl\s)',r'\1\2',assembly.read_text()))
                subprocess.run([cc,'--target=i686-pc-windows-msvc','-c',str(assembly),'-o',str(obj)],check=True,env=env)
                assembly.unlink()
            else:
                subprocess.run(cmd, check=True, env=env)
            stamp.write_text(sig)
        # Every object has a unique name even when source basenames coincide.
        objs.append(str(obj))
    library=folder/'libmesa-savage.a'
    # Write a fresh archive beside the old one and rename it into place, so a
    # concurrent link of the previous archive never reads a partial file.
    staging=folder/'libmesa-savage.a.new'
    staging.unlink(missing_ok=True)
    subprocess.run(['llvm-ar','rcsD',str(staging),*objs],check=True,env=env)
    os.replace(staging, library)
    print(f'Mesa Savage: {len(objs)} translation units -> {library}',flush=True)
    return library


if __name__=='__main__':
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--sdk',type=Path)
    ap.add_argument('--sanitize',action='store_true')
    ap.add_argument('--pe',action='store_true')
    ap.add_argument('--out',type=Path,default=ROOT/'build/host/mesa-savage')
    args=ap.parse_args()
    build(args.out,args.sdk,args.sanitize,args.pe)
