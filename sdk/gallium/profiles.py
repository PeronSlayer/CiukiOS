"""CiukiOS i686 build profiles of the Mesa 21.3.9 Gallium core (fx-gpuplat round 4).

docs/design/gpu-platform-complete.md 7.6 and 13.3. The host profile is the
oracle's own configuration (manifest.json host_profile). The two CiukiOS
profiles compile the same 826 manifest units, unchanged, for the i686
baseline (docs/design/hardware-baseline.md: i686 with CMOV, x87; SSE only
where the operating system enables it at run time):

  ciuki-i686  native CiukiOS programs: --target=i686-unknown-elf with the
              installed SDK's flags and newlib sysroot (ciuki-cc's ABI);
              the module is one relocatable object exporting only cm_*
              (the SDK has no shared objects).
  pe          Win32 programs: --target=i686-pc-windows-msvc with the Wine
              CRT headers of the classic PE recipe (sdk/mesa/build.py),
              libc imported from the existing msvcrt.dll; the module is one
              PE DLL per nominated family (lead decision D1).

What meson's configure would have probed is answered once, per define,
in PROBES below: the value each profile takes and why (the host value is
the oracle's, from manifest.json). Nothing here probes the build host.
"""
from pathlib import Path
import json
import os
import re
import subprocess

ROOT = Path(__file__).resolve().parents[2]
HERE = Path(__file__).resolve().parent
PROFILES = ('host', 'ciuki-i686', 'pe')

