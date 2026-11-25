# xddx logarithm

Pristine newlib 4.5.0.20241231 fdlibm `e_log.c`, Sun Microsystems copyright
and license retained. Exact archive, original paths and SHA-256 are recorded
in UPSTREAM.json. The only source view change is `#include "fdlibm.h"` to
`#include "../ciuki/fdlibm.h"`. The compilation vocabulary selects binary64
obsolete math, renames `__ieee754_log` to private `xddx_log` and implements
its three word-access macros with a uint64_t union. The numerical algorithm
and all constants are unchanged; arithmetic uses the existing xddx softfloat
runtime on i386. No new integer PLL algorithm replaces the DDX's log call.


## GTF rounding (fx-ddxintel round 3)

Pristine newlib/libm/common/s_rint.c from the same exact archive is retained
with its Sun notice and new hash/original path. ciuki/rint.c changes only
the fdlibm include and `(sx<<31)` to `((__uint32_t)sx<<31)` to form the
same sign bit without signed-shift UB. The vocabulary adds INSERT_WORDS
and renames rint to private xddx_rint. Its original floating-addition
algorithm/constants run on the existing round-to-nearest-even soft runtime;
no dynamic fenv or floating exceptions are claimed. This source is shared
by native xddx ports (GTF depends on it), independently compiled; log.c is
still Intel's PLL dependency. Native differential tests compare 220000
random/integral/halfway inputs against nearbyint, bit for bit including
signed zero. Target combined-link/nm/no-FPU audits cover the new operation.
