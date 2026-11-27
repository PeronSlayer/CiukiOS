/* tapi32.dll address translation and dialing-location functions:
 * lineTranslateAddress, lineGetTranslateCaps, lineSetCurrentLocation,
 * lineSetTollList, lineGetCountry and lineTranslateDialog (TAPI 2.1).
 * Settings are re-read from the user's registry on every call, so changes
 * made in Control Panel > Telephony apply at once to running programs.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "internal.h"
#include <stddef.h>

static LONG map(int e)
{
    switch (e) {
    case 0: return 0;
    case TC_ECARD: return LINEERR_INVALCARD;
    case TC_ELOCATION: return LINEERR_INVALLOCATION;
    case TC_ECOUNTRY: return LINEERR_INVALCOUNTRYCODE;
    case TC_ENOMEM: return LINEERR_NOMEM;
    case TC_EIO: return LINEERR_OPERATIONFAILED;
    default: return LINEERR_INVALADDRESS;
    }
}
/* hLineApp may be NULL for TAPI 2.x callers (lineTranslateAddress remarks). */
static LONG check_app(HLINEAPP h, DWORD version)
{
    LONG e = tapi_check_version(version);
    if (e) return e;
    if (!h) return version >= 0x00020000u ? 0 : (LONG)LINEERR_INVALAPPHANDLE;
    EnterCriticalSection(&tapi_lock);
    e = tapi_app_get(h) ? 0 : (LONG)LINEERR_INVALAPPHANDLE;
    LeaveCriticalSection(&tapi_lock);
    return e;
}
static struct tc_settings *load(LONG *e)
{
    struct tc_settings *s = tapi_alloc(sizeof(*s));
    if (!s) { *e = LINEERR_NOMEM; return 0; }
    if (tapi_settings_load(s)) { tapi_free(s); *e = LINEERR_INIFILECORRUPT; return 0; }
    *e = 0;
    return s;
}
LONG W32API lineTranslateAddressA(HLINEAPP h, DWORD device, DWORD version, const char *in, DWORD card, DWORD options, LINETRANSLATEOUTPUT *out)
{
    tapi_init_once();
    LONG e = check_app(h, version);
    if (e) return e;
    if (!in) return LINEERR_INVALPOINTER;
    if (options & ~0xfu) return LINEERR_INVALPARAM;
    if ((options & TC_OPT_FORCELOCAL) && (options & TC_OPT_FORCELD)) return LINEERR_INVALPARAM;
    if (h) {
        EnterCriticalSection(&tapi_lock);
        e = device >= tapi_device_count ? (LONG)LINEERR_BADDEVICEID : 0;
        LeaveCriticalSection(&tapi_lock);
        if (e) return e;
    }
    if ((e = tapi_var_check(out, sizeof(*out)))) return e;
    struct tc_settings *s = load(&e);
    if (!s) return e;
    struct tc_translation *t = tapi_alloc(sizeof(*t));
    if (!t) { tapi_free(s); return LINEERR_NOMEM; }
    e = map(tc_translate(s, in, card, options, t));
    if (!e) {
        tapi_var_add(out, &out->dwDialableStringSize, &out->dwDialableStringOffset, t->dialable, tc_len(t->dialable) + 1);
        tapi_var_add(out, &out->dwDisplayableStringSize, &out->dwDisplayableStringOffset, t->displayable, tc_len(t->displayable) + 1);
        out->dwCurrentCountry = t->current_country; out->dwDestCountry = t->dest_country; out->dwTranslateResults = t->results;
    }
    tapi_fill_secret(t, sizeof(*t));
    tapi_free(t); tapi_fill_secret(s, sizeof(*s)); tapi_free(s);
    return e;
}
LONG W32API lineTranslateAddress(HLINEAPP h, DWORD device, DWORD version, const char *in, DWORD card, DWORD options, LINETRANSLATEOUTPUT *out)
{ return lineTranslateAddressA(h, device, version, in, card, options, out); }
LONG W32API lineTranslateAddressW(HLINEAPP h, DWORD device, DWORD version, const WCHAR *in, DWORD card, DWORD options, LINETRANSLATEOUTPUT *out)
{
    char a[TC_ADDRESS];
    if (!in) return LINEERR_INVALPOINTER;
    if (!tapi_wide_to_ansi(in, a, sizeof(a))) return LINEERR_INVALADDRESS;
    LONG e = lineTranslateAddressA(h, device, version, a, card, options, out);
    if (!e) e = tapi_widen(out, sizeof(*out), (const DWORD[]){offsetof(LINETRANSLATEOUTPUT, dwDialableStringSize),
        offsetof(LINETRANSLATEOUTPUT, dwDisplayableStringSize)}, 2);
    return e;
}

