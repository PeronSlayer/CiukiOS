/* SPDX-License-Identifier: MIT
 * fx-pointprint continuation 24: the NDS password login and attribute reads (apps/libprint/pointprint_nds_login.c) against an authored directory-server model on the NetWare
 * transport model. The model is written from the ncpfs 2.2.6 layouts (lib/ndslib.c rsa_crypt2 and __NWDSGetPrivateKey read backwards): it unwraps the RSA-wrapped proof with
 * the server's private key, checks the password proof, and seals the user's private key twice; it answers the "Public Key" attribute reads and the entry-DN read.
 * test_pointprint_nds_login.py generates the key fixtures (a 448-bit server key: ncpfs wraps a 56-byte block, and a 512-bit user key from the authentication test), runs this
 * program and recomputes independently: the password shuffle, the encryption of a block, the unwrapping of the request, and the model's reply. Output is a few lines. */
#define NDS_AUTH_MAIN_NAME nds_auth_prior_main
#include "pointprint_nds_auth_test.c"
#include "../../../apps/libprint/pointprint_nds_login.c"

static uint8_t lsrv_pub[PP_NDS_KEY_MAX_BYTES], lsrv_priv[PP_NDS_KEY_MAX_BYTES]; static size_t lsrv_pub_n, lsrv_priv_n;
static void load_login_fixture(const char *path)
{
    FILE *f = fopen(path, "r"); assert(f);
    static char line[4096];
    while (fgets(line, sizeof(line), f)) {
        char *sp = strchr(line, ' '); if (!sp) continue; *sp = 0; char *hex = sp + 1; hex[strcspn(hex, "\r\n")] = 0;
        if (!strcmp(line, "lsrv_pub")) lsrv_pub_n = unhex(hex, lsrv_pub, sizeof(lsrv_pub));
        else if (!strcmp(line, "lsrv_priv")) lsrv_priv_n = unhex(hex, lsrv_priv, sizeof(lsrv_priv));
    }
    fclose(f); assert(lsrv_pub_n && lsrv_priv_n);
}

/* ---- the model ---- */
static const uint32_t l_user = 0x0100000bu, l_server = 0x01000007u, l_pseudo = 0x02000a4fu;
static const uint8_t l_seed[4] = { 0x12, 0x34, 0x56, 0x78 }, l_logindata[8] = { 0xa0, 0xa1, 0xa2, 0xa3, 0xa4, 0xa5, 0xa6, 0xa7 };
static uint8_t l_stored[16];                                       /* what the server keeps for the password: upper-case, shuffled with the pseudo ID */
static unsigned l_begins, l_finishes, l_reads, l_dn_reads, l_expired, l_tamper, l_wrong_server_key;
static uint8_t l_last_request[PP_NDS_LOGIN_MESSAGE_MAX]; static size_t l_last_request_n; static uint8_t l_last_reply[2048]; static size_t l_last_reply_n;
static uint8_t l_last_cbuf[1100]; static size_t l_last_cbuf_n;

