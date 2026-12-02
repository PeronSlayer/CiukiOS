/* fx-pointprint continuation 18 (decisions 3-5): the print broker's registry client (apps/printbroker/registry_w32r.c,
 * the SYSTEM role 10 of CIUKI_SECURITY_ROLE_PRINT) linked with the PRODUCTION registry broker, the production Win32
 * hive (apps/w32srv/registry.c, storage.c, defaults.c) and libreg's streaming transport. Only the kernel boundary is
 * a spy: the retained link names a peer of the role, exactly the rb_identity apps/registry/kernel_adapter.c builds
 * from QUERY_PEER for a SYSTEM service (uid 0, session 0, not interactive, no groups, role 10).
 * Checks: the SYSTEM print role is admitted and may create/replace/remove the driver key below
 * HKLM\System\CurrentControlSet\Control\Print\Environments\Windows 4.0\Drivers (the key is addressable in the Win32
 * hive view, survives a flush and a reload, values are UTF-16LE strings) and read Software\Microsoft\Driver Signing;
 * a Standard user and a Guest cannot write the layout; a Standard user can read it.
 * SPDX-License-Identifier: MIT */
#define _POSIX_C_SOURCE 200809L
#include "../../../apps/registry/broker.h"
#include "../../../apps/printbroker/registry_w32r.h"
#include "../../../apps/libprint/netprint_order.h"
#include "../../../sdk/libreg/internal.h"
#include "../../../sdk/libreg/transport.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

enum { PEER_PRINT, PEER_STANDARD, PEER_GUEST, PEER_ADMIN, PEERS };
struct boundary {
    struct rb_identity peer[PEERS]; int live[PEERS]; unsigned refs[PEERS];
    char *roots[2]; size_t lengths[2]; unsigned writes;
};
static struct boundary f;
static struct rb_broker broker;
static unsigned machine_hive_writes;
static int inspect(void *p, uintptr_t lease, struct rb_identity *out)
{ struct boundary *b = p; if (!lease || lease > PEERS || !b->live[lease - 1]) return -ESRCH; *out = b->peer[lease - 1]; return 0; }
static int role(void *p) { (void)p; return 0; }
static int retain(void *p, uintptr_t l) { struct boundary *b = p; if (!l || l > PEERS || !b->live[l - 1]) return -ESRCH; b->refs[l - 1]++; return 0; }
static void release(void *p, uintptr_t l) { struct boundary *b = p; assert(l && l <= PEERS && b->refs[l - 1]); b->refs[l - 1]--; }
static int live(void *p, uintptr_t l) { struct boundary *b = p; return l && l <= PEERS && b->live[l - 1] ? 0 : -ESRCH; }
static struct rb_authority authority(void)
{ return (struct rb_authority){.context = &f, .registry_role = role, .retain = retain, .release = release, .inspect = inspect, .live = live}; }
static int storage_read(void *p, unsigned root, char **out, size_t *n)
{ struct boundary *b = p; if (root < 1 || root > 2) return -EACCES; *n = b->lengths[root - 1]; *out = malloc(*n); assert(*out); memcpy(*out, b->roots[root - 1], *n); return 0; }
static int storage_write(void *p, unsigned root, const char *v, size_t n, uint64_t expected)
{
    struct boundary *b = p; struct rt *old = reg_parse(root == 1 ? "System" : "Programs", b->roots[root - 1], b->lengths[root - 1]); assert(old);
    int e = old->generation == expected ? 0 : -EAGAIN; reg_tree_free(old); if (e) return e;
    char *data = malloc(n); assert(data); memcpy(data, v, n); free(b->roots[root - 1]); b->roots[root - 1] = data; b->lengths[root - 1] = n; b->writes++; return 0;
}
void reg_remote_close(struct reg_remote *r) { if (r->fd >= 0) rb_disconnect(&broker, (unsigned)r->fd); r->fd = -1; }
int reg_registry_rpc(struct reg_remote *r, unsigned op, const void *p, size_t n, void *out, size_t cap, size_t *used)
{
    assert(r->fd >= 0);                 /* every link in this test was connected by its peer */
    int e = rb_exchange(&broker, (unsigned)r->fd, op, p, n, out, cap, used);
    return e ? reg_fail(-e) : 0;
}
int reg_file_read_limit(const char *p, size_t limit, char **out, size_t *n) { (void)p; (void)limit; (void)out; (void)n; return reg_fail(EACCES); }
int reg_file_read(const char *p, char **out, size_t *n) { (void)p; (void)out; (void)n; return reg_fail(EACCES); }
int reg_file_write(const char *p, const char *r, const char *s, size_t n, uint64_t g) { (void)p; (void)r; (void)s; (void)n; (void)g; return reg_fail(EACCES); }
int reg_recover(const char *p, const char *r) { (void)p; (void)r; return reg_fail(EACCES); }
struct rt *reg_hardware(uint64_t previous) { (void)previous; reg_fail(EROFS); return NULL; }

