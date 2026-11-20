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
FAMILIES = [runpy.run_path(str(HERE / 'drivers' / name / 'recipe.py')) for name in ('r128', 'radeon', 'tdfx', 'mach64', 'nouveau')]


def variables(path):
    text = path.read_text().replace('\\\n', ' ')
    values = dict(re.findall(r'^([\w-]+)\s*=\s*(.*)$', text, re.M))
    def expand(key):
        return re.sub(r'\$\(([^)]+)\)', lambda m: expand(m[1]), values[key])
    return lambda key: expand(key).split()


def sources():
    mesa = variables(MESA / 'src/mesa/sources.mak')
    result = [MESA / 'src/mesa' / p for key in ('MESA_SOURCES', 'MESA_CXX_SOURCES') for p in mesa(key)]
    glsl = variables(MESA / 'src/glsl/Makefile')
    result += [MESA / 'src/glsl' / p for key in ('C_SOURCES', 'CXX_SOURCES') for p in glsl(key)]
    result += [MESA / 'src/glsl/builtin_function.cpp']
    api = variables(MESA / 'src/mapi/glapi/sources.mak')
    result += [MESA / 'src/mapi/glapi' / p for p in api('GLAPI_SOURCES') if p != 'glapi_gentable.c']  # dlopen-only API table
    util = variables(MESA / 'src/mapi/mapi/sources.mak')
    result += [MESA / 'src/mapi/mapi' / p for p in util('MAPI_UTIL_SOURCES')]
    result += sorted((MESA / 'src/mesa/drivers/dri/savage').glob('*.c'))
    result += [MESA / 'src/mesa/drivers/dri/mga' / p for p in variables(MESA / 'src/mesa/drivers/dri/mga/Makefile')('DRIVER_SOURCES')]
    result += [HERE / 'drivers/mga/mga.c', HERE / 'drivers/mga/mga_wire.c']
    result += sorted((MESA / 'src/mesa/drivers/dri/sis').glob('*.c'))
    result += [HERE / "drivers/sis/sis.c"]
    result += sorted((MESA / 'src/mesa/drivers/dri/i810').glob('*.c'))
    result += [HERE / "drivers/i810/i810.c", HERE / "drivers/i810/i810_wire.c"]
    result += [MESA / 'src/mesa/drivers/dri/unichrome' / p for p in variables(MESA / 'src/mesa/drivers/dri/unichrome/Makefile')('DRIVER_SOURCES')]
    result += [HERE / 'drivers/unichrome/unichrome.c', HERE / 'drivers/unichrome/unichrome_wire.c']
    result += [MESA / 'src/mesa/drivers/dri/common' / p for p in ('utils.c','vblank.c','dri_util.c','texmem.c','drirenderbuffer.c')]
    return result + [s for f in FAMILIES for s in f['sources'](ROOT, variables)] + [HERE / "options.c", HERE / "cxx_runtime.cpp", HERE / "loader.c", HERE / "drivers/savage/savage.c", HERE / "drivers.c", HERE / "dri_platform.c", HERE / "device.c", HERE / "drivers/savage/savage_wire.c"]


def includes():
    return [str(p) for p in (HERE, HERE / 'compat', ROOT / 'third_party/libdrm-headers',
            ROOT / 'third_party/linux-savage-drm', ROOT / 'third_party/linux-dri1-drm/mga', MESA / 'src/mesa/drivers/dri/mga', MESA / 'src/mesa/drivers/dri/mga/server', MESA / 'include', MESA / 'src/mapi',
            MESA / 'src/mesa', MESA / 'src/glsl', MESA / 'src/mesa/drivers/dri/common',
            MESA / 'src/mesa/drivers/dri/sis', MESA / 'src/mesa/drivers/dri/sis/server',
            MESA / 'src/mesa/drivers/dri/savage', MESA / 'src/mesa/drivers/dri/savage/server',
            MESA / 'src/mesa/drivers/dri/i810', MESA / 'src/mesa/drivers/dri/i810/server',
            HERE / 'drivers/i810',
            MESA / 'src/mesa/drivers/dri/unichrome', MESA / 'src/mesa/drivers/dri/unichrome/server', ROOT / 'third_party/linux-dri1-drm/via', HERE / 'drivers/unichrome',
            MESA / 'src/gallium/include', MESA / 'src/gallium/auxiliary', ROOT / 'src/kernel/include')] + [i for f in FAMILIES for i in f['includes'](ROOT)]