static int model_decrypt_sk(const uint8_t *hashsrc, size_t hashlen, const uint8_t *enc, size_t n, uint8_t *plain, size_t *plain_len)
{
    /* the inverse of pp_nds_encrypt_sk, written from the layout: 12-byte header (1, 1, 6, length, plain length), body, filler, hash */
    if (n < 12 + 8 || rd(enc) != 1 || rd16(enc + 4) != 1 || rd16(enc + 6) != 6) return -1;
    size_t body = rd16(enc + 8), plain_n = rd16(enc + 10);
    if (12 + body != n || body % 8 || plain_n + 5 > body) return -1;
    uint8_t key[8] = { 0 }; for (int i = 0; i < 10; i++) pp_nds_hash1(key, 8, hashsrc, hashlen);
    uint8_t *tmp = malloc(body); assert(tmp); pp_nds_decrypt_blocks(key, enc + 12, body, tmp);
    uint8_t h5[5] = { 0 }; pp_nds_hash1(h5, 5, tmp, body - 5);
    int ok = !memcmp(h5, tmp + body - 5, 5) && body - 5 - plain_n >= 1 && body - 5 - plain_n <= 8;
    for (size_t i = plain_n; ok && i < body - 5; i++) if (tmp[i] != body - 5 - plain_n) ok = 0;
    if (ok) { memcpy(plain, tmp, plain_n); *plain_len = plain_n; }
    free(tmp); return ok ? 0 : -1;
}
/* rsa_crypt2 read backwards with the server's private key */
static int model_unwrap(const uint8_t *w, size_t n, uint8_t *plain, size_t *plain_len)
{
    if (n < 8 + 4 + 16 + 56 + 4 || memcmp(w, wrap_head1, 8) || memcmp(w + 12, wrap_head2, 16)) return -1;
    uint32_t total = rd(w + 8), elen = rd(w + 8 + 4 + 16 + 56);
    if (total != elen + 76 || n < 8 + 4 + 16 + 56 + 4 + elen) return -1;
    struct pp_nds_key sk; uint8_t block[56];
    assert(!pp_nds_key_parse(lsrv_priv, lsrv_priv_n, &sk));
    if (rsa_private_crt(w + 28, 56, &sk, block, 56)) return -1;
    if (block[0] != 11) return -1;
    for (unsigned i = 29; i < 40; i++) if (block[i] != 11) return -1;
    uint8_t h5[5] = { 0 }, h2[2] = { 0 }; pp_nds_hash1(h5, 5, block + 1, 39); pp_nds_hash1(h2, 2, block, 45);
    if (memcmp(h5, block + 40, 5) || memcmp(h2, block + 45, 2)) return -1;
    return model_decrypt_sk(block + 1, 28, w + 8 + 4 + 16 + 56 + 4, elen, plain, plain_len);
}
static size_t public_key_value(const uint8_t *key, size_t key_n, uint8_t *out)
{
    /* the attribute value: a 0x1a-byte header whose 16-bit word at 10 says how many more bytes precede the key (here 6: a distinguished-name-like prefix), then the key */
    memset(out, 0xee, 0x1a + 6); wr16(out + 10, 6);
    memcpy(out + 0x1a + 6, key, key_n);
    return 0x1a + 6 + key_n;
}
static int login_verb(uint32_t verb, const uint8_t *m, size_t n, uint8_t *out, size_t *out_len, int32_t *code)
{
    *code = 0; *out_len = 0;
    if (verb == PP_NDS_VERB_BEGIN_LOGIN) {
        l_begins++;
        if (n != 8 || rd(m) != 0 || nl_rd32be(m + 4) != l_user) { *code = -601; return 1; }
        nl_wr32be(out, l_pseudo); memcpy(out + 4, l_seed, 4); *out_len = 8; return 1;
    }
    if (verb == PP_NDS_VERB_READ) {
        l_reads++;
        if (n != 56 || rd(m) != 1 || rd(m + 4) != 1 || rd(m + 8) != 0xffffffffu || rd(m + 16) != 1 || rd(m + 20) != 0 || rd(m + 24) != 1 || rd(m + 28) != 22) { *code = -306; return 1; }
        uint32_t id = nl_rd32be(m + 12); uint8_t name[24] = { 0 }; for (unsigned i = 0; i < 10; i++) name[2 * i] = (uint8_t)"Public Key"[i];
        if (memcmp(m + 32, name, 24)) { *code = -603; return 1; }
        const uint8_t *k; size_t kn;
        if (id == l_server) { k = l_wrong_server_key ? srv_pub : lsrv_pub; kn = l_wrong_server_key ? srv_pub_n : lsrv_pub_n; }
        else if (id == l_user) { k = usr_pub; kn = usr_pub_n; } else { *code = -601; return 1; }
        uint8_t value[PP_NDS_KEY_MAX_BYTES + 40]; size_t vn = public_key_value(k, kn, value);
        wr(out, 0xffffffffu); wr(out + 4, 1); wr(out + 8, 1); wr(out + 12, PP_NDS_SYNTAX_OCTET_STRING); wr(out + 16, 22); memset(out + 20, 0, 24); memcpy(out + 20, name, 22);
        wr(out + 44, 1); wr(out + 48, (uint32_t)vn); memcpy(out + 52, value, vn); memset(out + 52 + vn, 0, nl_round4(vn) - vn);
        *out_len = 52 + nl_round4(vn); return 1;
    }
    if (verb == PP_NDS_VERB_READ_ENTRY_INFO) {
        l_dn_reads++;
        if (n != 16 || rd(m) != 2 || rd(m + 4) != 0 || rd(m + 8) != PP_NDS_DSI_ENTRY_DN || nl_rd32be(m + 12) != l_user) { *code = -601; return 1; }
        static const char dn[] = "CN=ALICE.O=ACME"; size_t len = 2 * (sizeof(dn));
        wr(out, (uint32_t)len); for (size_t i = 0; i < sizeof(dn); i++) { out[4 + 2 * i] = (uint8_t)dn[i]; out[5 + 2 * i] = 0; }
        *out_len = 4 + len; return 1;
    }
    if (verb == PP_NDS_VERB_FINISH_LOGIN) {
        l_finishes++; *code = -669;
        if (n > sizeof(l_last_request)) return 1;
        memcpy(l_last_request, m, n); l_last_request_n = n;
        if (n < 16 || rd(m) != 2 || (rd(m + 4) != 0 && rd(m + 4) != 1) || nl_rd32be(m + 8) != l_user || rd(m + 12) != n - 16) return 1;
        uint8_t cbuf[1200]; size_t cn = 0;
        if (model_unwrap(m + 16, n - 16, cbuf, &cn) || cn < 8 + 1024 + 4 + 28 || rd(cbuf + 4) != 1024) return 1;      /* the proof was not wrapped for this server */
        memcpy(l_last_cbuf, cbuf, cn); l_last_cbuf_n = cn;
        uint32_t pl = rd(cbuf + 8 + 1024); uint8_t seed[4]; size_t sn = 0;
        if (pl != 28 || cn != 8 + 1024 + 4 + 28 || model_decrypt_sk(l_stored, 16, cbuf + 8 + 1024 + 4, 28, seed, &sn) || sn != 4 || memcmp(seed, l_seed, 4)) return 1;   /* wrong password */
        /* the answer: the user's private key sealed with the password hash, inside a 1024-byte masked block, sealed with the hash of the proof */
        struct pp_nds_key uk; assert(!pp_nds_key_parse(usr_priv, usr_priv_n, &uk));
        size_t klen = uk.len, inner_n = (8 + klen + 7) & ~(size_t)7;
        uint8_t inner[1024]; memset(inner, 0x33, sizeof(inner));
        wr(inner, 1); wr16(inner + 4, 2); wr16(inner + 6, (uint32_t)klen); memcpy(inner + 8, uk.chunks, klen);
        if (l_tamper == 2) inner[8 + 30] ^= 1;                                                                          /* a self-consistent reply carrying a damaged key: the key's own MA check catches it */
        uint8_t hs[8] = { 0 }; for (int i = 10; i; i--) pp_nds_hash1(hs, 8, l_stored, 16);
        pp_nds_encrypt_blocks(hs, inner, inner_n, inner);
        uint8_t mid[1024 + 16]; memset(mid, 0, sizeof(mid));
        wr(mid, 1); wr(mid + 4, 0x00060001u); wr16(mid + 8, (uint32_t)inner_n); wr16(mid + 10, 0); memcpy(mid + 12, inner, inner_n);
        for (size_t i = 0; i < 1024; i++) mid[i] ^= cbuf[8 + i];                                                      /* masked with the 1024 random bytes */
        uint8_t outer[1100]; memset(outer, 0, sizeof(outer));
        memcpy(outer, cbuf, 4); wr(outer + 4, 1024); memcpy(outer + 8, mid, 1024);
        size_t n3 = (8 + 1024 + 5 + 7) & ~(size_t)7;
        uint8_t h[5] = { 0 }; pp_nds_hash1(h, 5, outer, n3 - 5); memcpy(outer + n3 - 5, h, 5);
        uint8_t tk[8] = { 0 }; for (int i = 10; i; i--) pp_nds_hash1(tk, 8, cbuf + 8 + 1024 + 4, 28);
        pp_nds_encrypt_blocks(tk, outer, n3, outer);
        memcpy(out, l_logindata, 8); wr(out + 8, (uint32_t)(12 + n3));
        wr(out + 12, 1); wr(out + 16, 0x00060001u); wr16(out + 20, (uint32_t)n3); wr16(out + 22, 0); memcpy(out + 24, outer, n3);
        *out_len = 12 + 12 + n3;
        if (l_tamper == 1) out[24 + 40] ^= 1;                                                                           /* inside the outer layer: its hash catches it */
        *code = l_expired ? PP_NDS_ERR_PASSWORD_EXPIRED : 0;
        memcpy(l_last_reply, out, *out_len); l_last_reply_n = *out_len;
        return 1;
    }
    return 0;
}

