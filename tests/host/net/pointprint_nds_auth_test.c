/* SPDX-License-Identifier: MIT
 * fx-pointprint continuation 23: NDS authentication (apps/libprint/pointprint_nds_auth.c) against an authored directory-server model on the NetWare transport model. The test includes
 * the module so that the model can use its arithmetic (white box); the model is written from the ncpfs 2.2.6 layouts: it signs the BeginAuthentication structure with the server's
 * private key and verifies the Guillou-Quisquater style proof of FinishAuthentication with the user's public key. The key fixtures and independent checks (Python big integers, an
 * independent port of the hashes and the cipher) are in test_pointprint_nds_auth.py, which runs this program with a fixture file and, in "vector" mode, prints values the script
 * recomputes. Output is a few lines. */
#define NCPIPX_NO_MAIN
#define main nds_prior_main
#include "pointprint_nds_test.c"
#undef main
#include "../../../apps/libprint/pointprint_nds_auth.c"
#include <stdio.h>

static uint8_t srv_pub[PP_NDS_KEY_MAX_BYTES], srv_priv[PP_NDS_KEY_MAX_BYTES], usr_pub[PP_NDS_KEY_MAX_BYTES], usr_priv[PP_NDS_KEY_MAX_BYTES];
static size_t srv_pub_n, srv_priv_n, usr_pub_n, usr_priv_n;
static size_t unhex(const char *h, uint8_t *out, size_t cap)
{
    size_t n = strlen(h) / 2; assert(n <= cap);
    for (size_t i = 0; i < n; i++) { unsigned v; assert(sscanf(h + 2 * i, "%2x", &v) == 1); out[i] = (uint8_t)v; }
    return n;
}
static void load_fixture(const char *path)
{
    FILE *f = fopen(path, "r"); assert(f);
    static char line[4096]; char name[32];
    while (fgets(line, sizeof(line), f)) {
        char *sp = strchr(line, ' '); if (!sp) continue; *sp = 0; strcpy(name, line); char *hex = sp + 1; hex[strcspn(hex, "\r\n")] = 0;
        if (!strcmp(name, "srv_pub")) srv_pub_n = unhex(hex, srv_pub, sizeof(srv_pub));
        else if (!strcmp(name, "srv_priv")) srv_priv_n = unhex(hex, srv_priv, sizeof(srv_priv));
        else if (!strcmp(name, "usr_pub")) usr_pub_n = unhex(hex, usr_pub, sizeof(usr_pub));
        else if (!strcmp(name, "usr_priv")) usr_priv_n = unhex(hex, usr_priv, sizeof(usr_priv));
    }
    fclose(f); assert(srv_pub_n && srv_priv_n && usr_pub_n && usr_priv_n);
}
static void hexdump(const char *name, const uint8_t *p, size_t n) { printf("%s ", name); for (size_t i = 0; i < n; i++) printf("%02x", p[i]); putchar('\n'); }

