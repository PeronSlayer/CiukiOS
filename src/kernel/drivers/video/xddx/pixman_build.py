#!/usr/bin/env python3
"""pixman 0.46.4, the whole library, for the shared X server's Render
compositor (fx-r300 continuation 16; docs/design/f7-family-radeon-r300.md
21.25). SPDX-License-Identifier: MIT

X.Org 1.7.7 composites through pixman (fb/fbpict.c fbComposite ->
pixman_image_composite; hw/xfree86/modes/xf86Rotate.c xf86RotateCrtcRedisplay
-> CompositePicture). Driver rule 3 asks for the whole library, so this recipe
takes every unit of upstream's own library target (pixman/meson.build
`pixman_files`, 32 units) from the pinned release archive, unmodified, with
the configuration upstream's meson.build gives:

  meson setup -Dmmx=disabled -Dsse2=disabled -Dssse3=disabled -Dvmx=disabled
              -Darm-simd=disabled -Dneon=disabled -Da64-neon=disabled
              -Dmips-dspr2=disabled -Drvv=disabled -Dloongson-mmi=disabled
              -Dopenmp=disabled -Dgtk=disabled -Dlibpng=disabled
              -Dtimers=false -Dgnuplot=false

Every SIMD implementation is a meson option (meson.options); with all of them
disabled pixman runs its generic C implementations (pixman-general.c,
pixman-fast-path.c, pixman-noop.c) selected by pixman-implementation.c, as on
any processor without them. The CiukiOS kernel compiles no SIMD code
(build_kernel.py), and the i686 baseline (docs/design/hardware-baseline.md)
has no SSE2 guarantee.

The archive's SHA-256 is pinned (third_party/pixman/README.md). Continuation
17 carries two listed changes (third_party/pixman/PATCHES.md, PATCHES below),
applied with --fuzz=0 to generated copies of three units in both profiles:
C1, general_composite_rect always takes upstream's own heap path for its
scanline buffer (the kernel's 4 KiB frame limit), and C2, the thirty
double -> 64-bit integer conversions of the gradient and region units go
through PIXMAN_CIUKI_DOUBLE_TO_INT64 (the C conversion itself unless the
configuration names a routine). Profiles:

  host-i386   the host oracle (tests/host/test_xddx_pixman.py): what meson's
              probes answer for clang -m32 on Linux glibc (config_h below),
              with upstream's own test programs (test/meson.build `tests`).
  kernel      the shared X server's profile (design 21.27, kernel_units):
              the kernel's soft-float i686 flags, PIXMAN_NO_TLS, no
              pthreads/constructors/__float128, -fwrapv, NDEBUG, the server's
              allocator and the platform glue of xddx/pixman_glue.c. Its
              configuration answers differ only in the probes that describe
              the platform, never in the SIMD options.
"""
from pathlib import Path
import hashlib
import runpy
import shutil
import subprocess
import tarfile

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[4]
ARCHIVE = ROOT / 'third_party/pixman/pixman-0.46.4.tar.xz'
ARCHIVE_SHA256 = 'a098c33924754ad43f981b740f6d576c70f9ed1006e12221b1845431ebce1239'
VERSION = '0.46.4'
TOP = 'pixman-' + VERSION

# pixman/meson.build pixman_files (0.46.4), in upstream's order.
LIBRARY = ('pixman.c', 'pixman-access.c', 'pixman-access-accessors.c', 'pixman-arm.c', 'pixman-bits-image.c',
           'pixman-combine32.c', 'pixman-combine-float.c', 'pixman-conical-gradient.c', 'pixman-edge.c',
           'pixman-edge-accessors.c', 'pixman-fast-path.c', 'pixman-filter.c', 'pixman-glyph.c',
           'pixman-general.c', 'pixman-gradient-walker.c', 'pixman-image.c', 'pixman-implementation.c',
           'pixman-linear-gradient.c', 'pixman-matrix.c', 'pixman-mips.c', 'pixman-noop.c', 'pixman-ppc.c',
           'pixman-radial-gradient.c', 'pixman-region16.c', 'pixman-region32.c', 'pixman-region64f.c',
           'pixman-riscv.c', 'pixman-solid-fill.c', 'pixman-timer.c', 'pixman-trap.c', 'pixman-utils.c',
           'pixman-x86.c')