# (define as in the host profile, ciuki-i686, pe, reason). True keeps the
# host value, False drops the define, a string replaces it.
PROBES = [
    ('-DEGL_NO_X11', True, True, 'no EGL/X11 in either profile; inert'),
    ('-DENABLE_ST_OMX_BELLAGIO=0', True, True, 'no OpenMAX frontend'),
    ('-DENABLE_ST_OMX_TIZONIA=0', True, True, 'no OpenMAX frontend'),
    ('-DHAS_SCHED_GETAFFINITY', False, False, 'newlib declares sched_getaffinity but the SDK libc has no '
     'definition; msvcrt has none (one CPU on the baseline)'),
    ('-DHAS_SCHED_H', True, True, 'sysroot <sched.h>; PE: sdk/mesa/compat-pe/sched.h (sched_yield)'),
    ('-DHAVE_CET_H', False, False, 'x86-64 CET header; i686 has none'),
    ('-DHAVE_DIRENT_D_TYPE', True, False, 'CiukiOS <dirent.h> has d_type (CIUKI_DIRENT_METADATA); msvcrt has no dirent'),
    ('-DHAVE_DLADDR', False, False, 'no dynamic loader API in either profile (static native programs; '
     'PE modules are loaded by opengl32, not by Mesa)'),
    ('-DHAVE_DLFCN_H', False, False, 'as HAVE_DLADDR'),
    ('-DHAVE_DL_ITERATE_PHDR', False, False, 'as HAVE_DLADDR (build-id lookup of the disk cache)'),
    ('-DHAVE_ENDIAN_H', True, True, '<endian.h> is compat/ciuki/endian.h (newlib <machine/endian.h>; PE: little endian)'),
    ('-DHAVE_FLOCK', False, False, 'newlib declares flock, the SDK libc has none; only the disk cache uses it'),
    ('-DHAVE_FUNC_ATTRIBUTE_ALIAS', True, False, 'COFF has no ELF symbol aliases (meson answers no for windows targets)'),
    ('-DHAVE_FUNC_ATTRIBUTE_CONST', True, True, 'clang'),
    ('-DHAVE_FUNC_ATTRIBUTE_FLATTEN', True, True, 'clang'),
    ('-DHAVE_FUNC_ATTRIBUTE_FORMAT', True, True, 'clang'),
    ('-DHAVE_FUNC_ATTRIBUTE_MALLOC', True, True, 'clang'),
    ('-DHAVE_FUNC_ATTRIBUTE_NORETURN', True, True, 'clang'),
    ('-DHAVE_FUNC_ATTRIBUTE_PACKED', True, True, 'clang'),
    ('-DHAVE_FUNC_ATTRIBUTE_PURE', True, True, 'clang'),
    ('-DHAVE_FUNC_ATTRIBUTE_RETURNS_NONNULL', True, True, 'clang'),
    ('-DHAVE_FUNC_ATTRIBUTE_UNUSED', True, True, 'clang'),
    ('-DHAVE_FUNC_ATTRIBUTE_VISIBILITY', True, False, 'ELF visibility; COFF exports come from the .def file'),
    ('-DHAVE_FUNC_ATTRIBUTE_WARN_UNUSED_RESULT', True, True, 'clang'),
    ('-DHAVE_FUNC_ATTRIBUTE_WEAK', True, False, 'ELF weak definitions; not relied on in a PE image'),
    ('-DHAVE_GETRANDOM', False, False, 'no getrandom(2); util/rand_xor seeds from the clock'),
    ('-DHAVE_LIBDRM', True, True, 'the module carries the libdrm personality (sdk/gallium/libdrm.c)'),
    ('-DHAVE_LINUX_FUTEX_H', False, False, 'no futex: simple_mtx is the c11 mtx_t (util/simple_mtx.h)'),
    ('-DHAVE_MEMFD_CREATE', False, False, 'no memfd_create(2)'),
    ('-DHAVE_MKOSTEMP', True, False, 'newlib provides mkostemp; msvcrt has none'),
    ('-DHAVE_POSIX_MEMALIGN', True, False, 'newlib provides posix_memalign; PE uses Mesa\'s own aligned '
     'allocator (util/os_memory_aligned.h)'),
    ('-DHAVE_PROGRAM_INVOCATION_NAME', False, False, 'glibc only'),
    ('-DHAVE_PTHREAD', True, True, 'c11/threads.h needs threads_posix.h (it has no other non-Windows path): '
     'native libpthread; PE: compat/pe/pthread.h over kernel32'),
    ('-DHAVE_PTHREAD_SETAFFINITY', False, False, 'no affinity API'),
    ('-DHAVE_QSORT_R', True, True, 'newlib qsort_r (GNU signature under _GNU_SOURCE); PE: the module\'s own '
     'qsort_r (compat/pe_runtime.c): without it util_qsort_r needs thread_local'),
    ('-DHAVE_RANDOM_R', False, False, 'glibc only'),
    ('-DHAVE_STRTOK_R', True, True, 'newlib strtok_r; PE: compat/pe_runtime.c'),
    ('-DHAVE_SYS_SHM_H', False, False, 'no System V shared memory'),
    ('-DHAVE_TIMESPEC_GET', False, False, 'neither C library has C11 timespec_get'),
    ('-DHAVE_UINT128', False, False, 'i686 has no __int128'),
    ('-DHAVE___BUILTIN_BSWAP32', True, True, 'clang'),
    ('-DHAVE___BUILTIN_BSWAP64', True, True, 'clang'),
    ('-DHAVE___BUILTIN_CLZ', True, True, 'clang'),
    ('-DHAVE___BUILTIN_CLZLL', True, True, 'clang'),
    ('-DHAVE___BUILTIN_CTZ', True, True, 'clang'),
    ('-DHAVE___BUILTIN_EXPECT', True, True, 'clang'),
    ('-DHAVE___BUILTIN_FFS', True, True, 'clang'),
    ('-DHAVE___BUILTIN_FFSLL', True, True, 'clang'),
    ('-DHAVE___BUILTIN_POPCOUNT', True, True, 'clang'),
    ('-DHAVE___BUILTIN_POPCOUNTLL', True, True, 'clang'),
    ('-DHAVE___BUILTIN_TYPES_COMPATIBLE_P', True, True, 'clang'),
    ('-DHAVE___BUILTIN_UNREACHABLE', True, True, 'clang'),
    ('-DMAJOR_IN_SYSMACROS', True, True, 'compat/ciuki/sys/sysmacros.h (glibc encoding): vmw_screen.c:40-59 '
     'keys its screen table on major/minor of st_rdev'),
    ('-DMESA_EXECMEM', False, False, 'lead decision D6 (W^X): mapi/u_execmem.c takes its no-execmem path; '
     'rtasm_execmem.c asks mmap for PROT_READ|PROT_WRITE|PROT_EXEC, which the CiukiOS kernel (proc/uaddr.c '
     'ua_protection) and the PE module (platform/pe_files.c mmap) refuse, so translate_sse never gets code '
     'memory and translate_create returns translate_generic'),
    ('-DNDEBUG', True, True, 'release build (b_ndebug=if-release)'),
    ('-DPACKAGE_BUGREPORT="https://gitlab.freedesktop.org/mesa/mesa/-/issues"', True, True, 'upstream'),
    ('-DPACKAGE_VERSION="21.3.9"', True, True, 'upstream'),
    ('-DUSE_ELF_TLS', False, False, 'no compiler TLS: the SDK refuses it, and a Win98-class loader gives '
     'no static TLS to a DLL loaded at run time; glapi uses its tss path (u_current.c)'),
    ('-DUSE_GCC_ATOMIC_BUILTINS', True, True, 'clang; i686 has lock cmpxchg8b'),
    ('-DUSE_SSE41', False, False, 'no SSE4.1 on the baseline; native tasks run with SSE disabled'),
    ('-DUSE_X86_64_ASM', False, False, 'x86-64 assembly; the profiles use the C paths (glapitemp.h dispatch)'),
    ('-DVK_USE_PLATFORM_DISPLAY_KHR', True, True, 'inert (no Vulkan)'),
    ('-D_FILE_OFFSET_BITS=64', True, False, 'newlib accepts it; msvcrt has no off64 variants'),
    ('-D_GNU_SOURCE', True, True, 'GNU qsort_r/strndup prototypes (newlib); inert for the Wine headers'),
    ('-D__STDC_CONSTANT_MACROS', True, True, 'C++ <stdint.h> macros'),
    ('-D__STDC_FORMAT_MACROS', True, True, 'C++ <inttypes.h> macros'),
    ('-D__STDC_LIMIT_MACROS', True, True, 'C++ <stdint.h> macros'),
]
# Defines the i686 profiles add (no meson probe stands for them):
# DETECT_OS_UNIX=1 names CiukiOS as a POSIX system to src/util/detect_os.h,
# which only knows the operating systems it lists (its final #ifndef
# defaults every DETECT_OS_* to 0, so a predefined value stands): the
# POSIX paths of os_time.c (clock_gettime, nanosleep, sched_yield),
# os_file.c and u_debug.c are then taken. The PE profile supplies those
# POSIX calls itself (platform/pe_runtime.c).
PROFILE_DEFINES = ['-DDETECT_OS_UNIX=1']
# Upstream units the i686 profiles compile from a CiukiOS file instead,
# because the upstream unit stops with #error on an unnamed system.
REPLACED_UNITS = {'src:src/util/os_misc.c': HERE / 'platform/os_misc.c'}
# Upstream units a profile does not compile, with the reason. The unit's
# functions must then be unreachable from the module boundary: the PE link
# (--no-undefined through the import audit) fails otherwise.
EXCLUDED_UNITS = {
    'ciuki-i686': {},
    # BSD sockets: a Win32 process has them only through Winsock (wsock32/
    # ws2_32), which the module does not import; the only user is the remote
    # debugger rbug (GALLIUM_RBUG, driver_rbug/rbug_core.c), and the module
    # never wraps its screens with it (sdk/gallium/frontend.c creates them
    # directly).
    'pe': {'src:src/gallium/auxiliary/util/u_network.c': 'BSD sockets (rbug remote debugger only)'},
}
# CiukiOS platform units added to the module (glue, -Werror).
PLATFORM_UNITS = {'ciuki-i686': ['platform/posix_ext.c', 'platform/dl.c', 'platform/cxx_runtime.cpp'],
                  'pe': ['platform/pe_runtime.c', 'platform/pe_aligned.c', 'platform/pe_pthread.c', 'platform/pe_files.c', 'platform/pe_math.c',
                         'platform/pe_libc.c',
                         'platform/dl.c', 'platform/cxx_runtime.cpp']}
