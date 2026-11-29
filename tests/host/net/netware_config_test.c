/* SPDX-License-Identifier: MIT
 * fx-pointprint round c26 (c31: the values Windows 98 SE's NWREDIR.VXD / NWNP32.DLL read): the Client for NetWare Networks / Service for NDS settings (apps/libprint/netware_config.c) over an in-memory registry that is both the reader and the writer:
 * the Windows 98 locations (WINDOWS.ADM of the Resource Kit CD), defaults, trimming, refusal of invalid values on read (the default) and on write (nothing written), diff-only writes,
 * removal of empty values, the first failing write, and a write/read round trip. */
#include "../../../apps/libprint/netware_config.h"
#include "../../../apps/libprint/netprint_nds.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct val { char key[96], name[32]; int kind; uint8_t data[600]; size_t n; int used; };
static struct val reg[16]; static unsigned writes, removes; static int fail_after = -1;
static struct val *find(const char *key, const char *name)
{ for (unsigned i = 0; i < 16; i++) if (reg[i].used && !strcmp(reg[i].key, key) && !strcmp(reg[i].name, name)) return &reg[i]; return NULL; }
static int r_read(void *ctx, const char *key, const char *value, int kind, void *out, size_t cap)
{
    (void)ctx; struct val *v = find(key, value);
    if (!v) return -ENOENT;
    if (v->kind != kind) return -EIO;
    if (kind == 2) { if (cap < 4) return -EIO; memcpy(out, v->data, 4); return 0; }
    if (kind == 3) { if (v->n != cap) return -EIO; memcpy(out, v->data, cap); return 0; }       /* exactly cap bytes, as NWREDIR.VXD's query with cbData = 1 */
    size_t n = v->n < cap ? v->n : cap; memcpy(out, v->data, n); ((char *)out)[n ? n - 1 : 0] = 0;     /* at most cap bytes and a NUL, as the registry reader */
    return 0;
}
static int r_write(void *ctx, const char *key, const char *value, int kind, const void *data, size_t n)
{
    (void)ctx;
    if (fail_after >= 0 && (int)writes + (int)removes >= fail_after) return -EACCES;
    struct val *v = find(key, value);
    for (unsigned i = 0; !v && i < 16; i++) if (!reg[i].used) v = &reg[i];
    assert(v && n <= sizeof(v->data) && (kind == 1 || (kind == 2 && n == 4) || (kind == 3 && n)) && (kind != 1 || ((const char *)data)[n - 1] == 0));
    memset(v, 0, sizeof(*v)); v->used = 1; v->kind = kind; v->n = n; memcpy(v->data, data, n); snprintf(v->key, sizeof(v->key), "%s", key); snprintf(v->name, sizeof(v->name), "%s", value);
    writes++; return 0;
}
static int r_remove(void *ctx, const char *key, const char *value)
{
    (void)ctx;
    if (fail_after >= 0 && (int)writes + (int)removes >= fail_after) return -EACCES;
    struct val *v = find(key, value); if (v) memset(v, 0, sizeof(*v));
    removes++; return 0;
}
static void put_sz(const char *key, const char *name, const char *text) { r_write(NULL, key, name, 1, text, strlen(text) + 1); writes--; }
static void put_bin(const char *key, const char *name, const void *data, size_t n) { r_write(NULL, key, name, 3, data, n); writes--; }
static void put_drive(unsigned char d) { put_bin(CP_NW_REDIR_KEY, CP_NW_DRIVE_VALUE, &d, 1); }
static const struct cp_order_reader R = { NULL, r_read };
static const struct cp_order_writer W = { NULL, r_write, r_remove };

