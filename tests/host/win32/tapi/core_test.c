/* Telephony core: locations/cards storage, dialing-rule translation, Phone
 * Dialer number conversion, Unimodem modem keys, modem INF installation and
 * the AT conversation against the simulated modem.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "../../../../sdk/win32/tapi32/core.h"
#include "memreg.h"
#include "modem_fixture.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static struct memreg *reg;
static struct tc_registry r;

static void expect_translate(struct tc_settings *s, const char *in, uint32_t options, const char *dialable, uint32_t results)
{
    struct tc_translation t;
    int e = tc_translate(s, in, 0, options, &t);
    if (e || strcmp(t.dialable, dialable) || (results && t.results != results)) {
        fprintf(stderr, "translate %s: e=%d dialable=%s results=%#x (want %s %#x)\n", in, e, t.dialable, t.results, dialable, results);
        abort();
    }
}
static struct tc_location *loc0(struct tc_settings *s) { return (struct tc_location *)tc_current(s); }

static void test_countries(void)
{
    assert(tc_country_count() >= 50);
    const struct tc_country *us = tc_country_by_id(1);
    assert(us && us->code == 1 && !strcmp(us->ld, "1FG") && !strcmp(us->intl, "011EFG"));
    assert(tc_country_by_id(2)->code == 1);
    assert(tc_country_by_code(39) && !strcmp(tc_country_by_code(39)->same, "FG"));
    assert(!strcmp(tc_country_by_code(49)->ld, "0FG"));
    assert(tc_country_from_lcid(0x0410) == 39 && tc_country_from_lcid(0x0407) == 49 && tc_country_from_lcid(0x9999) == 1);
    for (unsigned i = 0; i < tc_country_count(); i++) {
        const struct tc_country *c = tc_country_at(i);
        assert(tc_rule_valid(c->same) && tc_rule_valid(c->ld) && tc_rule_valid(c->intl) && c->name[0]);
        for (unsigned k = 0; k < i; k++) assert(tc_country_at(k)->id != c->id);
    }
    puts("PASS countries: TAPI rule table, E.164 prefixes, LCID mapping");
}

static void test_store(void)
{
    struct tc_settings *s = calloc(1, sizeof(*s)), *back = calloc(1, sizeof(*back));
    /* empty registry: default location for the regional country */
    assert(!tc_load(&r, s, 39));
    assert(s->locations == 1 && s->current_id == 1 && tc_current(s)->country_id == 39 && !strcmp(tc_current(s)->name, "Default Location"));
    /* HKLM machine location seeds a user without locations */
    memreg_set(reg, TC_HKLM, TC_KEY_LOCATIONS "\\Location4", "Name", TC_REG_SZ, "Office", 7);
    uint32_t v = 44; memreg_set(reg, TC_HKLM, TC_KEY_LOCATIONS "\\Location4", "Country", TC_REG_DWORD, &v, 4);
    memreg_set(reg, TC_HKLM, TC_KEY_LOCATIONS "\\Location4", "AreaCode", TC_REG_SZ, "20", 3);
    assert(!tc_load(&r, s, 1) && s->locations == 1 && s->location[0].id == 4 && s->location[0].country_id == 44 && s->current_id == 4);
    /* per-user edits go to HKCU only */
    uint32_t home = 0, card = 0;
    assert(!tc_location_add(s, "Home", &home) && home == 5);
    assert(tc_location_add(s, "home", 0) == TC_EINVAL);   /* names are unique, case-insensitively */
    struct tc_location *h = tc_location_by_id(s, home);
    strcpy(h->area, "425"); h->country_id = 1; strcpy(h->local_access, "9"); strcpy(h->ld_access, "8");
    strcpy(h->cancel_waiting, "*70,"); h->flags = TC_LOC_PULSE | TC_LOC_CANCEL_WAITING;
    assert(!tc_card_add(s, "Office card", &card) && card == 1);
    struct tc_card *c = tc_card_by_id(s, card);
    strcpy(c->number, "123456789");
    h->card_id = card; h->flags |= TC_LOC_USE_CARD;
    s->current_id = home;
    assert(!tc_save(&r, s));
    assert(memreg_key_exists(reg, TC_HKCU, TC_KEY_LOCATIONS "\\Location5") && memreg_key_exists(reg, TC_HKCU, TC_KEY_CARDS "\\Card1"));
    char name[64]; uint32_t type, size = sizeof(name);
    assert(!memreg_get(reg, TC_HKCU, TC_KEY_LOCATIONS "\\Location5", "OutsideAccess", &type, name, &size) && type == TC_REG_SZ && !strncmp(name, "9", size));
    size = 4; assert(!memreg_get(reg, TC_HKCU, TC_KEY_LOCATIONS, "CurrentID", &type, &v, &size) && v == home);
    assert(memreg_key_exists(reg, TC_HKLM, TC_KEY_LOCATIONS "\\Location4"));   /* machine copy untouched */
    assert(!tc_load(&r, back, 1));
    assert(back->locations == 2 && back->current_id == home && back->cards == 1);
    const struct tc_location *b = tc_current(back);
    assert(!strcmp(b->name, "Home") && !strcmp(b->area, "425") && b->flags == (TC_LOC_PULSE | TC_LOC_CANCEL_WAITING | TC_LOC_USE_CARD) && b->card_id == card);
    assert(!strcmp(back->card[0].number, "123456789") && !strcmp(back->card[0].ld, "0FG$H"));
    /* removing replaces the stored set; the last location cannot go */
    assert(!tc_location_remove(back, 4) && back->locations == 1);
    assert(tc_location_remove(back, home) == TC_EINVAL);
    assert(!tc_card_remove(back, card) && !back->location[0].card_id && !(back->location[0].flags & TC_LOC_USE_CARD));
    assert(!tc_save(&r, back));
    assert(!memreg_key_exists(reg, TC_HKCU, TC_KEY_LOCATIONS "\\Location4") && !memreg_key_exists(reg, TC_HKCU, TC_KEY_CARDS "\\Card1"));
    /* corrupt per-user entries are skipped, never trusted */
    memreg_set(reg, TC_HKCU, TC_KEY_LOCATIONS "\\Location9", "Name", TC_REG_SZ, "Bad", 4);
    memreg_set(reg, TC_HKCU, TC_KEY_LOCATIONS "\\Location9", "AreaCode", TC_REG_SZ, "4;ATH", 6);
    assert(!tc_load(&r, s, 1) && s->locations == 1 && !tc_location_by_id(s, 9));
    /* invalid edits are refused before anything is written */
    strcpy(loc0(s)->local_access, "9;ATZ");
    assert(tc_save(&r, s) == TC_ELOCATION);
    free(s); free(back);
    puts("PASS store: per-user HKCU locations/cards, HKLM seed, Wine/Windows value names, validation");
}