# PE glue units that include ciuki/abi.h (the kernel wire: sdk/mesa/device.h)
# after the Wine CRT's <errno.h>: abi.h redefines the POSIX errno names
# above 34 with the CiukiOS kernel's (Linux) numbers, which is what those
# units compare the kernel's replies with (as the classic PE recipe, which
# compiles the same device.c without -Werror). Everywhere else in the PE
# module errno names are msvcrt's; 1-34 (EPERM..ERANGE, incl. EINTR, EAGAIN,
# ENOMEM, EBUSY, EINVAL, EFAULT) are the same numbers in both.
PE_KERNEL_ERRNO_UNITS = ('drm_wire.c', '../mesa/device.c')
# Libraries of the host link order the i686 profiles omit: the SSE4.1
# streaming-load memcpy is only called under USE_SSE41.
OMITTED_LIBRARIES = {'libmesa_sse41'}
# Lead decision D1 (one module per family; round 5, gpu-platform-complete.md
# 14.9): the host module carries every family of the shared manifest (the
# host tests drive them all), a profile module carries the MG21 core with
# softpipe (the software provider, D4) and at most one hardware family: its
# libraries and glue below; the others' are left out, and families.c lists
# only the module's families (CG_MODULE_FAMILY_*).
# fx-r300's libraries and glue are listed so the softpipe and svga modules
# leave them out; its own module (MODULE_FAMILIES, libdrm_radeon in the
# profile link) was added by fx-r300 continuation 16. fx-nv30 (round 7): the same
# for the nouveau libraries (libnouveau, libnouveauwinsys, libdrm 2.4.110's
# libdrm_nouveau and the video stub it shares with r300) and the nv30 glue;
# round 8: the nv30 module itself (ciukigl-nv30.dll, MODULE_FAMILIES below,
# docs/design/f7-family-nvidia-nv30.md 20.5).
# fx-i915 round 6: the gen3 family (CG_FAMILY_I915): Mesa's driver_i915
# (libi915 + libi915drm, src/gallium/meson.build) and libdrm 2.4.110
# libdrm_intel (build.py LINK_ORDER/LIBDRM_INTEL), its glue i915.c; listed so
# every other profile module leaves them out (families.c
# CG_MODULE_FAMILY_I915 lists softpipe + i915 for its own module).
FAMILY_LIBRARIES = {'svga': ('libsvga', 'libsvgadrm'),
                    'r300': ('libr300', 'libradeonwinsys', 'libgalliumvl_stub', 'libdrm_radeon'),
                    'i915': ('libi915', 'libi915drm', 'libdrm_intel'),
                    'nv30': ('libnouveau', 'libnouveauwinsys', 'libdrm_nouveau', 'libgalliumvl_stub'),
                    # fx-chromeh6 part 4: the back-ported Chrome9 driver
                    # (build.py chrome9_commands), its glue chrome9.c.
                    'chrome9': ('libchrome9',)}