int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    struct cp_nw_config c, now; enum cp_nw_field f;
    /* the locations of Windows 98 (WINDOWS.ADM) */
    assert(!strcmp(CP_NW_REDIR_KEY, "System\\CurrentControlSet\\Services\\VxD\\NWREDIR") && !strcmp(CP_NW_PROVIDER_KEY, "System\\CurrentControlSet\\Services\\NWNP32\\NetworkProvider") &&
           !strcmp(CP_NDS_TREE_VALUE, "PreferredNDSTree") && !strcmp(CP_NDS_CONTEXT_VALUE, "DefaultNameContext") && !strcmp(CP_NW_SERVER_VALUE, "AuthenticatingAgent") && !strcmp(CP_NDS_KEY, CP_NW_REDIR_KEY));
    /* round c31: the values NWREDIR.VXD and NWNP32.DLL of Windows 98 SE read */
    assert(!strcmp(CP_NW_DRIVE_VALUE, "FirstNetworkDrive") && !strcmp(CP_NW_SCRIPT_KEY, "Network\\Logon") && !strcmp(CP_NW_SCRIPT_VALUE, "ProcessLoginScript"));
    /* nothing set: the defaults */
    assert(!cp_nw_config_read(&R, &c) && !c.preferred_server[0] && c.first_drive == 'F' && c.login_script == 1 && !c.tree[0] && !c.context[0]);
    assert(cp_nw_config_read(&R, NULL) == -EINVAL && cp_nw_config_read(NULL, &c) == -EINVAL && c.first_drive == 'F');
    cp_nw_config_defaults(&c); assert(!cp_nw_config_validate(&c, &f) && f == CP_NW_FIELD_NONE);
    puts("PASS NetWare configuration defaults: no server, tree or context, first network drive F:, logon script processing on");
    /* read */
    put_sz(CP_NW_PROVIDER_KEY, CP_NW_SERVER_VALUE, "  NW_SERVER ");
    put_drive(7);                                                                                        /* G = 7 */
    { uint32_t zero = 0; r_write(NULL, CP_NW_SCRIPT_KEY, CP_NW_SCRIPT_VALUE, 2, &zero, 4); writes--; }
    put_sz(CP_NW_REDIR_KEY, CP_NDS_TREE_VALUE, "CIUKI_TREE");
    put_sz(CP_NW_REDIR_KEY, CP_NDS_CONTEXT_VALUE, ".OU=SALES.O=ACME");
    assert(!cp_nw_config_read(&R, &c) && !strcmp(c.preferred_server, "NW_SERVER") && c.first_drive == 'G' && c.login_script == 0 && !strcmp(c.tree, "CIUKI_TREE") && !strcmp(c.context, "OU=SALES.O=ACME"));
    struct pp_nds_config nds; assert(!cp_nds_config_read(&R, &nds) && !strcmp(nds.tree, "CIUKI_TREE") && !strcmp(nds.context, "OU=SALES.O=ACME") && !strcmp(nds.server, "NW_SERVER"));
    /* invalid stored values fall back to the default, field by field */
    put_sz(CP_NW_PROVIDER_KEY, CP_NW_SERVER_VALUE, "bad server"); put_drive(27); put_sz(CP_NW_REDIR_KEY, CP_NDS_TREE_VALUE, "a b"); put_sz(CP_NW_REDIR_KEY, CP_NDS_CONTEXT_VALUE, "OU=A..O=B");
    { uint32_t two = 2; r_write(NULL, CP_NW_SCRIPT_KEY, CP_NW_SCRIPT_VALUE, 2, &two, 4); writes--; }
    assert(!cp_nw_config_read(&R, &c) && !c.preferred_server[0] && c.first_drive == 'F' && c.login_script == 1 && !c.tree[0] && !c.context[0]);
    assert(cp_nds_config_read(&R, &nds) == -ENOENT && !nds.tree[0]);
    { const unsigned char two[2] = { 8, 0 }; put_bin(CP_NW_REDIR_KEY, CP_NW_DRIVE_VALUE, two, 2); } { char longv[400]; memset(longv, 'x', 399); longv[399] = 0; put_sz(CP_NW_REDIR_KEY, CP_NDS_CONTEXT_VALUE, longv); put_sz(CP_NW_PROVIDER_KEY, CP_NW_SERVER_VALUE, longv); }
    assert(!cp_nw_config_read(&R, &c) && c.first_drive == 'F' && !c.context[0] && !c.preferred_server[0]);                              /* over-long values are not truncated into something else */
    { char fits[CP_NW_CONTEXT_MAX + 1]; memcpy(fits, "CN=", 3); memset(fits + 3, 'a', CP_NW_CONTEXT_MAX - 3); fits[CP_NW_CONTEXT_MAX] = 0; put_sz(CP_NW_REDIR_KEY, CP_NDS_CONTEXT_VALUE, fits);
      assert(!cp_nw_config_read(&R, &c) && strlen(c.context) == CP_NW_CONTEXT_MAX && !strcmp(c.context, fits)); }                      /* 250 characters fit (WINDOWS.ADM MAXLEN 250) */
    memset(reg, 0, sizeof(reg)); put_drive(8); assert(!cp_nw_config_read(&R, &c) && c.first_drive == 'H');
    put_drive(1); assert(!cp_nw_config_read(&R, &c) && c.first_drive == 'A'); put_drive(26); assert(!cp_nw_config_read(&R, &c) && c.first_drive == 'Z');
    put_drive(0); assert(!cp_nw_config_read(&R, &c) && c.first_drive == 'F');                                                            /* 0: not set (the redirector chooses) */
    put_sz(CP_NW_REDIR_KEY, CP_NW_DRIVE_VALUE, "G:"); assert(!cp_nw_config_read(&R, &c) && c.first_drive == 'F');                       /* a string is not the one-byte value */
    put_sz(CP_NW_SCRIPT_KEY, CP_NW_SCRIPT_VALUE, "1");                                                                                  /* a REG_SZ where a DWORD is expected: the default */
    assert(!cp_nw_config_read(&R, &c) && c.login_script == 1);
    memset(reg, 0, sizeof(reg)); { uint32_t zero = 0; r_write(NULL, CP_NW_REDIR_KEY, CP_NW_SCRIPT_VALUE, 2, &zero, 4); writes--; }
    assert(!cp_nw_config_read(&R, &c) && c.login_script == 1);                                                                          /* the c26 location is not read any more */
    puts("PASS NetWare configuration read: trimmed, the one-byte drive number (A = 1, 0 not set), a leading period of the context dropped, bad, over-long or wrongly typed values are the default");
    /* validate */
    cp_nw_config_defaults(&now);
    strcpy(now.preferred_server, "NW SERVER"); assert(cp_nw_config_validate(&now, &f) == -EINVAL && f == CP_NW_FIELD_SERVER);
    strcpy(now.preferred_server, "A\\B"); assert(cp_nw_config_validate(&now, &f) == -EINVAL && f == CP_NW_FIELD_SERVER);
    memset(now.preferred_server, 'S', CP_NW_SERVER_MAX); now.preferred_server[CP_NW_SERVER_MAX] = 0; assert(!cp_nw_config_validate(&now, &f));
    memset(now.preferred_server, 'S', sizeof(now.preferred_server)); assert(cp_nw_config_validate(&now, &f) == -EINVAL && f == CP_NW_FIELD_SERVER);                               /* not terminated */
    strcpy(now.preferred_server, "NW_SERVER");
    now.first_drive = 'a'; assert(cp_nw_config_validate(&now, &f) == -EINVAL && f == CP_NW_FIELD_DRIVE); now.first_drive = 0; assert(cp_nw_config_validate(&now, &f) == -EINVAL && f == CP_NW_FIELD_DRIVE); now.first_drive = 'Z'; assert(!cp_nw_config_validate(&now, &f));
    now.login_script = 2; assert(cp_nw_config_validate(&now, &f) == -EINVAL && f == CP_NW_FIELD_SCRIPT); now.login_script = 0; assert(!cp_nw_config_validate(&now, &f));
    strcpy(now.tree, "BAD TREE"); assert(cp_nw_config_validate(&now, &f) == -EINVAL && f == CP_NW_FIELD_TREE);
    memset(now.tree, 'T', PP_NDS_TREE_MAX); now.tree[PP_NDS_TREE_MAX] = 0; assert(!cp_nw_config_validate(&now, &f)); memset(now.tree, 'T', sizeof(now.tree)); assert(cp_nw_config_validate(&now, &f) == -EINVAL && f == CP_NW_FIELD_TREE);
    strcpy(now.tree, "CIUKI_TREE");
    strcpy(now.context, "OU=A..O=B"); assert(cp_nw_config_validate(&now, &f) == -EINVAL && f == CP_NW_FIELD_CONTEXT);
    strcpy(now.context, "OU=A.O=B."); assert(cp_nw_config_validate(&now, &f) == -EINVAL && f == CP_NW_FIELD_CONTEXT);
    memset(now.context, 'c', sizeof(now.context)); assert(cp_nw_config_validate(&now, &f) == -EINVAL && f == CP_NW_FIELD_CONTEXT);   /* unterminated */
    memset(now.context, 'c', CP_NW_CONTEXT_MAX); now.context[CP_NW_CONTEXT_MAX] = 0; assert(!cp_nw_config_validate(&now, &f));                                                     /* 250 characters are fine */
    strcpy(now.context, ".OU=SALES.O=ACME"); assert(!cp_nw_config_validate(&now, &f));
    assert(cp_nw_config_validate(NULL, &f) == -EINVAL);
    puts("PASS NetWare configuration validation: server names, drive letters A..Z, the 0/1 flag, tree names of 32 characters, complete NDS names of 250, unterminated fields");
    /* write: diff only, removal of empty values, failure stops, round trip */
    memset(reg, 0, sizeof(reg)); writes = removes = 0;
    cp_nw_config_defaults(&c);
    strcpy(now.preferred_server, "NW_SERVER"); now.first_drive = 'G'; now.login_script = 0; strcpy(now.tree, "CIUKI_TREE"); strcpy(now.context, ".OU=SALES.O=ACME");
    assert(!cp_nw_config_write(&W, &now, &c) && writes == 5 && removes == 0);
    struct val *v = find(CP_NW_PROVIDER_KEY, CP_NW_SERVER_VALUE); assert(v && v->kind == 1 && !strcmp((char *)v->data, "NW_SERVER"));
    v = find(CP_NW_REDIR_KEY, CP_NW_DRIVE_VALUE); assert(v && v->kind == 3 && v->n == 1 && v->data[0] == 7);                        /* REG_BINARY, one byte, G = 7 */
    v = find(CP_NW_SCRIPT_KEY, CP_NW_SCRIPT_VALUE); assert(v && v->kind == 2 && v->n == 4 && !v->data[0] && !find(CP_NW_REDIR_KEY, CP_NW_SCRIPT_VALUE));
    v = find(CP_NW_REDIR_KEY, CP_NDS_CONTEXT_VALUE); assert(v && !strcmp((char *)v->data, "OU=SALES.O=ACME"));                       /* stored complete, without the leading period */
    struct cp_nw_config back; assert(!cp_nw_config_read(&R, &back) && !strcmp(back.preferred_server, "NW_SERVER") && back.first_drive == 'G' && !back.login_script && !strcmp(back.tree, "CIUKI_TREE") && !strcmp(back.context, "OU=SALES.O=ACME"));
    writes = removes = 0; assert(!cp_nw_config_write(&W, &back, &back) && !writes && !removes);                                      /* nothing changed: nothing written */
    struct cp_nw_config next = back; next.first_drive = 'H'; assert(!cp_nw_config_write(&W, &next, &back) && writes == 1 && removes == 0); back = next;
    next.preferred_server[0] = 0; next.context[0] = 0; writes = 0; assert(!cp_nw_config_write(&W, &next, &back) && writes == 0 && removes == 2);       /* an empty value is removed */
    assert(!find(CP_NW_PROVIDER_KEY, CP_NW_SERVER_VALUE) && !find(CP_NW_REDIR_KEY, CP_NDS_CONTEXT_VALUE) && find(CP_NW_REDIR_KEY, CP_NDS_TREE_VALUE));
    assert(!cp_nw_config_read(&R, &back) && !back.preferred_server[0] && back.first_drive == 'H' && !back.context[0] && !strcmp(back.tree, "CIUKI_TREE"));
    /* invalid: nothing is written */
    writes = removes = 0; next = back; strcpy(next.tree, "a b"); assert(cp_nw_config_write(&W, &next, &back) == -EINVAL && !writes && !removes);
    assert(cp_nw_config_write(NULL, &next, &back) == -EINVAL && cp_nw_config_write(&W, NULL, &back) == -EINVAL);
    /* a failing write stops there */
    memset(reg, 0, sizeof(reg)); writes = removes = 0; fail_after = 2;
    cp_nw_config_defaults(&c); assert(cp_nw_config_write(&W, &now, &c) == -EACCES && writes == 2);                                    /* the server and the drive were written, the rest not */
    assert(find(CP_NW_PROVIDER_KEY, CP_NW_SERVER_VALUE) && find(CP_NW_REDIR_KEY, CP_NW_DRIVE_VALUE) && !find(CP_NW_REDIR_KEY, CP_NDS_TREE_VALUE));
    fail_after = -1;
    struct cp_order_writer no_remove = { NULL, r_write, NULL }; next = now; next.preferred_server[0] = 0; assert(cp_nw_config_write(&no_remove, &next, &now) == -ENOTSUP);
    puts("PASS NetWare configuration write: only what changed, empty values removed, nothing written for an invalid value, the first failing write stops the rest, round trip through the reader");
    puts("PASS NetWare configuration");
    return 0;
}
