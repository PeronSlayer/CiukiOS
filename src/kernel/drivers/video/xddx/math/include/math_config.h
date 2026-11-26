#ifndef CIUKI_XDDX_MATH_CONFIG_H
#define CIUKI_XDDX_MATH_CONFIG_H
#include <stdint.h>
#define __OBSOLETE_MATH 1
#ifndef __P
#define __P(args) args
#endif
static inline int issignaling_inline(double x)
{
    union { double f; uint64_t u; } v = {x};
    return (v.u & 0x7ff8000000000000ull) == 0x7ff0000000000000ull && (v.u & 0x0007ffffffffffffull);
}
static inline double __math_oflow(unsigned sign)
{ union { uint64_t u; double f; } v = {0x7ff0000000000000ull | (uint64_t)sign << 63}; return v.f; }
static inline double __math_uflow(unsigned sign)
{ union { uint64_t u; double f; } v = {(uint64_t)sign << 63}; return v.f; }
#endif
