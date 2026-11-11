/* HTTP authentication beyond Basic for the native fetcher (fx-bc-nw5).
 * Basic (RFC 7617), Digest (RFC 7616 with RFC 2617/2069 compatibility) and
 * NTLM (MS-NLMP NTLMv2 messages carried as MS-NTHT "NTLM" HTTP tokens).
 * Pure functions: parsing, selection and credential computation. The
 * connection-oriented NTLM exchange and the retry live in net.c.
 * Sources and decisions: docs/validation/fx-bc-nw5.md.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_HTTPAUTH_H
#define CIUKI_HTTPAUTH_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
/* Preference when a response offers several schemes, the order of curl's
 * pickoneauth() for CURLAUTH_ANY: Digest, then NTLM, then Basic. */
enum ciuki_auth_scheme { CIUKI_AUTH_NONE=0, CIUKI_AUTH_BASIC=1, CIUKI_AUTH_NTLM=2, CIUKI_AUTH_DIGEST=3 };
#define CIUKI_AUTH_FIELD 256u      /* realm, nonce, opaque */
#define CIUKI_AUTH_TOKEN 1024u     /* decoded NTLM CHALLENGE_MESSAGE */
#define CIUKI_AUTH_HEADER 2048u    /* one Authorization field value */
struct ciuki_auth_challenge {
    enum ciuki_auth_scheme scheme;
    char realm[CIUKI_AUTH_FIELD],nonce[CIUKI_AUTH_FIELD],opaque[CIUKI_AUTH_FIELD];
    bool qop_auth,stale,userhash,sess,sha256,has_opaque,has_realm;
    unsigned char token[CIUKI_AUTH_TOKEN];size_t token_bytes; /* NTLM type 2, 0 when bare */
};
/* One WWW-Authenticate (or Proxy-Authenticate) field value; it may carry
 * several comma-separated challenges. *best keeps the most preferred
 * supported challenge seen so far (start it zeroed). Returns the number of
 * supported challenges in this value; unsupported ones (Negotiate, Bearer,
 * Digest with an unknown algorithm or without qop=auth when qop is present)
 * are skipped, malformed values return -1 and leave *best unchanged. */
int ciuki_auth_parse(const char *value,size_t bytes,struct ciuki_auth_challenge *best);
/* Credentials as NetSurf's urldb stores them, "user:password". NTLM users may
 * be "DOMAIN\user" (IE 5's logon form). Returns 0 or -1. */
int ciuki_auth_split(const char *userpass,char *user,size_t user_cap,char *password,size_t password_cap);
int ciuki_auth_basic(char *out,size_t cap,const char *user,const char *password);
/* RFC 7616 section 3.4 response; cnonce is printable without quotes, nc
 * starts at 1. method/uri are the request line's. */
int ciuki_auth_digest(char *out,size_t cap,const struct ciuki_auth_challenge *c,const char *user,
                      const char *password,const char *method,const char *uri,const char *cnonce,unsigned nc);
/* "NTLM <base64 NEGOTIATE_MESSAGE>" (MS-NLMP 2.2.1.1). */
int ciuki_auth_ntlm_negotiate(char *out,size_t cap);
/* "NTLM <base64 AUTHENTICATE_MESSAGE>" (MS-NLMP 2.2.1.3) answering the
 * challenge's CHALLENGE_MESSAGE with an NTLMv2 response (3.3.2). The
 * timestamp is the server's MsvAvTimestamp when present, else the given
 * FILETIME; LmChallengeResponse is then Z(24) (3.1.5.1.2), else LMv2. */
int ciuki_auth_ntlm_authenticate(char *out,size_t cap,const struct ciuki_auth_challenge *c,const char *user,
                                 const char *domain,const char *password,const char *workstation,
                                 const unsigned char client_challenge[8],uint64_t filetime);
/* Building blocks, exported for the MS-NLMP 4.2.4 and RFC 1320 vectors. */
void ciuki_auth_md4(const void *data,size_t bytes,unsigned char out[16]);
int ciuki_auth_ntowfv2(const char *user,const char *domain,const char *password,unsigned char out[16]);
/* NtChallengeResponse (NTProofStr || temp) into out, returns its length or -1;
 * lm receives the 24-byte LmChallengeResponse. */
int ciuki_auth_ntlmv2_response(const unsigned char key[16],const unsigned char server[8],const unsigned char client[8],
                               uint64_t filetime,const unsigned char *target_info,size_t target_bytes,
                               unsigned char *out,size_t cap,unsigned char lm[24]);
size_t ciuki_auth_base64(const unsigned char *in,size_t bytes,char *out,size_t cap);
/* Unix time (seconds) to Windows FILETIME (100 ns units since 1601). */
static inline uint64_t ciuki_auth_filetime(uint64_t unix_seconds)
{ return (unix_seconds+11644473600ull)*10000000ull; }
#endif
