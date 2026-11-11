/* SPDX-License-Identifier: LGPL-2.1-or-later
 * fx-bc-net7 (AX-8): tc_registry over the w32srv registry RPC (serial_registry.h). */
#include "serial_registry.h"
#include "../../sdk/win32/include/w32/server.h"
#include <stdlib.h>
#include <string.h>
#define REPLY_BYTES 8192u
struct reply { struct w32r_reply r; uint8_t bytes[REPLY_BYTES]; };
static uint32_t root_key(int root) { return root == TC_HKCU ? W32R_HKCU : W32R_HKLM; }
/* One request: header, path, name (UTF-8, NUL-terminated) and data. 0 or a Win32 error. */
static uint32_t call(struct serial_registry *s, uint32_t op, uint32_t key, const char *path, const char *name, uint32_t index,
                     uint32_t type, const void *data, uint32_t bytes, struct reply *out)
{
    if (!path) path = "";
    if (!name) name = "";
    size_t p = strlen(path) + 1, n = strlen(name) + 1, total = sizeof(struct w32r_request) + p + n + bytes;
    if (p > W32R_PATH || n > W32R_NAME || bytes > W32R_DATA) return 87;
    uint8_t *wire = calloc(1, total);
    if (!wire) return 8;
    struct w32r_request r = {.version = W32R_VERSION, .op = op, .key = key, .index = index, .type = type,
                             .access = op == W32R_OPEN ? 0x20019u : op == W32R_CREATE ? 0x2001fu : 0,
                             .path_bytes = (uint32_t)p, .name_bytes = (uint32_t)n, .data_bytes = bytes};
    memcpy(wire, &r, sizeof(r)); memcpy(wire + sizeof(r), path, p); memcpy(wire + sizeof(r) + p, name, n);
    if (bytes) memcpy(wire + sizeof(r) + p + n, data, bytes);
    uint32_t used = 0, e = s->exchange(wire, (uint32_t)total, out, sizeof(*out), &used);
    free(wire);
    if (e) return e;
    if (used < sizeof(out->r) || out->r.version != W32R_VERSION || out->r.name_bytes >= W32R_NAME) return 13;
    if (out->r.error) return out->r.error;
    unsigned names = out->r.name_bytes || op == W32R_ENUM_VALUE ? out->r.name_bytes + 1 : 0;
    if (names + out->r.data_bytes > REPLY_BYTES || used != sizeof(out->r) + names + out->r.data_bytes ||
        (names && (out->bytes[names - 1] || memchr(out->bytes, 0, names - 1)))) return 13;
    return 0;
}
static uint32_t open_key(struct serial_registry *s, int root, const char *path, int create, uint32_t *key, struct reply *r)
{
    uint32_t e = call(s, create ? W32R_CREATE : W32R_OPEN, root_key(root), path, NULL, 0, 0, NULL, 0, r);
    *key = e ? 0 : r->r.key;
    return e;
}
static void close_key(struct serial_registry *s, uint32_t key, struct reply *r)
{ if (key) (void)call(s, W32R_CLOSE, key, NULL, NULL, 0, 0, NULL, 0, r); }
static int core_error(uint32_t e) { return !e ? TC_OK : e == 2 || e == 3 || e == 259 ? TC_ENOENT : e == 8 ? TC_ENOMEM : e == 234 ? TC_ERANGE : TC_EIO; }
/* REG_SZ/REG_EXPAND_SZ: UTF-16LE on the wire, UTF-8 for the core. */
static int from_utf16(const uint8_t *in, uint32_t bytes, char *out, uint32_t cap, uint32_t *length)
{
    uint32_t at = 0;
    for (uint32_t i = 0; i + 1 < bytes; i += 2) {
        uint32_t c = in[i] | (uint32_t)in[i + 1] << 8;
        if (!c) break;
        if (c >= 0xd800 && c <= 0xdbff && i + 3 < bytes) {
            uint32_t low = in[i + 2] | (uint32_t)in[i + 3] << 8;
            if (low >= 0xdc00 && low <= 0xdfff) { c = 0x10000 + ((c - 0xd800) << 10) + (low - 0xdc00); i += 2; }
        }
        unsigned n = c < 0x80 ? 1 : c < 0x800 ? 2 : c < 0x10000 ? 3 : 4;
        if (at + n + 1 > cap) return TC_ERANGE;
        if (n == 1) out[at++] = (char)c;
        else {
            out[at++] = (char)((n == 2 ? 0xc0 : n == 3 ? 0xe0 : 0xf0) | (c >> (6 * (n - 1))));
            for (unsigned k = n - 1; k; k--) out[at++] = (char)(0x80 | ((c >> (6 * (k - 1))) & 63));
        }
    }
    out[at++] = 0; *length = at;
    return 0;
}
static uint32_t to_utf16(const char *in, uint32_t length, uint8_t *out, uint32_t cap)
{
    uint32_t at = 0;
    for (uint32_t i = 0; i < length && in[i];) {
        uint32_t c = (uint8_t)in[i++]; unsigned more = c >= 0xf0 ? 3 : c >= 0xe0 ? 2 : c >= 0xc0 ? 1 : 0;
        if (more) c &= 0x3f >> more;
        while (more-- && i < length) c = c << 6 | ((uint8_t)in[i++] & 63);
        if (c > 0xffff) { if (at + 4 > cap) return 0; uint32_t h = 0xd800 + ((c - 0x10000) >> 10), l = 0xdc00 + ((c - 0x10000) & 1023);
            out[at++] = (uint8_t)h; out[at++] = (uint8_t)(h >> 8); out[at++] = (uint8_t)l; out[at++] = (uint8_t)(l >> 8); continue; }
        if (at + 2 > cap) return 0;
        out[at++] = (uint8_t)c; out[at++] = (uint8_t)(c >> 8);
    }
    if (at + 2 > cap) return 0;
    out[at++] = 0; out[at++] = 0;
    return at;
}
static int value_out(const struct reply *r, unsigned offset, uint32_t *type, void *data, uint32_t *size)
{
    *type = r->r.type;
    const uint8_t *bytes = r->bytes + offset;
    if (r->r.type == TC_REG_SZ || r->r.type == 2) return from_utf16(bytes, r->r.data_bytes, data, *size, size);
    if (r->r.data_bytes > *size) return TC_ERANGE;
    memcpy(data, bytes, r->r.data_bytes); *size = r->r.data_bytes;
    return 0;
}
static int get(void *ctx, int root, const char *path, const char *name, uint32_t *type, void *data, uint32_t *size)
{
    struct serial_registry *s = ctx; struct reply *r = malloc(sizeof(*r)); uint32_t key;
    if (!r) return TC_ENOMEM;
    uint32_t e = open_key(s, root, path, 0, &key, r);
    int result = core_error(e);
    if (!e) {
        e = call(s, W32R_QUERY, key, NULL, name, 0, 0, NULL, 0, r);
        result = e ? core_error(e) : value_out(r, 0, type, data, size);
        close_key(s, key, r);
    }
    free(r);
    return result;
}
static int set(void *ctx, int root, const char *path, const char *name, uint32_t type, const void *data, uint32_t size)
{
    struct serial_registry *s = ctx; struct reply *r = malloc(sizeof(*r)); uint8_t *wide = NULL; uint32_t key;
    if (!r) return TC_ENOMEM;
    if (type == TC_REG_SZ) {
        if (!(wide = malloc(size * 4u + 4u))) { free(r); return TC_ENOMEM; }
        size = to_utf16(data, size, wide, size * 4u + 4u); data = wide;
    }
    uint32_t e = open_key(s, root, path, 1, &key, r);
    if (!e) { e = call(s, W32R_SET, key, NULL, name, 0, type, data, size, r); close_key(s, key, r); }
    free(wide); free(r);
    return core_error(e);
}
static int enum_keys(void *ctx, int root, const char *path, unsigned index, char *name, unsigned cap)
{
    struct serial_registry *s = ctx; struct reply *r = malloc(sizeof(*r)); uint32_t key;
    if (!r) return TC_ENOMEM;
    uint32_t e = open_key(s, root, path, 0, &key, r);
    int result = e ? 1 : 0;   /* an absent key has no subkeys */
    if (!e) {
        e = call(s, W32R_ENUM_KEY, key, NULL, NULL, index, 0, NULL, 0, r);
        if (e || r->r.name_bytes + 1 > cap) result = 1;
        else memcpy(name, r->bytes, r->r.name_bytes + 1);
        close_key(s, key, r);
    }
    free(r);
    return result;
}
static int enum_values(void *ctx, int root, const char *path, unsigned index, char *name, unsigned cap, uint32_t *type, void *data, uint32_t *size)
{
    struct serial_registry *s = ctx; struct reply *r = malloc(sizeof(*r)); uint32_t key;
    if (!r) return TC_ENOMEM;
    uint32_t e = open_key(s, root, path, 0, &key, r);
    int result = e ? 1 : 0;
    if (!e) {
        e = call(s, W32R_ENUM_VALUE, key, NULL, NULL, index, 0, NULL, 0, r);
        if (e || r->r.name_bytes + 1 > cap) result = 1;
        else { memcpy(name, r->bytes, r->r.name_bytes + 1); if (value_out(r, r->r.name_bytes + 1, type, data, size)) result = 1; }
        close_key(s, key, r);
    }
    free(r);
    return result;
}
/* The Serial Terminal never removes telephony keys: Control Panel owns them. */
static int refuse_tree(void *ctx, int root, const char *path) { (void)ctx; (void)root; (void)path; return TC_EIO; }
static int refuse_value(void *ctx, int root, const char *path, const char *name) { (void)ctx; (void)root; (void)path; (void)name; return TC_EIO; }
void serial_registry_bind(struct serial_registry *s, serial_registry_exchange exchange, struct tc_registry *out)
{
    s->exchange = exchange;
    *out = (struct tc_registry){s, get, set, enum_keys, refuse_tree, refuse_value, enum_values};
}
