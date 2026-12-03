# pixman region code (X11 regions)

The desktop compositor (`apps/desktop/compositor.c`) keeps its damage and
clip regions with the region algorithms of the X11 sample server as
maintained in pixman (f2-95, lead amendment of 2026-10-22).

F2-98b also uses this exact region implementation in NetSurf's private
surface transport (`sdk/netsurf/port/surface.c`) to retain separate invalid
rectangles. The compositor keeps its existing fixed pool; the browser uses
ordinary allocation and releases the region after publication or resize.
Its build fingerprints these files and installs `COPYING` as `pixman.txt`.

Upstream release: pixman **0.46.4**, archive
<https://www.cairographics.org/releases/pixman-0.46.4.tar.xz>

| Item | SHA-256 |
| --- | --- |
| `pixman-0.46.4.tar.xz` (archive) | `a098c33924754ad43f981b740f6d576c70f9ed1006e12221b1845431ebce1239` |
| `pixman-region.c` (unmodified) | `d1b9ed3adfbc7565eda1c18e00490bc705b0d8fbe595c869827dfbf0487429e4` |
| `pixman-region32.c` (unmodified) | `cac3e594acfd346b5d8bf0a842d54a48d70b424454959e90bfb6b7882bcbecdf` |
| `pixman-matrix.c` (unmodified; native X server transform helpers) | `3b15051488f396aa7c327b80eb60c119f78819582e0592820d329c80e2cf855f` |
| `COPYING` (unmodified) | `fac9270f0987b96ff4533fca3548c633e02083cbba4a0172a3b149b2e4019793` |

The archive's SHA-512 matched upstream's published
`pixman-0.46.4.tar.xz.sha512`
(`83b133e7969ba34f883f4e08dcc5d388c4397f43ce836c191c05945fe77c16ff501d531600780c12678a0d08105828a6bdeff2156b63f9c1a84087bc7f40ae9f`)
when it was downloaded on 2026-10-22.

Files:

- `pixman-region.c`, `pixman-region32.c`: upstream, byte for byte. The
  region code descends from the X11 sample server's `miregion.c` (The Open
  Group, Digital Equipment Corporation, Keith Packard; notices in the file).
- `COPYING`: upstream licence and copyright list (MIT and the X11 notices).
- `pixman-private.h`: **not upstream**. A CiukiOS header that supplies only
  what the two files above need: the 32-bit region types copied from
  upstream `pixman.h`, the assertion macros of upstream `pixman-private.h`,
  the `_pixman_log_error` message of upstream `pixman-utils.c`, `MIN`/`MAX`,
  the little-endian `SCREEN_SHIFT_*` macros and stand-ins for the a1-image
  accessors of `pixman_region32_init_from_image`. It gives every region
  function internal linkage, so only the functions the compositor calls are
  compiled: the floating-point entry points and the bitmap converter are
  never emitted and the integer-only compositor audit of
  `apps/desktop/build_desktop.py` still applies.
  Upstream defines `pixman_region32_print` without `PIXMAN_EXPORT`; a prior
  `static` declaration in this header gives it internal linkage as well
  (C11 6.2.2p4). Without it, NetSurf (which links libdeskui with the
  compositor's copy and its own surface copy) failed with a duplicate symbol
  (lead fix 2026-10-23 after the f2-98a/f2-98b merges).

The native X server also uses the selected integer point-transform closure
and the native cursor's homogeneous floating-point helper, plus the
fixed/floating composition and inversion closure for the pinned RandR
transform service, from `pixman-matrix.c` (private software floating-point
runtime in the kernel).
See [PATCHES.md](PATCHES.md) for its exact release
tag/blob provenance, generated selection and private linkage. The region
consumers and their existing headers are unchanged.

Not taken: pixman's image, compositing and fast-path code
(`pixman-fast-path.c`, `pixman-mmx.c`, `pixman-sse2.c` and the
implementation dispatch). See `docs/design/desktop-rendering-architecture.md`
(f2-95) for the reasons and the measured gap.

## The whole library for the X server's Render compositor (fx-r300 continuation 16)

The release archive itself is now kept here: `pixman-0.46.4.tar.xz`, the
archive pinned above (SHA-256
`a098c33924754ad43f981b740f6d576c70f9ed1006e12221b1845431ebce1239`,
downloaded again from <https://www.cairographics.org/releases/pixman-0.46.4.tar.xz>
on 2026-11-28 and checked against that pin). The shared X server's
compositor recipe, `src/kernel/drivers/video/xddx/pixman_build.py`, checks
the hash and extracts the release's `pixman/` and `test/` trees at build
time. It takes every unit of upstream's library target (the 32 files of
`pixman/meson.build` `pixman_files`) unmodified, with upstream's meson
configuration and every SIMD option disabled.
`tests/host/test_xddx_pixman.py` runs upstream's own 35 test programs
against it. Design: `docs/design/f7-family-radeon-r300.md` 21.25. The
desktop compositor's region copy above, and the decision not to take the
image code for it, are unchanged.

Continuation 17 (lead decisions 2 and 4, 2026-11-28): the archive stays here,
and two listed changes (`patches/C1-general-heap-scanline.patch`,
`patches/C2-double-to-int64.patch`, PATCHES.md) apply to generated copies of
six files at build time so that the kernel profile of the shared X server
compiles under the kernel's 4 KiB frame limit and soft-float flags (design
21.27). The archive is unchanged.

| Listed change | SHA-256 |
| --- | --- |
| `patches/C1-general-heap-scanline.patch` | `d7b454810ae9c38348fef0ce369ce497387f58a0c7e31f82f83c2f699147f851` |
| `patches/C2-double-to-int64.patch` | `b4ec78734cd45aca0e2a6d60cb36f59432bb55a91f25a501f14a6dee65fe8465` |
