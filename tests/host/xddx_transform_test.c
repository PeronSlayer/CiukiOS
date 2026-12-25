/* Independent rational oracle for the imported fixed-point Render helper.
 * This host test uses 128-bit integers; production needs only i686 int64.
 * SPDX-License-Identifier: MIT */
#include "xddx.h"
#include "picturestr.h"
#include <assert.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>

#define ONE 65536
static uint32_t seed = 0x3e127b59;
static uint32_t random_word(void)
{ seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5; return seed; }
static int32_t signed_word(uint32_t bits)
{ int32_t n; memcpy(&n, &bits, sizeof(n)); return n; }
static const PictTransform identity = {.matrix = {{ONE,0,0}, {0,ONE,0}, {0,0,ONE}}};

static __int128 magnitude(__int128 n) { return n < 0 ? -n : n; }
static __int128 round_div(__int128 num, __int128 den)
{
    __int128 a = magnitude(num), b = magnitude(den);
    __int128 q = a / b + ((a % b) * 2 >= b);
    return (num < 0) != (den < 0) ? -q : q;
}
static Bool oracle(const PictTransform *t, const PictVector *in, PictVector *out)
{
    __int128 n[3] = {0}, result[2];
    *out = *in;
    for (unsigned y = 0; y < 3; y++) for (unsigned x = 0; x < 3; x++)
        n[y] += (__int128)t->matrix[y][x] * in->vector[x];
    if (!n[2]) return FALSE;
    for (unsigned i = 0; i < 2; i++) {
        if (n[2] == (__int128)ONE * ONE) {
            /* Affine rounds negative ties upward, as signed floor(x+.5). */
            __int128 q = n[i] + ONE / 2;
            result[i] = q / ONE - (q < 0 && q % ONE != 0);
        } else result[i] = round_div(n[i] * ONE, n[2]);
    }
    if (result[0] > INT64_MAX || result[0] < INT64_MIN ||
        result[1] > INT64_MAX || result[1] < INT64_MIN) return FALSE;
    out->vector[0] = signed_word((uint32_t)result[0]);
    out->vector[1] = signed_word((uint32_t)result[1]);
    out->vector[2] = ONE;
    return result[0] >= INT32_MIN && result[0] <= INT32_MAX &&
           result[1] >= INT32_MIN && result[1] <= INT32_MAX;
}
static unsigned comparisons;
static void compare(PictTransform t, PictVector in, unsigned tolerance)
{
    PictTransform before = t;
    PictVector expected, actual = in;
    Bool result = oracle(&t, &in, &expected);
    assert(PictureTransformPoint(&t, &actual) == result);
    assert(!memcmp(&t, &before, sizeof(t)));
    for (unsigned i = 0; i < 3; i++) {
        int64_t delta = (int64_t)actual.vector[i] - expected.vector[i];
        assert(delta >= -(int64_t)tolerance && delta <= tolerance);
    }
    comparisons++;
}
static void edge_cases(void)
{
    PictTransform t = identity;
    PictVector v = {.vector = {INT32_MIN, INT32_MAX, ONE}}, before = v;
    assert(!PictureTransformPoint(NULL, &v) && !memcmp(&v, &before, sizeof(v)));
    assert(!PictureTransformPoint(&t, NULL));
    compare(t, v, 0);
    t.matrix[0][2] = ONE; compare(t, v, 0);
    t = identity; t.matrix[0][0] = t.matrix[1][1] = 2 * ONE;
    compare(t, v, 0); /* final narrowing changes the vector, then returns FALSE */
    t = identity; t.matrix[2][2] = 0;
    compare(t, v, 0); /* a zero divisor leaves the complete vector intact */
    compare(t, (PictVector){.vector={0,0,0}}, 0);
    t.matrix[0][0] = INT32_MAX; t.matrix[2][2] = 1;
    compare(t, (PictVector){.vector={INT32_MAX,0,1}}, 0); /* 48.16 overflow */
    t = identity; t.matrix[0][0] = t.matrix[1][1] = 1;
    compare(t, (PictVector){.vector={-ONE/2,ONE/2,ONE}}, 0); /* affine ties */
    t = identity; t.matrix[2][2] = 2 * ONE;
    compare(t, (PictVector){.vector={-1,1,ONE}}, 0); /* projective ties */
    t.matrix[2][2] = -2 * ONE;
    compare(t, (PictVector){.vector={-1,1,ONE}}, 0);
    t = (PictTransform){.matrix={{ONE,2*ONE,3*ONE},{-ONE,ONE,-2*ONE},{ONE/2,ONE/4,ONE}}};
    compare(t, (PictVector){.vector={2*ONE,3*ONE,ONE}}, 0);
    /* The large-divisor branch must handle both signs and the exact minimum
     * input values; neither signed multiplication nor summation may overflow. */
    for (unsigned bits = 0; bits < 512; bits++) {
        for (unsigned k = 0; k < 9; k++) t.matrix[k/3][k%3] = bits & (1u<<k) ? INT32_MIN : INT32_MAX;
        for (unsigned signs = 0; signs < 8; signs++)
            compare(t, (PictVector){.vector={signs&1 ? INT32_MIN:INT32_MAX,
                signs&2 ? INT32_MIN:INT32_MAX, signs&4 ? INT32_MIN:INT32_MAX}}, 1);
    }
}
int main(void)
{
    edge_cases();
    for (unsigned n = 0; n < 100000; n++) {
        PictTransform t;
        PictVector in;
        for (unsigned k = 0; k < 9; k++) t.matrix[k/3][k%3] =
            n < 60000 ? (int32_t)(random_word() % (32*ONE)) - 16*ONE : signed_word(random_word());
        for (unsigned k = 0; k < 3; k++) in.vector[k] =
            n < 60000 ? (int32_t)(random_word() % (32*ONE)) - 16*ONE : signed_word(random_word());
        if (n < 20000) {
            t.matrix[2][0] = t.matrix[2][1] = 0; t.matrix[2][2] = ONE; in.vector[2] = ONE;
        }
        /* Pixman reduces a >48-bit projective divisor before division.
         * Full-width cases therefore allow one least-significant bit;
         * affine and smaller projective cases remain bit-exact. */
        compare(t, in, n < 60000 ? 0 : 1);
    }
    printf("xddx transform: %u rational checks; ties, projective signs, zero and overflow PASS\n", comparisons);
}