# test/meson.build `tests` (0.46.4), in upstream's order; thread-test is
# added there when pthreads are found (they are, for the host oracle).
TESTS = ('oob-test', 'infinite-loop', 'trap-crasher', 'fence-image-self-test', 'region-translate-test',
         'fetch-test', 'a1-trap-test', 'prng-test', 'radial-invalid', 'pdf-op-test', 'region-test',
         'region-fractional-test', 'combiner-test', 'scaling-crash-test', 'alpha-loop', 'scaling-helpers-test',
         'rotate-test', 'alphamap', 'gradient-crash-test', 'pixel-test', 'matrix-test', 'filter-reduction-test',
         'composite-traps-test', 'region-contains-test', 'glyph-test', 'solid-test', 'stress-test', 'cover-test',
         'blitters-test', 'affine-test', 'scaling-test', 'composite', 'tolerance-test', 'neg-stride-test',
         'thread-test')
TEST_TIMEOUT = 120          # test/meson.build: timeout : 120
TEST_UTILS = ('utils/utils.c', 'utils/utils-prng.c')   # test/utils/meson.build libtestutils

# meson.build add_project_arguments (the ones clang supports), the
# -Wno-unused-local-typedefs probe, default_options c_std=gnu99 and
# buildtype=debugoptimized (-O2 -g), and -DHAVE_CONFIG_H.
PROJECT_FLAGS = ['-std=gnu99', '-O2', '-g', '-Wdeclaration-after-statement', '-fno-strict-aliasing',
                 '-fvisibility=hidden', '-Wundef', '-ftrapping-math', '-Wno-unused-local-typedefs',
                 '-DHAVE_CONFIG_H']

# What meson.build's probes answer for clang -m32 on Linux glibc with the
# options above (each line cites its probe). USE_* SIMD macros are absent:
# their options are disabled, and meson sets them only for an enabled one.
HOST_I386_CONFIG = (
    ('USE_GCC_INLINE_ASM', '1'),          # gnu-inline-asm=auto, cc.compiles(asm): yes
    ('HAVE_PTHREADS', '1'),               # dependency('threads') and pthread.h
    ('HAVE_SIGACTION', '1'), ('HAVE_ALARM', '1'), ('HAVE_MPROTECT', '1'), ('HAVE_GETPAGESIZE', '1'),
    ('HAVE_MMAP', '1'), ('HAVE_GETTIMEOFDAY', '1'), ('HAVE_POSIX_MEMALIGN', '1'),   # funcs; no getisax
    ('HAVE_FEENABLEEXCEPT', '1'), ('HAVE_FEDIVBYZERO', '1'),
    ('HAVE_SYS_MMAN_H', '1'), ('HAVE_FENV_H', '1'), ('HAVE_UNISTD_H', '1'),
    ('TLS', '__thread'),                  # tls=auto: 'int __thread foo;' compiles
    ('TOOLCHAIN_SUPPORTS_ATTRIBUTE_CONSTRUCTOR', '1'), ('TOOLCHAIN_SUPPORTS_ATTRIBUTE_DESTRUCTOR', '1'),
    ('HAVE_FLOAT128', '1'),               # clang -m32 links __float128 arithmetic (libgcc)
    ('HAVE_BUILTIN_CLZ', '1'),            # cc.has_function('clz'): meson tries __builtin_clz
    ('HAVE_GCC_VECTOR_EXTENSIONS', '1'),
    ('SIZEOF_LONG', '4'),
    ('PACKAGE', '"foo"'),                 # "Required to make pixman-private.h"
)


# Listed changes (third_party/pixman/PATCHES.md C1, C2), each applied with
# --fuzz=0 to a generated copy of its units under
# build/external/pixman-0.46.4-ciuki/pixman; the pinned archive stays intact.
PATCH_DIR = ROOT / 'third_party/pixman/patches'
PATCHES = {'C1-general-heap-scanline.patch': ('pixman-general.c',),
           'C2-double-to-int64.patch': ('pixman-linear-gradient.c', 'pixman-radial-gradient.c', 'pixman-region.c',
                                        'pixman-region32.c', 'pixman-region64f.c')}
PATCHED_UNITS = {unit: name for name, units in PATCHES.items() for unit in units}
# pixman-region.c is not a unit of its own: pixman-region16/32/64f.c include
# it with their types. pixman-region16.c (no hunk) is copied unchanged beside
# the patched copy so that all three instantiate the same file.
INCLUDED = ('pixman-region.c',)
COPIED = ('pixman-region16.c',)