def build(folder, sdk=None, sanitize=False, pe=False, extra_flags=()):
    folder = Path(folder); folder.mkdir(parents=True, exist_ok=True)
    # Several family tests share one archive folder. Serialize builders of a
    # folder; each object is reused only when its exact command signature and
    # dependency times match, so objects compiled with other flags rebuild.
    with open(folder/'.build.lock','w') as lock:
        fcntl.flock(lock, fcntl.LOCK_EX)
        return _build(folder, sdk, sanitize, pe, tuple(extra_flags))


def _build(folder, sdk, sanitize, pe, extra_flags=()):
    env = dict(os.environ)
    for key in ('CPATH', 'C_INCLUDE_PATH', 'CPLUS_INCLUDE_PATH', 'LIBRARY_PATH'):
        env.pop(key, None)
    cc = 'clang'
    flags = ['-O2','-g','-ffunction-sections','-fdata-sections','-fno-strict-aliasing',
             '-ffp-contract=off','-DIN_DRI_DRIVER','-D__user=','-DUSE_MGL_NAMESPACE','-DMAPI_MODE_UTIL','-D_POSIX_C_SOURCE=200809L',
             '-D_DEFAULT_SOURCE','-D_XOPEN_SOURCE=700',
             '-DGLX_DIRECT_RENDERING','-DUSE_EXTERNAL_DXTN_LIB=0']
    if pe:
        flags += ['--target=i686-pc-windows-msvc','-march=pentiumpro','-fgnuc-version=4.2.1',
                  '-ffreestanding','-fno-builtin','-fno-stack-protector','-mno-sse','-mno-sse2','-mno-mmx',
                  '-fno-vectorize','-fno-slp-vectorize','-fno-jump-tables','-U_WIN32','-U__WIN32__','-UWIN32','-DCIUKI_MESA_PE=1','-D__CIUKIOS__=1',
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
    flags += [a for p in includes() for a in ('-I',p)]
    flags += ['-Wno-deprecated-register','-Wno-unused-parameter','-Wno-unused-variable',
              '-Wno-unused-function','-Wno-sign-compare','-Wno-constant-conversion',
              '-Wno-implicit-const-int-float-conversion','-Wno-tautological-constant-out-of-range-compare']
    objs = []
    selected = [p for p in sources() if not (pe and p.name=="dlopen.c")]
    if pe: selected.append(HERE / "pe_runtime.c")
    for src in selected:
        obj = folder / ('_'.join(src.relative_to(ROOT).parts)+'.o')
        language = ['-std=gnu++98','-fno-exceptions','-fno-rtti','-fno-threadsafe-statics'] if src.suffix=='.cpp' else ['-std=gnu99']
        dep = obj.with_suffix('.d')
        extra = [a for f in FAMILIES for a in f['flags'](ROOT, src)]
        if 'mga' in src.parts: extra += ['-DdriDriverAPI=cm_mga_DriverAPI', '-D__driConfigOptions=cm_mga_ConfigOptions', '-D__driDriverExtensions=cm_mga_DriverExtensions']
        if "sis" in src.parts and src.is_relative_to(MESA):
            extra += ["-DdriDriverAPI=cm_sis_driDriverAPI", "-D__driDriverExtensions=cm_sis_driDriverExtensions",
                      "-D__driConfigOptions=cm_sis_driConfigOptions", "-DdrmAgpBase=cm_sis_agp_base",
                      "-I", str(MESA / "src/mesa/drivers/dri/sis/server")]
        if pe and src.name in ('program_parse.tab.c','glcpp-parse.c'): extra += ['-Dmalloc=cm_parser_malloc','-Dfree=cm_parser_free']
        if pe and src.name in ('context.c','ralloc.c'): extra += ['-Datexit=cm_atexit']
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
        cmd = [cc,*flags,*extra,*language,'-MMD','-MF',str(dep),'-c',str(compile_src),'-o',str(obj)]
        stamp = obj.with_suffix('.cmd')
        sig = json.dumps(cmd)+(':baseline-bsf-v2' if pe else '')
        dependencies = shlex.split(dep.read_text().replace('\\\n', ' ').split(':',1)[1]) if dep.exists() else []
        fresh = dependencies and obj.exists() and all(Path(p).exists() and Path(p).stat().st_mtime<=obj.stat().st_mtime for p in dependencies)
        if not (fresh and stamp.exists() and stamp.read_text()==sig):
            if pe:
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
