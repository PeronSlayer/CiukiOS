/* Telephony core: string helpers and the country dialing-rule table.
 *
 * Country dialing rules follow the TAPI rule syntax (E = country code,
 * F = area code, G = subscriber number). The prefixes are the national
 * (trunk) and international prefixes of ITU-T E.164 "Dialling procedures"
 * (https://www.itu.int/pub/T-SP-E.164C-2011); closed numbering plans dial
 * the area part also for calls inside it (Italy and Spain since 1998, KB
 * 216565; France since 1996). TAPI keeps these rules in tapisrv, not in user
 * data (KB 216565), so they are built in here as well.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "core.h"

unsigned tc_len(const char *s) { unsigned n = 0; if (s) while (s[n]) n++; return n; }
void tc_fill(void *p, int c, unsigned n) { volatile unsigned char *b = p; while (n--) *b++ = (unsigned char)c; }
void tc_move(void *d, const void *s, unsigned n)
{
    unsigned char *a = d; const unsigned char *b = s;
    if (a == b || !n) return;
    if (a < b) for (unsigned i = 0; i < n; i++) a[i] = b[i];
    else while (n--) a[n] = b[n];
}
void tc_copy(char *out, unsigned cap, const char *s)
{
    if (!cap) return;
    unsigned n = 0;
    if (s) while (s[n] && n + 1 < cap) { out[n] = s[n]; n++; }
    out[n] = 0;
}
void tc_append(char *out, unsigned cap, const char *s)
{
    unsigned n = tc_len(out);
    if (n < cap) tc_copy(out + n, cap - n, s);
}
static int lower(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
int tc_equal_nocase(const char *a, const char *b)
{
    if (!a || !b) return a == b;
    while (*a && lower((unsigned char)*a) == lower((unsigned char)*b)) { a++; b++; }
    return !*a && !*b;
}
int tc_starts_nocase(const char *s, const char *prefix)
{
    while (*prefix) { if (lower((unsigned char)*s) != lower((unsigned char)*prefix)) return 0; s++; prefix++; }
    return 1;
}
void tc_utoa(char *out, unsigned cap, uint32_t v)
{
    char tmp[12]; unsigned n = 0;
    do { tmp[n++] = (char)('0' + v % 10); v /= 10; } while (v);
    unsigned i = 0;
    while (n && i + 1 < cap) out[i++] = tmp[--n];
    if (cap) out[i] = 0;
}
int tc_atou(const char *s, uint32_t *out)
{
    uint64_t v = 0;
    if (!s || !*s) return TC_EINVAL;
    for (; *s; s++) {
        if (*s < '0' || *s > '9') return TC_EINVAL;
        v = v * 10 + (uint64_t)(*s - '0');
        if (v > 0xffffffffu) return TC_ERANGE;
    }
    *out = (uint32_t)v; return 0;
}

#define OPEN(id, code, name, trunk, intl) {id, code, name, trunk, intl, "G", trunk "FG", intl "EFG"}
#define CLOSED(id, code, name, trunk, intl) {id, code, name, trunk, intl, trunk "FG", trunk "FG", intl "EFG"}
static const struct tc_country countries[] = {
    {1, 1, "United States of America", "1", "011", "G", "1FG", "011EFG"},
    {2, 1, "Canada", "1", "011", "G", "1FG", "011EFG"},
    OPEN(7, 7, "Russia", "8", "810"),
    OPEN(20, 20, "Egypt", "0", "00"),
    OPEN(27, 27, "South Africa", "0", "00"),
    CLOSED(30, 30, "Greece", "", "00"),
    OPEN(31, 31, "Netherlands", "0", "00"),
    CLOSED(32, 32, "Belgium", "0", "00"),
    CLOSED(33, 33, "France", "0", "00"),
    CLOSED(34, 34, "Spain", "", "00"),
    OPEN(36, 36, "Hungary", "06", "00"),
    CLOSED(39, 39, "Italy", "", "00"),
    OPEN(40, 40, "Romania", "0", "00"),
    CLOSED(41, 41, "Switzerland", "0", "00"),
    OPEN(43, 43, "Austria", "0", "00"),
    OPEN(44, 44, "United Kingdom", "0", "00"),
    CLOSED(45, 45, "Denmark", "", "00"),
    OPEN(46, 46, "Sweden", "0", "00"),
    CLOSED(47, 47, "Norway", "", "00"),
    CLOSED(48, 48, "Poland", "", "00"),
    OPEN(49, 49, "Germany", "0", "00"),
    OPEN(52, 52, "Mexico", "01", "00"),
    OPEN(54, 54, "Argentina", "0", "00"),
    OPEN(55, 55, "Brazil", "0", "00"),
    OPEN(56, 56, "Chile", "0", "00"),
    OPEN(60, 60, "Malaysia", "0", "00"),
    OPEN(61, 61, "Australia", "0", "0011"),
    OPEN(62, 62, "Indonesia", "0", "001"),
    OPEN(63, 63, "Philippines", "0", "00"),
    OPEN(64, 64, "New Zealand", "0", "00"),
    CLOSED(65, 65, "Singapore", "", "001"),
    CLOSED(66, 66, "Thailand", "0", "001"),
    OPEN(81, 81, "Japan", "0", "010"),
    OPEN(82, 82, "Korea (South)", "0", "001"),
    OPEN(86, 86, "China", "0", "00"),
    OPEN(90, 90, "Turkey", "0", "00"),
    OPEN(91, 91, "India", "0", "00"),
    CLOSED(351, 351, "Portugal", "", "00"),
    CLOSED(352, 352, "Luxembourg", "", "00"),
    OPEN(353, 353, "Ireland", "0", "00"),
    CLOSED(354, 354, "Iceland", "", "00"),
    OPEN(358, 358, "Finland", "0", "00"),
    OPEN(380, 380, "Ukraine", "0", "00"),
    OPEN(385, 385, "Croatia", "0", "00"),
    OPEN(386, 386, "Slovenia", "0", "00"),
    CLOSED(420, 420, "Czech Republic", "", "00"),
    CLOSED(421, 421, "Slovakia", "0", "00"),
    CLOSED(852, 852, "Hong Kong", "", "001"),
    OPEN(886, 886, "Taiwan", "0", "002"),
    OPEN(966, 966, "Saudi Arabia", "0", "00"),
    OPEN(971, 971, "United Arab Emirates", "0", "00"),
    OPEN(972, 972, "Israel", "0", "00"),
};
#define COUNTRIES (sizeof(countries) / sizeof(countries[0]))
unsigned tc_country_count(void) { return COUNTRIES; }
const struct tc_country *tc_country_at(unsigned i) { return i < COUNTRIES ? &countries[i] : 0; }
const struct tc_country *tc_country_by_id(uint32_t id)
{
    for (unsigned i = 0; i < COUNTRIES; i++) if (countries[i].id == id) return &countries[i];
    return 0;
}
const struct tc_country *tc_country_by_code(uint32_t code)
{
    for (unsigned i = 0; i < COUNTRIES; i++) if (countries[i].code == code) return &countries[i];
    return 0;
}
/* Windows LCID (low word, language and sublanguage) -> TAPI country ID. */
uint32_t tc_country_from_lcid(uint32_t lcid)
{
    static const struct { uint16_t lcid; uint16_t id; } map[] = {
        {0x0409, 1}, {0x1009, 2}, {0x0c0c, 2}, {0x0809, 44}, {0x0410, 39}, {0x0810, 41}, {0x0407, 49},
        {0x0807, 41}, {0x0c07, 43}, {0x040c, 33}, {0x080c, 32}, {0x100c, 41}, {0x040a, 34}, {0x0c0a, 34},
        {0x080a, 52}, {0x2c0a, 54}, {0x340a, 56}, {0x0413, 31}, {0x0813, 32}, {0x0416, 55}, {0x0816, 351},
        {0x0411, 81}, {0x0412, 82}, {0x0804, 86}, {0x0404, 886}, {0x0c04, 852}, {0x1004, 65}, {0x0c09, 61},
        {0x1409, 64}, {0x1809, 353}, {0x1c09, 27}, {0x041d, 46}, {0x0414, 47}, {0x0814, 47}, {0x0406, 45},
        {0x040b, 358}, {0x040f, 354}, {0x0415, 48}, {0x0405, 420}, {0x041b, 421}, {0x040e, 36},
        {0x0418, 40}, {0x0419, 7}, {0x0422, 380}, {0x041a, 385}, {0x0424, 386}, {0x0408, 30},
        {0x041f, 90}, {0x040d, 972}, {0x0401, 966}, {0x0439, 91}, {0x041e, 66}, {0x0421, 62}, {0x043e, 60},
        {0x046e, 352}, {0x0c01, 20},
    };
    for (unsigned i = 0; i < sizeof(map) / sizeof(map[0]); i++) if (map[i].lcid == (lcid & 0xffffu)) return map[i].id;
    return 1;
}
