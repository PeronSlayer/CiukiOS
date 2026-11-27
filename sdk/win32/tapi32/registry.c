/* tapi32.dll registry access: the telephony core's storage callbacks over
 * advapi32 (HKLM modems and machine locations, HKCU locations and cards).
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "internal.h"

static HKEY root_key(int root) { return root == TC_HKCU ? TAPI_HKCU : TAPI_HKLM; }
static int error(LONG e) { return e == 0 ? 0 : e == 2 || e == 3 ? TC_ENOENT : e == 234 ? TC_ERANGE : e == 8 || e == 14 ? TC_ENOMEM : TC_EIO; }
static int r_get(void *ctx, int root, const char *key, const char *name, uint32_t *type, void *data, uint32_t *size)
{
    (void)ctx;
    HKEY k; LONG e = RegOpenKeyExA(root_key(root), key, 0, 0x20019u, &k);
    if (e) return error(e);
    DWORD t = 0, n = *size + 1;
    uint8_t *buf = tapi_alloc(n + 2);
    if (!buf) { RegCloseKey(k); return TC_ENOMEM; }
    e = RegQueryValueExA(k, name, 0, &t, buf, &n);
    RegCloseKey(k);
    if (!e) {
        /* REG_SZ lengths include the terminator; the core counts characters */
        if (t == TC_REG_SZ && n && !buf[n - 1]) n--;
        if (n > *size) e = 234;
        else { w32_copy(data, buf, n); *size = n; *type = t; }
    }
    tapi_free(buf);
    return error(e);
}
static int r_set(void *ctx, int root, const char *key, const char *name, uint32_t type, const void *data, uint32_t size)
{
    (void)ctx;
    HKEY k; DWORD disposition;
    LONG e = RegCreateKeyExA(root_key(root), key, 0, 0, 0, 0x2001fu, 0, &k, &disposition);
    if (e) return error(e);
    e = RegSetValueExA(k, name, 0, type, data, size);
    RegCloseKey(k);
    return error(e);
}
static int r_enum(void *ctx, int root, const char *key, unsigned index, char *out, unsigned cap)
{
    (void)ctx;
    HKEY k; LONG e = RegOpenKeyExA(root_key(root), key, 0, 0x20019u, &k);
    if (e) return 1;
    DWORD n = cap;
    e = RegEnumKeyExA(k, index, out, &n, 0, 0, 0, 0);
    RegCloseKey(k);
    return e ? 1 : 0;
}
static int r_values(void *ctx, int root, const char *key, unsigned index, char *name, unsigned cap, uint32_t *type, void *data, uint32_t *size)
{
    (void)ctx;
    HKEY k; LONG e = RegOpenKeyExA(root_key(root), key, 0, 0x20019u, &k);
    if (e) return 1;
    DWORD n = cap, t = 0, bytes = *size;
    e = RegEnumValueA(k, index, name, &n, 0, &t, data, &bytes);
    RegCloseKey(k);
    if (e == 259 || e == 2) return 1;
    if (e) return error(e);
    *type = t; *size = bytes;
    return 0;
}
static int r_tree(void *ctx, int root, const char *key)
{
    (void)ctx;
    /* children first: RegDeleteKey removes only leaf keys on NT, so do the
     * Windows 98 recursive deletion explicitly */
    char child[64], path[300];
    for (unsigned guard = 0; guard < 4096; guard++) {
        if (r_enum(ctx, root, key, 0, child, sizeof(child))) break;
        tc_copy(path, sizeof(path), key); tc_append(path, sizeof(path), "\\"); tc_append(path, sizeof(path), child);
        int e = r_tree(ctx, root, path);
        if (e && e != TC_ENOENT) return e;
    }
    LONG e = RegDeleteKeyA(root_key(root), key);
    return error(e);
}
static int r_value(void *ctx, int root, const char *key, const char *name)
{
    (void)ctx;
    HKEY k; LONG e = RegOpenKeyExA(root_key(root), key, 0, 0x2001fu, &k);
    if (e) return error(e);
    e = RegDeleteValueA(k, name);
    RegCloseKey(k);
    return error(e);
}
void tapi_registry(struct tc_registry *r)
{
    r->ctx = 0; r->get = r_get; r->set = r_set; r->enum_keys = r_enum; r->delete_tree = r_tree;
    r->delete_value = r_value; r->enum_values = r_values;
}
int tapi_settings_load(struct tc_settings *s)
{
    struct tc_registry r; tapi_registry(&r);
    return tc_load(&r, s, tc_country_from_lcid(GetUserDefaultLCID()));
}
int tapi_settings_save(const struct tc_settings *s)
{
    struct tc_registry r; tapi_registry(&r);
    return tc_save(&r, s);
}