static void test_translate(void)
{
    struct tc_settings *s = calloc(1, sizeof(*s));
    tc_defaults(s, 1);
    struct tc_location *l = loc0(s);
    strcpy(l->area, "425"); strcpy(l->local_access, "9"); strcpy(l->ld_access, "9");
    expect_translate(s, "+1 (425) 882-8080", 0, "T98828080", TC_RES_CANONICAL | TC_RES_LOCAL);
    expect_translate(s, "+1 (206) 555-1212", 0, "T912065551212", TC_RES_CANONICAL | TC_RES_LONGDISTANCE);
    expect_translate(s, "+44 (20) 7946 0000", 0, "T9011442079460000", TC_RES_CANONICAL | TC_RES_INTERNATIONAL);
    expect_translate(s, "+44207946", 0, "T901144207946", TC_RES_CANONICAL | TC_RES_INTERNATIONAL);
    expect_translate(s, "+1 (425) 882-8080", TC_OPT_FORCELD, "T914258828080", 0);
    expect_translate(s, "+1 (425) 882-8080|1234^Ciuki", 0, "T98828080|1234^Ciuki", 0);
    expect_translate(s, "5551212", 0, "5551212", 0);   /* non-canonical: unchanged */
    struct tc_translation t;
    assert(tc_translate(s, "+", 0, 0, &t) == TC_EADDRESS && tc_translate(s, "+1 (425 1234", 0, 0, &t) == TC_EADDRESS);
    assert(tc_translate(s, "+1 (425) 12;34", 0, 0, &t) == TC_EADDRESS);
    /* call waiting, pulse and area code rules */
    strcpy(l->cancel_waiting, "*70,"); l->flags = TC_LOC_CANCEL_WAITING | TC_LOC_PULSE;
    expect_translate(s, "+1 (425) 882-8080", 0, "P*70,98828080", 0);
    l->flags = 0;
    expect_translate(s, "+1 (425) 882-8080", TC_OPT_CANCELCALLWAITING, "T*70,98828080", 0);
    strcpy(l->toll_prefixes, "555,882");
    expect_translate(s, "+1 (425) 882-8080", 0, "T914258828080", TC_RES_CANONICAL | TC_RES_LONGDISTANCE | TC_RES_INTOLLLIST);
    expect_translate(s, "+1 (425) 703-8080", 0, "T97038080", TC_RES_CANONICAL | TC_RES_LOCAL | TC_RES_NOTINTOLLLIST);
    l->toll_prefixes[0] = 0; strcpy(l->no_ld_areas, "206,253");
    expect_translate(s, "+1 (206) 555-1212", 0, "T92065551212", TC_RES_CANONICAL | TC_RES_LOCAL);
    l->flags = TC_LOC_ALWAYS_AREA;
    expect_translate(s, "+1 (425) 882-8080", 0, "T94258828080", TC_RES_CANONICAL | TC_RES_LOCAL);
    l->flags = 0; l->no_ld_areas[0] = 0;
    /* calling card: rule, masked number, override and missing card */
    uint32_t card;
    assert(!tc_card_add(s, "Travel", &card));
    struct tc_card *c = tc_card_by_id(s, card);
    strcpy(c->number, "4455667788"); strcpy(c->ld, "18005550000W1FG$H");
    l->card_id = card; l->flags = TC_LOC_USE_CARD;
    assert(!tc_translate(s, "+1 (206) 555-1212", 0, 0, &t));
    assert(!strcmp(t.dialable, "T918005550000W12065551212$4455667788"));
    assert(strstr(t.displayable, "[Travel]") && !strstr(t.displayable, "4455667788"));
    assert(t.results == (TC_RES_CANONICAL | TC_RES_LONGDISTANCE | TC_RES_DIALBILLING | TC_RES_DIALDIALTONE));
    assert(!tc_translate(s, "+1 (206) 555-1212", 0, TC_OPT_CARDOVERRIDE, &t) && !strcmp(t.dialable, "T912065551212"));
    assert(tc_translate(s, "+1 (206) 555-1212", 77, TC_OPT_CARDOVERRIDE, &t) == TC_ECARD);
    l->flags = 0;
    /* Italy: closed numbering plan, area dialed also locally */
    tc_defaults(s, 39); l = loc0(s); strcpy(l->area, "06");
    expect_translate(s, "+39 (06) 1234567", 0, "T061234567", TC_RES_CANONICAL | TC_RES_LOCAL);
    expect_translate(s, "+39 (02) 7654321", 0, "T027654321", TC_RES_CANONICAL | TC_RES_LONGDISTANCE);
    expect_translate(s, "+39 061234567", 0, "T061234567", 0);
    expect_translate(s, "+1 (425) 882-8080", 0, "T0014258828080", TC_RES_CANONICAL | TC_RES_INTERNATIONAL);
    /* Germany: trunk prefix 0 */
    tc_defaults(s, 49); l = loc0(s); strcpy(l->area, "30");
    expect_translate(s, "+49 (30) 1234567", 0, "T1234567", TC_RES_CANONICAL | TC_RES_LOCAL);
    expect_translate(s, "+49 (89) 123456", 0, "T089123456", TC_RES_CANONICAL | TC_RES_LONGDISTANCE);
    /* the injection guard of the modem dial string */
    char d[64];
    assert(tc_dial_digits("T9,(425) 882-8080", d, sizeof(d)) == 0 && !strcmp(d, "T9,4258828080"));
    assert(tc_dial_digits("555;ATH", d, sizeof(d)) == TC_EADDRESS && tc_dial_digits("555\rATZ", d, sizeof(d)) == 0 && !strcmp(d, "555"));
    assert(tc_dial_digits("12|sub^name", d, sizeof(d)) == 0 && !strcmp(d, "12"));
    free(s);
    puts("PASS translate: canonical parsing, local/LD/international rules, toll list, area code rules, cards, pulse, call waiting");
}

