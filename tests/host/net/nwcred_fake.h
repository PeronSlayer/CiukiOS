/* SPDX-License-Identifier: MIT
 * fx-pointprint c22: a host stand-in for the kernel's per-logon password list as nwcred.c uses it (CIUKI_NETWORK_CACHE_SET/GET/REMOVE with the session flag).
 * Same rules as src/kernel/fs/network_provider.c: resources compare case-insensitively with '/' as '\', one entry per resource and type, 32 entries, a session-only
 * entry is never counted as stored. nwcred_fake_stored() is what the kernel would write to the stored list. */
#ifndef CIUKI_TEST_NWCRED_FAKE_H
#define CIUKI_TEST_NWCRED_FAKE_H
#include "../../../apps/libprint/nwcred.h"
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#define NWFAKE_MAX 32
struct nwfake_entry { int used, session; char resource[260], user[128], password[128]; };
static struct nwfake_entry nwfake_list[NWFAKE_MAX];
static int nwfake_fail;                          /* when non-zero, every call returns -nwfake_fail */
static int nwfake_fail_after;                    /* round c26: when non-zero, the call after this many successful SETs fails with -EIO (a partial write) */
static int nwfake_sets;
static unsigned nwfake_calls;
static int nwfake_same(const char *a, const char *b)
{
    for (;; a++, b++) {
        unsigned x = (unsigned char)*a, y = (unsigned char)*b;
        if (x == '/') x = '\\'; if (y == '/') y = '\\';
        if (x >= 'a' && x <= 'z') x -= 32; if (y >= 'a' && y <= 'z') y -= 32;
        if (x != y) return 0;
        if (!x) return 1;
    }
}
static int nwfake_control(unsigned op, const char *resource, unsigned flags, char user[128], char password[128])
{
    nwfake_calls++;
    if (nwfake_fail) return -nwfake_fail;
    if (op == CP_NWC_SET && nwfake_fail_after && nwfake_sets >= nwfake_fail_after) return -EIO;
    struct nwfake_entry *hit = NULL, *free_slot = NULL;
    for (int i = 0; i < NWFAKE_MAX; i++) {
        if (nwfake_list[i].used && nwfake_same(nwfake_list[i].resource, resource)) hit = &nwfake_list[i];
        else if (!nwfake_list[i].used && !free_slot) free_slot = &nwfake_list[i];
    }
    if (op == CP_NWC_GET) { if (!hit) return -ENOENT; memcpy(password, hit->password, 128); return 0; }
    if (op == CP_NWC_REMOVE) { if (!hit) return -ENOENT; memset(hit, 0, sizeof(*hit)); return 0; }
    if (op != CP_NWC_SET || strlen(resource) >= sizeof(hit->resource) || memchr(user, 0, 128) == NULL || memchr(password, 0, 128) == NULL) return -EINVAL;
    if (!hit) { hit = free_slot; if (!hit) return -ENOSPC; }
    nwfake_sets++;
    memset(hit, 0, sizeof(*hit));
    hit->used = 1; hit->session = (flags & CP_NWCRED_SESSION) != 0;
    strcpy(hit->resource, resource); strcpy(hit->user, user); strcpy(hit->password, password);
    return 0;
}
static void nwfake_reset(void) { memset(nwfake_list, 0, sizeof(nwfake_list)); nwfake_fail = 0; nwfake_fail_after = 0; nwfake_sets = 0; nwfake_calls = 0; cp_nwcred_backend(nwfake_control); }
static int nwfake_stored(void) { int n = 0; for (int i = 0; i < NWFAKE_MAX; i++) n += nwfake_list[i].used && !nwfake_list[i].session; return n; }
static int nwfake_count(void) { int n = 0; for (int i = 0; i < NWFAKE_MAX; i++) n += nwfake_list[i].used; return n; }
/* Does any entry hold this text anywhere (the typed password must never be kept)? */
static int nwfake_holds(const char *text)
{
    size_t n = strlen(text);
    for (int i = 0; i < NWFAKE_MAX; i++) if (nwfake_list[i].used) {
        for (size_t j = 0; j + n <= sizeof(nwfake_list[i].password); j++) if (!memcmp(nwfake_list[i].password + j, text, n)) return 1;
        for (size_t j = 0; j + n <= sizeof(nwfake_list[i].user); j++) if (!memcmp(nwfake_list[i].user + j, text, n)) return 1;
    }
    return 0;
}
#endif