/* ---- the model ---- */
static uint8_t m_authid[4] = { 0xa1, 0xb2, 0xc3, 0xd4 }, m_logindata[8] = { 1, 2, 3, 4, 5, 6, 7, 8 };
static uint32_t m_entry = 0x0100000au; static uint8_t m_seed[4]; static unsigned m_begins, m_finishes, m_tamper_begin, m_wrong_user_key; static int32_t m_finish_result; 
static uint8_t m_login_name[64]; static size_t m_login_name_n;
static uint8_t m_signbuf[1024]; static size_t m_signbuf_n;
static size_t m_sig_bytes = 64;                       /* c25: the size of the server key the signed block is made for (56 with the 448-bit key of the login tests) */
static int model_begin(const uint8_t *m, size_t n, uint8_t *out, size_t *out_len, int32_t *code)
{
    assert(n == 12 && rd(m) == 0);                                                                       /* version 0 */
    /* the id is big endian on the wire */
    assert(m[4] == (m_entry >> 24) && m[7] == (m_entry & 255));
    memcpy(m_seed, m + 8, 4); m_begins++;
    const size_t n1 = m_sig_bytes;
    uint8_t plain[64], sig[64], temp[8] = {0}, blk[16], h5[5] = {0};
    memset(plain, 0, sizeof(plain));
    for (unsigned i = 1; i < 40; i++) plain[i] = (uint8_t)(i * 37 + 11);                                  /* data and the session key material */
    plain[0] = 0x0b;
    uint8_t h[8] = {0}; pp_nds_hash1(h, 5, plain + 1, 39); memcpy(plain + 40, h, 5);                       /* the hashes of the structure */
    uint8_t h2[2] = {0}; pp_nds_hash1(h2, 2, plain, 45); memcpy(plain + 45, h2, 2);
    for (unsigned i = 47; i < 56; i++) plain[i] = (uint8_t)(i * 5);
    if (n1 < 64) plain[n1 - 1] = 0;                                                                         /* below the (smaller) modulus */
    struct pp_nds_key sk; assert(!pp_nds_key_parse(srv_priv, srv_priv_n, &sk));
    assert(!rsa_private_crt(plain, n1, &sk, sig, n1));
    if (m_tamper_begin == 1) sig[10] ^= 1;                                                                 /* a server that does not hold the private key */
    for (int i = 10; i; i--) pp_nds_hash1(temp, 8, plain + 1, 28);
    memset(blk, 0x5a, sizeof(blk)); memcpy(blk, m_seed, 4); if (m_tamper_begin == 2) blk[0] ^= 1;
    pp_nds_hash1(h5, 5, blk, 11); memcpy(blk + 11, h5, 5); if (m_tamper_begin == 3 || m_tamper_begin == 4) blk[12] ^= 1; if (m_tamper_begin == 4) blk[0] ^= 1;
    pp_nds_encrypt_blocks(temp, blk, 16, blk);
    uint8_t *o = out; memcpy(o, m_authid, 4);
    size_t k1tl = 12 + n1, at = 8 + 12 + 4 + k1tl, padded = (at + 3) & ~3u, n3 = 4 + k1tl + (padded - at) + 32;
    wr(o + 4, (uint32_t)(12 + n3));
    wr(o + 8, 1); wr(o + 12, 0x00020009u); wr(o + 16, (uint32_t)n3);
    wr(o + 20, (uint32_t)k1tl); wr(o + 24, 1); wr(o + 28, 0x000A0001u); wr16(o + 32, (uint32_t)n1); wr16(o + 34, 0); memcpy(o + 36, sig, n1);
    memset(o + at, 0, padded - at);
    wr(o + padded, 28); wr(o + padded + 4, 1); wr(o + padded + 8, 0x00060001u); wr(o + padded + 12, 0x00040010u); memcpy(o + padded + 16, blk, 16);
    *out_len = padded + 32; *code = 0; return 1;
}
static int model_finish(const uint8_t *m, size_t n, int32_t *code)
{
    m_finishes++;
    *code = -669;
    const uint8_t *p = m; size_t left = n;
    if (left < 12 || rd(p) != 0) return 1;                                                                /* version 0 */
    uint32_t sl = rd(p + 4);                                                                              /* c25: the signature key (rsa_crypt of the signing root), empty when the connection does not sign */
    if (sl > sizeof(m_signbuf) || sl > left - 12) return 1;
    m_signbuf_n = sl; memcpy(m_signbuf, p + 8, sl);
    p += 8 + sl; left -= 8 + sl;
    if (left < 4) return 1;
    uint32_t ll = rd(p); p += 4; left -= 4;
    if (ll > left || ll < 22) return 1;
    const uint8_t *login = p;
    if (rd(login) != 1 || rd16(login + 4) != 6 || memcmp(login + 6, m_logindata, 8) || rd16(login + 18) != 0 || rd16(login + 20) != ll - 22) return 1;
    m_login_name_n = ll - 22; memcpy(m_login_name, login + 22, m_login_name_n < sizeof(m_login_name) ? m_login_name_n : sizeof(m_login_name));
    p += ll; left -= ll;
    if (left < 4) return 1;
    uint32_t al = rd(p); p += 4; left -= 4;
    if (al != left || al < 12 || rd(p) != 1 || rd(p + 4) != 0x00100008u || rd16(p + 8) != 3) return 1;
    uint32_t nbn = rd16(p + 10) / 3; if (rd16(p + 10) % 3 || al != 12 + 6 * nbn) return 1;
    struct pp_nds_key pub; const uint8_t *nn, *en; size_t nl, el;
    assert(!pp_nds_key_parse(m_wrong_user_key ? srv_pub : usr_pub, m_wrong_user_key ? srv_pub_n : usr_pub_n, &pub) && !pp_nds_key_chunk(&pub, "NN", &nn, &nl) && !pp_nds_key_chunk(&pub, "EN", &en, &el));
    struct bn_mod *mod = malloc(sizeof(*mod)); assert(mod && !mod_load(mod, nn, nl));
    const uint8_t *commit = p + 12, *resp = p + 12 + 3 * nbn;
    uint8_t st[PP_NDS_HASH2_STATE], digest[16], head[16];
    pp_nds_hash2_init(st); pp_nds_hash2_block(st, login, ll); pp_nds_hash2_end(st); memcpy(digest, st, 16);
    wr(head, 0); wr(head + 4, 0x3c); memcpy(head + 8, m_authid, 4); wr(head + 12, ll);
    pp_nds_hash2_init(st); pp_nds_hash2_block(st, head, 16); pp_nds_hash2_block(st, login, ll); pp_nds_hash2_block(st, commit, 3 * nbn); pp_nds_hash2_end(st);
    int ok = 1;
    for (unsigned i = 0; i < 3 && ok; i++) {
        uint8_t lhs[BN_MAX_BYTES], hp[BN_MAX_BYTES], rhs[BN_MAX_BYTES], hexp[2];
        wr16(hexp, rd16(st + 2 * i));
        assert(!mod_pow(mod, resp + i * nbn, nbn, en, el, lhs, nbn));                                      /* y^e */
        assert(!mod_pow(mod, digest, 16, hexp, 2, hp, nbn));                                               /* H^h */
        mod_mul(mod, hp, nbn, commit + i * nbn, nbn, rhs, nbn);                                            /* H^h * c */
        if (memcmp(lhs, rhs, nbn)) ok = 0;
    }
    free(mod);
    if (ok) *code = 0;
    m_finish_result = *code; return 1;
}
static int auth_verb(uint32_t verb, const uint8_t *m, size_t n, uint8_t *out, size_t *out_len, int32_t *code)
{
    if (verb == PP_NDS_VERB_BEGIN_AUTH) return model_begin(m, n, out, out_len, code);
    if (verb == PP_NDS_VERB_FINISH_AUTH) { *out_len = 0; return model_finish(m, n, code); }
    return 0;
}

