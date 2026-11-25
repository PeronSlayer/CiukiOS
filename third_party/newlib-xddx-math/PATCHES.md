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
as the only newlib import and removes the duplicate. Its `s_rint.c` is not
imported: IEEE 754 defines `rint` exactly, and the shared soft-float
`ciuki_sf_rint` (`xddx_rint`, used by GTF since fx-ddxr128/fx-ddxi740) gives
the same bits in the server's fixed round-to-nearest-even mode; the lanes'
differential tests compare it with the host's `nearbyint`.