FAMILY_GLUE = {'svga': ('svga.c', 'svga_transfer.c'), 'r300': ('r300.c',), 'i915': ('i915.c',),
               'nv30': ('nouveau/nv30_family.c',), 'chrome9': ('chrome9.c',)}
# Glue a family's profile module adds (never the host module, which carries
# every upstream unit). fx-nv30 round 8: nouveau/nv30_module.c answers the
# winsys' NV50+ screen entry points (FAMILY_EXCLUDED_UNITS below).
FAMILY_PROFILE_GLUE = {'nv30': ('nouveau/nv30_module.c',)}
# Units of a family's own libraries its module leaves out, with the reason
# (lead decision R4-G2: nv30 lists libnouveau's 28 NV50+ codegen units,
# src/gallium/drivers/nouveau/codegen/nv50_ir*.cpp). Their functions must be
# unreachable: the PE link refuses an undefined name (link_pe), the native
# module's link test runs ciuki-cc --no-undefined (test_gallium_profiles.py).
_NOUVEAU = 'src:src/gallium/drivers/nouveau/'
# fx-nv30 round 8 (lead decision R4-G2 applied; design 20.5): the nv30 module
# serves the boards the kernel binds to the Linux 6.1.100 nouveau port, NV30-
# NV4x and the NV6x IGPs, whose screens are nv30_screen_create's
# (nouveau_drm_winsys.c:88-93). Left out:
# - the 28 units of the NV50+ shader compiler (codegen/nv50_ir*.cpp): they
#   need <deque>, <map> and <set>, which the profiles' C++ subset lacks;
# - the NV50 (Tesla) and NVC0+ (Fermi and later) pipe drivers, which call
#   that compiler (nv50_program.c, nvc0_program.c: nv50_ir_generate_code),
#   and the VP3+ video decoder they alone use (nouveau_vp3_video*.c, called
#   from nv50/nv84_video*.c, nv98_video*.c and nvc0/nvc0_video*.c).
# The winsys still names nv50_screen_create and nvc0_screen_create for
# chipsets 0x50-0x160 (nouveau_drm_winsys.c:94-111); nouveau/nv30_module.c
# answers them with NULL, which the winsys handles as an unsupported board
# (its err path, :119-140). The PE link refuses any other undefined name.
_NV50PLUS = ('vp3 VP3+ video decoder, called only from the NV50/NVC0 video units',
             'nv50 NV50 (Tesla) pipe driver, needs the NV50+ shader compiler',
             'nvc0 NVC0+ pipe driver, needs the NV50+ shader compiler',
             'codegen NV50+ shader compiler: <deque>, <map>, <set> outside the profiles\' C++ subset (R4-G2)')


