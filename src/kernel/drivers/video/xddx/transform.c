/* Native Render and CRTC cursor point transforms, using pinned pixman.
 * SPDX-License-Identifier: MIT */
#include "xddx.h"
#include "picturestr.h"
/* Use the kernel DDX release profile in host models too. Upstream's
 * unsigned-divider assertion excludes the valid 2^48 endpoint reached by
 * negative exact-power-of-two divisors; its integer algorithm handles it.
 * No native input can exceed the documented 31.16 coordinate domain. */
#ifndef NDEBUG
#define NDEBUG 1
#endif
#include <assert.h>
#include <limits.h>
#include <string.h>
#include <math.h>

/* Private vocabulary for the selected upstream helper closure. Copy at the
 * boundary instead of casting the X server's separately declared records. */
typedef int pixman_bool_t;
typedef int32_t pixman_fixed_t;
typedef int64_t pixman_fixed_32_32_t;
typedef int64_t pixman_fixed_48_16_t;
struct pixman_vector { int32_t vector[3]; };
typedef struct { pixman_fixed_48_16_t v[3]; } pixman_vector_48_16_t;
struct pixman_f_vector { double v[3]; };
typedef struct pict_f_transform pixman_f_transform_t;
#define pixman_fixed_1 65536
#define pixman_max_fixed_48_16 ((int64_t)INT32_MAX)
#define pixman_min_fixed_48_16 ((int64_t)INT32_MIN)
#define pixman_fixed_to_double(x) ((double)(x) / 65536.0)
#define force_inline inline __attribute__((always_inline))
#define PIXMAN_EXPORT static
static Bool xddx_double_finite(double value)
{
    uint64_t bits;
    memcpy(&bits, &value, sizeof(bits));
    return (bits & UINT64_C(0x7ff0000000000000)) != UINT64_C(0x7ff0000000000000);
}
/* M5 bounds its only call to [-32767*65536+.5, 32767*65536+.5].
 * Avoid adding a baseline libm dependency to native ports without libm. */
static double xddx_matrix_floor(double value)
{
    int32_t n = (int32_t)value;
    return n - ((double)n > value);
}
/* pixman.h 125-135 (0.46.4), for the selected pixman_transform_bounds. */
#define pixman_fixed_e ((pixman_fixed_t)1)
#define pixman_fixed_1_minus_e (pixman_fixed_1 - pixman_fixed_e)
#define pixman_fixed_to_int(f) ((int)((f) >> 16))
#define pixman_fixed_floor(f) ((f) & ~pixman_fixed_1_minus_e)
#define pixman_fixed_ceil(f) pixman_fixed_floor((f) + pixman_fixed_1_minus_e)
/* pixman_f_transform_bounds' ceil, the same bounded helper (its inputs are
 * checked by xddx_f_transform_bounds below). */
static double xddx_matrix_ceil(double value) { return -xddx_matrix_floor(-value); }
#define floor xddx_matrix_floor
#define ceil xddx_matrix_ceil
#include "gen/pixman-matrix.c.inc"
#undef floor
#undef ceil
#undef PIXMAN_EXPORT
#undef force_inline
#undef pixman_fixed_1

Bool PictureTransformPoint(PictTransformPtr transform, PictVectorPtr vector)
{
    if (!transform || !vector) return FALSE;
    PictTransform t;
    struct pixman_vector v;
    memcpy(t.matrix, transform->matrix, sizeof(t.matrix));
    memcpy(v.vector, vector->vector, sizeof(v.vector));
    Bool result = pixman_transform_point(&t, &v);
    /* Upstream leaves the input intact on 48.16 failure, but writes the
     * narrowed coordinates before reporting a final 16.16 overflow. */
    memcpy(vector->vector, v.vector, sizeof(v.vector));
    return result;
}

/* xf86Cursors.c's cursor position after xserver 80d1a548d6ce (first in
 * 1.9.0, backported as listed patch R5, fx-r300 c21): the hotspot pixel's
 * centre (x + 0.5, y + 0.5) goes through the homogeneous transform and the
 * result is floored ("cursor will have 0.5 added to it already so floor is
 * sufficent"); 1.7.7 transformed the corner and rounded with floor(v + 0.5).
 * The kernel builds this with the shared private soft-float runtime.
 * Check range before C's float-to-int conversion (including NaN/Inf).
 * Keep output transactional when one axis cannot be represented. */