static void expect_canonical(struct tc_settings *s, const char *typed, const char *want)
{
    char out[128]; int e = tc_canonical(s, typed, out, sizeof(out));
    if (e || strcmp(out, want)) { fprintf(stderr, "canonical %s -> %s (%d), want %s\n", typed, out, e, want); abort(); }
}
static void test_canonical(void)
{
    struct tc_settings *s = calloc(1, sizeof(*s));
    tc_defaults(s, 1); strcpy(loc0(s)->area, "425");
    expect_canonical(s, "882-8080", "+1 (425) 8828080");
    expect_canonical(s, "(206) 555-1212", "+1 (206) 5551212");
    expect_canonical(s, "1 206 555 1212", "+1 (206) 5551212");
    expect_canonical(s, "011 44 20 7946 0000", "+44 2079460000");
    expect_canonical(s, "911", "911");
    expect_canonical(s, "+1 (425) 882-8080", "+1 (425) 882-8080");
    expect_canonical(s, "*69", "*69");
    char out[64]; assert(tc_canonical(s, "55;5", out, sizeof(out)) == TC_EADDRESS);
    tc_defaults(s, 49); strcpy(loc0(s)->area, "30");
    expect_canonical(s, "089 1234", "+49 891234");
    expect_canonical(s, "1234567", "+49 (30) 1234567");
    expect_canonical(s, "030 1234567", "+49 (30) 1234567");
    expect_canonical(s, "00 39 06 1234567", "+39 061234567");
    tc_defaults(s, 39); strcpy(loc0(s)->area, "06");
    expect_canonical(s, "06 1234567", "+39 061234567");
    struct tc_translation t;
    assert(!tc_translate(s, "+39 061234567", 0, 0, &t) && !strcmp(t.dialable, "T061234567"));
    free(s);
    puts("PASS canonical: Phone Dialer numbers become canonical addresses for the current location");
}