def _nv30_excluded():
    m = json.loads((HERE / 'manifest.json').read_text())
    out = {}
    for g in m['units'].get('libnouveau', ()):
        for src in g['sources']:
            rel = src[len(_NOUVEAU):] if src.startswith(_NOUVEAU) else ''
            if rel.startswith('codegen/'):
                out[src] = _NV50PLUS[3]
            elif rel.startswith('nv50/'):
                out[src] = _NV50PLUS[1]
            elif rel.startswith('nvc0/'):
                out[src] = _NV50PLUS[2]
            elif rel.startswith('nouveau_vp3_video'):
                out[src] = _NV50PLUS[0]
    return out


FAMILY_EXCLUDED_UNITS = {'nv30': _nv30_excluded()}
# fx-i915 round 7: the gen3 family's module, ciukigl-i915.dll (opengl32's
# gl_module_dll for GL_MODULE_FAMILY_I915): softpipe + Mesa's driver_i915 +
# libdrm 2.4.110 libdrm_intel compiled for the profile (build.py
# profile_libdrm_commands), its glue i915.c.
# fx-r300 continuation 16 (design f7-family-radeon-r300.md 21.24): the
# R300/R4xx module, ciukigl-r300.dll (opengl32's gl_module_dll for
# GL_MODULE_FAMILY_R300, DRM family 11): softpipe + Mesa's driver_r300
# (libr300, libradeonwinsys; libgalliumvl_stub, which r300_screen.c's video
# entry points reference) + libdrm 2.4.110 libdrm_radeon (radeon_surface.c,
# compiled for the profile by build.py profile_libdrm_commands), its glue
# r300.c.
# fx-chromeh6 part 4: the VIA Chrome9 HD module, ciukigl-chrome9.dll
# (opengl32's gl_module_dll for GL_MODULE_FAMILY_CHROME9, DRM family 24):
# softpipe + the back-ported Chrome9 driver (libchrome9), its glue chrome9.c.
MODULE_FAMILIES = ('softpipe', 'svga', 'i915', 'nv30', 'r300', 'chrome9')


def module_name(family):
    """The PE DLL of a family (sdk/win32/opengl32/module.c gl_module_dll)."""
    return 'ciukigl-' + family


def family_omitted_libraries(family):
    if family not in MODULE_FAMILIES:
        raise ValueError('unknown module family ' + str(family))
    # A library two families share (libgalliumvl_stub: r300 and nv30) stays
    # in the module of either.
    own = set(FAMILY_LIBRARIES.get(family, ()))
    return {lib for f, libs in FAMILY_LIBRARIES.items() if f != family for lib in libs} - own


def family_omitted_glue(family):
    if family not in MODULE_FAMILIES:
        raise ValueError('unknown module family ' + str(family))
    return {src for f, units in FAMILY_GLUE.items() if f != family for src in units}


def family_define(family):
    return '-DCG_MODULE_FAMILY_' + family.upper()
# Upstream flags each i686 profile removes or replaces (the rest of every
# group's meson flags stay): position independence and -pthread belong to
# the host's shared objects; -O3 becomes the SDK's -O2 (smaller code for the
# baseline's caches); the SSE4.1 group is omitted.
REMOVED_FLAGS = {'-fPIC', '-pthread', '-msse4.1'}


