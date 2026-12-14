/* SPDX-License-Identifier: MIT
 * fx-pointprint round c26: the Keyed Change Password body (apps/libprint/pointprint_ncp_login.c). Reads "<object id hex> <login key hex> <type hex> <name> <old password hex or -> <new password hex>"
 * lines on stdin and prints the body as hex for each; test_pointprint_ncp_change.py compares them with an independent port. Also checks the layout, the bounds and that no password is in the body. */
#include "../../../apps/libprint/pointprint_ncp_login.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static size_t unhex(const char *s, uint8_t *out, size_t cap)
{
    size_t n = 0;
    if (!strcmp(s, "-")) return 0;
    for (; s[0] && s[1]; s += 2) { unsigned v; assert(n < cap && sscanf(s, "%2x", &v) == 1); out[n++] = (uint8_t)v; }
    return n;
}
int main(void)
{
    setvbuf(stdout, NULL, _IOFBF, 1 << 16);
    uint8_t body[256], key[8] = {1, 2, 3, 4, 5, 6, 7, 8};
    /* layout and bounds */
    int n = pp_ncp_change_password_body(body, sizeof(body), 1, "ALICE", 0x01000102u, key, "secret", "newsecret");
    assert(n == 3 + 8 + 2 + 1 + 5 + 1 + 16 && body[0] == 0 && body[1] == (uint8_t)(n - 2) && body[2] == 75 && body[11] == 0 && body[12] == 1 && body[13] == 5 && !memcmp(body + 14, "ALICE", 5) && (body[19] & 0x40));
    for (int i = 0; i + 6 <= n; i++) assert(memcmp(body + i, "secret", 6) && memcmp(body + i, "SECRET", 6));
    for (int i = 0; i + 9 <= n; i++) assert(memcmp(body + i, "newsecret", 9) && memcmp(body + i, "NEWSECRET", 9));
    uint8_t upper[256]; int m = pp_ncp_change_password_body(upper, sizeof(upper), 1, "ALICE", 0x01000102u, key, "SeCrEt", "NewSecret");
    assert(m == n && !memcmp(upper, body, (size_t)n));                                    /* the case of the passwords does not matter */
    assert(pp_ncp_change_password_body(body, (size_t)n - 1, 1, "ALICE", 0x01000102u, key, "a", "b") == -ENOSPC);
    assert(pp_ncp_change_password_body(body, sizeof(body), 1, "ALICE", 0x01000102u, key, "a", "") == -EINVAL);                      /* an empty new password */
    assert(pp_ncp_change_password_body(body, sizeof(body), 1, "", 0x01000102u, key, "a", "b") == -EINVAL && pp_ncp_change_password_body(body, sizeof(body), 1, "AL*CE", 1, key, "a", "b") == -EINVAL);
    assert(pp_ncp_change_password_body(body, sizeof(body), 1, "ALICE", 0, key, "a", "b") == -EINVAL && pp_ncp_change_password_body(NULL, 8, 1, "A", 1, key, "a", "b") == -EINVAL);
    char longname[64]; memset(longname, 'N', 48); longname[48] = 0; assert(pp_ncp_change_password_body(body, sizeof(body), 1, longname, 1, key, "a", "b") == -ENAMETOOLONG);
    char longpw[200]; memset(longpw, 'p', 128); longpw[128] = 0; assert(pp_ncp_change_password_body(body, sizeof(body), 1, "A", 1, key, "a", longpw) == -ENAMETOOLONG && pp_ncp_change_password_body(body, sizeof(body), 1, "A", 1, key, longpw, "b") == -ENAMETOOLONG);
    /* the block function: sixteen rounds restore `old`, the output may alias the block */
    { uint8_t old[8] = {9, 8, 7, 6, 5, 4, 3, 2}, keep[8], blk[8] = {1, 1, 2, 3, 5, 8, 13, 21}, out[8], in_place[8]; memcpy(keep, old, 8); memcpy(in_place, blk, 8);
      pp_nw_new_password_block(old, blk, out); assert(!memcmp(old, keep, 8));
      pp_nw_new_password_block(old, in_place, in_place); assert(!memcmp(in_place, out, 8) && memcmp(out, blk, 8)); }
    char line[1024];
    while (fgets(line, sizeof(line), stdin)) {
        char idh[16], keyh[32], typeh[8], name[64], oldh[600], newh[600];
        assert(sscanf(line, "%15s %31s %7s %63s %599s %599s", idh, keyh, typeh, name, oldh, newh) == 6);
        uint8_t k[8], old[128], neu[128]; assert(unhex(keyh, k, sizeof(k)) == 8);
        size_t on = unhex(oldh, old, 127), nn = unhex(newh, neu, 127); old[on] = 0; neu[nn] = 0;
        unsigned type; uint32_t id; assert(sscanf(typeh, "%x", &type) == 1 && sscanf(idh, "%x", &id) == 1);
        int r = pp_ncp_change_password_body(body, sizeof(body), (uint16_t)type, name, id, k, (const char *)old, (const char *)neu);
        assert(r > 0);
        for (int i = 0; i < r; i++) printf("%02x", body[i]);
        printf("\n");
    }
    puts("PASS NetWare change-password codec");
    return 0;
}
