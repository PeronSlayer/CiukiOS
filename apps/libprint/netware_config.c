/* SPDX-License-Identifier: MIT
 * fx-pointprint round c26 (registry values of the drive and the script settled in round c31): see netware_config.h. */
#include "netware_config.h"
#include <errno.h>
#include <stdio.h>
#include <string.h>

static void trim(char *s)
{
    size_t n = strlen(s);
    while (n && (s[n - 1] == ' ' || s[n - 1] == '\t')) s[--n] = 0;
    size_t lead = 0; while (s[lead] == ' ' || s[lead] == '\t') lead++;
    if (lead) memmove(s, s + lead, strlen(s + lead) + 1);
}
void cp_nw_config_defaults(struct cp_nw_config *c)
{
    if (!c) return;
    memset(c, 0, sizeof(*c)); c->first_drive = 'F'; c->login_script = 1;
}
static int server_ok(const char *s)
{
    size_t n = strnlen(s, CP_NW_SERVER_MAX + 2);
    if (n > CP_NW_SERVER_MAX) return 0;
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)s[i];
        if (c <= 32 || c >= 127 || strchr("\\/:*?\"<>|,;=+[]", c)) return 0;
    }
    return 1;
}
static int tree_ok(const char *s)      /* a printable name without blanks, 32 characters at most (the rule of pp_nds_sap_tree_name: this unit must not need the directory's cryptography) */
{
    size_t n = strnlen(s, PP_NDS_TREE_MAX + 2);
    if (n > PP_NDS_TREE_MAX) return 0;
    for (size_t i = 0; i < n; i++) if ((unsigned char)s[i] < 33 || (unsigned char)s[i] > 126) return 0;
    return 1;
}
static int context_ok(const char *s)
{
    size_t n = strnlen(s, CP_NW_CONTEXT_MAX + 2);
    char complete[PP_NDS_NAME_MAX];
    return !n || (n <= CP_NW_CONTEXT_MAX && !pp_nds_name_complete("", s, complete));
}
int cp_nw_config_validate(const struct cp_nw_config *c, enum cp_nw_field *field)
{
    enum cp_nw_field f = CP_NW_FIELD_NONE;
    if (!c) f = CP_NW_FIELD_SERVER;
    else if (!memchr(c->preferred_server, 0, sizeof(c->preferred_server)) || !server_ok(c->preferred_server)) f = CP_NW_FIELD_SERVER;
    else if (c->first_drive < 'A' || c->first_drive > 'Z') f = CP_NW_FIELD_DRIVE;
    else if (c->login_script > 1) f = CP_NW_FIELD_SCRIPT;
    else if (!memchr(c->tree, 0, sizeof(c->tree)) || !tree_ok(c->tree)) f = CP_NW_FIELD_TREE;
    else if (!memchr(c->context, 0, sizeof(c->context)) || !context_ok(c->context)) f = CP_NW_FIELD_CONTEXT;
    if (field) *field = f;
    return f ? -EINVAL : 0;
}
/* A REG_SZ through the reader (cap includes the NUL). */
static int read_text(const struct cp_order_reader *r, const char *key, const char *value, char *out, size_t cap)
{
    char tmp[CP_NW_CONTEXT_MAX + 3];
    if (cap + 2 > sizeof(tmp)) return -EINVAL;
    memset(tmp, 0, sizeof(tmp));
    if (r->read(r->ctx, key, value, 1, tmp, cap + 1) != 0) return -ENOENT;     /* one byte more than the field holds: an over-long value is seen as such */
    tmp[cap + 1] = 0; trim(tmp);
    if (strlen(tmp) >= cap) return -ENAMETOOLONG;
    memcpy(out, tmp, strlen(tmp) + 1);
    return 0;
}
int cp_nw_config_read(const struct cp_order_reader *r, struct cp_nw_config *out)
{
    if (!out) return -EINVAL;
    cp_nw_config_defaults(out);
    if (!r || !r->read) return -EINVAL;
    struct cp_nw_config c; cp_nw_config_defaults(&c);
    if (!read_text(r, CP_NW_PROVIDER_KEY, CP_NW_SERVER_VALUE, c.preferred_server, sizeof(c.preferred_server)) && server_ok(c.preferred_server)) memcpy(out->preferred_server, c.preferred_server, sizeof(c.preferred_server));
    unsigned char drive = 0;                                                                     /* NWREDIR.VXD's one byte, A = 1; 0 or past Z is "not set" (the default) */
    if (r->read(r->ctx, CP_NW_REDIR_KEY, CP_NW_DRIVE_VALUE, 3, &drive, 1) == 0 && drive >= 1 && drive <= 26) out->first_drive = (char)('A' + drive - 1);
    uint32_t script = 0;
    if (r->read(r->ctx, CP_NW_SCRIPT_KEY, CP_NW_SCRIPT_VALUE, 2, &script, sizeof(script)) == 0 && script <= 1) out->login_script = script;
    if (!read_text(r, CP_NW_REDIR_KEY, CP_NDS_TREE_VALUE, c.tree, sizeof(c.tree)) && tree_ok(c.tree)) memcpy(out->tree, c.tree, sizeof(c.tree));
    if (!read_text(r, CP_NW_REDIR_KEY, CP_NDS_CONTEXT_VALUE, c.context, sizeof(c.context)) && context_ok(c.context)) {
        char complete[PP_NDS_NAME_MAX];
        if (*c.context && !pp_nds_name_complete("", c.context, complete) && strlen(complete) <= CP_NW_CONTEXT_MAX) memcpy(out->context, complete, strlen(complete) + 1);   /* a leading period only says it is complete */
    }
    return 0;
}
static int put_text(const struct cp_order_writer *w, const char *key, const char *value, const char *text)
{
    if (!*text) return w->remove ? w->remove(w->ctx, key, value) : -ENOTSUP;
    return w->write(w->ctx, key, value, 1, text, strlen(text) + 1);
}
int cp_nw_config_write(const struct cp_order_writer *w, const struct cp_nw_config *now, const struct cp_nw_config *old)
{
    if (!w || !w->write || !now) return -EINVAL;
    if (cp_nw_config_validate(now, NULL)) return -EINVAL;
    int e;
    if (!old || strcmp(old->preferred_server, now->preferred_server)) { e = put_text(w, CP_NW_PROVIDER_KEY, CP_NW_SERVER_VALUE, now->preferred_server); if (e) return e; }
    if (!old || old->first_drive != now->first_drive) {
        unsigned char d = (unsigned char)(now->first_drive - 'A' + 1);
        e = w->write(w->ctx, CP_NW_REDIR_KEY, CP_NW_DRIVE_VALUE, 3, &d, 1); if (e) return e;
    }
    if (!old || old->login_script != now->login_script) {
        uint32_t v = now->login_script;
        e = w->write(w->ctx, CP_NW_SCRIPT_KEY, CP_NW_SCRIPT_VALUE, 2, &v, sizeof(v)); if (e) return e;
    }
    if (!old || strcmp(old->tree, now->tree)) { e = put_text(w, CP_NW_REDIR_KEY, CP_NDS_TREE_VALUE, now->tree); if (e) return e; }
    if (!old || strcmp(old->context, now->context)) {
        char complete[PP_NDS_NAME_MAX];
        const char *text = now->context;
        if (*text && !pp_nds_name_complete("", text, complete)) text = complete;
        e = put_text(w, CP_NW_REDIR_KEY, CP_NDS_CONTEXT_VALUE, text); if (e) return e;
    }
    return 0;
}
