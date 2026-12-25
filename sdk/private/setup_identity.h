/* SPDX-License-Identifier: MIT -- IDENTIFY identity, not display text. */
#ifndef SETUP_IDENTITY_H
#define SETUP_IDENTITY_H
#include <stddef.h>
static inline size_t st_identity_length(const char *text, size_t bound)
{
    size_t n = 0;
    while (n < bound && text[n]) n++;
    while (n && text[n - 1] == ' ') n--;
    return n;
}
static inline int st_identity_equal(const char *a, const char *b, size_t bound)
{
    size_t na = st_identity_length(a, bound), nb = st_identity_length(b, bound);
    if (na != nb) return 0;
    for (size_t i = 0; i < na; i++) if (a[i] != b[i]) return 0;
    return 1;
}
#endif