#define HIVE_FILES 40u
static struct { char path[160]; uint8_t *bytes; size_t size; } hive_files[HIVE_FILES];
static unsigned hive_file(const char *name, int create)
{
    for (unsigned i = 0; i < HIVE_FILES; i++) if (!strcmp(hive_files[i].path, name)) return i;
    if (create) for (unsigned i = 0; i < HIVE_FILES; i++) if (!hive_files[i].path[0]) { assert(strlen(name) < 160); strcpy(hive_files[i].path, name); return i; }
    return HIVE_FILES;
}
static int hive_read(void *p, const char *name, uint8_t **out, size_t *n)
{ (void)p; unsigned i = hive_file(name, 0); if (i == HIVE_FILES) return 0; *n = hive_files[i].size; *out = malloc(*n); assert(*out); memcpy(*out, hive_files[i].bytes, *n); return 1; }
static int hive_write(void *p, const char *name, const void *v, size_t n)
{
    (void)p;
    /* The machine hive lives in the SYSTEM-only registry tree; nothing of this service writes elsewhere. */
    assert(!strncmp(name, "/System/Security/Registry/Machine/", 34) || !strncmp(name, "/Windows/Profiles/u", 19));
    if (!strncmp(name, "/System/", 8)) machine_hive_writes++;
    unsigned i = hive_file(name, 1); assert(i < HIVE_FILES);
    uint8_t *copy = malloc(n); assert(copy); memcpy(copy, v, n); free(hive_files[i].bytes); hive_files[i].bytes = copy; hive_files[i].size = n; return 0;
}
static int hive_patch(void *p, const char *name, size_t at, const void *v, size_t n)
{
    (void)p; unsigned i = hive_file(name, 0); if (i == HIVE_FILES) return -ENOENT;
    if (at) assert(at <= hive_files[i].size);
    if (n > hive_files[i].size - at) { assert(!at); uint8_t *g = realloc(hive_files[i].bytes, n); assert(g); hive_files[i].bytes = g; hive_files[i].size = n; }
    memcpy(hive_files[i].bytes + at, v, n); if (!at) machine_hive_writes += !strncmp(name, "/System/", 8); return 0;
}
static int hive_sync(void *p, const char *name) { (void)p; (void)name; return 0; }
static void hive_log(void *p, const char *name) { (void)p; (void)name; }

