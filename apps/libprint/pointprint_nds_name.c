/* SPDX-License-Identifier: GPL-2.0-or-later
 * fx-pointprint round c27: the NDS name rules (pp_nds_name_complete), split out of pointprint_nds.c so that the Control Panel's NetWare settings (netware_config.c) link them without the
 * NCP transport the rest of the NDS codec reaches through pp_ncpc_call. No dependency but libc. See pointprint_nds.h. */
#include "pointprint_nds.h"
#include <errno.h>
#include <string.h>

int pp_nds_name_printable(const char *s, size_t n)
{
    for (size_t i = 0; i < n; i++) { unsigned char c = (unsigned char)s[i]; if (c < 32 || c >= 127) return 0; }
    return 1;
}
/* The objects of a name, left to right, split at unescaped periods (a backslash escapes the next character, as in NDS names). */
static int split(const char *s, size_t n, size_t starts[], size_t lens[], unsigned cap, unsigned *count)
{
    unsigned k = 0; size_t at = 0;
    while (at <= n) {
        size_t b = at;
        while (at < n && s[at] != '.') { if (s[at] == '\\' && at + 1 < n) at++; at++; }
        if (at == b) return -EINVAL;                                     /* an empty object */
        if (k == cap) return -EINVAL;
        starts[k] = b; lens[k] = at - b; k++;
        if (at == n) break;
        at++;                                                             /* the period */
        if (at == n) return -EINVAL;                                      /* a trailing period is handled before the split */
    }
    *count = k; return 0;
}
int pp_nds_name_complete(const char *context, const char *name, char out[PP_NDS_NAME_MAX])
{
    if (out) out[0] = 0;
    if (!out || !name || !*name) return -EINVAL;
    size_t nl = strnlen(name, PP_NDS_NAME_MAX), cl = context ? strnlen(context, PP_NDS_NAME_MAX) : 0;
    if (nl >= PP_NDS_NAME_MAX || cl >= PP_NDS_NAME_MAX || !pp_nds_name_printable(name, nl) || (context && !pp_nds_name_printable(context, cl))) return -EINVAL;
    const char *ctx = context ? context : "";
    if (cl && *ctx == '.') { ctx++; cl--; }                              /* the context is itself a complete name */
    if (*name == '.') {                                                   /* complete: the leading period only says so */
        const char *r = name + 1; size_t rl = nl - 1;
        size_t st[64], ln[64]; unsigned n;
        if (!rl || r[rl - 1] == '.' || split(r, rl, st, ln, 64, &n)) return -EINVAL;
        memcpy(out, r, rl); out[rl] = 0; return 0;
    }
    unsigned trailing = 0;
    while (nl && name[nl - 1] == '.' && !(nl >= 2 && name[nl - 2] == '\\')) { nl--; trailing++; }
    if (!nl) return -EINVAL;
    size_t st[64], ln[64]; unsigned n;
    if (split(name, nl, st, ln, 64, &n)) return -EINVAL;
    size_t cs[64], cn[64]; unsigned cc = 0;
    if (cl && split(ctx, cl, cs, cn, 64, &cc)) return -EINVAL;
    if (trailing > cc) return -EINVAL;                                    /* more periods than the context has objects */
    size_t keep_from = trailing < cc ? cs[trailing] : cl;                 /* the context without its first `trailing` objects */
    size_t keep = cl - keep_from;
    if (nl + (keep ? 1 : 0) + keep >= PP_NDS_NAME_MAX) return -EINVAL;
    memcpy(out, name, nl);
    if (keep) { out[nl] = '.'; memcpy(out + nl + 1, ctx + keep_from, keep); nl += 1 + keep; }
    out[nl] = 0; return 0;
}