static Bool floored_coordinate(double value, int *out)
{
    if (!xddx_double_finite(value)) return FALSE;
    if (value < (double)INT_MIN || value >= (double)INT_MAX + 1.0) return FALSE;
    int n = (int)value;
    if ((double)n > value) n--;
    *out = n;
    return TRUE;
}
Bool xddx_transform_position(const struct pict_f_transform *transform, int x, int y, int *out_x, int *out_y)
{
    if (!transform || !out_x || !out_y) return FALSE;
    struct pict_f_transform t;
    struct pixman_f_vector v = {{(double)x + 0.5, (double)y + 0.5, 1}};
    memcpy(t.m, transform->m, sizeof(t.m));
    int tx, ty;
    if (!pixman_f_transform_point(&t, &v) ||
        !floored_coordinate(v.v[0], &tx) || !floored_coordinate(v.v[1], &ty)) return FALSE;
    *out_x = tx; *out_y = ty;
    return TRUE;
}

/* xf86Rotate.c's bounds (fx-r300 continuation 20, design 21.32, PATCHES.md
 * X5): the selected pixman_transform_bounds/pixman_f_transform_bounds run
 * only after the four corners are known to land inside the 16-bit box the
 * upstream body stores them in (floor/ceil of a non-finite or out-of-range
 * double converted to int is undefined, C99 6.3.1.4; an int outside the
 * BoxRec range would be truncated). A refusal leaves the box unchanged. */
static Bool box_coordinate(double v) { return xddx_double_finite(v) && v >= -32768.0 && v <= 32767.0; }
Bool xddx_f_transform_bounds(const struct pict_f_transform *transform, BoxPtr box)
{
    if (!transform || !box) return FALSE;
    struct pict_f_transform t;
    memcpy(t.m, transform->m, sizeof(t.m));
    const int xs[4] = {box->x1, box->x2, box->x2, box->x1}, ys[4] = {box->y1, box->y1, box->y2, box->y2};
    for (int i = 0; i < 4; i++) {
        struct pixman_f_vector v = {{xs[i], ys[i], 1}};
        if (!pixman_f_transform_point(&t, &v) || !box_coordinate(v.v[0]) || !box_coordinate(v.v[1])) return FALSE;
    }
    return pixman_f_transform_bounds(&t, box);
}
Bool xddx_transform_bounds(const PictTransform *transform, BoxPtr box)
{
    if (!transform || !box) return FALSE;
    PictTransform t;
    memcpy(t.matrix, transform->matrix, sizeof(t.matrix));
    const int xs[4] = {box->x1, box->x2, box->x2, box->x1}, ys[4] = {box->y1, box->y1, box->y2, box->y2};
    for (int i = 0; i < 4; i++) {
        struct pixman_vector v = {{xs[i] * 65536, ys[i] * 65536, 65536}};
        if (!pixman_transform_point(&t, &v)) return FALSE;
        for (int a = 0; a < 2; a++) {
            int lo = v.vector[a] >> 16; /* pixman_fixed_to_int; the ceiling is one more with a fraction */
            if (lo < -32768 || lo > 32767 || (lo == 32767 && (v.vector[a] & 0xffff))) return FALSE;
        }
    }
    return pixman_transform_bounds(&t, box);
}

/* The pristine server's record ownership and transform order. R1-R3 only
 * adapt the shared native vocabulary, float abs and checked wrapper names. */
#include "gen/rrtransform.c.inc"
#undef F

