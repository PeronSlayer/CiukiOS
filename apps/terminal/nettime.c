/* SPDX-License-Identifier: MIT
 * fx-bc-acc1 TM-3: NET TIME \\computer [/SET] [/YES], the Windows 98 time synchronisation command (and the
 * Resource Kit's NETTIME, which runs "net time ... /set /y"). The time comes from the server's SMB negotiate
 * response, as Samba's "net time" reads it (source3/utils/net_time.c, cli_servertime): [MS-CIFS] 2.2.4.52.2
 * SMB_COM_NEGOTIATE NT LM 0.12 response, SystemTime (FILETIME, UTC) and ServerTimeZone (minutes, UTC = local +
 * zone). Direct-hosted TCP 445 framing: [MS-SMB] 2.1, a 4-byte header with a 24-bit length. */
#include "nettime.h"
#include <string.h>

size_t nettime_request(uint8_t *out, size_t cap)
{
    static const char dialect[] = "\2NT LM 0.12";   /* l10n-ignore: protocol dialect */
    size_t body = 32 + 1 + 2 + sizeof(dialect);
    if (cap < body + 4) return 0;
    memset(out, 0, body + 4);
    out[1] = 0; out[2] = (uint8_t)(body >> 8); out[3] = (uint8_t)body;
    uint8_t *h = out + 4;
    h[0] = 0xff; h[1] = 'S'; h[2] = 'M'; h[3] = 'B'; h[4] = 0x72;   /* SMB_COM_NEGOTIATE */
    h[9] = 0x18;                                                  /* case-insensitive, canonical paths */
    h[10] = 0x01; h[11] = 0x40;                                   /* Flags2: long names, NT status codes */
    h[26] = 0xfe; h[27] = 0xca;                                   /* PID */
    h[32] = 0;                                                    /* WordCount */
    h[33] = (uint8_t)sizeof(dialect); h[34] = 0;                  /* ByteCount */
    memcpy(h + 35, dialect, sizeof(dialect));
    return body + 4;
}
static uint16_t le16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }
int nettime_parse(const uint8_t *in, size_t n, struct nettime *out)
{
    memset(out, 0, sizeof(*out));
    if (n < 4 || in[0] != 0) return -1;
    size_t body = (size_t)in[1] << 16 | (size_t)in[2] << 8 | in[3];
    if (body + 4 > n || body < 32 + 1 + 34 + 2) return -1;
    const uint8_t *h = in + 4;
    if (h[0] != 0xff || h[1] != 'S' || h[2] != 'M' || h[3] != 'B' || h[4] != 0x72) return -1;
    if (h[5] | h[6] | h[7] | h[8]) return -2;                       /* the server refused the negotiate */
    if (h[32] != 17) return -3;                                     /* not the NT LM 0.12 response */
    const uint8_t *w = h + 33;
    if (le16(w) != 0) return -3;                                    /* dialect index: the only one offered */
    uint64_t filetime = 0;
    for (int i = 7; i >= 0; i--) filetime = filetime << 8 | w[23 + i];
    if (filetime < 116444736000000000ull) return -4;                /* before 1970: no clock */
    uint64_t since = filetime - 116444736000000000ull;
    out->utc_seconds = (int64_t)(since / 10000000ull);
    out->milliseconds = (uint32_t)(since / 10000ull % 1000ull);
    out->zone_minutes = (int16_t)le16(w + 31);
    return 0;
}
size_t nettime_frame_length(const uint8_t *in, size_t n)
{ return n < 4 ? 0 : 4 + ((size_t)in[1] << 16 | (size_t)in[2] << 8 | in[3]); }