static void toll_list(const char *in, char *out, unsigned cap)
{
    /* TAPI toll prefix lists are ",prefix,prefix," */
    tc_copy(out, cap, in[0] ? "," : "");
    if (in[0]) { tc_append(out, cap, in); tc_append(out, cap, ","); }
}
LONG W32API lineGetTranslateCapsA(HLINEAPP h, DWORD version, LINETRANSLATECAPS *caps)
{
    tapi_init_once();
    LONG e = check_app(h, version);
    if (e) return e;
    if ((e = tapi_var_check(caps, sizeof(*caps)))) return e;
    struct tc_settings *s = load(&e);
    if (!s) return e;
    int v2 = version >= 0x00020000u;
    DWORD loc_size = v2 ? sizeof(LINELOCATIONENTRY) : offsetof(LINELOCATIONENTRY, dwCountryID);
    DWORD card_size = v2 ? sizeof(LINECARDENTRY) : offsetof(LINECARDENTRY, dwCardNumberDigits);
    caps->dwNumLocations = s->locations; caps->dwNumCards = s->cards;
    caps->dwCurrentLocationID = tc_current(s)->id;
    caps->dwCurrentPreferredCardID = tc_current(s)->card_id;
    uint8_t *zero = tapi_alloc(loc_size * TC_LOCATIONS + card_size * TC_CARDS + 4);
    if (!zero) { tapi_free(s); return LINEERR_NOMEM; }
    int locs = s->locations ? tapi_var_add(caps, &caps->dwLocationListSize, &caps->dwLocationListOffset, zero, loc_size * s->locations) : 0;
    int cards = s->cards ? tapi_var_add(caps, &caps->dwCardListSize, &caps->dwCardListOffset, zero, card_size * s->cards) : 0;
    tapi_free(zero);
    for (unsigned i = 0; i < s->locations; i++) {
        const struct tc_location *l = &s->location[i];
        LINELOCATIONENTRY tmp; w32_fill(&tmp, 0, sizeof(tmp));
        LINELOCATIONENTRY *x = locs ? (LINELOCATIONENTRY *)((uint8_t *)caps + caps->dwLocationListOffset + i * loc_size) : &tmp;
        const struct tc_country *k = tc_country_by_id(l->country_id);
        char tolls[TC_LIST + 2]; toll_list(l->toll_prefixes, tolls, sizeof(tolls));
        x->dwPermanentLocationID = l->id; x->dwCountryCode = k ? k->code : 1;
        x->dwPreferredCardID = (l->flags & TC_LOC_USE_CARD) ? l->card_id : 0;
        tapi_var_add(caps, &x->dwLocationNameSize, &x->dwLocationNameOffset, l->name, tc_len(l->name) + 1);
        tapi_var_add(caps, &x->dwCityCodeSize, &x->dwCityCodeOffset, l->area, tc_len(l->area) + 1);
        tapi_var_add(caps, &x->dwLocalAccessCodeSize, &x->dwLocalAccessCodeOffset, l->local_access, tc_len(l->local_access) + 1);
        tapi_var_add(caps, &x->dwLongDistanceAccessCodeSize, &x->dwLongDistanceAccessCodeOffset, l->ld_access, tc_len(l->ld_access) + 1);
        tapi_var_add(caps, &x->dwTollPrefixListSize, &x->dwTollPrefixListOffset, tolls, tc_len(tolls) + 1);
        if (v2) {
            x->dwCountryID = l->country_id; x->dwOptions = (l->flags & TC_LOC_PULSE) ? LINELOCATIONOPTION_PULSEDIAL : 0;
            const char *cw = (l->flags & TC_LOC_CANCEL_WAITING) ? l->cancel_waiting : "";
            tapi_var_add(caps, &x->dwCancelCallWaitingSize, &x->dwCancelCallWaitingOffset, cw, tc_len(cw) + 1);
        }
    }
    for (unsigned i = 0; i < s->cards; i++) {
        const struct tc_card *c = &s->card[i];
        LINECARDENTRY tmp; w32_fill(&tmp, 0, sizeof(tmp));
        LINECARDENTRY *x = cards ? (LINECARDENTRY *)((uint8_t *)caps + caps->dwCardListOffset + i * card_size) : &tmp;
        x->dwPermanentCardID = c->id;
        tapi_var_add(caps, &x->dwCardNameSize, &x->dwCardNameOffset, c->name, tc_len(c->name) + 1);
        if (v2) {
            x->dwCardNumberDigits = tc_len(c->number);   /* the number itself is never returned */
            tapi_var_add(caps, &x->dwSameAreaRuleSize, &x->dwSameAreaRuleOffset, c->local, tc_len(c->local) + 1);
            tapi_var_add(caps, &x->dwLongDistanceRuleSize, &x->dwLongDistanceRuleOffset, c->ld, tc_len(c->ld) + 1);
            tapi_var_add(caps, &x->dwInternationalRuleSize, &x->dwInternationalRuleOffset, c->intl, tc_len(c->intl) + 1);
            x->dwOptions = c->flags & (LINECARDOPTION_PREDEFINED | LINECARDOPTION_HIDDEN);
        }
    }
    tapi_fill_secret(s, sizeof(*s)); tapi_free(s);
    return 0;
}
LONG W32API lineGetTranslateCaps(HLINEAPP h, DWORD version, LINETRANSLATECAPS *caps) { return lineGetTranslateCapsA(h, version, caps); }
LONG W32API lineGetTranslateCapsW(HLINEAPP h, DWORD version, LINETRANSLATECAPS *caps)
{
    LONG e = lineGetTranslateCapsA(h, version, caps);
    if (e) return e;   /* not fitting: the widening reports the Unicode upper bound */
    /* convert every string of the entries; the arrays stay in place */
    int v2 = version >= 0x00020000u;
    DWORD loc_size = v2 ? sizeof(LINELOCATIONENTRY) : offsetof(LINELOCATIONENTRY, dwCountryID);
    DWORD card_size = v2 ? sizeof(LINECARDENTRY) : offsetof(LINECARDENTRY, dwCardNumberDigits);
    static const DWORD lf[] = {offsetof(LINELOCATIONENTRY, dwLocationNameSize), offsetof(LINELOCATIONENTRY, dwCityCodeSize),
        offsetof(LINELOCATIONENTRY, dwLocalAccessCodeSize), offsetof(LINELOCATIONENTRY, dwLongDistanceAccessCodeSize),
        offsetof(LINELOCATIONENTRY, dwTollPrefixListSize), offsetof(LINELOCATIONENTRY, dwCancelCallWaitingSize)};
    static const DWORD cf[] = {offsetof(LINECARDENTRY, dwCardNameSize), offsetof(LINECARDENTRY, dwSameAreaRuleSize),
        offsetof(LINECARDENTRY, dwLongDistanceRuleSize), offsetof(LINECARDENTRY, dwInternationalRuleSize)};
    return tapi_widen_entries(caps, caps->dwLocationListOffset, caps->dwNumLocations, loc_size, lf, v2 ? 6 : 5,
                              caps->dwCardListOffset, caps->dwNumCards, card_size, cf, v2 ? 4 : 1);
}
LONG W32API lineSetCurrentLocation(HLINEAPP h, DWORD location)
{
    tapi_init_once();
    EnterCriticalSection(&tapi_lock);
    LONG e = tapi_app_get(h) ? 0 : (LONG)LINEERR_INVALAPPHANDLE;
    LeaveCriticalSection(&tapi_lock);
    if (e) return e;
    struct tc_settings *s = load(&e);
    if (!s) return e;
    if (!tc_location_by_id(s, location)) e = LINEERR_INVALLOCATION;
    else if (s->current_id != location) {
        s->current_id = location;
        if (tapi_settings_save(s)) e = LINEERR_OPERATIONFAILED;
        else tapi_translate_changed();
    }
    tapi_fill_secret(s, sizeof(*s)); tapi_free(s);
    return e;
}
void tapi_translate_changed(void)
{
    EnterCriticalSection(&tapi_lock);
    for (unsigned i = 0; i < TAPI_LINES; i++)
        if (tapi_lines[i].used && (tapi_lines[i].line_states & LINEDEVSTATE_TRANSLATECHANGE))
            tapi_post_line(&tapi_lines[i], LINE_LINEDEVSTATE, LINEDEVSTATE_TRANSLATECHANGE, 0, 0);
    LeaveCriticalSection(&tapi_lock);
}
LONG W32API lineSetTollListA(HLINEAPP h, DWORD device, const char *address, DWORD option)
{
    tapi_init_once();
    EnterCriticalSection(&tapi_lock);
    LONG e = !tapi_app_get(h) ? (LONG)LINEERR_INVALAPPHANDLE : device >= tapi_device_count ? (LONG)LINEERR_BADDEVICEID : 0;
    LeaveCriticalSection(&tapi_lock);
    if (e) return e;
    if (!address) return LINEERR_INVALPOINTER;
    if (option != LINETOLLLISTOPTION_ADD && option != LINETOLLLISTOPTION_REMOVE) return LINEERR_INVALPARAM;
    struct tc_settings *s = load(&e);
    if (!s) return e;
    struct tc_translation *t = tapi_alloc(sizeof(*t));
    struct tc_location *l = (struct tc_location *)tc_current(s);
    /* the prefix is the first three digits of the canonical subscriber number */
    char prefix[4] = {0}; unsigned n = 0;
    const char *p = address;
    if (*p != '+') e = LINEERR_INVALADDRESS;
    else {
        while (*p && *p != ')') p++;
        if (*p) p++;
        for (; *p && n < 3; p++) if (*p >= '0' && *p <= '9') prefix[n++] = *p;
        if (n < 3) e = LINEERR_INVALADDRESS;
    }
    if (!e && t && tc_translate(s, address, 0, 0, t)) e = LINEERR_INVALADDRESS;
    if (!e) {
        char list[TC_LIST]; list[0] = 0;
        const char *q = l->toll_prefixes; int found = 0;
        while (*q) {
            const char *end = q; while (*end && *end != ',') end++;
            char item[16]; unsigned k = 0;
            for (const char *x = q; x < end && k + 1 < sizeof(item); x++) item[k++] = *x;
            item[k] = 0;
            if (tc_equal_nocase(item, prefix)) found = 1;
            else if (item[0]) { if (list[0]) tc_append(list, sizeof(list), ","); tc_append(list, sizeof(list), item); }
            q = *end ? end + 1 : end;
        }
        if (option == LINETOLLLISTOPTION_ADD) {
            if (tc_len(list) + 5 >= sizeof(list)) e = LINEERR_NOMEM;
            else { if (list[0]) tc_append(list, sizeof(list), ","); tc_append(list, sizeof(list), prefix); }
        }
        (void)found;
        if (!e) { tc_copy(l->toll_prefixes, sizeof(l->toll_prefixes), list); if (tapi_settings_save(s)) e = LINEERR_OPERATIONFAILED; else tapi_translate_changed(); }
    }
    tapi_free(t); tapi_fill_secret(s, sizeof(*s)); tapi_free(s);
    return e;
}
LONG W32API lineSetTollList(HLINEAPP h, DWORD device, const char *address, DWORD option) { return lineSetTollListA(h, device, address, option); }

