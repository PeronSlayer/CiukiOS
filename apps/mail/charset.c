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
 * are put in host order and the mark removed before decoding.
 *
 * fx-mail round 2: KOI8 and the CJK mail charsets, which libparserutils has
 * no codec for (NetSurf reaches them through iconv), decode here with the
 * mapping tables NetSurf's RISC OS distribution ships for its Iconv module
 * (same pinned archive, values unchanged, apps/mail/parserutils.py tables()):
 * KOI8-R; KOI8-U = KOI8-R with the eight letters of RFC 2319 section 2;
 * EUC-JP (JIS X 0208, 0212, 0201 katakana); Shift_JIS and Windows-31J
 * (JIS X 0208 with the CP932 NEC row 13, NEC-selected and IBM extensions and
 * the user-defined area as private use, as the WHATWG Shift_JIS decoder);
 * ISO-2022-JP (RFC 1468, with ESC $ ( D JIS X 0212 of RFC 2237 and ESC ( I
 * katakana); GB2312/EUC-CN; HZ-GB-2312 (RFC 1843); EUC-KR, KS_C_5601-1987 and
 * ISO-2022-KR (RFC 1557); Big5. Codes outside those tables (GBK/GB18030,
 * CP949 Unified Hangul and Big5-HKSCS extensions) show U+FFFD, one per
 * sequence. https://encoding.spec.whatwg.org/ gives the byte ranges. */
#include "mime.h"
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <parserutils/charset/codec.h>
#include <parserutils/charset/mibenum.h>

enum { MIB_US_ASCII = 3, MIB_ISO_8859_1 = 4, MIB_ISO_8859_9 = 12, MIB_UTF_8 = 106,
       MIB_UTF_16BE = 1013, MIB_UTF_16LE = 1014, MIB_UTF_16 = 1015,
       /* fx-mail round 2: IANA MIBenum values of libparserutils' build/Aliases */
       MIB_SHIFT_JIS = 17, MIB_EUC_JP = 18, MIB_KS_C_5601 = 36, MIB_ISO_2022_KR = 37, MIB_EUC_KR = 38,
       MIB_ISO_2022_JP = 39, MIB_ISO_2022_JP_2 = 40, MIB_GB_2312_80 = 57, MIB_GBK = 113, MIB_GB18030 = 114,
       MIB_WINDOWS_31J = 2024, MIB_GB2312 = 2025, MIB_BIG5 = 2026, MIB_KOI8_R = 2084, MIB_HZ = 2085,
       MIB_KOI8_U = 2088, MIB_BIG5_HKSCS = 2101, MIB_ISO_2022_JP_1 = 4008 };
extern const unsigned short mail_koi8r[128], mail_jis0208[94 * 94], mail_jis0212[94 * 94], mail_jis0201_kana[94],
       mail_gb2312[94 * 94], mail_ksx1001[94 * 94], mail_big5[94 * 157], mail_cp932[94 + 4 * 94 + 28];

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
/* ---- fx-mail round 2: table decoders ---- */
struct sink { char *out; size_t cap, used; int full; };
static void emit(struct sink *k, uint32_t cp)
{
    if (k->full) return;
    if (cp >= 0x80 && cp < 0xa0) cp = 0xfffd;                  /* C1 controls are not text */
    if (k->used + 5 > k->cap) { k->full = 1; return; }
    k->used += put_utf8(k->out + k->used, cp);
}
static uint32_t cell(const unsigned short *table, unsigned row, unsigned col)   /* 0x21..0x7e each */
{
    if (row < 0x21 || row > 0x7e || col < 0x21 || col > 0x7e) return 0xfffd;
    unsigned v = table[(row - 0x21) * 94 + (col - 0x21)]; return v == 0xffff ? 0xfffd : v;
}
static uint32_t kana(unsigned b) { unsigned v = b >= 0xa1 && b <= 0xdf ? mail_jis0201_kana[b - 0xa1] : 0xffff; return v == 0xffff ? 0xfffd : v; }
/* Shift_JIS / Windows-31J two-byte code (lead 0x81-0x9f or 0xe0-0xfc, valid trail). */
static uint32_t sjis(unsigned lead, unsigned trail)
{
    unsigned t = trail - (trail < 0x7f ? 0x40 : 0x41);          /* 0..187 inside the lead's two rows */
    unsigned pointer = (lead - (lead < 0xa0 ? 0x81 : 0xc1)) * 188 + t;
    if (lead >= 0xf0 && lead <= 0xf9) return 0xe000 + (lead - 0xf0) * 188 + t;   /* user-defined area */
    if (lead >= 0xfa) {                                         /* IBM extensions: 28 symbols, then rows 89-92's kanji in order */
        unsigned k = (lead - 0xfa) * 188 + t;
        if (k < 28) return mail_cp932[470 + k];
        if ((k -= 28) >= 360) return 0xfffd;                       /* FA5C-FC4B: 360 kanji */
        for (unsigned i = 0; i < 376; i++) if (mail_cp932[94 + i] != 0xffff && !k--) return mail_cp932[94 + i];
        return 0xfffd;
    }
    unsigned ku = pointer / 94 + 1, ten = pointer % 94;
    unsigned v = ku == 13 ? mail_cp932[ten] : ku >= 89 && ku <= 92 ? mail_cp932[94 + (ku - 89) * 94 + ten] : ku <= 94 ? mail_jis0208[(ku - 1) * 94 + ten] : 0xffff;
    return v == 0xffff ? 0xfffd : v;
}
static int table_mib(uint16_t mib)
{
    switch (mib) {
    case MIB_KOI8_R: case MIB_KOI8_U: case MIB_SHIFT_JIS: case MIB_WINDOWS_31J: case MIB_EUC_JP: case MIB_ISO_2022_JP:
    case MIB_ISO_2022_JP_1: case MIB_ISO_2022_JP_2: case MIB_GB2312: case MIB_GB_2312_80: case MIB_GBK: case MIB_GB18030:
    case MIB_HZ: case MIB_EUC_KR: case MIB_KS_C_5601: case MIB_ISO_2022_KR: case MIB_BIG5: case MIB_BIG5_HKSCS: return 1;
    default: return 0;
    }
}
static void decode_table(uint16_t mib, const unsigned char *s, size_t n, struct sink *k)
{
    enum { ASCII, ROMAN, KANA, JIS208, JIS212, GB, KSC } mode = ASCII;   /* ISO-2022 and HZ shift states */
    int ksc_designated = 0;
    for (size_t i = 0; i < n && !k->full;) {
        unsigned b = s[i], b1 = i + 1 < n ? s[i + 1] : 0x100, b2 = i + 2 < n ? s[i + 2] : 0x100;
        switch (mib) {
        case MIB_KOI8_R: case MIB_KOI8_U: {
            static const struct { unsigned char byte; unsigned short cp; } rfc2319[8] = {   /* RFC 2319 section 2: Ukrainian letters */
                {0xa4, 0x0454}, {0xa6, 0x0456}, {0xa7, 0x0457}, {0xad, 0x0491}, {0xb4, 0x0404}, {0xb6, 0x0406}, {0xb7, 0x0407}, {0xbd, 0x0490}};
            uint32_t cp = b < 0x80 ? b : mail_koi8r[b - 0x80];
            if (mib == MIB_KOI8_U) for (int j = 0; j < 8; j++) if (rfc2319[j].byte == b) cp = rfc2319[j].cp;
            emit(k, cp == 0xffff ? 0xfffd : cp); i++; break; }
        case MIB_SHIFT_JIS: case MIB_WINDOWS_31J:
            if (b < 0x80) { emit(k, b); i++; }
            else if (b >= 0xa1 && b <= 0xdf) { emit(k, kana(b)); i++; }
            else if (((b >= 0x81 && b <= 0x9f) || (b >= 0xe0 && b <= 0xfc)) && ((b1 >= 0x40 && b1 <= 0x7e) || (b1 >= 0x80 && b1 <= 0xfc))) { emit(k, sjis(b, b1)); i += 2; }
            else { emit(k, 0xfffd); i += (b1 >= 0x80 && b1 < 0x100 && b != 0x80 && b != 0xa0 && b < 0xfd) ? 2 : 1; }
            break;
        case MIB_EUC_JP:
            if (b < 0x80) { emit(k, b); i++; }
            else if (b == 0x8e && b1 >= 0xa1 && b1 <= 0xdf) { emit(k, kana(b1)); i += 2; }
            else if (b == 0x8f && b1 >= 0xa1 && b1 <= 0xfe && b2 >= 0xa1 && b2 <= 0xfe) { emit(k, cell(mail_jis0212, b1 - 0x80, b2 - 0x80)); i += 3; }
            else if (b >= 0xa1 && b <= 0xfe && b1 >= 0xa1 && b1 <= 0xfe) { emit(k, cell(mail_jis0208, b - 0x80, b1 - 0x80)); i += 2; }
            else { emit(k, 0xfffd); i++; }
            break;
        case MIB_EUC_KR: case MIB_KS_C_5601:
            if (b < 0x80) { emit(k, b); i++; }
            else if (b >= 0xa1 && b <= 0xfe && b1 >= 0xa1 && b1 <= 0xfe) { emit(k, cell(mail_ksx1001, b - 0x80, b1 - 0x80)); i += 2; }
            else { emit(k, 0xfffd); i += b >= 0x81 && b <= 0xfe && b1 >= 0x41 && b1 <= 0xfe ? 2 : 1; }   /* CP949 extension: one U+FFFD */
            break;
        case MIB_GB2312: case MIB_GB_2312_80: case MIB_GBK: case MIB_GB18030:
            if (b < 0x80) { emit(k, b); i++; }
            else if (b >= 0xa1 && b <= 0xfe && b1 >= 0xa1 && b1 <= 0xfe) { emit(k, cell(mail_gb2312, b - 0x80, b1 - 0x80)); i += 2; }
            else if (b >= 0x81 && b <= 0xfe && b1 >= 0x30 && b1 <= 0x39) { emit(k, 0xfffd); i += i + 3 < n ? 4 : n - i; }   /* GB18030 four bytes */
            else { emit(k, 0xfffd); i += b >= 0x81 && b <= 0xfe && b1 >= 0x40 && b1 <= 0xfe && b1 != 0x7f ? 2 : 1; }   /* GBK extension */
            break;
        case MIB_BIG5: case MIB_BIG5_HKSCS:
            if (b < 0x80) { emit(k, b); i++; }
            else if (b >= 0xa1 && b <= 0xfe && ((b1 >= 0x40 && b1 <= 0x7e) || (b1 >= 0xa1 && b1 <= 0xfe))) {
                unsigned v = mail_big5[(b - 0xa1) * 157 + (b1 < 0x7f ? b1 - 0x40 : b1 - 0xa1 + 63)]; emit(k, v == 0xffff ? 0xfffd : v); i += 2; }
            else { emit(k, 0xfffd); i += b >= 0x81 && ((b1 >= 0x40 && b1 <= 0x7e) || (b1 >= 0xa1 && b1 <= 0xfe)) ? 2 : 1; }   /* HKSCS extension */
            break;
        case MIB_HZ:                                               /* RFC 1843: ~{ GB 2312 ~}, ~~ a tilde, ~ newline a continuation */
            if (b == '~' && b1 == '{') { mode = GB; i += 2; }
            else if (b == '~' && b1 == '}') { mode = ASCII; i += 2; }
            else if (b == '~' && b1 == '~') { emit(k, '~'); i += 2; }
            else if (b == '~' && (b1 == '\n' || b1 == '\r')) i += b1 == '\r' && b2 == '\n' ? 3 : 2;
            else if (mode == GB && b >= 0x21 && b <= 0x7e && b1 >= 0x21 && b1 <= 0x7e) { emit(k, cell(mail_gb2312, b, b1)); i += 2; }
            else { if (b == '\n') mode = ASCII; emit(k, b < 0x80 ? b : 0xfffd); i++; }
            break;
        case MIB_ISO_2022_KR:                                      /* RFC 1557: ESC $ ) C once, SO to KS X 1001, SI back */
            if (b == 0x1b && b1 == '$' && b2 == ')' && i + 3 < n && s[i + 3] == 'C') { ksc_designated = 1; i += 4; }
            else if (b == 0x0e) { if (ksc_designated) mode = KSC; i++; }
            else if (b == 0x0f) { mode = ASCII; i++; }
            else if (mode == KSC && b >= 0x21 && b <= 0x7e && b1 >= 0x21 && b1 <= 0x7e) { emit(k, cell(mail_ksx1001, b, b1)); i += 2; }
            else { if (b == '\n') mode = ASCII; emit(k, b < 0x80 ? b : 0xfffd); i++; }
            break;
        default:                                                   /* ISO-2022-JP, -JP-1, -JP-2 (RFC 1468, RFC 2237, RFC 1554 sets) */
            if (b == 0x1b) {
                static const struct { const char *esc; int mode; } seqs[] = {
                    {"(B", ASCII}, {"(J", ROMAN}, {"(I", KANA}, {"$@", JIS208}, {"$B", JIS208}, {"$(D", JIS212}, {"$A", GB}, {"$(C", KSC}};
                size_t j = 0; for (; j < sizeof(seqs) / sizeof(seqs[0]); j++) {
                    size_t len = strlen(seqs[j].esc);
                    if (i + len < n && !memcmp(s + i + 1, seqs[j].esc, len)) { mode = seqs[j].mode; i += 1 + len; break; }
                }
                if (j == sizeof(seqs) / sizeof(seqs[0])) { emit(k, 0xfffd); i++; }
            } else if (b >= 0x80) { emit(k, 0xfffd); i++; }
            else if (mode >= JIS208 && b >= 0x21 && b <= 0x7e && b1 >= 0x21 && b1 <= 0x7e) {
                const unsigned short *t = mode == JIS208 ? mail_jis0208 : mode == JIS212 ? mail_jis0212 : mode == GB ? mail_gb2312 : mail_ksx1001;
                emit(k, cell(t, b, b1)); i += 2;
            } else if (mode == KANA && b >= 0x21 && b <= 0x5f) { emit(k, kana(b + 0x80)); i++; }
            else if (mode == ROMAN && (b == 0x5c || b == 0x7e)) { emit(k, b == 0x5c ? 0xa5 : 0x203e); i++; }   /* JIS X 0201 Roman: yen sign, overline */
            else { emit(k, b); i++; }
            break;
        }
    }
}
/* Labels the IANA table lacks but mail and the web use (WHATWG Encoding Standard labels). */
static uint16_t extra_label(const char *charset)
{
    static const struct { const char *label; uint16_t mib; } extra[] = {
        {"cp932", MIB_WINDOWS_31J}, {"ms932", MIB_WINDOWS_31J}, {"sjis", MIB_SHIFT_JIS}, {"x-euc-jp", MIB_EUC_JP},
        {"x-gbk", MIB_GBK}, {"cp949", MIB_KS_C_5601}, {"windows-949", MIB_KS_C_5601}, {"uhc", MIB_KS_C_5601},
        {"big5hkscs", MIB_BIG5_HKSCS}, {"koi8-ru", MIB_KOI8_U}, {"koi8", MIB_KOI8_R}};
    for (size_t i = 0; i < sizeof(extra) / sizeof(extra[0]); i++) if (!strcasecmp(charset, extra[i].label)) return extra[i].mib;
    return 0;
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
    if (!mib && charset && *charset) mib = extra_label(charset);
    if (table_mib(mib)) {
        struct sink k = {out, cap, 0, 0};
        decode_table(mib, (const unsigned char *)in, n, &k);
        out[k.used < cap ? k.used : cap - 1] = 0;
        return k.full ? -E2BIG : 0;
    }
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