def profile_defines(profile, m):
    host = m['host_profile']['defines']
    known = {d for d, *_ in PROBES}
    unknown = [d for d in host if d not in known]
    if unknown:
        raise ValueError('host define without a profile decision: ' + ', '.join(unknown))
    column = 1 if profile == 'ciuki-i686' else 2
    out = []
    for row in PROBES:
        choice = row[column]
        if choice is True:
            out.append(row[0])
        elif isinstance(choice, str):
            out.append(choice)
    return out + PROFILE_DEFINES


def sdk_root():
    """The installed CiukiOS SDK: $CIUKI_SDK, this tree's build/tools, or the
    main checkout's (worktrees share it)."""
    if os.environ.get('CIUKI_SDK'):
        return Path(os.environ['CIUKI_SDK'])
    local = ROOT / 'build/tools/ciuki-sdk'
    if local.exists():
        return local
    common = subprocess.run(['git', '-C', str(ROOT), 'rev-parse', '--git-common-dir'],
                            capture_output=True, text=True).stdout.strip()
    return (ROOT / common).resolve().parent / 'build/tools/ciuki-sdk'


def resource_include(cc='clang'):
    return subprocess.check_output([cc, '-print-resource-dir'], text=True).strip() + '/include'


def prefix_map_flags():
    """fx-relaudit round 2: map the repository root (and with it build/, where the
    recipes extract and generate their trees) to `.` in __FILE__, __builtin_FILE()
    and debug info, so no build-host path reaches a shipped module (assert and
    _mesa_problem strings). clang's -ffile-prefix-map implies -fmacro-prefix-map
    and -fdebug-prefix-map (Clang command line reference)."""
    return [f'-ffile-prefix-map={ROOT}=.']


def target_flags(profile, lang):
    """Toolchain flags of a profile for a C (`c`) or C++ (`c++`) unit, after the unit's own."""
    cxx = lang == 'c++'
    if profile == 'ciuki-i686':
        sdk = sdk_root()
        m = json.loads((sdk / 'manifest.json').read_text())
        # ciuki-cc's ABI flags, without its language level and -Werror (the
        # upstream units keep meson's warnings; the glue adds -Werror).
        flags = [f for f in m['flags'] if f not in ('-std=c17', '-Werror', '-Wextra', '-O2')]
        flags += ['--sysroot=' + str(sdk / 'sysroot'), '-nostdinc']
        if cxx:
            flags += ['-nostdinc++', '-isystem', str(HERE / 'compat/cxx')]
        flags += ['-include', str(HERE / 'compat/ciuki/ciuki_gallium_config.h'),
                  '-isystem', str(HERE / 'compat/ciuki'), '-isystem', str(sdk / 'sysroot/include'),
                  '-isystem', resource_include()]
    elif profile == 'pe':
        # The MinGW (GNU) i686 Windows target: COFF objects for a PE DLL with
        # the GNU record layout (-mno-ms-bitfields) and C++ ABI. Mesa takes
        # its POSIX paths here (DETECT_OS_UNIX), which assume that layout:
        # src/mesa/main/dlist.c:663-668 keeps `OpCode opcode:16` beside a
        # uint16_t only off Windows (STATIC_ASSERT(sizeof(Node) == 4) at 711),
        # and ENUM_PACKED (util/macros.h:331-335) packs enums under __GNUC__,
        # which the Microsoft layout ignores (u_prim.c:33 asserts a one-byte
        # enum pipe_prim_type). The module boundary (sdk/mesa/ciuki_mesa.h)
        # has no bit-fields or packed members, and i686 MinGW aligns 64-bit
        # members to 8 bytes as the Microsoft ABI does, so opengl32.dll
        # (built for i686-pc-windows-msvc) calls it with identical records
        # (tests/host/test_gallium_profiles.py checks the offsets).
        flags = ['--target=i686-pc-windows-gnu', '-mno-ms-bitfields', '-march=pentiumpro',
                 '-ffreestanding', '-fno-builtin', '-fno-stack-protector', '-mno-sse', '-mno-sse2', '-mno-mmx',
                 '-fno-vectorize', '-fno-slp-vectorize', '-fno-jump-tables', '-U_WIN32', '-U__WIN32__', '-UWIN32',
                 '-U__MINGW32__', '-U_WIN32_WINNT',
                 '-D__CIUKIOS__=1', '-DCIUKI_GALLIUM_PE=1', '-nostdinc']
        if cxx:
            flags += ['-nostdinc++', '-isystem', str(HERE / 'compat/cxx')]
        flags += ['-include', str(HERE / 'compat/pe/pe_config.h'),
                  '-isystem', str(HERE / 'compat/pe'), '-isystem', str(HERE / 'compat/ciuki'),
                  '-isystem', str(ROOT / 'sdk/mesa/compat-pe'),
                  '-isystem', str(ROOT / 'third_party/wine/mesa-headers'), '-isystem', resource_include()]
    else:
        raise ValueError(profile)
    if cxx:
        # Mesa's C++ uses neither exceptions nor RTTI (no throw/try/
        # dynamic_cast/typeid in the vendored units); the profiles have no
        # C++ runtime for them. Statics need no thread-safe guard: the
        # front end serializes the module (one GL call at a time).
        flags += ['-fno-exceptions', '-fno-rtti', '-fno-threadsafe-statics']
    return flags + prefix_map_flags() + ['-O2', '-g0' if profile == 'pe' else '-g']