static const char inf_text[] =
    "; authored test INF in the Unimodem format\r\n"
    "[Version]\r\nSignature=\"$CHICAGO$\"\r\nClass=Modem\r\nProvider=%Mfg%\r\n\r\n"
    "[Manufacturer]\r\n%Mfg% = Models\r\n\r\n"
    "[Models]\r\n%Modem1% = Modem1, UNIMODEM1234\r\n%Modem2% = Modem2, UNIMODEM5678\r\n\r\n"
    "[Modem1]\r\nAddReg=All, Modem1.AddReg\r\n\r\n"
    "[Modem2.NT]\r\nAddReg=All\r\n\r\n"
    "[All]\r\n"
    "HKR,, Properties, 1, 80,01,00,00, ff,00,00,00, ff,00,00,00, 07,00,00,00, 0f,00,00,00, f7,03,00,00, 00,c2,01,00, C0,DA,00,00\r\n"
    "HKR,, Default, 1, 3c,00,00,00, 08,07,00,00, 00,00,00,00, 01,00,00,00, 13,01,00,00\r\n"
    "HKR, Init, 1,, \"AT<cr>\"\r\n"
    "HKR, Init, 2,, \"AT&FE0&C1&D2&K3V1W3S0=0<cr>\"\r\n"
    "HKR, Hangup, 1,, \"ATH<cr>\"\r\nHKR, Answer, 1,, \"ATA<cr>\"\r\nHKR,, Reset,, \"AT&F<cr>\"\r\n"
    "HKR, Settings, Prefix,, \"AT\"\r\nHKR, Settings, Terminator,, \"<cr>\"\r\nHKR, Settings, DialPrefix,, \"D\"\r\n"
    "HKR, Settings, DialSuffix,, \"\"\r\nHKR, Settings, Tone,, \"T\"\r\nHKR, Settings, Pulse,, \"P\"\r\n"
    "HKR, Settings, SpeakerVolume_Low,, \"L1\"\r\nHKR, Settings, SpeakerVolume_Med,, \"L2\"\r\nHKR, Settings, SpeakerVolume_High,, \"L3\"\r\n"
    "HKR, Settings, SpeakerMode_Off,, \"M0\"\r\nHKR, Settings, SpeakerMode_Dial,, \"M1\"\r\n"
    "HKR, Settings, FlowControl_Off,, \"&K0\"\r\nHKR, Settings, FlowControl_Hard,, \"&K3\"\r\n"
    "HKR, Settings, ErrorControl_Off,, \"\\N0\"\r\nHKR, Settings, ErrorControl_On,, \"\\N3\"\r\n"
    "HKR, Settings, Compression_Off,, \"%%C0\"\r\nHKR, Settings, Compression_On,, \"%%C3\"\r\n"
    "HKR, Settings, Blind_Off,, \"X4\"\r\nHKR, Settings, Blind_On,, \"X1\"\r\n"
    "HKR, Settings, CallSetupFailTimer,, \"S7=<#>\"\r\nHKR, Settings, InactivityTimeout,, \"S30=<#>\"\r\n"
    "HKR, Responses, \"<cr><lf>OK<cr><lf>\", 1, 00, 00, 00,00,00,00, 00,00,00,00\r\n"
    "HKR, Responses, \"<cr><lf>CONNECT 33600/REL<cr><lf>\", 1, 02, 02, 40,83,00,00, 00,00,00,00\r\n"
    "HKR, Responses, \"<cr><lf>LINE IN USE<cr><lf>\", 1, 05, 00, 00,00,00,00, 00,00,00,00\r\n\r\n"
    "[Modem1.AddReg]\r\nHKR,, FriendlyName,, %Modem1%\r\n\r\n"
    "[Strings]\r\nMfg = \"Ciuki Test Modems\"\r\nModem1 = \"Ciuki 56K Data Fax\"\r\nModem2 = \"Ciuki NT-only Modem\"\r\n";

