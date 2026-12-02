/* fx-pointprint continuation 20: the NetWare packet signature primitives (apps/libprint/pointprint_ncp_sign.c). Reads command lines on
 * stdin and prints one answer word per command: tests/host/net/pointprint_ncp_sign_cases.py compares them with its independent oracle.
 *   H <state hex> <block hex>            -> the hash
 *   R <stored hex> <key hex>             -> the root
 *   S <root hex>                         -> starts a connection ("-")
 *   Q <total> <packet hex>               -> the signature of a request (the running value moves)
 *   V <total> <packet hex> <sig hex>     -> 0 verified, 1 refused
 * It also checks the negotiation bodies and argument bounds. SPDX-License-Identifier: MIT */
#include "../../../apps/libprint/pointprint_ncp_sign.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static size_t unhex(const char *s, uint8_t *out, size_t cap)
{
    size_t n = 0;
    for (; s[0] && s[1]; s += 2) { unsigned v; assert(n < cap && sscanf(s, "%2x", &v) == 1); out[n++] = (uint8_t)v; }
    return n;
}
static void hex(const uint8_t *p, size_t n) { for (size_t i = 0; i < n; i++) printf("%02x", p[i]); }
static void bodies(void)
{
    uint8_t body[8];
    assert(pp_ncp_negotiate_body(body, sizeof(body), 1024, 0) == 3 && body[0] == 0x04 && body[1] == 0x00 && body[2] == 0);
    assert(pp_ncp_negotiate_body(body, sizeof(body), 1024, 1) == 3 && body[0] == 0x04 && body[1] == 0x08 && body[2] == 2);   /* size + 8 when signing */
    assert(pp_ncp_negotiate_body(body, 2, 1024, 0) == -ENOSPC && pp_ncp_negotiate_body(NULL, 8, 1024, 0) == -EINVAL &&
           pp_ncp_negotiate_body(body, sizeof(body), 0, 0) == -EINVAL && pp_ncp_negotiate_body(body, sizeof(body), 0x10000, 0) == -EINVAL &&
           pp_ncp_negotiate_body(body, sizeof(body), 0xffffu - 7, 1) == -EINVAL);
    uint8_t reply[6] = {0x04, 0x00, 0, 0, 2, 0}; unsigned size, options;
    assert(!pp_ncp_parse_negotiate(reply, 5, 1024, &size, &options) && size == 1024 && options == 2);
    reply[0] = 0x02; assert(!pp_ncp_parse_negotiate(reply, 6, 1024, &size, &options) && size == 512);
    reply[0] = 0; reply[1] = 0; assert(!pp_ncp_parse_negotiate(reply, 5, 1024, &size, &options) && size == 1024);       /* 0: keep the request */
    reply[0] = 0x08; assert(!pp_ncp_parse_negotiate(reply, 5, 1024, &size, &options) && size == 1024);                   /* never above it */
    assert(pp_ncp_parse_negotiate(reply, 4, 1024, &size, &options) == -EMSGSIZE && pp_ncp_parse_negotiate(NULL, 5, 1024, &size, &options) == -EINVAL);
}
int main(void)
{
    bodies();
    struct pp_ncp_sign sign; memset(&sign, 0, sizeof(sign));
    char line[2048], a[1200], b[1200], c[200];
    while (fgets(line, sizeof(line), stdin)) {
        uint8_t x[600], y[600], out[16], sig[8]; unsigned total;
        if (sscanf(line, "H %1199s %1199s", a, b) == 2) { assert(unhex(a, x, 16) == 16 && unhex(b, y, 64) == 64); pp_nw_sign_hash(x, y, out); hex(out, 16); }
        else if (sscanf(line, "R %1199s %1199s", a, b) == 2) { assert(unhex(a, x, 16) == 16 && unhex(b, y, 8) == 8); pp_nw_sign_root(x, y, out); hex(out, 8); }
        else if (sscanf(line, "S %1199s", a) == 1) { assert(unhex(a, x, 8) == 8); pp_ncp_sign_start(&sign, x); printf("-"); }
        else if (sscanf(line, "Q %u %1199s", &total, a) == 2) { size_t n = unhex(a, x, sizeof(x)); pp_ncp_sign_request(&sign, x, n, total, out); hex(out, 8); }
        else if (sscanf(line, "V %u %1199s %199s", &total, a, c) == 3) {
            size_t n = unhex(a, x, sizeof(x)); assert(unhex(c, sig, 8) == 8);
            struct pp_ncp_sign before = sign; int r = pp_ncp_sign_verify(&sign, x, n, total, sig);
            assert(!memcmp(&before, &sign, sizeof(sign)));                  /* a check never moves the running value */
            printf("%d", r ? 1 : 0);
        } else assert(!"bad line");
        printf("\n");
    }
    return 0;
}
