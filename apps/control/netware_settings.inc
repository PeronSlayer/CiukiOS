/* SPDX-License-Identifier: MIT
 * fx-pointprint round c26: the registry transport of the NetWare client pages. The settings (apps/libprint/netware_config.h: Windows 98's own locations, from the Resource Kit CD's
 * WINDOWS.ADM) are read and written through the Win32 registry exchange the Control Panel already uses (desk_w32_exchange, w32/server.h W32R_*, as voodoo_settings.inc does), so a
 * non-administrator's write is the registry service's refusal (-EACCES) and the host tests drive it with an in-memory registry. Pure: no UI. */
#include <w32/server.h>
#include "../libprint/netware_config.h"

typedef uint32_t (*cpn_exchange_fn)(const void *, uint32_t, void *, uint32_t, uint32_t *);
struct cpn_link { cpn_exchange_fn x; };
struct cpn_reply { struct w32r_reply r; uint8_t bytes[640]; };

static int cpn_error(uint32_t e)
{
    switch (e) {
    case 0: return 0;
    case 2: case 3: case 259: return -ENOENT;
    case 5: return -EACCES;
    case 8: return -ENOMEM;
    default: return -EIO;
    }
}
/* One request: path for OPEN/CREATE, a value name, data with its type (UTF-16LE text, a DWORD or binary). */
static int cpn_call(cpn_exchange_fn x, unsigned op, uint32_t key, const char *path, const char *name, uint32_t type, const void *data, unsigned bytes, struct cpn_reply *out)
{
    uint8_t wire[sizeof(struct w32r_request) + 112 + 32 + 640];
    if (!path) path = "";
    if (!name) name = "";
    size_t p = strlen(path) + 1, n = strlen(name) + 1;
    if (p > 112 || n > 32 || bytes > 640) return -EINVAL;
    struct w32r_request r = {.version = 1, .op = op, .key = key, .path_bytes = (uint32_t)p, .name_bytes = (uint32_t)n,
        .access = op == W32R_OPEN ? 0x20019u : op == W32R_CREATE ? 0x2001fu : 0u, .type = type, .data_bytes = bytes};
    memcpy(wire, &r, sizeof(r));
    memcpy(wire + sizeof(r), path, p);
    memcpy(wire + sizeof(r) + p, name, n);
    if (bytes) memcpy(wire + sizeof(r) + p + n, data, bytes);
    uint32_t used = 0, e = x(wire, (uint32_t)(sizeof(r) + p + n + bytes), out, sizeof(*out), &used);
    if (e) return cpn_error(e);
    if (used < sizeof(out->r) || out->r.version != 1 || out->r.data_bytes > sizeof(out->bytes) || used != sizeof(out->r) + out->r.data_bytes) return -EIO;
    return cpn_error(out->r.error);
}
/* cp_order_reader's read: a REG_SZ (kind 1: at most cap - 1 characters and a NUL, non-ASCII as '?'), a 4-byte number (kind 2) or a REG_BINARY of exactly cap bytes (kind 3) of HKLM. */
static int cpn_read(void *ctx, const char *key, const char *value, int kind, void *out, size_t cap)
{
    struct cpn_link *l = ctx; struct cpn_reply r;
    int e = cpn_call(l->x, W32R_OPEN, W32R_HKLM, key, NULL, 0, NULL, 0, &r);
    if (e) return e;
    uint32_t handle = r.r.key;
    e = cpn_call(l->x, W32R_QUERY, handle, NULL, value, 0, NULL, 0, &r);
    if (!e) {
        if (kind == 2 && (r.r.type == 4u || r.r.type == 3u) && r.r.data_bytes == 4u && cap >= 4) memcpy(out, r.bytes, 4);
        else if (kind == 3 && r.r.type == 3u && r.r.data_bytes == cap) memcpy(out, r.bytes, cap);
        else if (kind == 1 && (r.r.type == 1u || r.r.type == 2u) && !(r.r.data_bytes % 2u) && cap) {
            size_t at = 0;
            for (unsigned i = 0; i + 1 < r.r.data_bytes && at + 1 < cap; i += 2) {
                unsigned c = r.bytes[i] | (unsigned)r.bytes[i + 1] << 8;
                if (!c) break;
                ((char *)out)[at++] = c < 128u ? (char)c : '?';
            }
            ((char *)out)[at] = 0;
        } else e = -EINVAL;
    }
    (void)cpn_call(l->x, W32R_CLOSE, handle, NULL, NULL, 0, NULL, 0, &r);
    return e;
}
static int cpn_write(void *ctx, const char *key, const char *value, int kind, const void *data, size_t n)
{
    struct cpn_link *l = ctx; struct cpn_reply r;
    uint8_t wide[640];
    int e = cpn_call(l->x, W32R_CREATE, W32R_HKLM, key, NULL, 0, NULL, 0, &r);
    if (e) return e;
    uint32_t handle = r.r.key;
    if (kind == 2) e = n == 4 ? cpn_call(l->x, W32R_SET, handle, NULL, value, 4u, data, 4u, &r) : -EINVAL;
    else if (kind == 3) e = n && n <= sizeof(wide) ? cpn_call(l->x, W32R_SET, handle, NULL, value, 3u, data, (unsigned)n, &r) : -EINVAL;
    else if (n < 1 || 2 * n > sizeof(wide) || ((const char *)data)[n - 1]) e = -EINVAL;
    else {
        for (size_t i = 0; i < n; i++) { wide[2 * i] = (uint8_t)((const char *)data)[i]; wide[2 * i + 1] = 0; }
        e = cpn_call(l->x, W32R_SET, handle, NULL, value, 1u, wide, (unsigned)(2 * n), &r);
    }
    if (!e) e = cpn_call(l->x, W32R_FLUSH, handle, NULL, NULL, 0, NULL, 0, &r);
    (void)cpn_call(l->x, W32R_CLOSE, handle, NULL, NULL, 0, NULL, 0, &r);
    return e;
}
static int cpn_remove(void *ctx, const char *key, const char *value)
{
    struct cpn_link *l = ctx; struct cpn_reply r;
    int e = cpn_call(l->x, W32R_OPEN, W32R_HKLM, key, NULL, 0, NULL, 0, &r);
    if (e == -ENOENT) return 0;
    if (e) return e;
    uint32_t handle = r.r.key;
    e = cpn_call(l->x, W32R_DELETE_VALUE, handle, NULL, value, 0, NULL, 0, &r);
    if (e == -ENOENT) e = 0;
    if (!e) e = cpn_call(l->x, W32R_FLUSH, handle, NULL, NULL, 0, NULL, 0, &r);
    (void)cpn_call(l->x, W32R_CLOSE, handle, NULL, NULL, 0, NULL, 0, &r);
    return e;
}
/* The settings as the registry holds them (invalid or absent values are Windows 98's defaults). 0 or -errno of a missing exchange. */
static int cpn_load(cpn_exchange_fn x, struct cp_nw_config *out)
{
    if (!x) { memset(out, 0, sizeof(*out)); out->first_drive = 'F'; out->login_script = 1; return -ENOSYS; }
    struct cpn_link l = { x };
    struct cp_order_reader rd = { &l, cpn_read };
    return cp_nw_config_read(&rd, out);
}
/* Writes what differs from `old` (cp_nw_config_write): 0, -EINVAL (an invalid value: nothing written), -EACCES (not an administrator), -errno. */
static int cpn_save(cpn_exchange_fn x, const struct cp_nw_config *now, const struct cp_nw_config *old)
{
    if (!x) return -ENOSYS;
    struct cpn_link l = { x };
    struct cp_order_writer wr = { &l, cpn_write, cpn_remove };
    return cp_nw_config_write(&wr, now, old);
}