def unit_flags(profile, flags):
    out = []
    for f in flags:
        if f in REMOVED_FLAGS:
            continue
        if f == '-O3':
            f = '-O2'
        if profile == 'pe' and f == '-fvisibility=hidden':
            continue
        out.append(f)
    return out


# ---- module links ----------------------------------------------------------
# The module boundary (doc 7.2): the cm_* functions of sdk/mesa/ciuki_mesa.h
# and the cm_device_* functions of sdk/mesa/device.h; the device registry and
# the families' staging buffer stay private, as in the host module.
PRIVATE_CM = {'cm_drivers', 'cm_device_staging'}


def exports(glue_archive):
    out = subprocess.run(['llvm-nm', '--defined-only', '--extern-only', '--format=just-symbols', str(glue_archive)],
                         check=True, capture_output=True, text=True).stdout.split()
    names = {n.lstrip('_') if n.startswith('_cm_') else n for n in out}
    return sorted(n for n in names if n.startswith('cm_') and n not in PRIVATE_CM)


def link_native(folder, glue, libraries):
    """ciuki-i686: one relocatable ELF object, the glue whole and every
    upstream archive member it reaches (lld -r resolves archives as a link
    does), whose only global definitions are the module boundary
    (llvm-objcopy --keep-global-symbols): native programs link it beside any
    other GL implementation without a symbol meeting another."""
    folder = Path(folder)
    module = folder / 'ciuki-gallium.o'
    staging = folder / 'ciuki-gallium.o.new'
    keep = folder / 'exports.txt'
    names = exports(glue)
    keep.write_text(''.join(n + '\n' for n in names))
    subprocess.run(['ld.lld', '-m', 'elf_i386', '-r', '-o', str(staging), '--whole-archive', str(glue),
                    '--no-whole-archive', '--start-group', *map(str, libraries), '--end-group'], check=True)
    subprocess.run(['llvm-objcopy', '--keep-global-symbols=' + str(keep), str(staging)], check=True)
    os.replace(staging, module)
    return module


MSVCRT_EXPORTS = ROOT / 'sdk/mesa/compat-pe/msvcrt-exports.json'
# The CiukiOS kernel32.dll functions the module's platform units import
# (sdk/win32/kernel32: core.c, condition.c, comm.c, time.c, files.c).
KERNEL32 = ['CloseHandle@4', 'CreateThread@24', 'DeleteCriticalSection@4', 'EnterCriticalSection@4',
            'ExitThread@4', 'GetCurrentProcessId@0', 'GetLastError@0', 'GetSystemTimeAsFileTime@4',
            'GetTickCount@0', 'GlobalMemoryStatus@4', 'InitializeConditionVariable@4',
            'InitializeCriticalSection@4', 'LeaveCriticalSection@4', 'QueryPerformanceCounter@4',
            'QueryPerformanceFrequency@4', 'SleepConditionVariableCS@12', 'Sleep@4', 'TlsAlloc@0',
            'TlsFree@4', 'TlsGetValue@4', 'TlsSetValue@8', 'TryEnterCriticalSection@4', 'VirtualAlloc@16',
            'VirtualFree@12', 'VirtualProtect@16', 'WaitForSingleObject@8', 'WakeAllConditionVariable@4',
            'WakeConditionVariable@4']


