/* SPDX-License-Identifier: MIT
 * fx-voodoo12 round 3: an in-memory HKLM answering the Control Panel's W32R
 * registry exchange (w32/server.h): OPEN, CREATE (a refusal on request),
 * CLOSE, FLUSH, SET, QUERY, DELETE_VALUE. Shared by voodoo_settings_test.c
 * and desktop/voodoo_page_test.c. The includer defines CHECK. */
#ifndef CIUKI_VOODOO_REGISTRY_FIXTURE_H
#define CIUKI_VOODOO_REGISTRY_FIXTURE_H
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <w32/server.h>
struct vr_reply { struct w32r_reply r; uint8_t bytes[512]; };
/* ---- in-memory HKLM ---- */
struct value { char key[64], name[32]; uint32_t type, bytes; uint8_t data[64]; int used; };
static struct value values[64];
static char keys[8][64];
static unsigned key_count, flushes, deny_create, exchanges;
static inline uint32_t open_key(const char *path, int create)
{
    for (unsigned i = 0; i < key_count; i++) if (!strcmp(keys[i], path)) return 0x100u + i;
    if (!create || key_count == 8) return 0;
    snprintf(keys[key_count], sizeof(keys[0]), "%s", path);
    return 0x100u + key_count++;
}
static inline struct value *find(uint32_t key, const char *name)
{
    for (unsigned i = 0; i < 64; i++)
        if (values[i].used && !strcmp(values[i].key, keys[key - 0x100u]) && !strcmp(values[i].name, name)) return &values[i];
    return NULL;
}
static inline uint32_t exchange(const void *in, uint32_t bytes, void *out_, uint32_t cap, uint32_t *used)
{
    exchanges++;
    const struct w32r_request *q = in;
    struct vr_reply *out = out_;
    memset(out, 0, sizeof(*out));
    CHECK(cap >= sizeof(out->r) && bytes == sizeof(*q) + q->path_bytes + q->name_bytes + q->data_bytes && q->version == 1);
    const char *path = (const char *)in + sizeof(*q), *name = path + q->path_bytes;
    const uint8_t *data = (const uint8_t *)name + q->name_bytes;
    out->r.version = 1;
    *used = sizeof(out->r);
    switch (q->op) {
    case W32R_OPEN: case W32R_CREATE:
        CHECK(q->key == W32R_HKLM);
        if (q->op == W32R_CREATE && deny_create) { out->r.error = 5; break; }
        out->r.key = open_key(path, q->op == W32R_CREATE);
        if (!out->r.key) out->r.error = 2;
        break;
    case W32R_CLOSE: case W32R_FLUSH: if (q->op == W32R_FLUSH) flushes++; break;
    case W32R_SET: {
        struct value *v = find(q->key, name);
        for (unsigned i = 0; !v && i < 64; i++) if (!values[i].used) v = &values[i];
        CHECK(v && q->data_bytes <= sizeof(v->data));
        *v = (struct value){.type = q->type, .bytes = q->data_bytes, .used = 1};
        snprintf(v->key, sizeof(v->key), "%s", keys[q->key - 0x100u]);
        snprintf(v->name, sizeof(v->name), "%s", name);
        memcpy(v->data, data, q->data_bytes);
        break;
    }
    case W32R_QUERY: {
        struct value *v = find(q->key, name);
        if (!v) { out->r.error = 2; break; }
        out->r.type = v->type; out->r.data_bytes = v->bytes;
        memcpy(out->bytes, v->data, v->bytes);
        *used += v->bytes;
        break;
    }
    case W32R_DELETE_VALUE: {
        struct value *v = find(q->key, name);
        if (!v) out->r.error = 2; else v->used = 0;
        break;
    }
    default: CHECK(!"unexpected op");
    }
    return 0;
}
static inline void put_text(const char *key, const char *name, const char *text)
{
    uint32_t k = open_key(key, 1);
    struct value *v = find(k, name);
    for (unsigned i = 0; !v && i < 64; i++) if (!values[i].used) v = &values[i];
    *v = (struct value){.type = 1, .used = 1};
    snprintf(v->key, sizeof(v->key), "%s", key); snprintf(v->name, sizeof(v->name), "%s", name);
    for (; *text; text++) { v->data[v->bytes++] = (uint8_t)*text; v->data[v->bytes++] = 0; }
    v->data[v->bytes++] = 0; v->data[v->bytes++] = 0;
}
static inline void put_dword(const char *key, const char *name, uint32_t d)
{
    uint32_t k = open_key(key, 1);
    struct value *v = find(k, name);
    for (unsigned i = 0; !v && i < 64; i++) if (!values[i].used) v = &values[i];
    *v = (struct value){.type = 4, .bytes = 4, .used = 1};
    snprintf(v->key, sizeof(v->key), "%s", key); snprintf(v->name, sizeof(v->name), "%s", name);
    memcpy(v->data, &d, 4);
}
/* A value as text (REG_SZ ASCII, REG_DWORD decimal), NULL when absent. */
static inline const char *vr_text(const char *key, const char *name)
{
    static char text[64];
    uint32_t k = open_key(key, 0);
    struct value *v = k ? find(k, name) : NULL;
    if (!v) return NULL;
    if (v->type == 4) { uint32_t d; memcpy(&d, v->data, 4); snprintf(text, sizeof(text), "%u", d); return text; }
    unsigned at = 0;
    for (unsigned i = 0; i + 1 < v->bytes && v->data[i] && at + 1 < sizeof(text); i += 2) text[at++] = (char)v->data[i];
    text[at] = 0;
    return text;
}
static inline void vr_reset(void) { memset(values, 0, sizeof(values)); memset(keys, 0, sizeof(keys)); key_count = flushes = deny_create = 0; }
#endif
