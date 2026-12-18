/* SPDX-License-Identifier: MIT
 * fx-area-shell / filesperf: fm_kind/fm_type_name (extension lookup through
 * type_index) and compare() (ASCII fast path) answer exactly as the original
 * linear Unicode-folding scan over the type table did. */
#include "../../../apps/libdeskui/deskui.h"
#include "../../../apps/files/model.c"
#include <assert.h>
#include <stdio.h>
#include <string.h>

/* The pre-optimisation scan, over the model's own table. fx-f9update round 5: by the registry's folding
 * (sdk/libreg/extfold.h), the rule HKCR applies to the same extension. */
static int slow_type(const char *ext)
{
    for (size_t i = 0; i < sizeof(types) / sizeof(types[0]); i++) if (ciuki_reg_name_is(ext, types[i].ext)) return (int)i;
    return -1;
}
/* compare() without the ASCII loop. */
static int slow_compare(const char *a, const char *b)
{
    size_t x = 0, y = 0;
    while (a[x] && b[y]) {
        unsigned ca = ciuki_match_fold(ciuki_match_next(a, &x)), cb = ciuki_match_fold(ciuki_match_next(b, &y));
        if (ca != cb) return ca < cb ? -1 : 1;
    }
    return (unsigned char)a[x] - (unsigned char)b[y];
}
static unsigned checked;
static void check_ext(const char *ext)
{
    assert(type_index(ext) == slow_type(ext));
    char name[64]; snprintf(name, sizeof(name), "file.%s", ext);
    struct fm_entry e; memset(&e, 0, sizeof(e)); e.name = name; e.meta.type = FM_FILE;
    int at = slow_type(ext);
    char buffer[64], expected[64];
    const char *type = fm_type_name(&e, buffer, sizeof(buffer));
    if (at >= 0) snprintf(expected, sizeof(expected), "%s", _(types[at].type));
    else if (!ext[0] || ext[0] == 0) snprintf(expected, sizeof(expected), "%s", _("File"));
    if (at >= 0) assert(!strcmp(type, expected));
    assert(fm_kind(&e) == (at >= 0 ? types[at].kind : FM_KIND_FILE));
    checked++;
}
int main(void)
{
    /* Every table extension in the four case shapes. */
    for (size_t i = 0; i < sizeof(types) / sizeof(types[0]); i++) {
        char up[16], title[16]; snprintf(up, sizeof(up), "%s", types[i].ext); snprintf(title, sizeof(title), "%s", types[i].ext);
        for (char *p = up; *p; p++) if (*p >= 'a' && *p <= 'z') *p -= 32;
        if (title[0] >= 'a' && title[0] <= 'z') title[0] -= 32;
        check_ext(types[i].ext); check_ext(up); check_ext(title);
    }
    /* Near misses, long suffixes, digits, non-ASCII (folded Latin-1 capitals included), empty. */
    static const char *const other[] = {"", "t", "tx", "txtt", "txtx", "html5", "tiffs", "jsonx", "dll", "vxd", "386", "cpl", "ocx", "a", "zz9",
        "TXT\xc3\xa9", "\xc3\x80", "\xc3\xa0", "t\xc3\x97t", "\xc5\x92", "\xc5\x93", "\xe2\x80\xa6", "x\x80", "average_long_extension_name"};
    for (unsigned i = 0; i < sizeof(other) / sizeof(*other); i++) check_ext(other[i]);
    /* fx-f9update round 5 (review r4 finding 1): an extension has the type HKCR resolves it to. fx-regcase: the
     * registry compares names as Windows does (sdk/libreg/upcase.h), so a non-ASCII spelling (U+017F, U+212A,
     * U+FB00, U+00DF, U+1E9E, U+015B) reaches no type, as HKCR\.<that spelling> reaches no class; ASCII case does. */
    static const struct { const char *ext; const char *type; enum fm_kind kind; } folded[] = {
        {"\305\277h", NULL, FM_KIND_FILE}, {"ln\342\204\252", NULL, FM_KIND_FILE}, {"ti\357\254\200", NULL, FM_KIND_FILE},
        {"j\305\277on", NULL, FM_KIND_FILE}, {"i\305\277o", NULL, FM_KIND_FILE}, {"\305\277f2", NULL, FM_KIND_FILE},
        {"c\305\277v", NULL, FM_KIND_FILE}, {"a\305\277m", NULL, FM_KIND_FILE}, {"\303\237h", NULL, FM_KIND_FILE},
        {"\341\272\236", NULL, FM_KIND_FILE}, {"\305\233h", NULL, FM_KIND_FILE},
        {"SH", "sh", FM_KIND_SCRIPT}, {"lNk", "lnk", FM_KIND_FILE}, {"TiFf", "tiff", FM_KIND_IMAGE}, {"ISO", "iso", FM_KIND_FILE}};
    for (unsigned i = 0; i < sizeof(folded) / sizeof(*folded); i++) {
        int at = type_index(folded[i].ext);
        check_ext(folded[i].ext);
        assert(folded[i].type ? at >= 0 && !strcmp(types[at].ext, folded[i].type) : at < 0);
        char name[32]; snprintf(name, sizeof(name), "x.%s", folded[i].ext);
        struct fm_entry e; memset(&e, 0, sizeof(e)); e.name = name; e.meta.type = FM_FILE;
        assert(fm_kind(&e) == folded[i].kind);
    }
    /* compare(): all ASCII pairs, mixed with non-ASCII neighbours, against the general loop. */
    char a[4], b[4];
    for (unsigned x = 1; x < 128; x++) for (unsigned y = 1; y < 128; y++) {
        a[0] = (char)x; a[1] = 'a'; a[2] = 0; b[0] = (char)y; b[1] = 'A'; b[2] = 0;
        assert(compare(a, b) == slow_compare(a, b)); assert(compare(b, a) == slow_compare(b, a));
        a[1] = 0; b[1] = 0;
        assert(compare(a, b) == slow_compare(a, b));
        checked++;
    }
    static const char *const names[] = {"Readme.TXT", "readme.txt", "\xc3\x80rea", "\xc3\xa0rea", "Alpha", "alphA", "alpha2", "", "Z", "\xc5\x92uvre", "\xc5\x93uvre", "ab\xc3\x80", "ab\xc3\xa0"};
    for (unsigned i = 0; i < sizeof(names) / sizeof(*names); i++) for (unsigned j = 0; j < sizeof(names) / sizeof(*names); j++) {
        assert(compare(names[i], names[j]) == slow_compare(names[i], names[j])); checked++;
    }
    printf("PASS Files type lookup: %u extension and name comparisons equal the original scan\n", checked);
    return 0;
}