static struct pp_reg_key *driver_key(const char *model)
{
    struct pp_reg_key *k = calloc(1, sizeof(*k)); assert(k);
    snprintf(k->path, sizeof(k->path), "%s\\%s", PP_REG_DRIVERS, model);
    struct { const char *name; uint32_t type; const char *text; uint32_t dword; } rows[] = {
        {"Driver", PP_REG_SZ, "UNIDRV.DLL", 0}, {"Data File", PP_REG_SZ, "MODEL.DRV", 0}, {"Version", PP_REG_DWORD, 0, 0},
        {"Datatype", PP_REG_SZ, "RAW", 0}, {"Dependent Files", PP_REG_MULTI_SZ, "UNIHELP.HLP\0EXTRA.DAT\0", 0}};
    for (unsigned i = 0; i < 5; i++) {
        struct pp_reg_value *v = &k->values[k->count++]; strcpy(v->name, rows[i].name); v->type = rows[i].type;
        if (rows[i].type == PP_REG_DWORD) { v->bytes = 4; memcpy(v->data, &rows[i].dword, 4); }
        else if (rows[i].type == PP_REG_MULTI_SZ) { v->bytes = sizeof("UNIHELP.HLP\0EXTRA.DAT\0"); memcpy(v->data, rows[i].text, v->bytes); }
        else { v->bytes = (uint32_t)strlen(rows[i].text) + 1; memcpy(v->data, rows[i].text, v->bytes); }
    }
    return k;
}
static struct wr_key *driver_node(struct wr_server *s, const char *model)
{
    char path[256]; snprintf(path, sizeof(path), "%s\\%s", PP_REG_DRIVERS, model);
    return wr_walk(s, 0, path);
}
static struct wr_value *value_of(struct wr_key *k, const char *name)
{ struct wr_value *v = k->values; while (v && strcasecmp(v->name, name)) v = v->next; return v; }
static void expect_wide(struct wr_key *k, const char *name, uint32_t type, const char *ascii, size_t ascii_bytes)
{
    struct wr_value *v = value_of(k, name); assert(v && v->type == type && v->bytes == 2 * ascii_bytes);
    for (size_t i = 0; i < ascii_bytes; i++) assert(v->data[2 * i] == (uint8_t)ascii[i] && !v->data[2 * i + 1]);
}
/* One W32R call as a user-side client would make it (path from the hive root, no name). */
static struct w32r_reply w32(unsigned slot, unsigned op, uint32_t key, const char *path, uint32_t access)
{
    size_t pn = strlen(path) + 1, n = sizeof(struct w32r_request) + pn + 1; uint8_t *in = calloc(1, n), out[2048]; assert(in);
    struct w32r_request q = {.version = 1, .op = op, .key = key, .access = access, .path_bytes = (uint32_t)pn, .name_bytes = 1};
    memcpy(in, &q, sizeof(q)); memcpy(in + sizeof(q), path, pn);
    size_t used = 0; int e = rb_exchange(&broker, slot, RB_WIN32, in, n, out, sizeof(out), &used); free(in);
    if (e) fprintf(stderr, "rb_exchange op=%u slot=%u error=%d\n", op, slot, e);
    assert(!e && used >= sizeof(struct w32r_reply)); struct w32r_reply r; memcpy(&r, out, sizeof(r)); return r;
}
int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    for (unsigned i = 0; i < PEERS; i++) {
        f.live[i] = 1;
        f.peer[i] = (struct rb_identity){.uid = 1000 + i, .session = 1 + i, .groups = {545}, .group_count = 1, .process_generation = 1,
                                          .interactive = 1, .machine_sid = {1, 2, 3}, .volume = 42, .account_generation = 1};
        snprintf(f.peer[i].profile, sizeof(f.peer[i].profile), "/Windows/Profiles/u%08x", 1000 + i);
        snprintf(f.peer[i].name, sizeof(f.peer[i].name), "user%u", i);
    }
    /* The kernel adapter's answer for the print broker: QUERY_PEER gives uid 0 / session 0 and the role of the link. */
    f.peer[PEER_PRINT] = (struct rb_identity){.uid = 0, .session = 0, .group_count = 0, .process_generation = 1, .role = 10,
                                              .interactive = 0, .machine_sid = {1, 2, 3}, .volume = 42, .account_generation = 1};
    f.peer[PEER_GUEST].uid = 501; f.peer[PEER_GUEST].groups[0] = 546;
    f.peer[PEER_ADMIN].groups[0] = 544;
    for (unsigned i = 0; i < 2; i++) { struct rt *t = reg_tree_new(i ? "Programs" : "System"); assert(t); f.roots[i] = reg_serialise(t, NULL, &f.lengths[i]); assert(f.roots[i]); reg_tree_free(t); }

    struct wr_server s; struct wr_io io = {NULL, hive_read, hive_write, hive_patch, hive_sync, hive_log};
    assert(wr_init_secure(&s, &io, 0));
    struct rb_authority a = authority(); struct rb_storage storage = {.context = &f, .read = storage_read, .write = storage_write};
    assert(!rb_init(&broker, &a, &storage, &s));
    unsigned slot[PEERS];
    for (unsigned i = 0; i < PEERS; i++) assert(!rb_connect(&broker, i + 1, &slot[i]));
    struct reg_remote print = {.fd = (int)slot[PEER_PRINT]};

    /* 1. The SYSTEM print role creates the driver key; the layout is addressable in the Win32 hive view. */
    struct pp_reg_key *key = driver_key("Authored Laser Printer");
    assert(!ppb_reg_put(&print, key));
    struct wr_key *node = driver_node(&s, "Authored Laser Printer");
    assert(node);
    expect_wide(node, "Driver", 1, "UNIDRV.DLL", 11);
    expect_wide(node, "Data File", 1, "MODEL.DRV", 10);
    expect_wide(node, "Datatype", 1, "RAW", 4);
    expect_wide(node, "Dependent Files", 7, "UNIHELP.HLP\0EXTRA.DAT\0", 23);
    struct wr_value *version = value_of(node, "Version"); assert(version && version->type == 4 && version->bytes == 4 && !memcmp(version->data, "\0\0\0\0", 4));
    assert(wr_walk(&s, 0, "System\\CurrentControlSet\\Control\\Print\\Environments\\Windows 4.0\\Drivers"));
    assert(wr_walk(&s, 0, "System\\CurrentControlSet\\Control\\Print"));
    puts("PASS print role: driver key created through the production registry broker below HKLM\\System\\CurrentControlSet\\Control\\Print");

    /* 2. Replacement is complete (an old value does not survive) and removal leaves the ancestors. */
    key->count = 2; strcpy(key->values[1].name, "Version"); key->values[1].type = PP_REG_DWORD; key->values[1].bytes = 4; memset(key->values[1].data, 0, 4);
    assert(!ppb_reg_put(&print, key));
    node = driver_node(&s, "Authored Laser Printer"); assert(node && !value_of(node, "Data File") && !value_of(node, "Dependent Files") && value_of(node, "Driver"));
    assert(!ppb_reg_remove(&print, key->path)); assert(!driver_node(&s, "Authored Laser Printer"));
    assert(!ppb_reg_remove(&print, key->path));   /* an absent key is success */
    assert(wr_walk(&s, 0, PP_REG_DRIVERS));
    puts("PASS print role: replace is complete, remove keeps the Drivers key, absent key removes cleanly");

    /* 3. The allowlist of the client holds against this broker too (and the broker was not asked). */
    unsigned before = machine_hive_writes;
    struct pp_reg_key *bad = driver_key("x"); strcpy(bad->path, PP_REG_PRINTERS "\\Evil");
    assert(ppb_reg_put(&print, bad) == -EACCES);
    strcpy(bad->path, "Software\\Microsoft\\Windows\\CurrentVersion\\Run\\Evil"); assert(ppb_reg_put(&print, bad) == -EACCES);
    strcpy(bad->path, PP_REG_DRIVERS "\\a\\b"); assert(ppb_reg_put(&print, bad) == -EACCES);
    assert(ppb_reg_remove(&print, PP_REG_MONITORS) == -EACCES);
    assert(!wr_walk(&s, 0, PP_REG_PRINTERS "\\Evil") && machine_hive_writes == before);
    free(bad);

    /* 4. Driver Signing policy: absent -> the Windows 98 default; set by an administrator -> read by the role. */
    unsigned policy = 99; assert(!ppb_reg_policy(&print, &policy) && policy == PP_SIGNING_DEFAULT);
    struct w32r_reply r = w32(slot[PEER_ADMIN], W32R_CREATE, W32R_HKLM, "Software\\Microsoft\\Driver Signing", 0xf003f); assert(!r.error);
    {
        uint32_t two = 2; uint8_t buf[sizeof(struct w32r_request) + 1 + 7 + 4], out[256]; memset(buf, 0, sizeof(buf));
        struct w32r_request q = {.version = 1, .op = W32R_SET, .key = r.key, .type = 4, .path_bytes = 1, .name_bytes = 7, .data_bytes = 4};
        memcpy(buf, &q, sizeof(q)); memcpy(buf + sizeof(q) + 1, "Policy", 7); memcpy(buf + sizeof(buf) - 4, &two, 4);
        size_t used = 0; assert(!rb_exchange(&broker, slot[PEER_ADMIN], RB_WIN32, buf, sizeof(buf), out, sizeof(out), &used));
        struct w32r_reply sr; memcpy(&sr, out, sizeof(sr)); assert(!sr.error);
    }
    assert(!ppb_reg_policy(&print, &policy) && policy == 2);
    puts("PASS print role: Driver Signing policy read through the broker (absent default, administrator's value)");

    /* fx-pointprint c21: the print worker's provider order read through the production registry (HKLM\System\CurrentControlSet\Control\NetworkProvider\Order
     * ProviderOrder, or the providers' CallOrder, Q155857): absent -> Microsoft Network first; the administrator's REG_SZ list or CallOrder values decide. */
    {
        struct reg_remote user = {.fd = (int)slot[PEER_STANDARD]};
        struct cp_order_reader rd = cp_provider_order_over(&user); enum cp_provider first = CP_PROVIDER_NETWARE; int source = 9;
        assert(!cp_provider_order_read(&rd, &first, &source) && first == CP_PROVIDER_SMB && source == 0);               /* nothing configured */
        struct w32r_reply k = w32(slot[PEER_ADMIN], W32R_CREATE, W32R_HKLM, CP_ORDER_PATH, 0xf003f); assert(!k.error);
        uint8_t wide[64] = {0}; const char *text = "NWNP32,MSNP32"; size_t tn = strlen(text) + 1; for (size_t i = 0; i < tn; i++) wide[2 * i] = (uint8_t)text[i];
        {
            uint8_t buf[sizeof(struct w32r_request) + 1 + 14 + 64], out[256]; memset(buf, 0, sizeof(buf));
            struct w32r_request q = {.version = 1, .op = W32R_SET, .key = k.key, .type = 1, .path_bytes = 1, .name_bytes = 14, .data_bytes = (uint32_t)(2 * tn)};
            memcpy(buf, &q, sizeof(q)); memcpy(buf + sizeof(q) + 1, CP_ORDER_VALUE, 14); memcpy(buf + sizeof(q) + 1 + 14, wide, 2 * tn);
            size_t used = 0; assert(!rb_exchange(&broker, slot[PEER_ADMIN], RB_WIN32, buf, sizeof(q) + 1 + 14 + 2 * tn, out, sizeof(out), &used));
            struct w32r_reply sr; memcpy(&sr, out, sizeof(sr)); assert(!sr.error);
        }
        assert(!cp_provider_order_read(&rd, &first, &source) && first == CP_PROVIDER_NETWARE && source == 1);           /* a standard user reads the administrator's list */
        /* a list naming no known provider is absent; then the CallOrder values (lower first) decide */
        text = "RDPNP,webclient"; tn = strlen(text) + 1; memset(wide, 0, sizeof(wide)); for (size_t i = 0; i < tn; i++) wide[2 * i] = (uint8_t)text[i];
        {
            uint8_t buf[sizeof(struct w32r_request) + 1 + 14 + 64], out[256]; memset(buf, 0, sizeof(buf));
            struct w32r_request q = {.version = 1, .op = W32R_SET, .key = k.key, .type = 1, .path_bytes = 1, .name_bytes = 14, .data_bytes = (uint32_t)(2 * tn)};
            memcpy(buf, &q, sizeof(q)); memcpy(buf + sizeof(q) + 1, CP_ORDER_VALUE, 14); memcpy(buf + sizeof(q) + 1 + 14, wide, 2 * tn);
            size_t used = 0; assert(!rb_exchange(&broker, slot[PEER_ADMIN], RB_WIN32, buf, sizeof(q) + 1 + 14 + 2 * tn, out, sizeof(out), &used));
        }
        assert(!cp_provider_order_read(&rd, &first, &source) && first == CP_PROVIDER_SMB && source == 0);
        const char *keys[2] = {CP_ORDER_MSNP32, CP_ORDER_NWNP32}; uint32_t call[2] = {0x40, 0x20};
        for (unsigned i = 0; i < 2; i++) {
            struct w32r_reply sk = w32(slot[PEER_ADMIN], W32R_CREATE, W32R_HKLM, keys[i], 0xf003f); assert(!sk.error);
            uint8_t buf[sizeof(struct w32r_request) + 1 + 10 + 4], out[256]; memset(buf, 0, sizeof(buf));
            struct w32r_request q = {.version = 1, .op = W32R_SET, .key = sk.key, .type = 4, .path_bytes = 1, .name_bytes = 10, .data_bytes = 4};
            memcpy(buf, &q, sizeof(q)); memcpy(buf + sizeof(q) + 1, CP_ORDER_CALL_VALUE, 10); memcpy(buf + sizeof(buf) - 4, &call[i], 4);
            size_t used = 0; assert(!rb_exchange(&broker, slot[PEER_ADMIN], RB_WIN32, buf, sizeof(buf), out, sizeof(out), &used));
        }
        assert(!cp_provider_order_read(&rd, &first, &source) && first == CP_PROVIDER_NETWARE && source == 2);           /* Q155857's defaults: NetWare 0x20 before Microsoft 0x40 */
        struct reg_remote dead = {.fd = 77}; rd = cp_provider_order_over(&dead);                                   /* a link the broker does not know */
        assert(!cp_provider_order_read(&rd, &first, &source) && first == CP_PROVIDER_SMB && source == 0);              /* an unreachable registry is the default, never a failure of the worker */
    }
    puts("PASS print worker provider order: read through the production registry (absent default, ProviderOrder list, unknown list falls to CallOrder, unreachable registry is the default)");

    /* 5. Nobody but SYSTEM/administrators writes the layout; every user reads it. */
    assert(!ppb_reg_put(&print, key));
    for (unsigned who = PEER_STANDARD; who <= PEER_GUEST; who++) {
        before = machine_hive_writes;
        r = w32(slot[who], W32R_CREATE, W32R_HKLM, PP_REG_DRIVERS "\\Planted", 0xf003f);
        assert(r.error == 5 && machine_hive_writes == before && !driver_node(&s, "Planted"));
        r = w32(slot[who], W32R_DELETE_KEY, W32R_HKLM, PP_REG_DRIVERS "\\Authored Laser Printer", 0xf003f); assert(r.error == 5);
    }
    assert(driver_node(&s, "Authored Laser Printer"));
    r = w32(slot[PEER_STANDARD], W32R_OPEN, W32R_HKLM, PP_REG_DRIVERS "\\Authored Laser Printer", 0x20019); assert(!r.error);
    r = w32(slot[PEER_GUEST], W32R_OPEN, W32R_HKLM, PP_REG_DRIVERS "\\Authored Laser Printer", 0x20019); assert(!r.error);
    r = w32(slot[PEER_STANDARD], W32R_OPEN, W32R_HKLM, PP_REG_DRIVERS "\\Authored Laser Printer", 0xf003f); assert(r.error == 5);
    puts("PASS authority: Standard and Guest read the Printers layout and cannot write or delete it; no machine hive write from them");

    /* 6. A flush commits the machine hive under the SYSTEM-only tree; a new server loaded from those bytes has the key. */
    before = machine_hive_writes; assert(!rb_flush(&broker)); assert(machine_hive_writes > before);
    rb_destroy(&broker); wr_destroy(&s);
    struct wr_server again; assert(wr_init_secure(&again, &io, 0));
    struct wr_key *reloaded = driver_node(&again, "Authored Laser Printer"); assert(reloaded);
    expect_wide(reloaded, "Driver", 1, "UNIDRV.DLL", 11);
    wr_destroy(&again);
    puts("PASS persistence: the driver key is in the machine hive after a flush and after a reload");

    free(key);
    for (unsigned i = 0; i < HIVE_FILES; i++) free(hive_files[i].bytes);
    for (unsigned i = 0; i < 2; i++) free(f.roots[i]);
    for (unsigned i = 0; i < PEERS; i++) assert(!f.refs[i]);
    puts("PASS P6/P8 registry broker admission: production broker, Win32 hive and print client");
    return 0;
}