#ifdef NDS_LOGIN_MAIN_NAME      /* c25: pointprint_nds_conn_test.c includes this file and brings its own main */
#define main NDS_LOGIN_MAIN_NAME
#endif
int main(int argc, char **argv)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    assert(argc >= 2); load_fixture(argv[1]); load_login_fixture(argv[1]);
    if (argc > 2 && !strcmp(argv[2], "vector")) {                                    /* values the script recomputes with its own port of the shuffle and the cipher */
        static const char *pw[] = { "", "a", "Secr3t!", "abcdefghijklmnopqrstuvwxyz012345", "abcdefghijklmnopqrstuvwxyz0123456", "0123456789012345678901234567890123456789012345678901234567890123456789" };
        for (unsigned i = 0; i < sizeof(pw) / sizeof(*pw); i++) for (unsigned up = 0; up < 2; up++) {
            uint8_t h[16]; assert(!pp_nds_password_hash(0x0200004fu + i, pw[i], (int)up, h)); printf("pwhash %u %u %s ", 0x0200004fu + i, up, *pw[i] ? pw[i] : "-"); for (unsigned k = 0; k < 16; k++) printf("%02x", h[k]); putchar('\n'); }
        uint8_t in[40], out[80], hs[16]; size_t olen;
        for (unsigned i = 0; i < sizeof(in); i++) in[i] = (uint8_t)(i * 11 + 5);
        for (unsigned i = 0; i < 16; i++) hs[i] = (uint8_t)(i * 17 + 1);
        for (unsigned n = 1; n <= 40; n += 3) { assert(!pp_nds_encrypt_sk(hs, 16, in, n, out, sizeof(out), &olen)); printf("sk %u %u ", n, 16); for (size_t k = 0; k < olen; k++) printf("%02x", out[k]); putchar('\n'); }
        return 0;
    }
    uint8_t ent[PP_NDS_LOGIN_ENTROPY]; for (unsigned i = 0; i < sizeof(ent); i++) ent[i] = (uint8_t)(i * 131 + 17);
    assert(!pp_nds_password_hash(l_pseudo, "SECR3T!", 0, l_stored));
    /* ---- primitives ---- */
    { uint8_t out[300], h1[16], h2[16]; size_t olen; uint8_t in[8] = { 1, 2, 3, 4, 5, 6, 7, 8 };
      assert(pp_nds_encrypt_sk(h1, 16, in, 0, out, sizeof(out), &olen) == -EINVAL && pp_nds_encrypt_sk(h1, 16, in, 8, out, 20, &olen) == -ENOSPC);
      memset(h1, 7, 16); assert(!pp_nds_encrypt_sk(h1, 16, in, 8, out, sizeof(out), &olen) && olen == 12 + 16 && rd(out) == 1 && rd16(out + 8) == 16 && rd16(out + 10) == 8);
      uint8_t plain[16]; size_t pn; assert(!model_decrypt_sk(h1, 16, out, olen, plain, &pn) && pn == 8 && !memcmp(plain, in, 8));
      out[20] ^= 1; assert(model_decrypt_sk(h1, 16, out, olen, plain, &pn));                                                   /* a changed byte */
      assert(!pp_nds_password_hash(5, "abc", 1, h1) && !pp_nds_password_hash(5, "ABC", 0, h2) && !memcmp(h1, h2, 16));          /* upper-casing is the login's rule */
      assert(!pp_nds_password_hash(5, "abc", 0, h2) && memcmp(h1, h2, 16));
      char longpw[200]; memset(longpw, 'x', 199); longpw[199] = 0;
      assert(pp_nds_password_hash(1, longpw, 1, h1) == -ENAMETOOLONG && pp_nds_password_hash(1, NULL, 1, h1) == -EINVAL); }
    puts("PASS NDS login primitives: block encryption with the password-derived key, the password hash (upper-case rule), refusals");
    /* ---- the wrapped proof ---- */
    { uint8_t in[100], w[400], plain[400]; size_t wl, pn; for (unsigned i = 0; i < sizeof(in); i++) in[i] = (uint8_t)(i * 3 + 1);
      assert(!pp_nds_wrap(lsrv_pub, lsrv_pub_n, in, sizeof(in), ent + PP_NDS_LOGIN_RANDOM, w, sizeof(w), &wl) && wl >= 8 + 4 + 16 + 56 + 4 + 100);
      assert(!memcmp(w, wrap_head1, 8) && !memcmp(w + 12, wrap_head2, 16) && rd(w + 8) == rd(w + 8 + 4 + 16 + 56) + 76);
      assert(!model_unwrap(w, wl, plain, &pn) && pn == sizeof(in) && !memcmp(plain, in, pn));                                   /* only the server's private key opens it */
      hexdump("wrap_in", in, sizeof(in)); hexdump("wrap_out", w, wl); hexdump("wrap_rnd", ent + PP_NDS_LOGIN_RANDOM, PP_NDS_WRAP_ENTROPY);
      for (size_t i = 0; i < wl; i++) { uint8_t t[400]; memcpy(t, w, wl); t[i] ^= 1; assert(model_unwrap(t, wl, plain, &pn) != 0); }               /* every changed byte is noticed */
      assert(pp_nds_wrap(lsrv_pub, lsrv_pub_n, in, sizeof(in), ent, w, 10, &wl) == -ENOSPC && pp_nds_wrap(usr_pub, usr_pub_n, in, sizeof(in), ent, w, sizeof(w), &wl) == -EPROTO);
      assert(pp_nds_wrap(lsrv_priv, lsrv_priv_n, in, sizeof(in), ent, w, sizeof(w), &wl) == -EPROTO && pp_nds_wrap(lsrv_pub, lsrv_pub_n, in, 0, ent, w, sizeof(w), &wl) == -EINVAL); }
    puts("PASS NDS wrap (rsa_crypt2): the head, the 56-byte RSA block and the encrypted data; only the private key opens it; a key too large for the block, a short output and an empty input are refused");
    /* ---- the attribute and the entry name on a connection ---- */
    struct pp_ncpc c; struct pp_ipx_addr addr; memset(&addr, 0, sizeof(addr)); memcpy(addr.network, servers[0].net, 4); memcpy(addr.node, servers[0].node, 6); addr.socket = 0x0451;
    world_reset(); nds_reset(); nds_extra_verb = login_verb;
    assert(!pp_ncpc_open(&c, &ops, &addr, 0, 0));
    uint8_t key[PP_NDS_KEY_MAX_BYTES]; size_t kn; int32_t code;
    assert(!pp_nds_read_public_key(&c, l_server, key, sizeof(key), &kn, &code) && kn == lsrv_pub_n && !memcmp(key, lsrv_pub, kn) && l_reads == 1);
    assert(!pp_nds_read_public_key(&c, l_user, key, sizeof(key), &kn, &code) && kn == usr_pub_n && !memcmp(key, usr_pub, kn));
    assert(pp_nds_read_public_key(&c, 0x01000099u, key, sizeof(key), &kn, &code) == -ENOENT && code == -601 && kn == 0);                 /* no such entry */
    assert(pp_nds_read_public_key(&c, l_server, key, 10, &kn, &code) == -ENOSPC);
    { uint8_t msg[160]; int n = pp_nds_read_attr_message(l_user, "Public Key", msg, sizeof(msg)); assert(n == 56 && rd(msg) == 1 && rd(msg + 28) == 22);
      assert(pp_nds_read_attr_message(l_user, "", msg, sizeof(msg)) == -EINVAL && pp_nds_read_attr_message(l_user, "Public Key", msg, 55) == -ENOSPC && pp_nds_read_attr_message(l_user, "A\tB", msg, sizeof(msg)) == -EINVAL); }
    /* the reply parser refuses every truncation and other shapes */
    { uint8_t reply[600]; size_t got; uint8_t msg[160]; int n = pp_nds_read_attr_message(l_server, "Public Key", msg, sizeof(msg));
      assert(!pp_nds_request(&c, PP_NDS_VERB_READ, msg, (size_t)n, reply, sizeof(reply), &got, &code)); const uint8_t *v; size_t vl;
      assert(!pp_nds_read_attr_parse_octets(reply, got, "Public Key", &v, &vl) && vl == 0x1a + 6 + lsrv_pub_n);
      for (size_t i = 0; i < got; i++) { const uint8_t *vv; size_t l2; int e = pp_nds_read_attr_parse_octets(reply, i, "Public Key", &vv, &l2); assert(i < 52 + vl ? e == -EPROTO : !e); }   /* every truncation short of the value */
      assert(pp_nds_read_attr_parse_octets(reply, got, "Other", &v, &vl) == -EPROTO);
      uint8_t t[600]; memcpy(t, reply, got); wr(t + 12, 3); assert(pp_nds_read_attr_parse_octets(t, got, "Public Key", &v, &vl) == -EPROTO);              /* not an octet string */
      memcpy(t, reply, got); wr(t + 8, 2); assert(pp_nds_read_attr_parse_octets(t, got, "Public Key", &v, &vl) == -EPROTO);                                /* two attributes */
      memcpy(t, reply, got); wr(t + 48, 0x7fffffff); assert(pp_nds_read_attr_parse_octets(t, got, "Public Key", &v, &vl) == -EPROTO);                    /* a length beyond the reply */
      assert(pp_nds_public_key_find(v, 3, &v, &vl) == -EPROTO); }
    { uint8_t value[PP_NDS_KEY_MAX_BYTES + 40]; size_t vn = public_key_value(usr_pub, usr_pub_n, value); const uint8_t *b; size_t bl;
      assert(!pp_nds_public_key_find(value, vn, &b, &bl) && bl == usr_pub_n && !memcmp(b, usr_pub, bl));
      value[0x1a + 6 + 20] ^= 1; assert(pp_nds_public_key_find(value, vn, &b, &bl) == -EPROTO && !b);                                                     /* the MA check */
      value[0x1a + 6 + 20] ^= 1; assert(pp_nds_public_key_find(value, vn - 1, &b, &bl) == -EPROTO); wr16(value + 10, 0xffff); assert(pp_nds_public_key_find(value, vn, &b, &bl) == -EPROTO); }
    { uint8_t name[PP_NDS_NAME_MAX * 2]; int n = pp_nds_entry_dn(&c, l_user, name, sizeof(name), &code);
      assert(n == 2 * 16 && name[0] == 'C' && name[2 * 14] == 'E' && !name[n - 1] && !name[n - 2] && l_dn_reads == 1);
      assert(pp_nds_entry_dn(&c, l_server, name, sizeof(name), &code) == -ENOENT && pp_nds_entry_dn(&c, l_user, name, 8, &code) == -ENOSPC);
      uint8_t bad[12] = { 8, 0, 0, 0, 'A', 0, 'B', 0, 'C', 0, 'D', 0 }; assert(pp_nds_entry_dn_parse(bad, sizeof(bad), name, sizeof(name)) == -EPROTO); }
    puts("PASS NDS attribute reads: the Public Key attribute (request bytes, reply shapes, key location and MA check) and the entry's distinguished name");
    /* ---- the login ---- */
    struct pp_nds_session s; static const char *password = "secr3t!";                          /* typed in lower case: the login upper-cases it */
    assert(!pp_nds_login(&c, l_user, l_server, password, ent, sizeof(ent), &s, &code) && !code && !s.grace && s.private_len == usr_priv_n && !memcmp(s.private_key, usr_priv, usr_priv_n));
    assert(!memcmp(s.logindata, l_logindata, 8) && s.user_entry == l_user && l_begins == 1 && l_finishes == 1);
    hexdump("login_request", l_last_request, l_last_request_n); hexdump("login_reply", l_last_reply, l_last_reply_n); hexdump("login_entropy", ent, sizeof(ent));
    hexdump("login_cbuf", l_last_cbuf, l_last_cbuf_n); hexdump("login_logindata", s.logindata, 8);
    assert(l_last_request_n > 1100 && l_last_request_n < PP_NDS_LOGIN_MESSAGE_MAX && rd(l_last_request) == 2 && rd(l_last_request + 4) == 0);
    /* the key the server sent is the user's: the authentication of c23 accepts it */
    assert(pp_nds_key_check(s.private_key, s.private_len));
    /* a wrong password is refused by the server, nothing of the key is returned and the session is wiped */
    { struct pp_nds_session w; assert(pp_nds_login(&c, l_user, l_server, "wrong", ent, sizeof(ent), &w, &code) == -EACCES && code == -669 && !w.private_len && !w.private_key[0] && !w.logindata[0]); }
    /* the same password after the failure; the entropy is unused twice only if the caller repeats it: another random block gives another request that works */
    { uint8_t ent2[PP_NDS_LOGIN_ENTROPY]; for (unsigned i = 0; i < sizeof(ent2); i++) ent2[i] = (uint8_t)(i * 29 + 3);
      struct pp_nds_session w; assert(!pp_nds_login(&c, l_user, l_server, "SECR3T!", ent2, sizeof(ent2), &w, &code) && !memcmp(w.private_key, usr_priv, usr_priv_n));
      assert(l_last_request_n > 1100); }
    /* an expired password with grace logins: the same key, flagged */
    l_expired = 1; { struct pp_nds_session w; assert(!pp_nds_login(&c, l_user, l_server, password, ent, sizeof(ent), &w, &code) && w.grace && code == PP_NDS_ERR_PASSWORD_EXPIRED && w.private_len == usr_priv_n); } l_expired = 0;
    /* a reply that does not verify is a protocol error, with no key kept */
    l_tamper = 2; { struct pp_nds_session w; assert(pp_nds_login(&c, l_user, l_server, password, ent, sizeof(ent), &w, &code) == -EPROTO && !w.private_len && !w.private_key[0]); } l_tamper = 0;
    l_tamper = 1; { struct pp_nds_session w; assert(pp_nds_login(&c, l_user, l_server, password, ent, sizeof(ent), &w, &code) == -EPROTO && !w.private_len && !w.private_key[0]); } l_tamper = 0;
    /* the server key of another server: the proof is wrapped for someone else, the server refuses */
    l_wrong_server_key = 1; { struct pp_nds_session w; int e = pp_nds_login(&c, l_user, l_server, password, ent, sizeof(ent), &w, &code); assert(e == -EPROTO || e == -EACCES); assert(!w.private_len); } l_wrong_server_key = 0;
    /* no such user */
    { struct pp_nds_session w; assert(pp_nds_login(&c, 0x01000099u, l_server, password, ent, sizeof(ent), &w, &code) == -ENOENT && code == -601); }
    /* entropy rules and refusals */
    { struct pp_nds_session w; assert(pp_nds_login(&c, l_user, l_server, password, ent, sizeof(ent) - 1, &w, &code) == -EINVAL && pp_nds_login(&c, l_user, l_server, NULL, ent, sizeof(ent), &w, &code) == -EINVAL); }
    /* the reply parser against every changed byte and every truncation of a genuine reply */
    {   struct pp_nds_login st; uint8_t seed[4] = { 0 }, hash[16], req[PP_NDS_LOGIN_MESSAGE_MAX], ld[8], k2[PP_NDS_KEY_MAX_BYTES]; size_t kl2;
        assert(!pp_nds_password_hash(l_pseudo, password, 1, hash)); memcpy(seed, l_seed, 4);
        int rl = pp_nds_finish_login_message(&st, lsrv_pub, lsrv_pub_n, l_user, hash, seed, 1, ent, sizeof(ent), req, sizeof(req)); assert(rl > 0);
        size_t got; int32_t cd; uint8_t reply[2048];
        assert(!pp_nds_request(&c, PP_NDS_VERB_FINISH_LOGIN, req, (size_t)rl, reply, sizeof(reply), &got, &cd) && !cd);
        assert(!pp_nds_finish_login_parse(&st, reply, got, ld, k2, sizeof(k2), &kl2) && kl2 == usr_priv_n && !memcmp(ld, l_logindata, 8));
        unsigned accepted = 0;
        for (size_t i = 0; i < got; i++) { uint8_t t[2048]; memcpy(t, reply, got); t[i] ^= 0x40;
            int e = pp_nds_finish_login_parse(&st, t, got, ld, k2, sizeof(k2), &kl2);
            if (!e) { accepted++; assert(i < 8 || (i >= 12 + 10 && i < 12 + 12)); }                                           /* the login data and the two bytes nothing reads */
            else { static const uint8_t zero8[8]; assert(e == -EPROTO && !kl2 && !memcmp(ld, zero8, 8)); } }
        assert(accepted == 8 + 2);
        for (size_t n = 0; n < got; n++) assert(pp_nds_finish_login_parse(&st, reply, n, ld, k2, sizeof(k2), &kl2) == -EPROTO);
        assert(pp_nds_finish_login_parse(&st, reply, got, ld, k2, 100, &kl2) == -ENOSPC);                                      /* a key buffer that is too small */
        struct pp_nds_login other = st; other.pwd[0] ^= 1; assert(pp_nds_finish_login_parse(&other, reply, got, ld, k2, sizeof(k2), &kl2) == -EPROTO);   /* another password's reply */
        other = st; other.random[0] ^= 1; assert(pp_nds_finish_login_parse(&other, reply, got, ld, k2, sizeof(k2), &kl2) == -EPROTO);                       /* another exchange's echo */
        other = st; other.proof[3] ^= 1; assert(pp_nds_finish_login_parse(&other, reply, got, ld, k2, sizeof(k2), &kl2) == -EPROTO);
        assert(pp_nds_finish_login_message(&st, lsrv_pub, lsrv_pub_n, l_user, hash, seed, 1, ent, sizeof(ent), req, 100) == -ENOSPC && !st.proof_len);
        assert(pp_nds_finish_login_message(&st, usr_pub, usr_pub_n, l_user, hash, seed, 1, ent, sizeof(ent), req, sizeof(req)) == -EPROTO);                 /* a 512-bit key cannot wrap the 56-byte block */
    }
    puts("PASS NDS login: BeginLogin, the server's key, the wrapped proof, the doubly sealed private key; wrong password, grace login, tampered reply, wrong server key, no user, every changed byte and truncation");
    pp_ncpc_close(&c);
    puts("PASS P3 NDS password login");
    return 0;
}
#ifdef NDS_LOGIN_MAIN_NAME
#undef main
#endif
