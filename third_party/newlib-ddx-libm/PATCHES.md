# SDK-pinned newlib generic libm for xddx

No upstream file is modified. The retained release archive is
newlib-4.5.0.20241231.tar.gz, SHA-256
`33f12605e0054965996c25c1382b3e463b0af91799001f5bb8c0630f2ec8c852`,
from https://sourceware.org/pub/newlib/newlib-4.5.0.20241231.tar.gz, identical
to config/sdk-pins.json. UPSTREAM.json maps all 23 imported files to exact
archive members; SHA256SUMS covers the archive and every imported file.
COPYING.NEWLIB, COPYING.LIBGLOSS and all individual notices are preserved.

The 18 complete C compilation views replace include directives with line
comments and include xddx_libm.h, keeping original #line locations. The
fdlibm.h view makes the same include-only adaptation. A line comment cannot
terminate a documentation block that contains an example #include. No
function body, polynomial, table, reduction algorithm or branch is changed.
The generator verifies every imported digest before writing/checking views.

xddx_libm.h supplies the existing freestanding math declarations, exact
32-bit signed/unsigned types, __IEEE_LITTLE_ENDIAN=1, _IEEE_LIBM=1 and
__OBSOLETE_MATH=1 (the release's complete generic fdlibm branch). It uses the
pinned fdlibm word-access definitions. It adapts only these selected helpers:

- common/math_config.h issignaling_inline: select IEEE_754_2008_SNAN=1, with
  a union bit conversion in place of the header's asuint64 utility. Same
  expression and NaN convention.
- common/math_err.c xflow/__math_uflow/__math_oflow: use the same signed
  multiplication and 2^-767/2^769 constants; a volatile operand preserves
  runtime evaluation. The process errno assignment is omitted because the
  private kernel server has no errno or fenv endpoint. The existing
  soft-float runtime supplies fixed nearest/even arithmetic and IEEE values.
- xddx/libm.c aliases log/pow/fmod to the respective complete IEEE cores.
  The POSIX process errno wrappers are not linked or advertised.

The shared xddx build module defines the opt-in source inventory and header
path; existing DDX compositions do not acquire a new dependency. Each math
source is compiled separately, then the driver relocatable link detects
strong duplicates before localization. The native differential fixture
prefixes only imported math definitions, so the reference side continues
to call the independent host libm. Upstream code uses ASan and the fixture
uses ASan/UBSan, matching the existing DDX test policy. No sanitizer policy
is changed. Canonical target flags and the no-FPU/nm audits cover all sources;
no i386 runtime or alternate rounding/fenv support is claimed in the sandbox.

Round 4 adds the complete generic common/s_rint.c for the pinned server's
GTF mode generator. The source is unchanged apart from the same include
vocabulary replacement. Native comparisons check exact nearest/even results,
including signed zero, midpoint and non-finite inputs; target compilation
uses the same integer-only runtime. No alternate fenv endpoint is added.
