/* fx-pointprint continuation 19: the NetWare login codec (apps/libprint/pointprint_ncp_login.c). Reads "<object id hex> <key hex>
 * <password hex or ->" lines on stdin and prints "<stored form hex> <proof hex>" for each: tests/host/net/pointprint_ncp_login_cases.py
 * compares them with its independent oracle. Also checks the request body layouts and the argument bounds.
 * SPDX-License-Identifier: MIT */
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
static void hex(const uint8_t *p, size_t n) { for (size_t i = 0; i < n; i++) printf("%02x", p[i]); }
static void bodies(void)
{
    uint8_t body[128], key[8] = {1, 2, 3, 4, 5, 6, 7, 8}, proof[8];
    /* Get Login Key: length 1, subfunction 23 */
    assert(pp_ncp_login_key_body(body, sizeof(body)) == 3 && body[0] == 0 && body[1] == 1 && body[2] == 23);
    assert(pp_ncp_login_key_body(body, 2) == -ENOSPC && pp_ncp_login_key_body(NULL, 8) == -EINVAL);
    uint8_t reply[9] = {1, 2, 3, 4, 5, 6, 7, 8, 9}, got[8];
    assert(!pp_ncp_parse_login_key(reply, 8, got) && !memcmp(got, key, 8) && !pp_ncp_parse_login_key(reply, 9, got));
    assert(pp_ncp_parse_login_key(reply, 7, got) == -EMSGSIZE && !got[0] && pp_ncp_parse_login_key(NULL, 8, got) == -EMSGSIZE && pp_ncp_parse_login_key(reply, 8, NULL) == -EINVAL);
    /* Keyed Object Login: length word, 24, proof (8), type BE, Pascal name; the password is nowhere in it */
    int n = pp_ncp_keyed_login_body(body, sizeof(body), 1, "ALICE", 0x01000102u, key, "secret");
    assert(n == 3 + 8 + 2 + 1 + 5 && body[0] == 0 && body[1] == (uint8_t)(n - 2) && body[2] == 24);
    assert(!pp_nw_login_proof(0x01000102u, "secret", key, proof) && !memcmp(body + 3, proof, 8));
    assert(body[11] == 0 && body[12] == 1 && body[13] == 5 && !memcmp(body + 14, "ALICE", 5));
    for (int i = 0; i + 6 <= n; i++) assert(memcmp(body + i, "secret", 6) && memcmp(body + i, "SECRET", 6));
    /* the proof is the same for any case of the password and differs with the key and the object */
    uint8_t other[8];
    assert(!pp_nw_login_proof(0x01000102u, "SeCrEt", key, other) && !memcmp(other, proof, 8));
    assert(!pp_nw_login_proof(0x01000103u, "secret", key, other) && memcmp(other, proof, 8));
    key[7] ^= 1; assert(!pp_nw_login_proof(0x01000102u, "secret", key, other) && memcmp(other, proof, 8)); key[7] ^= 1;
    /* bounds */
    char long_password[130]; memset(long_password, 'a', 128); long_password[128] = 0;
    assert(pp_nw_login_proof(1, long_password, key, proof) == -ENAMETOOLONG);
    long_password[127] = 0; assert(!pp_nw_login_proof(1, long_password, key, proof));
    assert(pp_nw_login_proof(1, NULL, key, proof) == -EINVAL && pp_nw_login_proof(1, "x", NULL, proof) == -EINVAL && pp_nw_login_proof(1, "x", key, NULL) == -EINVAL);
    char name[64]; memset(name, 'N', 48); name[48] = 0;
    assert(pp_ncp_keyed_login_body(body, sizeof(body), 1, name, 1, key, "x") == -ENAMETOOLONG);
    name[47] = 0; assert(pp_ncp_keyed_login_body(body, sizeof(body), 1, name, 1, key, "x") == 3 + 8 + 2 + 1 + 47);
    assert(pp_ncp_keyed_login_body(body, sizeof(body), 1, "", 1, key, "x") == -EINVAL && pp_ncp_keyed_login_body(body, sizeof(body), 1, "A B", 1, key, "x") == -EINVAL);
    assert(pp_ncp_keyed_login_body(body, sizeof(body), 1, "AL*", 1, key, "x") == -EINVAL && pp_ncp_keyed_login_body(body, sizeof(body), 1, "ALICE", 0, key, "x") == -EINVAL);
    assert(pp_ncp_keyed_login_body(body, 10, 1, "ALICE", 1, key, "x") == -ENOSPC && pp_ncp_keyed_login_body(body, sizeof(body), 1, "ALICE", 1, key, NULL) == -EINVAL);
    /* trailing zero bytes of the shuffle input never count; the empty password has a defined stored form */
    uint8_t a[16], b[16], lon[4] = {0, 1, 2, 3};
    pp_nw_shuffle(lon, (const uint8_t *)"ab\0\0", 4, a); pp_nw_shuffle(lon, (const uint8_t *)"ab", 2, b); assert(!memcmp(a, b, 16));
    pp_nw_shuffle(lon, (const uint8_t *)"", 0, a); pp_nw_shuffle(lon, (const uint8_t *)"\0\0", 2, b); assert(!memcmp(a, b, 16));
}
int main(void)
{
    setvbuf(stdout, NULL, _IOFBF, 1 << 16);
    bodies();
    char line[1024];
    while (fgets(line, sizeof(line), stdin)) {
        char id[16], key[40], pw[512];
        assert(sscanf(line, "%15s %39s %511s", id, key, pw) == 3);
        uint8_t k[8], password[260], stored[16], proof[8], ib[4];
        char text[260];
        assert(unhex(key, k, 8) == 8);
        size_t n = unhex(pw, password, 255);
        memcpy(text, password, n); text[n] = 0;
        uint32_t object = (uint32_t)strtoul(id, NULL, 16);
        ib[0] = (uint8_t)(object >> 24); ib[1] = (uint8_t)(object >> 16); ib[2] = (uint8_t)(object >> 8); ib[3] = (uint8_t)object;
        uint8_t upper[260]; for (size_t i = 0; i < n; i++) upper[i] = password[i] >= 'a' && password[i] <= 'z' ? (uint8_t)(password[i] - 32) : password[i];
        pp_nw_shuffle(ib, upper, n, stored);
        assert(!pp_nw_login_proof(object, text, k, proof));
        hex(stored, 16); putchar(' '); hex(proof, 8); putchar('\n');
    }
    puts("PASS NetWare login codec");
    return 0;
}
