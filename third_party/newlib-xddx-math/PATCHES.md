No upstream file is modified. The math configuration selects IEEE binary64 little-endian and the original fdlibm algorithms. The kernel has no errno or FPU exception state; overflow and underflow helpers return the IEEE result. pow is the IEEE core without the userspace errno wrapper. All symbols are localized inside the family object.

## e_log.c (fx-ddxintel) and the single import (fx-xddxinteg)

`newlib/libm/math/e_log.c` (Sun Microsystems notice retained) is the i810
PLL's `log`, byte for byte from the same archive (SHA-256 in SHA256SUMS). It
compiles like the other sources here, with `src/kernel/drivers/video/xddx/math/include`
selecting `__OBSOLETE_MATH` and the pristine `common/fdlibm.h`; the private
entry `src/kernel/drivers/video/xddx/math/log.c` returns `__ieee754_log` as
`xddx_log`, which the freestanding `libc/math.h` maps `log(x)` to (so host
models can still compare it with the host libm). The algorithm and constants
are unchanged; arithmetic runs on the shared soft-float runtime.

fx-ddxintel had imported the same newlib 4.5.0.20241231 archive a second time
(`third_party/xddx-libm`, identical SHA-256) with a copied `log.c`/`rint.c`
view and a private word-access vocabulary. fx-xddxinteg keeps this directory
as the only newlib import and removes the duplicate.

## One libm for every DDX port (fx-xddxinteg round 2, lead decision)

`newlib/libm/common/s_rint.c` (Sun Microsystems notice retained) is imported
byte for byte from the same archive (SHA-256 in SHA256SUMS). It is the `rint`
of every port: `src/kernel/drivers/video/xddx/math/rint.c` compiles it
unchanged under the private name `xddx_rint`, which `xddx_dix.h` maps `rint`
to (GTF in the shared `monitor.c` calls it), and the shared server sources
(`xddx/build.py` SHARED) link it into each port. The earlier soft-float
`ciuki_sf_rint` is removed. Its TWO52 additions run on the shared soft-float
runtime, whose binary64 addition rounds to nearest, ties to even, as the X
server's FPU does by default.

The SiS port (xf86-video-sis 0.12.0 calls `pow`, `sin`, `cos`) takes the same
selection as the Trident port (`xddx/build.py` `libm()`: `math/*.c` without
`s_fabs.c` and `e_log.c`, `common/s_scalbn.c`, `xddx/math/pow.c`) instead of
the Tiny Math Library wrapper `xddx/math.c` (removed; `third_party/jsvendor`
stays for its other users). `fabs` and `copysign` remain the compiler's exact
builtins (`libc/math.h`). The math headers (`xddx/math/include`,
`libm/common`) are searched after the server's own directories for every port;
in a hosted host build the `sys/types.h` shim defers to the system header.

## Radeon continuation on the unified server

Four additional pristine members of the SAME retained archive supply ceil,
fmod, frexpf and lrint: math/s_ceil.c, math/e_fmod.c, math/sf_frexp.c and
common/s_lrint.c (SHA256SUMS). The IEEE fmod entry is math/fmod.c, like the
existing pow/log entries. No algorithm/constants/rounding policy changes.
The common freestanding sys/types.h now supplies fdlibm's __int32_t and
__uint32_t too, because it precedes the math-specific shim. The redundant
third_party/newlib-ddx-libm import and its include-rewriting views are retired;
newlib-xddx-math is the only DDX math import and compiled library selection.
The host oracle renames compiled definitions and references with objcopy,
then compares the actual shared objects with the independent system libm.

## pixman's compositor (fx-r300 continuation 17)

Four more pristine members of the SAME retained archive supply the libm names
pixman 0.46.4 calls (`atan2` in pixman-conical-gradient.c, `exp` in
pixman-filter.c, `sqrtf` in pixman-combine-float.c; `sqrt`'s core e_sqrt.c
was already imported): math/e_atan2.c, math/s_atan.c, math/e_exp.c and
math/ef_sqrt.c (SHA256SUMS). Their IEEE cores are reached through
`src/kernel/drivers/video/xddx/math/entries.c` (`sqrt`, `sqrtf`, `exp`,
`atan2`, like math/pow.c and math/fmod.c; `atan` is s_atan.c's own public
name), without the errno wrappers. No algorithm, constant or rounding policy
changes. tests/host/xddx_libm_test.c compares the five functions with the host
libm (sqrt and sqrtf bit-exact, the others within 4 ULP).
## Voodoo add-in initialization (fx-tdfxfin Part 5)

`voodoo/build.py` also consumes complete private views of existing
`e_pow.c`/`e_sqrt.c`, and pristine `s_scalbn.c`, with the existing IEEE pow entry and integer-only soft-float
runtime. These are privately combined with the complete original Glide
video/gamma/PLL functions in VOODOO.CKM; no generic math/runtime name escapes.
Original upstream bytes and hashes remain unchanged. The native sanitized
register oracle namespaces only library definitions/references, preserving
instrumentation metadata and comparing results with the independent host
libm. Canonical target objects retain the no-FPU/frame/symbol audits.

The new sanitized consumer exposed signed negative exponent shifts in
original `e_pow.c:315` and `e_sqrt.c:190`. C11 6.5.7 does not define those
signed shifts. `ciuki/generate.py` verifies both pristine inputs against
SHA256SUMS and retains their COMPLETE original bodies/notices in
`ciuki/gen/{e_pow,e_sqrt}.c`, changing only the exponent operand to uint32_t
before its 20-bit shift. This preserves the IEEE exponent-field bits with
defined unsigned arithmetic; no new approximation or math algorithm.
Generated views also normalize trailing whitespace, retaining all notices.
Only `voodoo/build.py` consumes these views. Shared X server sources remain
unchanged. The native production-fdlibm register oracle, including gamma 2.0
to execute sqrt, runs with the existing address/undefined sanitizer checks;
no sanitizer category is disabled.
