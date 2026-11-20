/* fx-gap61 w32r3: the computer name at w32srv start-up (apps/w32srv/identity.c) over a
 * minimal registry tree and a fake native System root.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#define W32SRV_GUEST 1
/* The SDK registry header is not includable beside the host libc: its guard is set
 * here and the four calls the sync uses are declared. */
#define CIUKI_SDK_REGISTRY_H
#include <stddef.h>
#include <stdint.h>
struct reg_root;
struct reg_root *reg_open_root(const char *);
void reg_close_root(struct reg_root *);
int reg_get_string(struct reg_root *, const char *, const char *, char *, size_t *);
int reg_set_string(struct reg_root *, const char *, const char *, const char *);
#include "../../../apps/w32srv/identity.c"
#include <assert.h>
#include <stdlib.h>
static struct wr_server server;
static struct wr_key key_pool[16];
static unsigned keys_used;
int wr_equal(const char *a, const char *b) { return !strcasecmp(a, b); }
struct wr_key *wr_child(struct wr_server *s, struct wr_key *k, const char *name) {
    (void)s;
    for (unsigned i = 0; i < keys_used; i++) if (key_pool[i].parent == k && !strcasecmp(key_pool[i].name, name)) return &key_pool[i];
    return NULL;
}
struct wr_key *wr_add_key(struct wr_server *s, struct wr_key *k, const char *name, unsigned hive) {
    (void)s; assert(keys_used < 16);
    key_pool[keys_used] = (struct wr_key){.parent = k, .name = strdup(name), .hive = hive};
    return &key_pool[keys_used++];
}
uint32_t wr_put(struct wr_server *s, struct wr_key *k, const char *name, uint32_t type, const void *data, uint32_t n) {
    (void)s;
    struct wr_value *v = k->values;
    for (; v; v = v->next) if (!strcasecmp(v->name, name)) break;
    if (!v) { v = calloc(1, sizeof(*v)); v->name = strdup(name); v->next = k->values; k->values = v; }
    free(v->data); v->data = malloc(n); memcpy(v->data, data, n); v->type = type; v->bytes = n;
    return 0;
}
/* The native registry: one string, with failure switches. */
static char native[64]; static int native_present, native_writable, root_open_fails;
struct reg_root { int unused; };
static struct reg_root the_root;
struct reg_root *reg_open_root(const char *name) { assert(!strcmp(name, "System")); return root_open_fails ? NULL : &the_root; }
void reg_close_root(struct reg_root *r) { assert(r == &the_root); }
int reg_get_string(struct reg_root *r, const char *key, const char *name, char *out, size_t *size) {
    (void)r; assert(!strcmp(key, "System\\Identity") && !strcmp(name, "ComputerName"));
    if (!native_present) return -1;
    assert(strlen(native) + 1 <= *size); strcpy(out, native); return 0;
}
int reg_set_string(struct reg_root *r, const char *key, const char *name, const char *value) {
    (void)r; assert(!strcmp(key, "System\\Identity") && !strcmp(name, "ComputerName"));
    if (!native_writable) return -1;
    strcpy(native, value); native_present = 1; return 0;
}
static void value_of(const char *path, char out[32]) {
    server.roots[0] = &key_pool[0];
    struct wr_key *k = key_at(&server, path); out[0] = 0;
    char tmp[WI_MAX + 1] = ""; if (stored(k, tmp)) strcpy(out, tmp);
}
#define ACTIVE "System\\CurrentControlSet\\Control\\ComputerName\\ActiveComputerName"
#define PENDING "System\\CurrentControlSet\\Control\\ComputerName\\ComputerName"
static void seed(const char *active, const char *pending) {
    char t[32]; value_of(ACTIVE, t);
    struct wr_key *a = key_at(&server, ACTIVE), *p = key_at(&server, PENDING);
    if (active) assert(store(&server, a, active));
    if (pending) assert(store(&server, p, pending));
}
int main(void) {
    char a[32], p[32];
    key_pool[0] = (struct wr_key){.name = "HKLM"}; keys_used = 1; server.roots[0] = &key_pool[0];
    /* First start, native name known: both values take it (upper case). */
    strcpy(native, "retrobox"); native_present = 1;
    wr_identity_sync(&server); value_of(ACTIVE, a); value_of(PENDING, p);
    assert(!strcmp(a, "RETROBOX") && !strcmp(p, "RETROBOX"));
    /* SetComputerName stored a new name: the next start adopts it into the native registry. */
    native_writable = 1; seed(NULL, "NEWNAME");
    wr_identity_sync(&server); value_of(ACTIVE, a); value_of(PENDING, p);
    assert(!strcmp(native, "NEWNAME") && !strcmp(a, "NEWNAME") && !strcmp(p, "NEWNAME"));
    /* A native root that refuses the write keeps its own name: the single name is never split. */
    native_writable = 0; seed(NULL, "OTHER");
    wr_identity_sync(&server); value_of(ACTIVE, a);
    assert(!strcmp(a, "NEWNAME") && !strcmp(native, "NEWNAME"));
    /* Nothing was stored since the last start: the native name wins (Setup or Control Panel changed it). */
    strcpy(native, "SETUPNAME"); wr_identity_sync(&server); value_of(ACTIVE, a); value_of(PENDING, p);
    assert(!strcmp(a, "SETUPNAME") && !strcmp(p, "SETUPNAME"));
    /* A stored name that is not valid is ignored. */
    seed(NULL, "BAD NAME"); wr_identity_sync(&server); value_of(PENDING, p);
    assert(!strcmp(p, "SETUPNAME"));
    /* Native registry unreadable: the Win32 values stay; an empty hive gets the image default. */
    root_open_fails = 1; seed(NULL, "KEEP"); wr_identity_sync(&server); value_of(ACTIVE, a);
    assert(!strcmp(a, "SETUPNAME") || !strcmp(a, "KEEP"));
    keys_used = 1; key_pool[0].values = NULL; wr_identity_sync(&server); value_of(ACTIVE, a);
    assert(!strcmp(a, "CIUKIOS"));
    puts("PASS w32srv computer name start-up sync (native adoption, active/stored values, defaults)");
    return 0;
}
