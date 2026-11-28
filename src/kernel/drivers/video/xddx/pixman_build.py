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

The archive's SHA-256 is pinned (third_party/pixman/README.md); nothing is
patched. Profiles:

  host-i386   the host oracle (tests/host/test_xddx_pixman.py): what meson's
              probes answer for clang -m32 on Linux glibc (config_h below),
              with upstream's own test programs (test/meson.build `tests`).

The kernel profile (soft-float, no TLS/pthreads, the server's allocator) is
the next step of 21.25; its configuration answers differ only in the probes
that describe the platform, never in the SIMD options.
"""
from pathlib import Path
import hashlib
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
    if profile != 'host-i386':
        raise ValueError('unknown pixman profile ' + profile)
    return ''.join(f'#define {k} {v}\n' for k, v in HOST_I386_CONFIG)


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
    output) and pixman-version.h under folder/gen; returns the include
    flags (gen, then pixman/, as meson's build and source dirs)."""
    gen = Path(folder) / 'gen'
    gen.mkdir(parents=True, exist_ok=True)
    for name, text in (('pixman-config.h', config_h(profile)), ('pixman-version.h', version_h(top))):
        path = gen / name
        if not path.is_file() or path.read_text() != text:
            path.write_text(text)
    return ['-I', str(gen), '-I', str(Path(top) / 'pixman')]
