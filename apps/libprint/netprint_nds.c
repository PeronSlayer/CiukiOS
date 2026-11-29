/* SPDX-License-Identifier: MIT
 * fx-pointprint round c25 / c26: see netprint_nds.h. */
#include "netprint_nds.h"
#include <errno.h>
#include <stdio.h>
#include <string.h>

static void to_nds(const struct cp_nw_config *c, struct pp_nds_config *out)
{
    memset(out, 0, sizeof(*out));
    snprintf(out->tree, sizeof(out->tree), "%s", c->tree);
    snprintf(out->context, sizeof(out->context), "%s", c->context);
    snprintf(out->server, sizeof(out->server), "%s", c->preferred_server);
}
int cp_nds_config_read(const struct cp_order_reader *r, struct pp_nds_config *out)
{
    if (out) memset(out, 0, sizeof(*out));
    if (!out) return -EINVAL;
    if (!r || !r->read) return -ENOENT;
    struct cp_nw_config c;
    if (cp_nw_config_read(r, &c)) return -ENOENT;
    if (!*c.tree) return -ENOENT;
    to_nds(&c, out);
    return 0;
}
