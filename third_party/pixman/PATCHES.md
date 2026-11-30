# Native fixed-point transform view (fx-r300 continuation round 5)

`pixman-matrix.c` is unmodified pixman 0.46.4, retrieved through the
[read-only upstream mirror](https://github.com/X11Libre/mirror.fdo.pixman/blob/pixman-0.46.4/pixman/pixman-matrix.c).
Tag object `3f63e263be9e7c17962918f9372600b5668b6856` points to release
commit `9cc163c9da0fb4da430641715313d95a6ec466d9`. The file's Git blob is
`da5209cbeeb3aab34ffc6a0e3538d4a4a08d2e54`, SHA-256
`3b15051488f396aa7c327b80eb60c119f78819582e0592820d329c80e2cf855f`.
Its header carries Keith Packard's permissive notice. Existing COPYING
and region sources are unchanged; the mirror's tagged region32 file has
the same Git blob as the previously imported file. The existing release
archive pin remains in README.md. No new archive or version was selected.

- **M1**: xddx/generate.py emits the original copyright/permission notice,
  pixman_transform_point and its six-function integer helper closure into
  xddx/gen/pixman-matrix.c.inc, with original line labels and a source hash
  check. No arithmetic or control flow is patched. PIXMAN_EXPORT becomes
  static in the including translation unit. Continuation round 7 additionally
  selects the original `pixman_f_transform_point` for the shared native CRTC
  cursor position path; the kernel uses its existing private soft-float
  runtime. No unrelated transform/image routines are selected.
- **M2** (continuation round 7): the floating helper's zero-denominator guard
  also checks that all three homogeneous row sums are finite before division.
  Otherwise a denominator overflow could silently become a finite zero
  position. Arithmetic, traversal and ordinary division are unchanged.
- xddx/transform.c supplies private integer records/constants, the inline
  macro and the release-profile assertion header. All native 16.16 inputs
  satisfy upstream's 31.16 preconditions. The existing NDEBUG release
  profile has no abort/panic service. The wrapper refuses NULL records,
  copies matching fields without incompatible pointer casts and preserves
  upstream output-on-failure behavior. The server builds this unit once;
  no region/compositor or Gallium library receives new global symbols.

The native double-position wrapper copies the matching matrix fields and
uses upstream `floor(v + 0.5)` cursor rounding, checking finite values and
integer range before conversion. Both output coordinates commit together.
The independent rational oracle covers 20,000 projective matrices, integer
endpoints/ties and nonfinite/overflow boundaries. Ordinary fixed Render
point semantics and the 104,106-check integer oracle remain unchanged.

The unit selects NDEBUG for the imported view in host builds too (other
host code and the independent test keep assertions). Upstream's debug
divider assertion requires a magnitude strictly below 2^48, although a
negative exact-power-of-two divisor can reach 2^48 and the algorithm
handles that endpoint. The rational boundary test covers it with ASan and
UBSan enabled. No arithmetic or sanitizer check is disabled or changed.

The raw server/DDX/module and sibling-library nm/link gates check external
definitions before symbol localization. The independent host rational
oracle uses 128-bit arithmetic only in the test, never in production.

## Shared RandR composition (fx-r300 continuation round 8)

The original matrix file and release pin remain unchanged. M1 additionally
selects the complete helper closure used by server 1.7.7 rrtransform.c:
fixed/floating identity, multiplication, rotate, scale, translate, identity
comparison, fixed/floating conversion and floating inversion. M3 maps the
matrix types to the single native PictTransform/pict_f_transform records;
there are no incompatible-pointer casts or duplicate libraries. Selected
functions have static linkage. The existing shared soft-float runtime serves
them in i686 builds. No image/compositing functions are selected.

- **M4** widens `within_epsilon`'s subtraction to int64_t before absolute
  value. Full-range 16.16 coefficients can otherwise overflow subtraction.
- **M5** checks finiteness before fixed conversion. The private floor helper
  implements the same floor for this routine's checked, integer-bounded
  input interval, avoiding an extra baseline libm dependency.

The native checked composition reconstructs the client floating matrix and
inverse from its fixed coefficients, validates geometry/rotation, and commits
all outputs together. A singular client, nonfinite inverse, or a fixed matrix
whose homogeneous rescale lost rank is refused without publication. This
last case is a representability failure, not successful shadow admission.
RRTransformCompute retains the upstream classification ABI and optional
outputs; a failed checked composition latches the ordinary server fault.
The direct CRTC caller consumes the checked result instead.

# Whole library for the X server's Render compositor (fx-r300 continuation 16)

No change. The 32 library units of pixman 0.46.4 (`pixman/meson.build`
`pixman_files`) and its test programs are compiled from the pinned archive
(`pixman-0.46.4.tar.xz`, extracted at build time by
`src/kernel/drivers/video/xddx/pixman_build.py`) byte for byte. The only
inputs CiukiOS writes are the two files upstream's meson build generates:
`pixman-config.h`, whose answers are those of `meson.build`'s probes with every
SIMD option disabled (listed one by one in `HOST_I386_CONFIG`), and
`pixman-version.h`, from `pixman-version.h.in` with the release version.

# Listed changes for the kernel profile (fx-r300 continuation 17, lead decision 4)

Both changes apply with `--fuzz=0` to generated copies under
`build/external/pixman-0.46.4-ciuki/pixman` (`pixman_build.py PATCHES`,
`patched`); the pinned archive stays byte for byte. Both profiles compile the
patched copies, so upstream's 35 test programs run against them in the plain
and sanitized host tiers, and against the soft-float kernel objects in the
kernel tier (`tests/host/test_xddx_pixman.py`). `pixman-region16.c` has no hunk;
it is copied unchanged beside the patched `pixman-region.c` that it includes,
so the three region instantiations use the same file.

- **C1** (`patches/C1-general-heap-scanline.patch`, `pixman-general.c`):
  `general_composite_rect` (`pixman-general.c:127-238`) keeps a
  `3 * SCANLINE_BUFFER_LENGTH` (24 KiB) scanline buffer on the stack and takes
  `pixman_malloc_ab_plus_c` only for wider rows. Its 24,836-byte frame exceeds
  the kernel's 4 KiB frame limit, which the build enforces as an error. C1
  removes the stack buffer: every call takes upstream's own heap path
  (allocation, zero fill, the same 16-byte alignment of the three buffers,
  `free` at the end); an allocation failure returns without compositing, as
  upstream's heap path does. The arithmetic, iteration and combiners are
  unchanged.
- **C2** (`patches/C2-double-to-int64.patch`): clang cannot lower a `double`
  to 64-bit integer conversion (`fptosi double to i64`, also its
  `-ftrapping-math` constrained form) for i686 without x87: the backend aborts
  with "Do not know how to soften this operator's operand" (reduced with
  llvm-reduce to that single instruction; `-msoft-float` does not avoid it).
  Thirty such conversions exist in the library:
  - `pixman-linear-gradient.c` 4 (`linear_get_scanline`: `t`, the
    `(pixman_fixed_32_32_t)(inc * width)` test, `next_inc`, and the projective
    `write_pixel` argument);
  - `pixman-radial-gradient.c` 6 (`radial_write_color`'s `write_pixel`
    arguments `t`, `t0`, `t1`);
  - `pixman-region.c` 12 explicit `(overflow_int_t)(...)` casts of doubles in
    `_translatef` and 8 implicit `primitive_t` -> `overflow_int_t` assignments
    in `_translate`, which are double -> int64 only in `pixman-region64f.c`
    (and the casts double -> int64 in `pixman-region32.c` and
    `pixman-region64f.c`, where `overflow_int_t` is `int64_t`; in
    `pixman-region16.c` it is `int32_t` and nothing changes).
  Each goes through `PIXMAN_CIUKI_DOUBLE_TO_INT64` (directly, or through
  `PIXMAN_CIUKI_OVERFLOW_INT` / `PIXMAN_CIUKI_PRIMITIVE_OVERFLOW_INT`, which
  the 64-bit region instantiations define). The default is the C conversion
  itself, so the host profiles compile exactly upstream's semantics; the
  kernel profile's `pixman-config.h` maps it to the shared soft-float
  runtime's `__fixdfdi` (`xddx/softfloat.c ciuki_sf_to_int64`: truncation
  toward zero; a NaN or out-of-range value, undefined in C, gives the x86
  integer-indefinite value INT64_MIN, as the host's conversion does).
  `-Wfloat-conversion` reports no remaining double -> int64 conversion in the
  library units.

The kernel profile's other inputs are CiukiOS files, not changes to pixman:
the generated `pixman-config.h` (`KERNEL_CONFIG`, `KERNEL_PLATFORM`), an empty
generated `time.h` (`pixman-private.h:26`), and `xddx/pixman_glue.c`.

# CRTC rotation bounds (fx-r300 continuation 20, pixman step 4)

The original matrix file and release pin remain unchanged. M1 additionally
selects `pixman_transform_bounds` and `pixman_f_transform_bounds`, which
X.Org 1.7.7's `xf86Rotate.c` uses for the shadow's damage and redisplay
boxes; M3 maps `struct pixman_box16` to the native `BoxRec` (same layout,
four int16 members). transform.c supplies pixman.h's `pixman_fixed_e`,
`pixman_fixed_1_minus_e`, `pixman_fixed_to_int`, `pixman_fixed_floor` and
`pixman_fixed_ceil` (pixman.h 125-135) and a private `ceil` beside the
private `floor`. No arithmetic or control flow is patched. The exported
`xddx_f_transform_bounds`/`xddx_transform_bounds` first transform the four
corners and refuse (box unchanged) non-finite results or corners whose
floor/ceiling leave [-32768, 32767]: the upstream bodies convert those to
`int` and store them in an int16 box, which would be undefined (C99
6.3.1.4) or truncated. With those inputs the private floor/ceil helpers are
exact. Host evidence: tests/host/xddx_render_test.c (bounds section and
every rotation, -m32, ASan/UBSan).
