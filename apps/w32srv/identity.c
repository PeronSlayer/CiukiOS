/* The computer name at start-up (fx-gap61 w32r3). The system keeps one name,
 * System\Identity\ComputerName of the native registry (Setup writes it).
 * Windows 98 reads the name from HKLM\System\CurrentControlSet\Control\
 * ComputerName at start-up and SetComputerName only stores a new one for the
 * next start (Microsoft Learn SetComputerName), so each start of this service:
 *  - a name SetComputerName stored since the last start (the stored value
 *    differs from the active one) is adopted by the native registry;
 *  - the active name (ActiveComputerName, what GetComputerName returns) and the
 *    stored one are then both set to the native name.
 * Without a readable native registry the Win32 values are left as they are,
 * and the image default CIUKIOS seeds an empty hive.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "registry.h"
#ifdef W32SRV_GUEST
#include <ciuki/registry.h>
#include <stdio.h>
#include <string.h>
#define WI_MAX 15u
static struct wr_key *key_at(struct wr_server *s, const char *path)
{
    struct wr_key *k = s->roots[0]; char part[W32R_NAME];
    while (k && *path) {
        const char *e = strchr(path, '\\'); size_t n = e ? (size_t)(e - path) : strlen(path);
        if (n >= sizeof(part)) return NULL;
        memcpy(part, path, n); part[n] = 0;
        struct wr_key *c = wr_child(s, k, part); if (!c) c = wr_add_key(s, k, part, 0);
        k = c; if (!e) break; path = e + 1;
    }
    return k;
}
static int stored(struct wr_key *k, char out[WI_MAX + 1])
{
    for (struct wr_value *v = k ? k->values : NULL; v; v = v->next) {
        if (!wr_equal(v->name, "ComputerName")) continue;
        if (v->type != 1 || v->bytes < 4 || (v->bytes & 1)) return 0;
        unsigned chars = v->bytes / 2 - 1;
        if (chars < 1 || chars > WI_MAX || v->data[v->bytes - 1] || v->data[v->bytes - 2]) return 0;
        for (unsigned i = 0; i < chars; i++) { if (v->data[2 * i + 1] || v->data[2 * i] < 33 || v->data[2 * i] > 126) return 0; out[i] = (char)v->data[2 * i]; }
        out[chars] = 0; return 1;
    }
    return 0;
}
static int store(struct wr_server *s, struct wr_key *k, const char *name)
{
    uint8_t data[2 * (WI_MAX + 1)]; size_t n = strlen(name) + 1;
    for (size_t i = 0; i < n; i++) { data[2 * i] = (uint8_t)name[i]; data[2 * i + 1] = 0; }
    return !wr_put(s, k, "ComputerName", 1, data, (uint32_t)(2 * n));
}
static int valid(const char *name)
{
    size_t n = strlen(name); if (!n || n > WI_MAX) return 0;
    for (size_t i = 0; i < n; i++) { char c = name[i];
        if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || strchr("!@#$%^&()-_'{}.~", c))) return 0; }
    return 1;
}
void wr_identity_sync(struct wr_server *s)
{
    struct wr_key *active = key_at(s, "System\\CurrentControlSet\\Control\\ComputerName\\ActiveComputerName");
    struct wr_key *pending = key_at(s, "System\\CurrentControlSet\\Control\\ComputerName\\ComputerName");
    if (!active || !pending) return;
    char native[64] = "", was[WI_MAX + 1] = "", next[WI_MAX + 1] = "";
    struct reg_root *r = reg_open_root("System");
    size_t size = sizeof(native);
    if (r && reg_get_string(r, "System\\Identity", "ComputerName", native, &size)) native[0] = 0;
    for (char *p = native; *p; p++) if (*p >= 'a' && *p <= 'z') *p = (char)(*p - 32);
    int have_active = stored(active, was), have_pending = stored(pending, next);
    if (have_pending && have_active && strcmp(was, next) && valid(next)) {
        /* SetComputerName ran since the last start: the registry adopts it. */
        if (r && !reg_set_string(r, "System\\Identity", "ComputerName", next)) snprintf(native, sizeof(native), "%s", next);
        else if (!native[0]) snprintf(native, sizeof(native), "%s", next);
    }
    if (!valid(native)) snprintf(native, sizeof(native), "%s", have_active && valid(was) ? was : have_pending && valid(next) ? next : "CIUKIOS");
    if (r) reg_close_root(r);
    if (!store(s, active, native) || !store(s, pending, native)) fprintf(stderr, "[win32] computer name sync failed\n");
}
#else
void wr_identity_sync(struct wr_server *s) { (void)s; }
#endif
