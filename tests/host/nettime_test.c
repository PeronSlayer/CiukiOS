/* SPDX-License-Identifier: MIT
 * fx-bc-acc1 TM-3: the SMB negotiate exchange behind NET TIME (apps/terminal/nettime.c): the request is a valid
 * direct-TCP SMB_COM_NEGOTIATE offering NT LM 0.12, and a server's response yields its UTC clock ([MS-CIFS]
 * 2.2.4.52.2 SystemTime/ServerTimeZone); refusals and other dialects are errors. */
#include "../../apps/terminal/nettime.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static size_t response(uint8_t *out, uint64_t filetime, int zone, uint8_t words, uint32_t status)
{
    size_t body = 32 + 1 + words * 2 + 2 + 8;
    memset(out, 0, body + 4);
    out[2] = (uint8_t)(body >> 8); out[3] = (uint8_t)body;
    uint8_t *h = out + 4;
    h[0] = 0xff; h[1] = 'S'; h[2] = 'M'; h[3] = 'B'; h[4] = 0x72; h[9] = 0x98;
    for (int i = 0; i < 4; i++) h[5 + i] = (uint8_t)(status >> (8 * i));
    h[32] = words;
    uint8_t *w = h + 33;
    w[2] = 3;                                                      /* SecurityMode: user, encrypted */
    for (int i = 0; i < 8; i++) w[23 + i] = (uint8_t)(filetime >> (8 * i));
    w[31] = (uint8_t)zone; w[32] = (uint8_t)((unsigned)zone >> 8);
    w[33] = 8;                                                     /* ChallengeLength */
    return body + 4;
}
int main(void)
{
    uint8_t q[128];
    size_t n = nettime_request(q, sizeof(q));
    assert(n == 4 + 32 + 3 + 12 && nettime_frame_length(q, n) == n);
    assert(q[0] == 0 && !memcmp(q + 4, "\xffSMB\x72", 5) && q[4 + 32] == 0 && q[4 + 33] == 12 && !memcmp(q + 4 + 35, "\2NT LM 0.12", 12));
    assert(!nettime_request(q, 40));
    /* 2026-11-11 17:30:15.250 UTC; a server one hour east of UTC reports ServerTimeZone -60 */
    const int64_t when = 1794418215;
    uint64_t filetime = (uint64_t)(when + 11644473600ll) * 10000000ull + 2500000ull;
    uint8_t r[256]; struct nettime t;
    n = response(r, filetime, -60, 17, 0);
    assert(nettime_frame_length(r, 3) == 0 && nettime_frame_length(r, n) == n);
    assert(!nettime_parse(r, n, &t) && t.utc_seconds == when && t.milliseconds == 250 && t.zone_minutes == -60);
    assert(nettime_parse(r, n - 1, &t) == -1);                                     /* truncated */
    n = response(r, filetime, 0, 17, 0xc0000022u); assert(nettime_parse(r, n, &t) == -2);   /* STATUS_ACCESS_DENIED */
    n = response(r, filetime, 0, 13, 0); assert(nettime_parse(r, n, &t) == -1 || nettime_parse(r, n, &t) == -3);   /* LANMAN 2.1 shape */
    n = response(r, 0, 0, 17, 0); assert(nettime_parse(r, n, &t) == -4);          /* no clock */
    n = response(r, filetime, 0, 17, 0); r[4] = 0xfe; assert(nettime_parse(r, n, &t) == -1);   /* SMB2 */
    puts("PASS fx-bc-acc1 NET TIME negotiate request and server clock");
    return 0;
}