void RRTransformInit(RRTransformPtr transform)
{
    if (!transform) return;
    memset(transform, 0, sizeof(*transform));
    xddx_RRTransformInit_core(transform);
}
void RRTransformFini(RRTransformPtr transform)
{
    if (!transform) return;
    xddx_RRTransformFini_core(transform);
    RRTransformInit(transform);
}
static Bool filter_valid(RRTransformPtr transform)
{
    return transform && transform->nparams >= 0 && transform->nparams <= INT_MAX / (int)sizeof(xFixed) &&
        (!transform->nparams || transform->params) && transform->width >= 0 && transform->height >= 0;
}
Bool RRTransformEqual(RRTransformPtr a, RRTransformPtr b)
{
    if ((a && !filter_valid(a)) || (b && !filter_valid(b))) return FALSE;
    /* The original zero-length memcmp can pass NULL pointers to libc. */
    xFixed unused = 0;
    RRTransformRec ca, cb;
    if (a) { ca = *a; if (!ca.params) ca.params = &unused; a = &ca; }
    if (b) { cb = *b; if (!cb.params) cb.params = &unused; b = &cb; }
    return xddx_RRTransformEqual_core(a, b);
}
Bool RRTransformSetFilter(RRTransformPtr dst, PictFilterPtr filter, xFixed *params,
                          int nparams, int width, int height)
{
    if (!dst || nparams < 0 || nparams > INT_MAX / (int)sizeof(xFixed) ||
        (nparams && !params) || width < 0 || height < 0) return FALSE;
    return xddx_RRTransformSetFilter_core(dst, filter, params, nparams, width, height);
}
Bool RRTransformCopy(RRTransformPtr dst, RRTransformPtr src)
{
    if (!dst || (src && !filter_valid(src))) return FALSE;
    return xddx_RRTransformCopy_core(dst, src);
}
static Bool finite_matrix(const struct pict_f_transform *matrix)
{
    for (int y = 0; y < 3; y++) for (int x = 0; x < 3; x++)
        if (!xddx_double_finite(matrix->m[y][x])) return FALSE;
    return TRUE;
}
Bool xddx_transform_compute(int x, int y, int width, int height, Rotation rotation, RRTransformPtr rr,
                            PictTransformPtr fixed, struct pict_f_transform *forward,
                            struct pict_f_transform *inverse, Bool *needed)
{
    unsigned turn = rotation & 15;
    if (!fixed || !forward || !inverse || forward == inverse || !needed ||
        !turn || (turn & (turn - 1)) || (rotation & ~63u) ||
        x < -32767 || x > 32767 || y < -32767 || y > 32767 ||
        width < 1 || width > 32767 || height < 1 || height > 32767 ||
        (rr && !filter_valid(rr))) return FALSE;
    RRTransformRec client;
    if (rr) {
        client = *rr;
        pixman_f_transform_from_pixman_transform(&client.f_transform, &client.transform);
        if (!pixman_f_transform_invert(&client.f_inverse, &client.f_transform) ||
            !finite_matrix(&client.f_inverse)) return FALSE;
        rr = &client;
    }
    PictTransform tf;
    struct pict_f_transform ff, fi;
    Bool active = xddx_RRTransformCompute_core(x, y, width, height, rotation, rr, &tf, &ff, &fi);
    if (!finite_matrix(&ff) || !finite_matrix(&fi)) return FALSE;
    /* The original rescale ignores a failed narrowing; reconstruct and
     * validate its final matrix before publishing any output. */
    struct pict_f_transform check, check_inverse;
    pixman_f_transform_from_pixman_transform(&check, &tf);
    if (!pixman_f_transform_invert(&check_inverse, &check) || !finite_matrix(&check_inverse)) return FALSE;
    *fixed = tf; *forward = ff; *inverse = fi; *needed = active;
    return TRUE;
}
/* Upstream returns a transform classification, not an error code. Keep
 * that ABI, including optional outputs; invalid native inputs latch the
 * normal server fault. New native callers use the checked boundary above. */
Bool RRTransformCompute(int x, int y, int width, int height, Rotation rotation, RRTransformPtr rr,
                        PictTransformPtr fixed, struct pict_f_transform *forward, struct pict_f_transform *inverse)
{
    PictTransform tf;
    struct pict_f_transform ff, fi;
    Bool needed;
    if (!xddx_transform_compute(x, y, width, height, rotation, rr, &tf, &ff, &fi, &needed)) {
        if (xddx_current && !xddx_current->fault) xddx_current->fault = "invalid_crtc_transform";
        return TRUE;
    }
    if (fixed) *fixed = tf;
    if (forward) *forward = ff;
    if (inverse) *inverse = fi;
    return needed;
}
