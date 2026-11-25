/* Integer-ABI view of the one rint of the DDX ports (xddx/math/rint.c, newlib
 * fdlibm s_rint.c as xddx_rint; fx-xddxinteg round 2) for host tests. An i386
 * test links soft-float target objects, which return a double in EDX:EAX,
 * with x87/SSE test code, which reads ST(0): compiled with the target
 * objects' flags, this wrapper passes the bits as a 64-bit integer.
 * SPDX-License-Identifier: MIT */
#include <stdint.h>
#include <string.h>
double xddx_rint(double);
uint64_t xddx_rint_bits(uint64_t u)
{
    double d;
    memcpy(&d, &u, sizeof(d));
    d = xddx_rint(d);
    memcpy(&u, &d, sizeof(u));
    return u;
}
