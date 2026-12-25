/* Newlib private numeric-engine platform vocabulary. MIT. */
#ifndef XDDX_NUMERIC_CONFIG_H
#define XDDX_NUMERIC_CONFIG_H
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <float.h>
#include <errno.h>
#define __IEEE_LITTLE_ENDIAN 1
#define _REENT_ONLY 1
/* This kernel has no floating rounding-mode transitions. */
#define Flt_Rounds 1
typedef int32_t __Long;
typedef uint32_t __ULong;
typedef int32_t __int32_t;
typedef uint32_t __uint32_t;
typedef int64_t __int64_t;
int64_t ciuki_sf_to_int64(uint64_t);
/* Clang cannot lower FP_TO_SINT i64 on i686 without x87. The same shared
 * exact compiler-runtime conversion already serves pixman's compositor. */
static inline int64_t xddx_numeric_i64(double d)
{ union { double d; uint64_t bits; } u = { .d = d }; return ciuki_sf_to_int64(u.bits); }
#define nan(text) __builtin_nan(text)
typedef void *xddx_numeric_locale;
#define locale_t xddx_numeric_locale
#define __get_current_locale() ((locale_t)0)
struct _Bigint { struct _Bigint *_next; int _k, _maxwds, _sign, _wds; __ULong _x[1]; };
struct numeric_allocation;
struct _reent {
    struct _Bigint **freelist, *p5s, *result;
    int result_k;
    struct numeric_allocation *allocations;
    void *jump[5];
};
#define _Kmax (sizeof(size_t) * 8)
#define _REENT_CHECK_MP(p) ((void)0)
#define _REENT_MP_FREELIST(p) ((p)->freelist)
#define _REENT_MP_P5S(p) ((p)->p5s)
#define _REENT_MP_RESULT(p) ((p)->result)
#define _REENT_MP_RESULT_K(p) ((p)->result_k)
int *xddx_errno_location(void);
#undef errno
#define errno (*xddx_errno_location())
#define _REENT_ERRNO(p) (*xddx_errno_location())
void *xddx_numeric_calloc(struct _reent *, size_t, size_t);
void xddx_numeric_fail(void) __attribute__((noreturn));
#define _calloc_r xddx_numeric_calloc
#define __assert_func(...) xddx_numeric_fail()
/* No libm, host libc or public Newlib symbols escape the shared server. */
#define _Balloc xddx_num_Balloc
#define _Bfree xddx_num_Bfree
#define __multadd xddx_num_multadd
#define __s2b xddx_num_s2b
#define __lo0bits xddx_num_lo0bits
#define __hi0bits xddx_num_hi0bits
#define __i2b xddx_num_i2b
#define __multiply xddx_num_multiply
#define __pow5mult xddx_num_pow5mult
#define __lshift xddx_num_lshift
#define __match xddx_num_match
#define __mcmp xddx_num_mcmp
#define __mdiff xddx_num_mdiff
#define __ulp xddx_num_ulp
#define __b2d xddx_num_b2d
#define __d2b xddx_num_d2b
#define __ratio xddx_num_ratio
#define __any_on xddx_num_any_on
#define __gethex xddx_num_gethex
#define __copybits xddx_num_copybits
#define __hexnan xddx_num_hexnan
#define __hexdig xddx_num_hexdig
#define __hexdig_fun xddx_num_hexdig_fun
#define __mprec_tens xddx_num_tens
#define __mprec_bigtens xddx_num_bigtens
#define __mprec_tinytens xddx_num_tinytens
#define _mprec_log10 xddx_num_log10
#define _strtod_l xddx_num_strtod_l
#define _strtod_r xddx_num_strtod_r
#define _dtoa_r xddx_num_dtoa_r
#endif