# The kernel profile's configuration (pixman-config.h): meson.build's probes
# answered for the kernel's freestanding i686 target. Absent against
# HOST_I386_CONFIG: pthreads and the libc probes (sigaction, alarm, mprotect,
# getpagesize, mmap, gettimeofday, posix_memalign, fenv; used only by the
# test utilities), TLS (PIXMAN_NO_TLS instead: pixman-compiler.h 108-130, the
# server runs pixman in one execution context), the constructor/destructor
# attributes (the kernel runs no constructors: get_implementation then
# chooses lazily, pixman-private.h 817-825), __float128 and the vector
# extensions (the kernel has no __float128 runtime; neither is used by the
# library units).
KERNEL_CONFIG = (
    ('USE_GCC_INLINE_ASM', '1'),          # the compiler accepts GNU inline asm (unused without SIMD)
    ('PIXMAN_NO_TLS', '1'),               # meson.build: tls=disabled defines PIXMAN_NO_TLS
    ('HAVE_BUILTIN_CLZ', '1'),
    ('SIZEOF_LONG', '4'),
    ('PACKAGE', '"foo"'),
)
# The platform part of the kernel profile's pixman-config.h: the X server's
# allocator (xddx/xserver.c xddx_malloc family, the heap a server process
# returns when it ends), pixman-implementation.c's malloc bound to the
# never-freed implementation pool (xddx/pixman_glue.c explains why), the
# glue's messages/getenv/strchr, and C2's conversion routine (the shared
# soft-float runtime's __fixdfdi, xddx/softfloat.c).
KERNEL_PLATFORM = """\
/* CiukiOS kernel profile (fx-r300 continuation 17, design 21.27) */
#include <stddef.h>
void *xddx_malloc(size_t);
void *xddx_calloc(size_t, size_t);
void *xddx_realloc_c(void *, size_t);
void xddx_free(void *);
void *xddx_pixman_implementation_alloc(size_t);
int xddx_pixman_fprintf(void *, const char *, ...);
int xddx_pixman_printf(const char *, ...);
char *xddx_pixman_getenv(const char *);
char *xddx_pixman_strchr(const char *, int);
long long __fixdfdi(double);
#ifdef PIXMAN_CIUKI_IMPLEMENTATION_UNIT
#define malloc(n) xddx_pixman_implementation_alloc(n)
#else
#define malloc(n) xddx_malloc(n)
#endif
#define calloc(n, s) xddx_calloc((n), (s))
#define realloc(p, n) xddx_realloc_c((p), (n))
#define free(p) xddx_free(p)
#define fprintf xddx_pixman_fprintf
#define printf xddx_pixman_printf
#define stderr ((void *)0)
#define getenv(n) xddx_pixman_getenv(n)
#define strchr(s, c) xddx_pixman_strchr((s), (c))
#define PIXMAN_CIUKI_DOUBLE_TO_INT64(d) __fixdfdi(d)
"""
# pixman-private.h:26 includes <time.h>; nothing of it is used without
# PIXMAN_TIMERS (meson's timers=false), and the server's C library subset has
# no such header. The kernel profile's generated folder provides an empty one.
KERNEL_TIME_H = '/* pixman-private.h:26 includes <time.h>; the kernel profile (timers=false) uses nothing from it. */\n'
GLUE = HERE / 'pixman_glue.c'
RENDER_BRIDGE = HERE / 'render_pixman.c'


