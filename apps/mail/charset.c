/* SPDX-License-Identifier: MIT
 * Message charsets of Mail and News (fx-mail, NW-9): text in a MIME charset
 * (RFC 2045 5.1, RFC 2046 4.1.2, RFC 2047 and RFC 2231 labels) converted to
 * UTF-8 by the complete codecs of NetSurf's libparserutils 0.2.5 (MIT,
 * pinned NetSurf 3.11 release, apps/mail/parserutils.py): US-ASCII,
 * ISO-8859-1..16, Windows-1250..1258, UTF-8 and UTF-16, with the IANA alias
 * table of upstream build/Aliases. Labels follow the WHATWG Encoding Standard
 * where it differs from IANA, as mail clients and browsers do
 * (https://encoding.spec.whatwg.org/#names-and-labels): "iso-8859-1" and
 * "us-ascii" decode as windows-1252, "iso-8859-9" as windows-1254. Text that
 * claims UTF-8 or US-ASCII but is not valid UTF-8, an unknown label and a
 * charset without a codec fall back to valid UTF-8 or windows-1252, so 8-bit
 * mail is always readable. C1 controls and invalid sequences show U+FFFD.
 * Upstream's UTF-16 codec reads host-order units under the one label
 * "UTF-16"; RFC 2781 section 4 gives the byte order (UTF-16BE, UTF-16LE, or
 * "UTF-16" with its byte-order mark, big-endian without one), so the units
 * are put in host order and the mark removed before decoding. */
#include "mime.h"
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <parserutils/charset/codec.h>
#include <parserutils/charset/mibenum.h>

enum { MIB_US_ASCII = 3, MIB_ISO_8859_1 = 4, MIB_ISO_8859_9 = 12, MIB_UTF_8 = 106,
       MIB_UTF_16BE = 1013, MIB_UTF_16LE = 1014, MIB_UTF_16 = 1015 };