LONG W32API lineGetCountryA(DWORD id, DWORD version, LINECOUNTRYLIST *list)
{
    tapi_init_once();
    LONG e = tapi_check_version(version);
    if (e) return e;
    if (id && !tc_country_by_id(id)) return LINEERR_INVALCOUNTRYCODE;
    if ((e = tapi_var_check(list, sizeof(*list)))) return e;
    unsigned count = id ? 1 : tc_country_count();
    uint8_t *zero = tapi_alloc(sizeof(LINECOUNTRYENTRY) * count);
    if (!zero) return LINEERR_NOMEM;
    w32_fill(zero, 0, sizeof(LINECOUNTRYENTRY) * count);
    int fit = tapi_var_add(list, &list->dwCountryListSize, &list->dwCountryListOffset, zero, sizeof(LINECOUNTRYENTRY) * count);
    tapi_free(zero);
    list->dwNumCountries = count;
    for (unsigned i = 0, at = 0; i < tc_country_count() && at < count; i++) {
        const struct tc_country *k = tc_country_at(i);
        if (id && k->id != id) continue;
        LINECOUNTRYENTRY tmp; w32_fill(&tmp, 0, sizeof(tmp));
        LINECOUNTRYENTRY *x = fit ? (LINECOUNTRYENTRY *)((uint8_t *)list + list->dwCountryListOffset) + at : &tmp;
        x->dwCountryID = k->id; x->dwCountryCode = k->code;
        const struct tc_country *next = tc_country_at(i + 1);
        x->dwNextCountryID = next ? next->id : 0;
        tapi_var_add(list, &x->dwCountryNameSize, &x->dwCountryNameOffset, k->name, tc_len(k->name) + 1);
        tapi_var_add(list, &x->dwSameAreaRuleSize, &x->dwSameAreaRuleOffset, k->same, tc_len(k->same) + 1);
        tapi_var_add(list, &x->dwLongDistanceRuleSize, &x->dwLongDistanceRuleOffset, k->ld, tc_len(k->ld) + 1);
        tapi_var_add(list, &x->dwInternationalRuleSize, &x->dwInternationalRuleOffset, k->intl, tc_len(k->intl) + 1);
        at++;
    }
    return 0;
}
LONG W32API lineGetCountry(DWORD id, DWORD version, LINECOUNTRYLIST *list) { return lineGetCountryA(id, version, list); }
LONG W32API lineGetCountryW(DWORD id, DWORD version, LINECOUNTRYLIST *list)
{
    LONG e = lineGetCountryA(id, version, list);
    if (e) return e;   /* not fitting: the widening reports the Unicode upper bound */
    static const DWORD f[] = {offsetof(LINECOUNTRYENTRY, dwCountryNameSize), offsetof(LINECOUNTRYENTRY, dwSameAreaRuleSize),
        offsetof(LINECOUNTRYENTRY, dwLongDistanceRuleSize), offsetof(LINECOUNTRYENTRY, dwInternationalRuleSize)};
    return tapi_widen_entries(list, list->dwCountryListOffset, list->dwNumCountries, sizeof(LINECOUNTRYENTRY), f, 4, 0, 0, 0, 0, 0);
}
LONG W32API lineTranslateDialogA(HLINEAPP h, DWORD device, DWORD version, HWND owner, const char *address)
{
    tapi_init_once();
    LONG e = check_app(h, version);
    if (e) return e;
    if (h) {
        EnterCriticalSection(&tapi_lock);
        e = device >= tapi_device_count && tapi_device_count ? (LONG)LINEERR_BADDEVICEID : 0;
        LeaveCriticalSection(&tapi_lock);
        if (e) return e;
    }
    if (address && w32_strlen(address) >= TC_ADDRESS) return LINEERR_INVALADDRESS;
    return tapi_dialing_dialog(owner, address, 0);
}
LONG W32API lineTranslateDialog(HLINEAPP h, DWORD device, DWORD version, HWND owner, const char *address)
{ return lineTranslateDialogA(h, device, version, owner, address); }
LONG W32API lineTranslateDialogW(HLINEAPP h, DWORD device, DWORD version, HWND owner, const WCHAR *address)
{
    char a[TC_ADDRESS];
    if (address && !tapi_wide_to_ansi(address, a, sizeof(a))) return LINEERR_INVALADDRESS;
    return lineTranslateDialogA(h, device, version, owner, address ? a : 0);
}