static void test_modems(void)
{
    struct tc_modem m = {0}, back, list[TC_MODEMS];
    strcpy(m.port, "COM2");
    assert(!tc_modem_new_key(&r, m.key) && !strcmp(m.key, "0000"));
    tc_modem_standard(&m, 33600);
    assert(!strcmp(m.name, "Standard 33600 bps Modem") && m.max_dte == 115200 && m.baud == 57600);
    assert(!tc_modem_save(&r, &m));
    assert(memreg_key_exists(reg, TC_HKLM, TC_KEY_MODEMS "\\0000\\Init") && memreg_key_exists(reg, TC_HKLM, TC_KEY_MODEMS "\\0000\\Settings"));
    assert(!tc_modem_load(&r, "0000", &back) && !strcmp(back.port, "COM2") && back.inits == 2 && back.call_setup_fail == 60 &&
           back.options == m.options && back.max_dce == 33600 && !strcmp(back.settings[TC_SET_BLIND_ON], "X3"));
    struct tc_modem bad = back; strcpy(bad.extra, "&C1;H");
    assert(tc_modem_save(&r, &bad) == TC_EINVAL);
    bad = back; strcpy(bad.port, "LPT1"); assert(tc_modem_save(&r, &bad) == TC_EINVAL);
    /* Have Disk: models, AddReg into the class key, .NT fallback */
    char names[8][TC_NAME];
    assert(tc_inf_models(inf_text, sizeof(inf_text) - 1, names, 8) == 2);
    assert(!strcmp(names[0], "Ciuki 56K Data Fax") && !strcmp(names[1], "Ciuki NT-only Modem"));
    struct tc_modem inf = {0}; strcpy(inf.port, "COM1");
    assert(!tc_modem_new_key(&r, inf.key) && !strcmp(inf.key, "0001"));
    assert(!tc_inf_install(inf_text, sizeof(inf_text) - 1, 0, &inf));
    assert(!strcmp(inf.name, "Ciuki 56K Data Fax") && !strcmp(inf.manufacturer, "Ciuki Test Modems") && inf.inits == 2);
    assert(!strcmp(inf.init[1], "AT&FE0&C1&D2&K3V1W3S0=0<cr>") && !strcmp(inf.settings[TC_SET_COMP_ON], "%C3"));
    assert(inf.max_dte == 115200 && inf.max_dce == 56000 && inf.call_setup_fail == 60 && inf.options == 0x113 && inf.responses == 3);
    assert(!strcmp(inf.port, "COM1") && !strcmp(inf.key, "0001"));
    assert(!tc_modem_save(&r, &inf));
    struct tc_modem nt = {0}; strcpy(nt.port, "COM3"); strcpy(nt.key, "0002");
    assert(!tc_inf_install(inf_text, sizeof(inf_text) - 1, 1, &nt) && nt.inits == 2);
    assert(tc_inf_install("[Version]\r\nClass=Net\r\n", 22, 0, &nt) == TC_EINVAL);
    assert(tc_modem_list(&r, list, TC_MODEMS) == 2 && !strcmp(list[0].key, "0000") && !strcmp(list[1].key, "0001"));
    assert(list[1].responses == 3);
    struct tc_connect c = {0};
    assert(tc_classify(&list[1], "LINE IN USE", &c) == TC_MSS_NODIALTONE);
    assert(tc_classify(&list[1], "CONNECT 33600/REL", &c) == TC_MSS_CONNECT && c.dce == 33600 && c.options == TC_MDM_ERROR_CONTROL);
    assert(tc_classify(&list[0], "CONNECT 26400/LAPM/V42BIS", &c) == TC_MSS_CONNECT && c.dce == 26400 && c.options == (TC_MDM_ERROR_CONTROL | TC_MDM_COMPRESSION));
    assert(tc_classify(&list[0], "CARRIER 26400", &c) < 0 && tc_classify(&list[0], "NO DIAL TONE", 0) == TC_MSS_NODIALTONE);
    assert(!tc_modem_remove(&r, "0001") && tc_modem_list(&r, list, TC_MODEMS) == 1);
    /* continuation lines join ("\\" at the end); a crafted Have Disk INF
     * with 200000 of them must not exhaust the stack (review fix 8) */
    static const char joined[] = "[Version]\r\nClass=\\\r\n  Modem\r\n[Manufacturer]\r\nMaker = \\\r\nModels\r\n[Models]\r\n\"Joined \\\r\nModem\" = Install\r\n";
    assert(tc_inf_models(joined, sizeof(joined) - 1, names, 8) == 1 && !strcmp(names[0], "Joined Modem"));
    size_t big = 200000 * 3 + 64; char *crafted = malloc(big); size_t at = 0;
    at += (size_t)sprintf(crafted, "[Version]\nClass=Modem\n[Manufacturer]\nM = ");
    for (unsigned i = 0; i < 200000; i++) { crafted[at++] = 'x'; crafted[at++] = '\\'; crafted[at++] = '\n'; }
    assert(tc_inf_models(crafted, (unsigned)at, names, 8) == TC_ENOENT);
    free(crafted);
    puts("PASS modems: Unimodem class keys, Standard Modem Types, Have Disk INF install, response table");
}

