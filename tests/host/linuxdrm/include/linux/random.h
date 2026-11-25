/* SPDX-License-Identifier: GPL-2.0-only
 * fx-gpuplat round 2, host tests only: the seeded generator the vendored
 * KUnit suites use (drm_mm_test.c through drivers/gpu/drm/lib/
 * drm_random.c): struct rnd_state and prandom_seed_state as Linux v6.1.100
 * include/linux/prandom.h, prandom_u32_state as lib/random32.c (the
 * Tausworthe generator, same constants). Not part of the layer. */
#ifndef CIUKI_LINUXDRM_TEST_RANDOM_H
#define CIUKI_LINUXDRM_TEST_RANDOM_H
#include <ciuki_linuxdrm.h>
struct rnd_state { __u32 s1, s2, s3, s4; };
static inline u32 prandom_u32_state(struct rnd_state *state)
{
#define TAUSWORTHE(s, a, b, c, d) ((s & c) << d) ^ (((s << a) ^ s) >> b)
    state->s1 = TAUSWORTHE(state->s1,  6U, 13U, 4294967294U, 18U);
    state->s2 = TAUSWORTHE(state->s2,  2U, 27U, 4294967288U,  2U);
    state->s3 = TAUSWORTHE(state->s3, 13U, 21U, 4294967280U,  7U);
    state->s4 = TAUSWORTHE(state->s4,  3U, 12U, 4294967168U, 13U);
#undef TAUSWORTHE
    return (state->s1 ^ state->s2 ^ state->s3 ^ state->s4);
}
/* include/linux/prandom.h prandom_u32_max (get_random_u32_below). */
static inline u32 prandom_u32_max(u32 ep_ro) { return (u32)(((u64)get_random_u32() * ep_ro) >> 32); }
static inline u32 __seed(u32 x, u32 m) { return (x < m) ? x + m : x; }
static inline void prandom_seed_state(struct rnd_state *state, u64 seed)
{
    u32 i = ((seed >> 32) ^ (seed << 10) ^ seed) & 0xffffffffUL;
    state->s1 = __seed(i, 2U);
    state->s2 = __seed(i, 8U);
    state->s3 = __seed(i, 16U);
    state->s4 = __seed(i, 128U);
}
#endif
