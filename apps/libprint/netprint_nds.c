/* SPDX-License-Identifier: MIT
 * fx-pointprint round c25: see netprint_nds.h. */
#include "netprint_nds.h"
#include <errno.h>
#include <string.h>

static void trim(char *s)
{
    size_t n = strlen(s);
    while (n && (s[n - 1] == ' ' || s[n - 1] == '\t')) s[--n] = 0;
    size_t lead = 0; while (s[lead] == ' ' || s[lead] == '\t') lead++;
    if (lead) memmove(s, s + lead, strlen(s + lead) + 1);
}
int cp_nds_config_read(const struct cp_order_reader *r, struct pp_nds_config *out)
{
    if (out) memset(out, 0, sizeof(*out));
    if (!out) return -EINVAL;
    if (!r || !r->read) return -ENOENT;
    char tree[PP_NDS_TREE_MAX + 2], context[PP_NDS_NAME_MAX + 1], check[PP_NDS_TREE_MAX + 1];
    memset(tree, 0, sizeof(tree)); memset(context, 0, sizeof(context));
    if (r->read(r->ctx, CP_NDS_KEY, CP_NDS_TREE_VALUE, 1, tree, sizeof(tree) - 1) != 0) return -ENOENT;
    tree[sizeof(tree) - 1] = 0; trim(tree);
    if (strlen(tree) > PP_NDS_TREE_MAX || pp_nds_sap_tree_name(tree, check)) return -ENOENT;       /* empty, over 32 characters or not printable: no tree */
    strcpy(out->tree, tree);
    if (r->read(r->ctx, CP_NDS_KEY, CP_NDS_CONTEXT_VALUE, 1, context, sizeof(context) - 1) == 0) {
        context[sizeof(context) - 1] = 0; trim(context);
        char complete[PP_NDS_NAME_MAX];
        if (*context && !pp_nds_name_complete("", context, complete)) {                          /* the context is itself a complete name (a leading period only says so) */
            size_t n = strlen(complete); memcpy(out->context, complete, n + 1);
        }
    }
    return 0;
}