/* ---- AT conversation against the fixture ----------------------------- */
struct io_state { struct fake_modem *m; char pending[512]; size_t used; int cancel_after; unsigned reads; char log[8192]; unsigned stages; };
static int io_write(void *c, const char *s, unsigned n) { fm_write(((struct io_state *)c)->m, s, n); return (int)n; }
static int io_read_line(void *c, char *out, unsigned cap, uint32_t timeout)
{
    struct io_state *s = c; (void)timeout;
    s->reads++;
    for (;;) {
        for (size_t i = 0; i < s->used; i++) if (s->pending[i] == '\r' || s->pending[i] == '\n') {
            size_t n = i < cap - 1 ? i : cap - 1;
            memcpy(out, s->pending, n); out[n] = 0;
            memmove(s->pending, s->pending + i + 1, s->used - i - 1); s->used -= i + 1;
            if (n) return 1;
            i = (size_t)-1;
        }
        size_t got = fm_read(s->m, s->pending + s->used, sizeof(s->pending) - s->used, 0);
        if (!got) return 0;   /* virtual time: the slice elapses at once */
        s->used += got;
    }
}
static int io_cancelled(void *c) { struct io_state *s = c; return s->cancel_after >= 0 && s->reads >= (unsigned)s->cancel_after; }
static int io_dtr(void *c, int on) { fm_dtr(((struct io_state *)c)->m, on); return 0; }
static void io_log(void *c, int out, const char *t) { struct io_state *s = c; strncat(s->log, out ? "> " : "< ", sizeof(s->log) - strlen(s->log) - 1); strncat(s->log, t, sizeof(s->log) - strlen(s->log) - 1); strncat(s->log, "\n", sizeof(s->log) - strlen(s->log) - 1); }
static void io_progress(void *c, unsigned st) { ((struct io_state *)c)->stages |= 1u << st; }
static void io_sleep(void *c, uint32_t ms) { (void)c; (void)ms; }
static struct tc_io make_io(struct io_state *s)
{
    struct tc_io io = {s, io_write, io_read_line, io_cancelled, io_dtr, io_log, io_progress, io_sleep};
    return io;
}
static void test_conversation(void)
{
    struct tc_modem m = {0}; strcpy(m.port, "COM2"); strcpy(m.key, "0000");
    tc_modem_standard(&m, 56000);
    char buf[128];
    assert(tc_build_init(&m, 1, buf, sizeof(buf)) > 0 && !strcmp(buf, "AT &F E0 V1 &D2 &C1 S0=0\r"));
    assert(tc_build_settings(&m, buf, sizeof(buf)) > 0 && !strcmp(buf, "ATX4L2M1&K3B1S7=60\r"));
    m.options |= TC_MDM_BLIND_DIAL | TC_MDM_CCITT_OVERRIDE; m.volume = 0; m.speaker_mode = 0;
    assert(tc_build_settings(&m, buf, sizeof(buf)) > 0 && !strcmp(buf, "ATX3L0M0&K3B0S7=60\r"));
    m.options &= ~(TC_MDM_BLIND_DIAL | TC_MDM_CCITT_OVERRIDE); m.volume = 1; m.speaker_mode = 1;
    const char *longnum = "T12345678901234567890123456789012345678901234567890";
    assert(tc_build_dial(&m, longnum, 0, 0, buf, sizeof(buf)) == 1 && buf[strlen(buf) - 2] == ';');
    assert(tc_build_dial(&m, longnum, 0, 1, buf, sizeof(buf)) == 0 && !strcmp(buf, "ATD01234567890\r"));
    assert(tc_build_dial(&m, "T5551212", 1, 0, buf, sizeof(buf)) == 0 && !strcmp(buf, "ATDT5551212;\r"));

    struct io_state st = {.cancel_after = -1}; st.m = fm_new();
    struct tc_io io = make_io(&st);
    struct tc_connect c;
    assert(tc_modem_dial(&m, &io, "T9,(425) 882-8080", 0, &c) == TC_CALL_OK);
    assert(c.dce == 28800 && c.options == (TC_MDM_ERROR_CONTROL | TC_MDM_COMPRESSION) && fm_online(st.m));
    assert(fm_saw(st.m, "AT &F E0 V1 &D2 &C1 S0=0") && fm_saw(st.m, "ATX4L2M1&K3B1S7=60") && fm_saw(st.m, "ATDT9,4258828080"));
    assert(st.stages == ((1u << TC_STAGE_INIT) | (1u << TC_STAGE_DIALTONE) | (1u << TC_STAGE_DIALING) | (1u << TC_STAGE_PROCEEDING) | (1u << TC_STAGE_CONNECTED)));
    assert(strstr(st.log, "> ATDT9,4258828080") && strstr(st.log, "< CONNECT 28800"));
    assert(tc_modem_hangup(&m, &io) == TC_CALL_OK && !fm_online(st.m) && fm_dtr_drops(st.m) == 1 && fm_saw(st.m, "ATH"));
    /* failures */
    static const struct { int outcome, want; } fail[] = {
        {FM_OUTCOME_BUSY, TC_CALL_BUSY}, {FM_OUTCOME_NOANSWER, TC_CALL_NOANSWER},
        {FM_OUTCOME_NODIALTONE, TC_CALL_NODIALTONE}, {FM_OUTCOME_NOCARRIER, TC_CALL_NOCARRIER}, {FM_OUTCOME_SILENT, TC_CALL_TIMEOUT}};
    for (unsigned i = 0; i < 5; i++) {
        fm_outcome(st.m, fail[i].outcome, 0);
        int e = tc_modem_dial(&m, &io, "T5551212", 0, &c);
        if (e != fail[i].want) { fprintf(stderr, "outcome %d: %d\n", fail[i].outcome, e); abort(); }
    }
    assert(!fm_offhook(st.m));   /* the timed-out dial was aborted by a character */
    /* voice call: ';' returns to command state, the handset carries the call */
    fm_outcome(st.m, FM_OUTCOME_CONNECT, 0);
    assert(tc_modem_dial(&m, &io, "T5551212", 1, &c) == TC_CALL_OK && fm_offhook(st.m) && !fm_online(st.m) && !strcmp(c.text, "VOICE"));
    assert(!strcmp(fm_last_dial(st.m), "T5551212;"));
    assert(tc_modem_hangup(&m, &io) == TC_CALL_OK && !fm_offhook(st.m));
    /* long numbers in 40-digit parts */
    assert(tc_modem_dial(&m, &io, longnum, 0, &c) == TC_CALL_OK && !strcmp(fm_last_dial(st.m), "01234567890"));
    tc_modem_hangup(&m, &io);
    /* extra settings refused by the modem abort the call */
    strcpy(m.extra, "&Q5"); fm_reject(st.m, "&Q5");
    assert(tc_modem_dial(&m, &io, "T5551212", 0, &c) == TC_CALL_ERROR);
    fm_reject(st.m, 0); m.extra[0] = 0;
    /* a numeric-mode modem (V0) still talks: init switches it to verbose */
    fm_numeric(st.m, 1);
    assert(tc_modem_dial(&m, &io, "T5551212", 0, &c) == TC_CALL_OK);
    tc_modem_hangup(&m, &io);
    /* cancellation while waiting */
    fm_outcome(st.m, FM_OUTCOME_SILENT, 0); st.reads = 0; st.cancel_after = 12;
    assert(tc_modem_dial(&m, &io, "T5551212", 0, &c) == TC_CALL_CANCELLED);
    st.cancel_after = -1; fm_outcome(st.m, FM_OUTCOME_CONNECT, 0);
    /* answer and monitor */
    assert(tc_modem_monitor(&m, &io) == TC_CALL_OK && fm_saw(st.m, "ATS0=0"));
    fm_ring(st.m);
    char line[64]; assert(io_read_line(&st, line, sizeof(line), 0) == 1 && tc_classify(&m, line, 0) == TC_MSS_RING);
    assert(tc_modem_answer(&m, &io, &c) == TC_CALL_OK && fm_online(st.m) && c.dce == 28800);
    tc_modem_hangup(&m, &io);
    /* injection guard: the number never reaches the modem */
    unsigned before = fm_commands(st.m, st.log, sizeof(st.log));
    assert(tc_modem_dial(&m, &io, "555;ATZ", 0, &c) == TC_CALL_BADADDRESS);
    assert(fm_commands(st.m, st.log, sizeof(st.log)) == before);
    /* identification for detection and Diagnostics > More Info */
    char ident[256];
    int ie = tc_modem_identify(&io, ident, sizeof(ident));
    assert(!ie && !strcmp(ident, "56000 | CiukiOS Test Modem V.90 | Hayes compatible"));
    fm_free(st.m);
    puts("PASS conversation: init/settings/dial/answer/hangup against the V.250 modem fixture, results, parts, voice, cancel");
}

int main(void)
{
    reg = memreg_new(); memreg_bind(reg, &r);
    test_countries();
    test_store();
    test_translate();
    test_canonical();
    test_modems();
    test_conversation();
    memreg_free(reg);
    puts("PASS telephony core");
    return 0;
}
