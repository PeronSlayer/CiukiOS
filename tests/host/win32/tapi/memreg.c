#define _POSIX_C_SOURCE 200809L
/* In-memory registry (case-insensitive keys and values, as Windows).
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "memreg.h"
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <pthread.h>
struct value { char *name; uint32_t type, size; unsigned char *data; };
struct key { int root; char *path; struct value *values; unsigned count; };
struct memreg { struct key *keys; unsigned count; int fail_after; pthread_mutex_t lock; };

struct memreg *memreg_new(void)
{
    struct memreg *r = calloc(1, sizeof(*r));
    r->fail_after = -1;
    pthread_mutex_init(&r->lock, 0);
    return r;
}
void memreg_free(struct memreg *r)
{
    if (!r) return;
    for (unsigned i = 0; i < r->count; i++) {
        for (unsigned k = 0; k < r->keys[i].count; k++) { free(r->keys[i].values[k].name); free(r->keys[i].values[k].data); }
        free(r->keys[i].values); free(r->keys[i].path);
    }
    free(r->keys); pthread_mutex_destroy(&r->lock); free(r);
}
void memreg_fail_writes(struct memreg *r, int after) { r->fail_after = after; }
static struct key *find(struct memreg *r, int root, const char *path)
{
    for (unsigned i = 0; i < r->count; i++) if (r->keys[i].root == root && !strcasecmp(r->keys[i].path, path)) return &r->keys[i];
    return 0;
}
static struct key *ensure(struct memreg *r, int root, const char *path)
{
    struct key *k = find(r, root, path);
    if (k) return k;
    /* parents exist implicitly: create them so enumeration sees them */
    char parent[512]; strncpy(parent, path, sizeof(parent) - 1); parent[sizeof(parent) - 1] = 0;
    char *slash = strrchr(parent, '\\');
    if (slash) { *slash = 0; ensure(r, root, parent); }
    r->keys = realloc(r->keys, (r->count + 1) * sizeof(*r->keys));
    k = &r->keys[r->count++];
    memset(k, 0, sizeof(*k)); k->root = root; k->path = strdup(path);
    return k;
}
int memreg_create_key(struct memreg *r, int root, const char *path)
{ pthread_mutex_lock(&r->lock); ensure(r, root, path); pthread_mutex_unlock(&r->lock); return 0; }
int memreg_key_exists(struct memreg *r, int root, const char *path)
{ pthread_mutex_lock(&r->lock); int e = find(r, root, path) != 0; pthread_mutex_unlock(&r->lock); return e; }
unsigned memreg_values(struct memreg *r)
{ unsigned n = 0; for (unsigned i = 0; i < r->count; i++) n += r->keys[i].count; return n; }
int memreg_get(struct memreg *r, int root, const char *path, const char *name, uint32_t *type, void *data, uint32_t *size)
{
    pthread_mutex_lock(&r->lock);
    struct key *k = find(r, root, path); int e = TC_ENOENT;
    for (unsigned i = 0; k && i < k->count; i++) if (!strcasecmp(k->values[i].name, name ? name : "")) {
        struct value *v = &k->values[i];
        if (type) *type = v->type;
        if (data && *size < v->size) { *size = v->size; e = TC_ERANGE; break; }
        if (data) memcpy(data, v->data, v->size);
        *size = v->size;
        /* REG_SZ readers expect the terminator excluded from length here */
        if (v->type == TC_REG_SZ && v->size && ((char *)v->data)[v->size - 1] == 0) (*size)--;
        e = 0; break;
    }
    pthread_mutex_unlock(&r->lock);
    return e;
}
int memreg_set(struct memreg *r, int root, const char *path, const char *name, uint32_t type, const void *data, uint32_t size)
{
    pthread_mutex_lock(&r->lock);
    if (r->fail_after == 0) { pthread_mutex_unlock(&r->lock); return TC_EIO; }
    if (r->fail_after > 0) r->fail_after--;
    struct key *k = ensure(r, root, path);
    struct value *v = 0;
    for (unsigned i = 0; i < k->count; i++) if (!strcasecmp(k->values[i].name, name ? name : "")) v = &k->values[i];
    if (!v) {
        k->values = realloc(k->values, (k->count + 1) * sizeof(*k->values));
        v = &k->values[k->count++]; memset(v, 0, sizeof(*v)); v->name = strdup(name ? name : "");
    }
    free(v->data); v->data = malloc(size ? size : 1); memcpy(v->data, data, size); v->size = size; v->type = type;
    pthread_mutex_unlock(&r->lock);
    return 0;
}
int memreg_enum_keys(struct memreg *r, int root, const char *path, unsigned index, char *out, unsigned cap)
{
    pthread_mutex_lock(&r->lock);
    size_t n = strlen(path); unsigned seen = 0; int e = 1;
    for (unsigned i = 0; i < r->count; i++) {
        struct key *k = &r->keys[i];
        if (k->root != root || strncasecmp(k->path, path, n) || k->path[n] != '\\' || strchr(k->path + n + 1, '\\')) continue;
        if (seen++ == index) { strncpy(out, k->path + n + 1, cap - 1); out[cap - 1] = 0; e = 0; break; }
    }
    pthread_mutex_unlock(&r->lock);
    return e;
}
int memreg_enum_values(struct memreg *r, int root, const char *path, unsigned index, char *name, unsigned cap, uint32_t *type, void *data, uint32_t *size)
{
    pthread_mutex_lock(&r->lock);
    struct key *k = find(r, root, path); int e = 1;
    if (k && index < k->count) {
        struct value *v = &k->values[index];
        strncpy(name, v->name, cap - 1); name[cap - 1] = 0;
        if (type) *type = v->type;
        if (data && *size >= v->size) { memcpy(data, v->data, v->size); *size = v->size; e = 0; }
        else { *size = v->size; e = data ? TC_ERANGE : 0; }
    }
    pthread_mutex_unlock(&r->lock);
    return e;
}
int memreg_delete_tree(struct memreg *r, int root, const char *path)
{
    pthread_mutex_lock(&r->lock);
    size_t n = strlen(path); int found = 0;
    for (unsigned i = 0; i < r->count;) {
        struct key *k = &r->keys[i];
        if (k->root == root && !strncasecmp(k->path, path, n) && (k->path[n] == 0 || k->path[n] == '\\')) {
            for (unsigned v = 0; v < k->count; v++) { free(k->values[v].name); free(k->values[v].data); }
            free(k->values); free(k->path);
            r->keys[i] = r->keys[--r->count]; found = 1; continue;
        }
        i++;
    }
    pthread_mutex_unlock(&r->lock);
    return found ? 0 : TC_ENOENT;
}
int memreg_delete_value(struct memreg *r, int root, const char *path, const char *name)
{
    pthread_mutex_lock(&r->lock);
    struct key *k = find(r, root, path); int e = TC_ENOENT;
    for (unsigned i = 0; k && i < k->count; i++) if (!strcasecmp(k->values[i].name, name)) {
        free(k->values[i].name); free(k->values[i].data); k->values[i] = k->values[--k->count]; e = 0; break;
    }
    pthread_mutex_unlock(&r->lock);
    return e;
}
static int b_get(void *c, int root, const char *k, const char *n, uint32_t *t, void *d, uint32_t *s) { return memreg_get(c, root, k, n, t, d, s); }
static int b_set(void *c, int root, const char *k, const char *n, uint32_t t, const void *d, uint32_t s) { return memreg_set(c, root, k, n, t, d, s); }
static int b_enum(void *c, int root, const char *k, unsigned i, char *o, unsigned cap) { return memreg_enum_keys(c, root, k, i, o, cap); }
static int b_tree(void *c, int root, const char *k) { return memreg_delete_tree(c, root, k); }
static int b_value(void *c, int root, const char *k, const char *n) { return memreg_delete_value(c, root, k, n); }
static int b_values(void *c, int root, const char *k, unsigned i, char *n, unsigned cap, uint32_t *t, void *d, uint32_t *s)
{ return memreg_enum_values(c, root, k, i, n, cap, t, d, s); }
void memreg_bind(struct memreg *r, struct tc_registry *out)
{
    out->ctx = r; out->get = b_get; out->set = b_set; out->enum_keys = b_enum; out->delete_tree = b_tree;
    out->delete_value = b_value; out->enum_values = b_values;
}
