/* Point and Print consent records (fx-pointprint continuation 17). Pure table logic: the call 101 operation
 * CIUKI_SECURITY_PRINT_CONSENT (proc/security.c) supplies the authenticated subjects, the clock and the session
 * state; nothing here reads a syscall record. SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_PRINT_CONSENT_H
#define CIUKI_PRINT_CONSENT_H
#include <ciuki/abi.h>
#include <stdbool.h>
#include <stdint.h>

struct print_consent_subject {
    uint32_t uid;
    uint32_t session;
    uint32_t session_generation;
};
struct print_consent_entry {
    bool used;
    struct print_consent_subject subject;
    uint64_t ticket;
    uint64_t expires;               /* g_ticks milliseconds */
    uint8_t manifest[32];
    char target[CIUKI_PRINT_TARGET_MAX];
};
/* The environment of one call: the clock, and whether a subject's session is still the live one (same id, same
 * generation, ACTIVE). A record whose session is not live is dead. */
struct print_consent_env {
    uint64_t now;
    bool (*live)(void *ctx, const struct print_consent_subject *);
    void *ctx;
};
struct print_consent_table {
    struct print_consent_entry entry[CIUKI_PRINT_CONSENT_MAX];
    uint64_t next;                  /* tickets start at 1 and never repeat within a boot */
};
/* Header-only: the kernel's security.c is linked by many host fixtures, and the table has no other user.
 * CIUKI_PRINT_CONSENT_HOST: a plain host program (tests/host/net/pointprint_channel_test.c) instead of the kernel. */
#ifdef CIUKI_PRINT_CONSENT_HOST
#include <errno.h>
#include <string.h>
#else
#include <ciuki/kernel.h>
#endif

static inline bool pc_same_subject(const struct print_consent_subject *a, const struct print_consent_subject *b)
{ return a->uid == b->uid && a->session == b->session && a->session_generation == b->session_generation; }
static inline bool pc_equal32(const uint8_t *a, const uint8_t *b)
{
    uint8_t d = 0;
    for (unsigned i = 0; i < 32; i++) d |= a[i] ^ b[i];
    return d == 0;
}
static inline bool pc_same_target(const char *a, const char *b)
{
    for (unsigned i = 0; i < CIUKI_PRINT_TARGET_MAX; i++) {
        if (a[i] != b[i]) return false;
        if (!a[i]) return true;
    }
    return false;
}
static inline bool print_consent_target_valid(const char target[CIUKI_PRINT_TARGET_MAX])
{
    unsigned n = 0;
    while (n < CIUKI_PRINT_TARGET_MAX && target[n]) n++;
    if (n < 5 || n >= CIUKI_PRINT_TARGET_MAX) return false;
    if (target[0] != '\\' || target[1] != '\\') return false;
    unsigned slash = 0;
    for (unsigned i = 2; i < n; i++) {
        unsigned char c = (unsigned char)target[i];
        if (c < 32 || c >= 127) return false;
        if (c == '\\') { if (slash || i == 2 || i + 1 == n) return false; slash = i; }
    }
    return slash != 0;
}
static inline bool pc_dead(const struct print_consent_env *env, const struct print_consent_entry *e)
{ return env->now >= e->expires || (env->live && !env->live(env->ctx, &e->subject)); }
static inline int print_consent_grant(struct print_consent_table *t, const struct print_consent_env *env,
                        const struct print_consent_subject *who, const char target[CIUKI_PRINT_TARGET_MAX],
                        const uint8_t manifest[32], uint64_t *ticket)
{
    if (!t || !env || !who || !target || !manifest || !ticket) return -EINVAL;
    *ticket = 0;
    if (!who->session || !print_consent_target_valid(target)) return -EINVAL;
    if (t->next == UINT64_MAX) return -EOVERFLOW;
    for (unsigned i = 0; i < CIUKI_PRINT_CONSENT_MAX; i++)
        if (t->entry[i].used && pc_dead(env, &t->entry[i])) memset(&t->entry[i], 0, sizeof(t->entry[i]));
    struct print_consent_entry *slot = 0;
    for (unsigned i = 0; i < CIUKI_PRINT_CONSENT_MAX; i++) {
        struct print_consent_entry *e = &t->entry[i];
        if (e->used && pc_same_subject(&e->subject, who) && pc_same_target(e->target, target)) { slot = e; break; }
    }
    for (unsigned i = 0; !slot && i < CIUKI_PRINT_CONSENT_MAX; i++) if (!t->entry[i].used) slot = &t->entry[i];
    if (!slot) return -EAGAIN;
    memset(slot, 0, sizeof(*slot));
    slot->used = true;
    slot->subject = *who;
    slot->ticket = ++t->next;
    slot->expires = env->now + CIUKI_PRINT_CONSENT_TTL_MS;
    memcpy(slot->manifest, manifest, 32);
    memcpy(slot->target, target, CIUKI_PRINT_TARGET_MAX);
    *ticket = slot->ticket;
    return 0;
}
static inline int print_consent_revoke(struct print_consent_table *t, const struct print_consent_subject *who, uint64_t ticket)
{
    if (!t || !who || !ticket) return -EINVAL;
    for (unsigned i = 0; i < CIUKI_PRINT_CONSENT_MAX; i++) {
        struct print_consent_entry *e = &t->entry[i];
        if (!e->used || e->ticket != ticket) continue;
        if (!pc_same_subject(&e->subject, who)) return -EACCES;
        memset(e, 0, sizeof(*e));
        return 0;
    }
    return -ENOENT;
}
static inline int print_consent_check(struct print_consent_table *t, const struct print_consent_env *env,
                        const struct print_consent_subject *peer, uint64_t ticket,
                        const char target[CIUKI_PRINT_TARGET_MAX], const uint8_t manifest[32], bool consume)
{
    if (!t || !env || !peer || !target || !manifest || !ticket) return -EINVAL;
    for (unsigned i = 0; i < CIUKI_PRINT_CONSENT_MAX; i++) {
        struct print_consent_entry *e = &t->entry[i];
        if (!e->used || e->ticket != ticket) continue;
        if (!pc_same_subject(&e->subject, peer) || !pc_same_target(e->target, target) || !pc_equal32(e->manifest, manifest))
            return -EACCES;
        if (pc_dead(env, e)) { memset(e, 0, sizeof(*e)); return -ESTALE; }
        if (consume) memset(e, 0, sizeof(*e));
        return 0;
    }
    return -ENOENT;
}

#endif
