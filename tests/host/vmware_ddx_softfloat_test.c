/* Differential test of xddx/softfloat.c's binary32 operations (fx-svga
 * round 2: xf86-video-vmware vmwaremodes.c computes a float mode clock)
 * against the host processor's IEEE 754 single precision, round to nearest
 * even. SPDX-License-Identifier: MIT */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

uint32_t ciuki_sf_to_single(uint64_t);
uint64_t ciuki_sf_from_single(uint32_t);
uint32_t ciuki_sf_single_add(uint32_t, uint32_t);
uint32_t ciuki_sf_single_sub(uint32_t, uint32_t);
uint32_t ciuki_sf_single_mul(uint32_t, uint32_t);
uint32_t ciuki_sf_single_div(uint32_t, uint32_t);
uint32_t ciuki_sf_single_from_int(int32_t);
int32_t ciuki_sf_to_int(uint64_t);

static unsigned failures, compared;
static uint64_t state = 0x2545f4914f6cdd1dull;
static uint64_t next(void) { state ^= state << 13; state ^= state >> 7; state ^= state << 17; return state; }
static float f_of(uint32_t u) { float f; memcpy(&f, &u, 4); return f; }
static uint32_t u_of(float f) { uint32_t u; memcpy(&u, &f, 4); return u; }
static double d_of(uint64_t u) { double d; memcpy(&d, &u, 8); return d; }
static int nan32(uint32_t u) { return (u & 0x7f800000u) == 0x7f800000u && (u & 0x7fffffu); }
static void same(const char *op, uint64_t a, uint64_t b, uint32_t got, uint32_t want)
{
    compared++;
    if (got == want || (nan32(got) && nan32(want))) return;
    if (failures++ < 20)
        fprintf(stderr, "FAIL %s %llx %llx: %08x, host %08x\n", op, (unsigned long long)a, (unsigned long long)b, got, want);
}
static void pair(uint32_t a, uint32_t b)
{
    volatile float x = f_of(a), y = f_of(b);
    same("add", a, b, ciuki_sf_single_add(a, b), u_of(x + y));
    same("sub", a, b, ciuki_sf_single_sub(a, b), u_of(x - y));
    same("mul", a, b, ciuki_sf_single_mul(a, b), u_of(x * y));
    same("div", a, b, ciuki_sf_single_div(a, b), u_of(x / y));
}
static void narrow(uint64_t d)
{
    volatile double x = d_of(d);
    same("to_single", d, 0, ciuki_sf_to_single(d), u_of((float)x));
}
static void truncate32(uint32_t a)
{
    volatile float x = f_of(a);
    if (x != x || x >= 2147483648.0f || x < -2147483648.0f) return; /* C leaves these undefined */
    compared++;
    if (ciuki_sf_to_int(ciuki_sf_from_single(a)) != (int32_t)x && failures++ < 20)
        fprintf(stderr, "FAIL fix %08x\n", a);
}
int main(void)
{
    static const uint32_t edges[] = {
        0, 0x80000000u, 1, 0x007fffffu, 0x00800000u, 0x00ffffffu, 0x3f800000u, 0xbf800000u, 0x3f000000u,
        0x3f7fffffu, 0x3f800001u, 0x40000000u, 0x7f7fffffu, 0x7f800000u, 0xff800000u, 0x7fc00000u, 0x7f800001u,
        0x4b7fffffu, 0x4b800000u, 0x33800000u, 0x42700000u /* 60 */, 0x447a0000u /* 1000 */, 0x44a00000u /* 1280 */,
        0x00000003u, 0x80000001u, 0x7f000000u, 0x0c000000u,
    };
    unsigned n = sizeof(edges) / sizeof(*edges);
    for (unsigned i = 0; i < n; i++) {
        truncate32(edges[i]);
        for (unsigned j = 0; j < n; j++) pair(edges[i], edges[j]);
    }
    for (unsigned i = 0; i < 3000000; i++) {
        uint64_t r = next();
        uint32_t a = (uint32_t)r, b = (uint32_t)(r >> 32);
        pair(a, b);
        /* close magnitudes: cancellation, ties, subnormal results */
        pair(a, (a & 0xff800000u) ^ (b & 0x807fffffu));
        pair(a & 0x80ffffffu, b & 0x80ffffffu);
        truncate32(a);
        uint64_t d = next();
        narrow(d);
        /* doubles near the binary32 range edges and ties */
        narrow((d & 0x800fffffffffffffull) | ((uint64_t)(0x380 + (d >> 52) % 0x100) << 52));
        narrow((d & 0x8000000000000000ull) | ((uint64_t)(0x36a + (d >> 40) % 0x30) << 52) | (d & 0xfffffe0000000ull));
        narrow((d & 0x800fffffe0000000ull) | 0x10000000ull | ((uint64_t)(0x381 + (d >> 50) % 0xfc) << 52));
    }
    /* the driver's own computation: 60 Hz * VTotal * HTotal / 1000 (vmwaremodes.c) */
    for (int vt = 1; vt < 3000; vt += 7)
        for (int ht = 1; ht < 4000; ht += 13) {
            volatile float hz = 60.0f, v = (float)vt, h = (float)ht;
            uint32_t got = ciuki_sf_single_div(ciuki_sf_single_mul(ciuki_sf_single_mul(u_of(60.0f), ciuki_sf_single_from_int(vt)),
                                                                 ciuki_sf_single_from_int(ht)), u_of(1000.0f));
            same("clock", (uint64_t)vt, (uint64_t)ht, got, u_of(hz * v * h / 1000.0f));
        }
    fprintf(stderr, "%u binary32 results compared, %u failures\n", compared, failures);
    if (failures) return 1;
    fprintf(stderr, "binary32 soft-float: PASS\n");
    return 0;
}
