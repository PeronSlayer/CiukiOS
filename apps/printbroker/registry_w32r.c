/* See registry_w32r.h. SPDX-License-Identifier: MIT */
#include "registry_w32r.h"
#include "../../sdk/win32/include/w32/server.h"
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

static int map_error(uint32_t e)
{
    switch (e) {
    case 0: return 0;
    case 2: case 3: return -ENOENT;
    case 5: return -EACCES;
    case 87: return -EINVAL;
    case 1018: return -ESTALE;
    default: return -EIO;
    }
}
/* One exchange: request header, path (with NUL), name (with NUL), data. */
static int exchange(struct reg_remote *r, uint32_t op, uint32_t key, uint32_t type, const char *path, const char *name,
                    const void *data, size_t data_bytes, struct w32r_reply *reply, uint8_t *tail, size_t tail_cap, size_t *tail_used)
{
    size_t pn = strlen(path) + 1, nn = strlen(name) + 1;
    if (pn > W32R_PATH || nn > W32R_NAME || data_bytes > W32R_DATA) return -EINVAL;
    size_t n = sizeof(struct w32r_request) + pn + nn + data_bytes;
    uint8_t *in = malloc(n); uint8_t *out = malloc(sizeof(*reply) + tail_cap);
    if (!in || !out) { free(in); free(out); return -ENOMEM; }
    struct w32r_request q = {.version = W32R_VERSION, .op = op, .key = key, .type = type,
                             .access = (op == W32R_OPEN || op == W32R_CREATE) ? 0xf003fu : 0u,
                             .path_bytes = (uint32_t)pn, .name_bytes = (uint32_t)nn, .data_bytes = (uint32_t)data_bytes};
    memcpy(in, &q, sizeof(q)); memcpy(in + sizeof(q), path, pn); memcpy(in + sizeof(q) + pn, name, nn);
    if (data_bytes) memcpy(in + sizeof(q) + pn + nn, data, data_bytes);
    size_t used = 0;
    int e = reg_remote_win32(r, in, n, out, sizeof(*reply) + tail_cap, &used) ? -(errno ? errno : EIO) : 0;
    if (!e && (used < sizeof(*reply))) e = -EPROTO;
    if (!e) {
        memcpy(reply, out, sizeof(*reply));
        if (reply->version != W32R_VERSION) e = -EPROTO;
        size_t extra = used - sizeof(*reply);
        if (!e && tail && extra <= tail_cap) { memcpy(tail, out + sizeof(*reply), extra); if (tail_used) *tail_used = extra; }
    }
    memset(in, 0, n); free(in); free(out);
    return e;
}
static int open_key(struct reg_remote *r, uint32_t op, const char *path, uint32_t *handle)
{
    struct w32r_reply rep;
    int e = exchange(r, op, W32R_HKLM, 0, path, "", NULL, 0, &rep, NULL, 0, NULL);
    if (e) return e;
    e = map_error(rep.error);
    if (!e) *handle = rep.key;
    return e;
}
static void close_key(struct reg_remote *r, uint32_t handle)
{ struct w32r_reply rep; (void)exchange(r, W32R_CLOSE, handle, 0, "", "", NULL, 0, &rep, NULL, 0, NULL); }
int ppb_reg_path_allowed(const char *path)
{
    static const char root[] = PP_REG_DRIVERS "\\";
    if (!path || strncasecmp(path, root, sizeof(root) - 1)) return -EACCES;
    const char *leaf = path + sizeof(root) - 1;
    if (!*leaf || strchr(leaf, '\\') || strlen(path) >= W32R_PATH) return -EACCES;
    return 0;
}
int ppb_reg_remove(struct reg_remote *r, const char *path)
{
    int e = ppb_reg_path_allowed(path); if (e) return e;
    char parent[PP_PATH]; const char *slash = strrchr(path, '\\');
    size_t pn = (size_t)(slash - path);
    if (pn >= sizeof(parent)) return -ENAMETOOLONG;
    memcpy(parent, path, pn); parent[pn] = 0;
    uint32_t handle = 0;
    e = open_key(r, W32R_OPEN, parent, &handle);
    if (e == -ENOENT) return 0;
    if (e) return e;
    struct w32r_reply rep;
    e = exchange(r, W32R_DELETE_KEY, handle, 0, slash + 1, "", NULL, 0, &rep, NULL, 0, NULL);
    if (!e) { e = map_error(rep.error); if (e == -ENOENT) e = 0; }
    close_key(r, handle);
    return e;
}
int ppb_reg_put(struct reg_remote *r, const struct pp_reg_key *k)
{
    if (!r || !k) return -EINVAL;
    int e = ppb_reg_path_allowed(k->path); if (e) return e;
    if ((e = ppb_reg_remove(r, k->path))) return e;
    uint32_t handle = 0;
    if ((e = open_key(r, W32R_CREATE, k->path, &handle))) return e;
    for (uint32_t i = 0; !e && i < k->count && i < PP_REG_VALUES; i++) {
        const struct pp_reg_value *v = &k->values[i];
        uint8_t wide[2 * PP_REG_VALUE_BYTES]; const void *data = v->data; size_t n = v->bytes;
        if (v->type == PP_REG_SZ || v->type == PP_REG_MULTI_SZ) {    /* canonical UTF-16LE on the wire; the data is ASCII */
            for (size_t j = 0; j < n; j++) { if (v->data[j] >= 0x80) { e = -EILSEQ; break; } wide[2 * j] = v->data[j]; wide[2 * j + 1] = 0; }
            data = wide; n *= 2;
        }
        if (e) break;
        struct w32r_reply rep;
        e = exchange(r, W32R_SET, handle, v->type, "", v->name, data, n, &rep, NULL, 0, NULL);
        if (!e) e = map_error(rep.error);
    }
    close_key(r, handle);
    if (e) (void)ppb_reg_remove(r, k->path);     /* never leave half a driver key */
    return e;
}
int ppb_reg_policy(struct reg_remote *r, unsigned *policy)
{
    if (!r || !policy) return -EINVAL;
    *policy = PP_SIGNING_DEFAULT;
    uint32_t handle = 0;
    int e = open_key(r, W32R_OPEN, "Software\\Microsoft\\Driver Signing", &handle);
    if (e == -ENOENT) return 0;
    if (e) return e;
    struct w32r_reply rep; uint8_t tail[64 + 16]; size_t used = 0;
    e = exchange(r, W32R_QUERY, handle, 0, "", "Policy", NULL, 0, &rep, tail, sizeof(tail), &used);
    if (!e) e = map_error(rep.error);
    close_key(r, handle);
    if (e == -ENOENT) return 0;
    if (e) return e;
    if (rep.data_bytes != used || rep.data_bytes > 16) return -EPROTO;
    return pp_signing_policy(tail, rep.data_bytes, policy);
}