def import_library(folder, dll, names):
    definition = Path(folder) / (dll + '.def')
    definition.write_text('LIBRARY ' + dll + '.dll\nEXPORTS\n' + ''.join(' ' + n + '\n' for n in names))
    library = definition.with_suffix('.lib')
    subprocess.run(['llvm-dlltool', '-m', 'i386', '-k', '-d', str(definition), '-l', str(library)], check=True)
    return library


def _undefined_imports(objects):
    """C names (without the i386 leading underscore) the objects call or
    import: `_name` (a direct call, answered by the import library's thunk)
    and `__imp__name` (Wine's dllimport declarations)."""
    out = subprocess.run(['llvm-nm', '--undefined-only', '--format=just-symbols', *map(str, objects)],
                         check=True, capture_output=True, text=True).stdout.split()
    names = set()
    for n in out:
        if n.startswith('__imp__'):
            names.add(n[len('__imp__'):])
        elif n.startswith('_'):
            names.add(n[1:])
    return names


def link_pe(folder, glue, libraries, name='ciukigl-softpipe', dead_undefined=()):
    """pe: one PE DLL (lead decision D1) linked by lld in MinGW mode: the
    glue whole, the upstream archive members it reaches, msvcrt.dll for the
    C library (only names the existing msvcrt.dll exports:
    sdk/mesa/compat-pe/msvcrt-exports.json; the platform units define the
    rest) and kernel32.dll. Exports: the module boundary, by name, from a
    .def file. Base address 0x6A000000 (opengl32.dll is at 0x76000000).

    dead_undefined (fx-gpuhist round 22): symbol-name prefixes that the whole-archive glue may reference only from code
    /opt:ref removes (the ViRGE module's xmlconfig.o names Expat's XML_* functions, and the module links no Expat). A
    link whose only undefined symbols carry one of these prefixes is repeated with /force:unresolved; any other
    undefined symbol still fails the link, and the caller must prove from the map that no live code names them."""
    folder = Path(folder)
    names = exports(glue)
    allowed = set(json.loads(MSVCRT_EXPORTS.read_text())['exports'])
    members = folder / 'link-closure'
    # The imports of every member that can join the link: what msvcrt.dll
    # exports goes into its import library; anything else stays undefined
    # and the link reports it (a name the platform units must define).
    wanted = _undefined_imports([glue, *libraries])
    crt = sorted(n for n in wanted if '@' not in n and n in allowed)
    k32 = sorted(n for n in wanted if '@' in n and n[0].isupper())
    unknown = [n for n in k32 if n not in KERNEL32]
    if unknown:
        raise ValueError('kernel32 imports outside the reviewed list: ' + ', '.join(unknown))
    msvcrt = import_library(folder, 'msvcrt', crt)
    kernel32 = import_library(folder, 'kernel32', KERNEL32)
    definition = folder / (name + '.def')
    definition.write_text('LIBRARY ' + name + '.dll\nEXPORTS\n' + ''.join(' ' + n + '\n' for n in names))
    image = folder / (name + '.dll')
    staging = folder / (name + '.dll.new')
    cmd = ['lld-link', '-lldmingw', '/machine:x86', '/dll', '/entry:CgDllMain@12', '/nodefaultlib', '/safeseh:no',
           '/timestamp:0', '/incremental:no', '/opt:ref', '/base:0x6A000000', '/subsystem:windows,4.0',
           '/osversion:4.0', '/def:' + str(definition), '/out:' + str(staging), '/map:' + str(folder / (name + '.map')),
           '/wholearchive:' + str(glue), *map(str, libraries), str(msvcrt), str(kernel32)]
    result = subprocess.run(cmd, capture_output=True, text=True)
    if result.returncode and dead_undefined:
        undefined = set(re.findall(r'undefined symbol: (\S+)', result.stdout + result.stderr))
        if undefined and all(any(n.lstrip('_').startswith(p) for p in dead_undefined) for n in undefined):
            result = subprocess.run(cmd + ['/force:unresolved'], capture_output=True, text=True)
    if result.returncode:
        raise RuntimeError('PE link failed:\n' + result.stdout[-6000:] + result.stderr[-6000:])
    os.replace(staging, image)
    return image