#ifdef NDS_AUTH_MAIN_NAME      /* c24: pointprint_nds_login_test.c includes this file and brings its own main */
#define main NDS_AUTH_MAIN_NAME
#endif
int main(int argc, char **argv)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    assert(argc >= 2); load_fixture(argv[1]);
    if (argc > 2 && !strcmp(argv[2], "vector")) {                                                          /* values the script recomputes with an independent port */
        uint8_t data[300], h[8], st[PP_NDS_HASH2_STATE], key[8] = { 1, 2, 3, 4, 5, 6, 7, 8 }, buf[64];
        for (unsigned i = 0; i < sizeof(data); i++) data[i] = (uint8_t)(i * 7 + 3);
        for (unsigned len = 0; len < 120; len += 7) {
            for (unsigned hl = 2; hl <= 8; hl++) { if (hl == 6) continue; memset(h, 0, 8); pp_nds_hash1(h, hl, data, len); printf("hash1 %u %u ", hl, len); for (unsigned i = 0; i < hl; i++) printf("%02x", h[i]); putchar('\n'); }
            pp_nds_hash2_init(st); pp_nds_hash2_block(st, data, len); pp_nds_hash2_end(st); printf("hash2 %u ", len); for (unsigned i = 0; i < 16; i++) printf("%02x", st[i]); putchar('\n');
        }
        pp_nds_encrypt_blocks(key, data, 64, buf); hexdump("enc", buf, 64);
        pp_nds_decrypt_blocks(key, buf, 64, buf); assert(!memcmp(buf, data, 64)); hexdump("dec", buf, 64);
        pp_nds_encrypt_blocks(key, data, 21, buf); hexdump("enc21", buf, 16);                                 /* only whole blocks */
        return 0;
    }
    /* ---- keys ---- */
    struct pp_nds_key k; const uint8_t *d; size_t dl;
    assert(!pp_nds_key_parse(srv_pub, srv_pub_n, &k) && !pp_nds_key_chunk(&k, "NN", &d, &dl) && dl == 64 && !pp_nds_key_chunk(&k, "EN", &d, &dl) && dl == 3 && pp_nds_key_chunk(&k, "ZQ", &d, &dl) == -ENOENT && !d);
    assert(pp_nds_key_check(srv_pub, srv_pub_n) && pp_nds_key_check(usr_pub, usr_pub_n) && pp_nds_key_check(srv_priv, srv_priv_n) && pp_nds_key_check(usr_priv, usr_priv_n));
    { uint8_t bad[PP_NDS_KEY_MAX_BYTES]; memcpy(bad, srv_pub, srv_pub_n); bad[20] ^= 1; assert(!pp_nds_key_check(bad, srv_pub_n));                       /* a changed byte */
      memcpy(bad, srv_pub, srv_pub_n); bad[0] = 2; assert(pp_nds_key_parse(bad, srv_pub_n, &k) == -EPROTO);                                              /* wrong header */
      memcpy(bad, srv_pub, srv_pub_n); assert(pp_nds_key_parse(bad, srv_pub_n - 1, &k) == -EPROTO && pp_nds_key_parse(bad, 9, &k) == -EPROTO && pp_nds_key_parse(NULL, 20, &k) == -EPROTO); }
    assert(pp_nds_countbits((const uint8_t[]){ 0xff, 0x00 }, 2) == 4 && pp_nds_countbits((const uint8_t[]){ 0x01 }, 1) == 1 && pp_nds_countbits((const uint8_t[]){ 0, 0, 0x80 }, 3) == 20);   /* ncpfs' base-4 digit count */
    puts("PASS NDS keys: blob header and chunks, the MA check (a changed byte, a wrong header, truncation), ncpfs' bit count");
    /* ---- RSA: public and private against each other (Python recomputes with big integers in the script) ---- */
    { uint8_t x[64], y[64], z[64]; struct pp_nds_key sk;
      for (unsigned i = 0; i < 63; i++) x[i] = (uint8_t)(i * 29 + 7); x[63] = 0;
      assert(!pp_nds_key_parse(srv_priv, srv_priv_n, &sk) && !rsa_private_crt(x, 64, &sk, y, 64) && !pp_nds_rsa_public(srv_pub, srv_pub_n, y, z, 64) && !memcmp(x, z, 64));   /* (x^d)^e = x */
      assert(pp_nds_rsa_public(srv_priv, srv_priv_n, y, z, 64) == -EPROTO && pp_nds_rsa_public(srv_pub, srv_pub_n, y, z, 0) == -EINVAL);
      hexdump("rsa_in", x, 64); hexdump("rsa_sig", y, 64); }
    puts("PASS NDS RSA: the CRT private operation and the public operation undo each other on the key fixtures");
    /* ---- the exchange on a connection ---- */
    struct pp_ncpc c; struct pp_ipx_addr addr; memset(&addr, 0, sizeof(addr)); memcpy(addr.network, servers[0].net, 4); memcpy(addr.node, servers[0].node, 6); addr.socket = 0x0451;
    world_reset(); nds_reset(); nds_extra_verb = auth_verb;
    assert(!pp_ncpc_open(&c, &ops, &addr, 0, 0));
    uint8_t seed[4] = { 9, 8, 7, 6 }, body[12], reply[1024], authid[4]; size_t got; int32_t code;
    assert(pp_nds_begin_auth_message(m_entry, seed, body) == 12 && !memcmp(body, "\0\0\0\0\x01\x00\x00\x0a\x09\x08\x07\x06", 12));
    assert(!pp_nds_request(&c, PP_NDS_VERB_BEGIN_AUTH, body, 12, reply, sizeof(reply), &got, &code) && !code && got > 100);
    assert(!pp_nds_begin_auth_parse(reply, got, srv_pub, srv_pub_n, seed, authid) && !memcmp(authid, m_authid, 4) && m_begins == 1 && !memcmp(m_seed, seed, 4));
    hexdump("begin_reply", reply, got);
    /* the server's proof is checked: a signature that is not the server's, a changed seed echo, a changed hash, every truncation, the wrong key */
    { uint8_t t[1024]; memcpy(t, reply, got);
      for (size_t i = 0; i < got; i++) { t[i] ^= 0x40; int e = pp_nds_begin_auth_parse(t, got, srv_pub, srv_pub_n, seed, authid); t[i] = reply[i];
          /* only bytes nothing depends on may change the verdict: the authentication id (carried, not checked), the two skipped header bytes, and the second block of the
           * final pair (ncpfs accepts the hash OR the seed echo, and the seed is in the first block) */
          if (!e) assert(i < 4 || i == 34 || i == 35 || i >= got - 8); }
      for (size_t n = 0; n < got; n++) assert(pp_nds_begin_auth_parse(reply, n, srv_pub, srv_pub_n, seed, authid) == -EPROTO && !authid[0] && !authid[1]);
      assert(pp_nds_begin_auth_parse(reply, got, usr_pub, usr_pub_n, seed, authid) == -EPROTO); }
    assert(!pp_nds_begin_auth_parse(reply, got, srv_pub, srv_pub_n, seed, authid) && !memcmp(authid, m_authid, 4));        /* the genuine reply again: the tampering above refused and zeroed the id */
    puts("PASS NDS BeginAuthentication: the request bytes, the server's signed structure verified with its public key, the session key and the seed echo; tampering, truncation and the wrong key refused");
    /* the login identity of the user, then FinishAuthentication */
    static const uint8_t name[] = { 'C',0,'N',0,'=',0,'A',0,'L',0,'I',0,'C',0,'E',0,'.',0,'O',0,'=',0,'A',0,'C',0,'M',0,'E',0,0,0 };
    uint8_t rnd[512]; for (unsigned i = 0; i < sizeof(rnd); i++) rnd[i] = (uint8_t)(i * 131 + 17);
    uint8_t finish[1100]; size_t need = pp_nds_finish_auth_entropy(usr_pub, usr_pub_n); assert(need == 4 + 3 * 64);
    int fl = pp_nds_finish_auth_message(usr_pub, usr_pub_n, usr_priv, usr_priv_n, authid, m_logindata, name, sizeof(name), rnd, need, finish, sizeof(finish));
    assert(fl > 0);
    hexdump("finish_request", finish, (size_t)fl); hexdump("finish_rnd", rnd, need); hexdump("finish_authid", authid, 4);
    { int fe = pp_nds_request(&c, PP_NDS_VERB_FINISH_AUTH, finish, (size_t)fl, reply, sizeof(reply), &got, &code);
      assert(!fe && !code && !got && m_finishes == 1 && m_finish_result == 0); }
    assert(m_login_name_n == sizeof(name) && !memcmp(m_login_name, name, sizeof(m_login_name) < m_login_name_n ? sizeof(m_login_name) : m_login_name_n));
    assert(m_signbuf_n == 0);                                                                         /* c25: without signing the key field is empty */
    /* c25: the signature key of a signing connection travels in front of the identity, any bytes up to 1024; the same request otherwise */
    { uint8_t sk[40], sf[1300]; for (unsigned i = 0; i < sizeof(sk); i++) sk[i] = (uint8_t)(i * 7 + 1);
      int l3 = pp_nds_finish_auth_message_sk(usr_pub, usr_pub_n, usr_priv, usr_priv_n, authid, m_logindata, name, sizeof(name), rnd, need, sk, sizeof(sk), sf, sizeof(sf));
      assert(l3 == fl + (int)sizeof(sk) && !memcmp(sf, finish, 4) && rd(sf + 4) == sizeof(sk) && !memcmp(sf + 8, sk, sizeof(sk)) && !memcmp(sf + 8 + sizeof(sk), finish + 8, (size_t)fl - 8));
      assert(!pp_nds_request(&c, PP_NDS_VERB_FINISH_AUTH, sf, (size_t)l3, reply, sizeof(reply), &got, &code) && !code && m_signbuf_n == sizeof(sk) && !memcmp(m_signbuf, sk, sizeof(sk)));
      assert(pp_nds_finish_auth_message_sk(usr_pub, usr_pub_n, usr_priv, usr_priv_n, authid, m_logindata, name, sizeof(name), rnd, need, NULL, 4, sf, sizeof(sf)) == -EINVAL);
      assert(pp_nds_finish_auth_message_sk(usr_pub, usr_pub_n, usr_priv, usr_priv_n, authid, m_logindata, name, sizeof(name), rnd, need, sk, 1025, sf, sizeof(sf)) == -EINVAL);
      assert(pp_nds_finish_auth_message_sk(usr_pub, usr_pub_n, usr_priv, usr_priv_n, authid, m_logindata, name, sizeof(name), rnd, need, sk, sizeof(sk), sf, (size_t)l3 - 1) == -ENOSPC);
      m_signbuf_n = 0; m_finishes--; }
    /* the proof is the user's: a changed byte anywhere in the identity or the proof, the wrong authentication id, other login data, another user's key: the directory says failed authentication */
    for (size_t i = 12; i < (size_t)fl; i++) { uint8_t t[1100]; memcpy(t, finish, (size_t)fl); t[i] ^= 1; int fe = pp_nds_request(&c, PP_NDS_VERB_FINISH_AUTH, t, (size_t)fl, reply, sizeof(reply), &got, &code); assert(fe == -EACCES && code == -669); }
    { uint8_t other[4] = { 0, 0, 0, 0 }; int l2 = pp_nds_finish_auth_message(usr_pub, usr_pub_n, usr_priv, usr_priv_n, other, m_logindata, name, sizeof(name), rnd, need, finish, sizeof(finish));
      assert(l2 == fl && pp_nds_request(&c, PP_NDS_VERB_FINISH_AUTH, finish, (size_t)l2, reply, sizeof(reply), &got, &code) == -EACCES);                     /* the id of another authentication */
      uint8_t ld[8] = { 9 }; l2 = pp_nds_finish_auth_message(usr_pub, usr_pub_n, usr_priv, usr_priv_n, authid, ld, name, sizeof(name), rnd, need, finish, sizeof(finish));
      assert(pp_nds_request(&c, PP_NDS_VERB_FINISH_AUTH, finish, (size_t)l2, reply, sizeof(reply), &got, &code) == -EACCES);                                 /* other login data */
      l2 = pp_nds_finish_auth_message(usr_pub, usr_pub_n, srv_priv, srv_priv_n, authid, m_logindata, name, sizeof(name), rnd, need, finish, sizeof(finish));
      assert(l2 > 0 && pp_nds_request(&c, PP_NDS_VERB_FINISH_AUTH, finish, (size_t)l2, reply, sizeof(reply), &got, &code) == -EACCES); }                        /* a private key that is not the user's */
    m_wrong_user_key = 1; fl = pp_nds_finish_auth_message(usr_pub, usr_pub_n, usr_priv, usr_priv_n, authid, m_logindata, name, sizeof(name), rnd, need, finish, sizeof(finish));
    assert(pp_nds_request(&c, PP_NDS_VERB_FINISH_AUTH, finish, (size_t)fl, reply, sizeof(reply), &got, &code) == -EACCES); m_wrong_user_key = 0;                    /* the server holds another public key for this user */
    /* fresh randomness gives a different proof that verifies as well */
    for (unsigned i = 0; i < sizeof(rnd); i++) rnd[i] = (uint8_t)(i * 97 + 3);
    { uint8_t second[1100]; int l2 = pp_nds_finish_auth_message(usr_pub, usr_pub_n, usr_priv, usr_priv_n, authid, m_logindata, name, sizeof(name), rnd, need, second, sizeof(second));
      assert(l2 == fl && memcmp(second, finish, (size_t)fl) && !pp_nds_request(&c, PP_NDS_VERB_FINISH_AUTH, second, (size_t)l2, reply, sizeof(reply), &got, &code)); }
    /* argument and entropy rules: too little entropy, a zero random number, a short output, a missing key */
    { uint8_t out[1100]; assert(pp_nds_finish_auth_message(usr_pub, usr_pub_n, usr_priv, usr_priv_n, authid, m_logindata, name, sizeof(name), rnd, need - 1, out, sizeof(out)) == -EINVAL);
      uint8_t zero[512] = {0}; assert(pp_nds_finish_auth_message(usr_pub, usr_pub_n, usr_priv, usr_priv_n, authid, m_logindata, name, sizeof(name), zero, need, out, sizeof(out)) == -EAGAIN);
      assert(pp_nds_finish_auth_message(usr_pub, usr_pub_n, usr_priv, usr_priv_n, authid, m_logindata, name, sizeof(name), rnd, need, out, (size_t)fl - 1) == -ENOSPC);
      assert(pp_nds_finish_auth_message(usr_priv, usr_priv_n, usr_priv, usr_priv_n, authid, m_logindata, name, sizeof(name), rnd, need, out, sizeof(out)) == -EPROTO);   /* no NN in a private key */
      assert(pp_nds_finish_auth_message(usr_pub, usr_pub_n, usr_pub, usr_pub_n, authid, m_logindata, name, sizeof(name), rnd, need, out, sizeof(out)) == -EPROTO);       /* no CRT chunks in a public key */
      assert(pp_nds_finish_auth_message(NULL, 0, usr_priv, usr_priv_n, authid, m_logindata, name, sizeof(name), rnd, need, out, sizeof(out)) == -EINVAL && pp_nds_finish_auth_entropy(usr_priv, usr_priv_n) == 0); }
    puts("PASS NDS FinishAuthentication: the identity and the proof of the user's private key verified by the model with the user's public key; every changed byte, another authentication id, other login data and keys that are not the user's refused; randomness rules");
    /* the model's other answers to BeginAuthentication: a server that cannot sign (1); a wrong seed echo with a good hash (2) and a wrong hash with a good echo (3) are accepted, as ncpfs
     * accepts either; neither (4) is refused */
    for (unsigned t = 1; t <= 4; t++) {
        m_tamper_begin = t;
        assert(!pp_nds_request(&c, PP_NDS_VERB_BEGIN_AUTH, body, 12, reply, sizeof(reply), &got, &code));
        int e = pp_nds_begin_auth_parse(reply, got, srv_pub, srv_pub_n, seed, authid);
        assert((t == 2 || t == 3) ? e == 0 : e == -EPROTO);
    }
    m_tamper_begin = 0;
    pp_ncpc_close(&c);
    puts("PASS P3 NDS authentication");
    return 0;
}
#ifdef NDS_AUTH_MAIN_NAME
#undef main
#endif