def sha256(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def extract(dest):
    """The release tree under dest/pixman-0.46.4 (pixman/ and test/ only),
    after checking the archive's pinned hash. Members are taken by exact
    name: no absolute path, link or parent reference is written."""
    dest = Path(dest)
    got = sha256(ARCHIVE)
    if got != ARCHIVE_SHA256:
        raise ValueError(f'{ARCHIVE}: SHA-256 {got}, pinned {ARCHIVE_SHA256}')
    top = dest / TOP
    stamp = top / '.extracted'
    if stamp.is_file() and stamp.read_text() == ARCHIVE_SHA256:
        return top
    with tarfile.open(ARCHIVE, 'r:xz') as tar:
        for member in tar.getmembers():
            name = member.name
            parts = Path(name).parts
            if (not member.isfile() or len(parts) < 3 or parts[0] != TOP or parts[1] not in ('pixman', 'test')
                    or '..' in parts or Path(name).is_absolute()):
                continue
            target = dest / Path(*parts)
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes(tar.extractfile(member).read())
    stamp.write_text(ARCHIVE_SHA256)
    return top


def config_h(profile='host-i386'):
    if profile == 'host-i386':
        return ''.join(f'#define {k} {v}\n' for k, v in HOST_I386_CONFIG)
    if profile == 'kernel':
        return ''.join(f'#define {k} {v}\n' for k, v in KERNEL_CONFIG) + KERNEL_PLATFORM
    raise ValueError('unknown pixman profile ' + profile)


def patch_part(text, rel):
    """The hunks of one file of a unified diff (its '--- a/<rel>' header to
    the next file header)."""
    lines = text.splitlines(keepends=True)
    start = lines.index(f'--- a/{rel}\n')
    end = next((i for i in range(start + 2, len(lines)) if lines[i].startswith('--- a/')), len(lines))
    return ''.join(lines[start:end])


def patched(top, unit):
    """A listed unit's generated copy (C1/C2), refreshed when the pinned
    source or its hunks change."""
    top = Path(top)
    source = top / 'pixman' / unit
    base = top.parent / (TOP + '-ciuki')
    dest = base / 'pixman' / unit
    part = patch_part((PATCH_DIR / PATCHED_UNITS[unit]).read_text(), 'pixman/' + unit)
    digest = hashlib.sha256(source.read_bytes() + part.encode()).hexdigest()
    stamp = dest.with_suffix('.stamp')
    if not dest.is_file() or not stamp.is_file() or stamp.read_text() != digest:
        dest.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(source, dest)
        subprocess.run(['patch', '--batch', '--fuzz=0', '-p1'], input=part.encode(), cwd=base, check=True,
                       capture_output=True)
        stamp.write_text(digest)
    return dest


def copied(top, unit):
    """A unit without hunks placed beside the patched files it includes."""
    source = Path(top) / 'pixman' / unit
    dest = Path(top).parent / (TOP + '-ciuki') / 'pixman' / unit
    if not dest.is_file() or dest.read_bytes() != source.read_bytes():
        dest.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(source, dest)
    return dest


def library_sources(top):
    """The 32 units in upstream's order, the listed ones as patched copies
    (the included pixman-region.c refreshed first)."""
    for unit in INCLUDED:
        patched(top, unit)
    return [patched(top, unit) if unit in PATCHED_UNITS else copied(top, unit) if unit in COPIED
            else Path(top) / 'pixman' / unit for unit in LIBRARY]


def version_h(top):
    """pixman/pixman-version.h from pixman-version.h.in, as meson's
    configure_file with version_conf (meson.build:592-596)."""
    text = (Path(top) / 'pixman/pixman-version.h.in').read_text()
    major, minor, micro = VERSION.split('.')
    for key, value in (('PIXMAN_VERSION_MAJOR', major), ('PIXMAN_VERSION_MINOR', minor),
                       ('PIXMAN_VERSION_MICRO', micro)):
        text = text.replace('@' + key + '@', value)
    if '@' in text.replace('@cworth.org', ''):
        raise ValueError('pixman-version.h.in: unexpanded substitution')
    return text


def generate(folder, top, profile='host-i386'):
    """Write pixman-config.h (pixman/meson.build:21-24 configure_file
    output) and pixman-version.h under folder/gen (and, for the kernel
    profile, the empty time.h); returns the include flags (gen, then
    pixman/, as meson's build and source dirs)."""
    gen = Path(folder) / 'gen'
    gen.mkdir(parents=True, exist_ok=True)
    files = [('pixman-config.h', config_h(profile)), ('pixman-version.h', version_h(top))]
    if profile == 'kernel':
        files.append(('time.h', KERNEL_TIME_H))
    for name, text in files:
        path = gen / name
        if not path.is_file() or path.read_text() != text:
            path.write_text(text)
    return ['-I', str(gen), '-I', str(Path(top) / 'pixman')]


def kernel_flags(frame_limit, folder, top):
    """What the kernel compiles each unit with after its CFLAGS
    (scripts/build_kernel.py): the server's dialect and frame-limit error
    (xddx/build.py flags), one section per function/object, upstream's
    project arguments that matter for code (-fno-strict-aliasing,
    -fvisibility=hidden, -ftrapping-math), -fwrapv (pixman's 16.16
    arithmetic wraps by design, design 21.25), NDEBUG (the server's release
    profile, libc/assert.h), then the generated folder, pixman/ and the
    server's freestanding include set."""
    X = runpy.run_path(str(HERE / 'build.py'))
    return [*X['flags'](frame_limit), *X['SECTION_FLAGS'], '-fno-strict-aliasing', '-fvisibility=hidden',
            '-ftrapping-math', '-fwrapv', '-DNDEBUG', *generate(folder, top, 'kernel'), *X['server_includes']()]


def kernel_units(frame_limit, folder, external=None):
    """(source, arguments after the kernel's CFLAGS) for the 32 library
    units and the glue, the kernel profile of the shared X server
    (xddx/build.py server_library_units; build_kernel.py compiles them with
    the server). pixman-implementation.c alone binds malloc to the
    implementation pool (KERNEL_PLATFORM)."""
    top = extract(external or ROOT / 'build/external')
    flags = kernel_flags(frame_limit, folder, top)
    units = []
    for source in library_sources(top):
        extra = ['-DPIXMAN_CIUKI_IMPLEMENTATION_UNIT'] if source.name == 'pixman-implementation.c' else []
        units.append((source, [*flags, *extra]))
    units.append((GLUE, flags))
    # fx-r300 continuation 20: fbComposite's pixman half (render_pixman.c,
    # design 21.31), compiled with pixman's headers like the glue.
    units.append((RENDER_BRIDGE, flags))
    return units