static size_t put_utf8(char *out, uint32_t cp)
{
    if (cp > 0x10ffff || (cp >= 0xd800 && cp <= 0xdfff)) cp = 0xfffd;
    if (cp < 0x80) { out[0] = (char)cp; return 1; }
    if (cp < 0x800) { out[0] = (char)(0xc0 | cp >> 6); out[1] = (char)(0x80 | (cp & 63)); return 2; }
    if (cp < 0x10000) { out[0] = (char)(0xe0 | cp >> 12); out[1] = (char)(0x80 | ((cp >> 6) & 63)); out[2] = (char)(0x80 | (cp & 63)); return 3; }
    out[0] = (char)(0xf0 | cp >> 18); out[1] = (char)(0x80 | ((cp >> 12) & 63)); out[2] = (char)(0x80 | ((cp >> 6) & 63)); out[3] = (char)(0x80 | (cp & 63));
    return 4;
}
/* RFC 3629 well-formed UTF-8 (no overlongs, surrogates or values past U+10FFFF). */
int mime_valid_utf8(const char *text, size_t n)
{
    const unsigned char *s = (const void *)text;
    for (size_t i = 0; i < n;) {
        unsigned c = s[i++], k; uint32_t v, min;
        if (c < 0x80) continue;
        if (c >= 0xc2 && c <= 0xdf) { k = 1; v = c & 31; min = 0x80; }
        else if (c >= 0xe0 && c <= 0xef) { k = 2; v = c & 15; min = 0x800; }
        else if (c >= 0xf0 && c <= 0xf4) { k = 3; v = c & 7; min = 0x10000; }
        else return 0;
        if (k > n - i) return 0;
        while (k--) { c = s[i++]; if ((c & 0xc0) != 0x80) return 0; v = v << 6 | (c & 63); }
        if (v < min || v > 0x10ffff || (v >= 0xd800 && v <= 0xdfff)) return 0;
    }
    return 1;
}
/* The libparserutils canonical name for a MIME label, or NULL to fall back. */
static const char *codec_for(const char *charset)
{
    uint16_t mib = charset && *charset ? parserutils_charset_mibenum_from_name(charset, strlen(charset)) : 0;
    if (mib == MIB_ISO_8859_1 || mib == MIB_US_ASCII) return "Windows-1252";
    if (mib == MIB_ISO_8859_9) return "Windows-1254";
    return mib ? parserutils_charset_mibenum_to_name(mib) : NULL;
}
int mime_charset_utf8(const char *charset, const char *in, size_t n, char *out, size_t cap)
{
    if (!cap) return -E2BIG;
    out[0] = 0;
    uint16_t mib = charset && *charset ? parserutils_charset_mibenum_from_name(charset, strlen(charset)) : 0;
    int utf8 = mime_valid_utf8(in, n);
    const char *name = codec_for(charset);
    /* No label, a UTF-8 or US-ASCII label, or an unknown label: well-formed UTF-8 stays as it is. */
    if (utf8 && (!name || mib == MIB_UTF_8 || mib == MIB_US_ASCII)) {
        if (n + 1 > cap) return -E2BIG;
        memcpy(out, in, n); out[n] = 0; return 0;
    }
    if (!name || mib == MIB_UTF_8) name = "Windows-1252";      /* mislabelled 8-bit text */
    char *units = NULL;
    if (mib == MIB_UTF_16BE || mib == MIB_UTF_16LE || mib == MIB_UTF_16) {
        const unsigned char *b = (const void *)in; int big = mib != MIB_UTF_16LE;
        if (mib == MIB_UTF_16 && n >= 2 && ((b[0] == 0xfe && b[1] == 0xff) || (b[0] == 0xff && b[1] == 0xfe))) { big = b[0] == 0xfe; in += 2; n -= 2; }
        n &= ~(size_t)1;
        if (!(units = malloc(n ? n : 1))) return -ENOMEM;
        const uint16_t probe = 1; int host_little = *(const unsigned char *)&probe;
        for (size_t i = 0; i < n; i += 2) {
            unsigned char hi = (unsigned char)in[big ? i : i + 1], lo = (unsigned char)in[big ? i + 1 : i];
            units[i] = (char)(host_little ? lo : hi); units[i + 1] = (char)(host_little ? hi : lo);
        }
        in = units; name = "UTF-16";
    }
    parserutils_charset_codec *codec = NULL;
    if (parserutils_charset_codec_create(name, &codec) != PARSERUTILS_OK &&
        parserutils_charset_codec_create("Windows-1252", &codec) != PARSERUTILS_OK) { free(units); return -ENOMEM; }
    parserutils_charset_codec_optparams loose = {.error_mode = {PARSERUTILS_CHARSET_CODEC_ERROR_LOOSE}};
    parserutils_charset_codec_setopt(codec, PARSERUTILS_CHARSET_CODEC_ERROR_MODE, &loose);
    const uint8_t *src = (const uint8_t *)in; size_t left = n, o = 0; int e = 0;
    while (left && !e) {
        uint8_t ucs[512], *dst = ucs; size_t room = sizeof(ucs);
        parserutils_error r = parserutils_charset_codec_decode(codec, &src, &left, &dst, &room);
        /* A truncated final sequence or a codec refusal ends the text shown; no progress never loops. */
        int stop = (r != PARSERUTILS_OK && r != PARSERUTILS_NOMEM) || dst == ucs;
        for (uint8_t *p = ucs; p + 4 <= dst; p += 4) {
            uint32_t cp = (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];   /* UCS-4 big-endian */
            if (cp >= 0x80 && cp < 0xa0) cp = 0xfffd;              /* C1 controls are not text */
            if (o + 5 > cap) { e = -E2BIG; break; }
            o += put_utf8(out + o, cp);
        }
        if (stop) break;
    }
    parserutils_charset_codec_destroy(codec); free(units);
    out[o < cap ? o : cap - 1] = 0;
    return e;
}
