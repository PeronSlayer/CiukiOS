/* SPDX-License-Identifier: MIT
 * fx-pointprint continuation 21: see netprint_order.h. */
#include "netprint_order.h"
#include <errno.h>
#include <string.h>
#include <strings.h>
#include <stdlib.h>
#if defined(__i386__) || defined(CP_ORDER_W32R)
#include "../../sdk/win32/include/w32/server.h"
#include "../../sdk/libreg/transport.h"
#endif

static int name_is(const char *s, size_t n, const char *name) { return strlen(name) == n && !strncasecmp(s, name, n); }
enum cp_provider cp_provider_order_resolve(const char *order, const uint32_t *ms_call, const uint32_t *nw_call)
{
    if (order) {
        const char *p = order;
        while (*p) {
            while (*p == ' ' || *p == '\t' || *p == ',') p++;
            const char *e = p;
            while (*e && *e != ',') e++;
            const char *end = e;
            while (end > p && (end[-1] == ' ' || end[-1] == '\t')) end--;
            size_t n = (size_t)(end - p);
            if (name_is(p, n, "MSNP32") || name_is(p, n, "LanmanWorkstation")) return CP_PROVIDER_SMB;
            if (name_is(p, n, "NWNP32") || name_is(p, n, "NWCWorkstation")) return CP_PROVIDER_NETWARE;
            p = e;
        }
    }
    if (ms_call && nw_call) return *nw_call < *ms_call ? CP_PROVIDER_NETWARE : CP_PROVIDER_SMB;
    return CP_PROVIDER_SMB;
}
int cp_provider_order_read(const struct cp_order_reader *r, enum cp_provider *first, int *source)
{
    if (!first) return -EINVAL;
    *first = CP_PROVIDER_SMB;
    if (source) *source = 0;
    if (!r || !r->read) return 0;
    char text[160]; memset(text, 0, sizeof(text));
    int e = r->read(r->ctx, CP_ORDER_PATH, CP_ORDER_VALUE, 1, text, sizeof(text) - 1);
    if (e == 0) {
        text[sizeof(text) - 1] = 0;
        enum cp_provider f = cp_provider_order_resolve(text, NULL, NULL);
        /* a list that names neither provider is absent: fall through to CallOrder */
        const char *p = text; int known = 0;
        for (; *p && !known; ) {
            while (*p == ' ' || *p == '\t' || *p == ',') p++;
            const char *q = p; while (*q && *q != ',') q++;
            const char *end = q; while (end > p && (end[-1] == ' ' || end[-1] == '\t')) end--;
            size_t n = (size_t)(end - p);
            known = name_is(p, n, "MSNP32") || name_is(p, n, "LanmanWorkstation") || name_is(p, n, "NWNP32") || name_is(p, n, "NWCWorkstation");
            p = q;
        }
        if (known) { *first = f; if (source) *source = 1; return 0; }
    } else if (e != -ENOENT) {
        return 0;               /* the registry cannot be read: the default, not a failure of the worker (and no second attempt on a failed link) */
    }
    uint32_t ms = 0, nw = 0; int have_ms = 0, have_nw = 0;
    if (r->read(r->ctx, CP_ORDER_MSNP32, CP_ORDER_CALL_VALUE, 2, &ms, sizeof(ms)) == 0) have_ms = 1;
    if (r->read(r->ctx, CP_ORDER_NWNP32, CP_ORDER_CALL_VALUE, 2, &nw, sizeof(nw)) == 0) have_nw = 1;
    if (have_ms && have_nw) { *first = cp_provider_order_resolve(NULL, &ms, &nw); if (source) *source = 2; }
    return 0;
}

#if defined(__i386__) || defined(CP_ORDER_W32R)
/* The registry broker's read protocol (W32R, <w32/server.h>), as apps/hwreport/uninstall.c reads HKLM. */
struct order_response { struct w32r_reply header; uint8_t bytes[W32R_MAX - sizeof(struct w32r_reply)]; };
static struct reg_remote order_broker = { .fd = -1 };
static uint32_t order_call(struct reg_remote *link, struct order_response *r, unsigned op, uint32_t key, const char *path, const char *name)
{
    if (!path) path = "";
    if (!name) name = "";
    size_t p = strlen(path) + 1, n = strlen(name) + 1;
    if (p > W32R_PATH || n > W32R_NAME) return 87;
    size_t size = sizeof(struct w32r_request) + p + n;
    uint8_t *wire = malloc(size); if (!wire) return 8;
    struct w32r_request a = { .version = W32R_VERSION, .op = op, .key = key, .access = 0x20019, .path_bytes = (uint32_t)p, .name_bytes = (uint32_t)n };
    memcpy(wire, &a, sizeof(a)); memcpy(wire + sizeof(a), path, p); memcpy(wire + sizeof(a) + p, name, n);
    size_t used = 0;
    int e = reg_remote_win32(link, wire, size, r, sizeof(*r), &used);
    free(wire);
    if (e) return 1062;
    if (used < sizeof(r->header) || r->header.version != W32R_VERSION || r->header.data_bytes > W32R_DATA) return 13;
    return r->header.error;
}
static int native_read(void *ctx, const char *key, const char *value, int kind, void *out, size_t cap)
{
    struct reg_remote *link = ctx;
    struct order_response *r = malloc(sizeof(*r)); if (!r) return -ENOMEM;
    int result = -EIO;
    uint32_t e = order_call(link, r, W32R_OPEN, W32R_HKLM, key, NULL);
    if (e == 2) { free(r); return -ENOENT; }
    if (!e) {
        uint32_t handle = r->header.key;
        e = order_call(link, r, W32R_QUERY, handle, NULL, value);
        if (!e) {
            size_t count = r->header.data_bytes;
            if (kind == 2 && (r->header.type == 4 || r->header.type == 3) && count == 4 && cap >= 4) { memcpy(out, r->bytes, 4); result = 0; }   /* a 4-byte REG_BINARY too, as Windows 9x's RegEntry::GetNumber reads it */
            else if (kind == 3 && r->header.type == 3 && count == cap) { memcpy(out, r->bytes, cap); result = 0; }
            else if (kind == 1 && (r->header.type == 1 || r->header.type == 2) && !(count % 2)) {
                size_t at = 0;
                for (size_t i = 0; i + 1 < count && at + 1 < cap; i += 2) {
                    uint32_t c = r->bytes[i] | (uint32_t)r->bytes[i + 1] << 8;
                    if (!c) break;
                    ((char *)out)[at++] = c < 128 ? (char)c : '?';
                }
                ((char *)out)[at] = 0; result = 0;
            }
        } else if (e == 2) result = -ENOENT;
        (void)order_call(link, r, W32R_CLOSE, handle, NULL, NULL);
    }
    free(r);
    return result;
}
static struct cp_order_reader native_reader = { &order_broker, native_read };
const struct cp_order_reader *cp_provider_order_native(void) { return &native_reader; }
/* The same reader over an existing registry link (tests, and callers that hold one). */
struct cp_order_reader cp_provider_order_over(struct reg_remote *link) { return (struct cp_order_reader){ link, native_read }; }
#else
const struct cp_order_reader *cp_provider_order_native(void) { return NULL; }
#endif
