/* Telephony core: per-user locations and calling cards, Unimodem modem
 * class keys and the "Have Disk" modem INF installer.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "core.h"

const char *const tc_setting_names[TC_SETTINGS] = {
    "Prefix", "Terminator", "DialPrefix", "DialSuffix", "Tone", "Pulse", "Blind_Off", "Blind_On",
    "SpeakerVolume_Low", "SpeakerVolume_Med", "SpeakerVolume_High",
    "SpeakerMode_Off", "SpeakerMode_Dial", "SpeakerMode_On", "SpeakerMode_Setup",
    "FlowControl_Off", "FlowControl_Hard", "FlowControl_Soft",
    "ErrorControl_Off", "ErrorControl_On", "ErrorControl_Forced", "Compression_Off", "Compression_On",
    "Modulation_CCITT", "Modulation_Bell", "ErrorControl_Cellular_Off", "ErrorControl_Cellular",
    "CallSetupFailTimer", "InactivityTimeout"};

static int get_sz(const struct tc_registry *r, int root, const char *key, const char *name, char *out, unsigned cap)
{
    uint32_t type = 0, size = cap ? cap - 1 : 0;
    if (!cap) return TC_EINVAL;
    out[0] = 0;
    int e = r->get(r->ctx, root, key, name, &type, out, &size);
    if (e) { out[0] = 0; return e; }
    if (type != TC_REG_SZ || size >= cap) { out[0] = 0; return TC_EINVAL; }
    out[size] = 0;
    return 0;
}
static int get_dword(const struct tc_registry *r, int root, const char *key, const char *name, uint32_t *out)
{
    uint32_t type = 0, size = 4; uint8_t b[4];
    int e = r->get(r->ctx, root, key, name, &type, b, &size);
    if (e) return e;
    if (type != TC_REG_DWORD || size != 4) return TC_EINVAL;
    *out = (uint32_t)b[0] | (uint32_t)b[1] << 8 | (uint32_t)b[2] << 16 | (uint32_t)b[3] << 24;
    return 0;
}
static int set_sz(const struct tc_registry *r, int root, const char *key, const char *name, const char *v)
{ return r->set(r->ctx, root, key, name, TC_REG_SZ, v, tc_len(v) + 1); }
static int set_dword(const struct tc_registry *r, int root, const char *key, const char *name, uint32_t v)
{
    uint8_t b[4] = {(uint8_t)v, (uint8_t)(v >> 8), (uint8_t)(v >> 16), (uint8_t)(v >> 24)};
    return r->set(r->ctx, root, key, name, TC_REG_DWORD, b, 4);
}
static uint32_t le32(const uint8_t *b) { return (uint32_t)b[0] | (uint32_t)b[1] << 8 | (uint32_t)b[2] << 16 | (uint32_t)b[3] << 24; }
static void put32(uint8_t *b, uint32_t v) { b[0] = (uint8_t)v; b[1] = (uint8_t)(v >> 8); b[2] = (uint8_t)(v >> 16); b[3] = (uint8_t)(v >> 24); }
static void subkey(char *out, unsigned cap, const char *base, const char *leaf)
{ tc_copy(out, cap, base); tc_append(out, cap, "\\"); tc_append(out, cap, leaf); }
static void numbered(char *out, unsigned cap, const char *prefix, uint32_t n)
{ char d[12]; tc_utoa(d, sizeof(d), n); tc_copy(out, cap, prefix); tc_append(out, cap, d); }

/* ---- validation ------------------------------------------------------- */
static int printable(const char *s)
{
    for (; *s; s++) if ((unsigned char)*s < 32 || *s == 127) return 0;
    return 1;
}
static int digits_only(const char *s, const char *extra)
{
    for (; *s; s++) {
        int ok = *s >= '0' && *s <= '9';
        for (const char *x = extra; !ok && *x; x++) ok = *s == *x;
        if (!ok) return 0;
    }
    return 1;
}
int tc_rule_valid(const char *s)
{
    /* Dial-rule alphabet of TAPI: digits, keypad symbols, pause and the
     * E/F/G/H substitutions plus W @ $ ? ! T P waits and switches. */
    return digits_only(s, "*#ABCDabcd,!W@$?TPEFGHwtpefgh ");
}
int tc_location_valid(const struct tc_location *l)
{
    return l->name[0] && printable(l->name) && tc_country_by_id(l->country_id) &&
        digits_only(l->area, "") && digits_only(l->local_access, "*#,") && digits_only(l->ld_access, "*#,") &&
        digits_only(l->cancel_waiting, "*#,") && digits_only(l->toll_prefixes, ",") &&
        digits_only(l->no_ld_areas, ",") && !(l->flags & ~TC_LOC_KNOWN);
}
int tc_card_valid(const struct tc_card *c)
{
    return c->id && c->name[0] && printable(c->name) && digits_only(c->number, "*#") &&
        tc_rule_valid(c->local) && tc_rule_valid(c->ld) && tc_rule_valid(c->intl);
}

/* ---- locations and cards ---------------------------------------------- */
void tc_defaults(struct tc_settings *s, uint32_t country_id)
{
    tc_fill(s, 0, sizeof(*s));
    if (!tc_country_by_id(country_id)) country_id = 1;
    struct tc_location *l = &s->location[0];
    l->id = 1; l->country_id = country_id;
    tc_copy(l->name, sizeof(l->name), "Default Location");
    s->locations = 1; s->current_id = 1; s->next_location_id = 2; s->next_card_id = 1;
}
struct tc_location *tc_location_by_id(struct tc_settings *s, uint32_t id)
{
    for (unsigned i = 0; i < s->locations; i++) if (s->location[i].id == id) return &s->location[i];
    return 0;
}
const struct tc_location *tc_current(const struct tc_settings *s)
{
    for (unsigned i = 0; i < s->locations; i++) if (s->location[i].id == s->current_id) return &s->location[i];
    return s->locations ? &s->location[0] : 0;
}
struct tc_card *tc_card_by_id(struct tc_settings *s, uint32_t id)
{
    for (unsigned i = 0; id && i < s->cards; i++) if (s->card[i].id == id) return &s->card[i];
    return 0;
}
int tc_location_add(struct tc_settings *s, const char *name, uint32_t *id)
{
    if (s->locations >= TC_LOCATIONS) return TC_ENOSPC;
    if (!name || !name[0] || tc_len(name) >= TC_NAME || !printable(name)) return TC_EINVAL;
    for (unsigned i = 0; i < s->locations; i++) if (tc_equal_nocase(s->location[i].name, name)) return TC_EINVAL;
    const struct tc_location *cur = tc_current(s);
    struct tc_location *l = &s->location[s->locations];
    tc_fill(l, 0, sizeof(*l));
    if (!s->next_location_id) s->next_location_id = 1;
    while (tc_location_by_id(s, s->next_location_id)) s->next_location_id++;
    l->id = s->next_location_id++;
    l->country_id = cur ? cur->country_id : 1;
    if (cur) tc_copy(l->area, sizeof(l->area), cur->area);
    tc_copy(l->name, sizeof(l->name), name);
    s->locations++;
    if (id) *id = l->id;
    return 0;
}
int tc_location_remove(struct tc_settings *s, uint32_t id)
{
    /* Windows keeps at least one location. */
    if (s->locations <= 1) return TC_EINVAL;
    for (unsigned i = 0; i < s->locations; i++) if (s->location[i].id == id) {
        tc_move(&s->location[i], &s->location[i + 1], (s->locations - i - 1) * sizeof(s->location[0]));
        s->locations--;
        if (s->current_id == id) s->current_id = s->location[0].id;
        return 0;
    }
    return TC_ELOCATION;
}
int tc_card_add(struct tc_settings *s, const char *name, uint32_t *id)
{
    if (s->cards >= TC_CARDS) return TC_ENOSPC;
    if (!name || !name[0] || tc_len(name) >= TC_NAME || !printable(name)) return TC_EINVAL;
    for (unsigned i = 0; i < s->cards; i++) if (tc_equal_nocase(s->card[i].name, name)) return TC_EINVAL;
    struct tc_card *c = &s->card[s->cards];
    tc_fill(c, 0, sizeof(*c));
    if (!s->next_card_id) s->next_card_id = 1;
    while (tc_card_by_id(s, s->next_card_id)) s->next_card_id++;
    c->id = s->next_card_id++;
    tc_copy(c->name, sizeof(c->name), name);
    /* A new card dials the number by the current country's rules, then the
     * card number after the billing tone ("$"); the user edits the rules
     * for the card's access numbers in the Calling Card dialog. */
    const struct tc_location *cur = tc_current(s);
    const struct tc_country *k = tc_country_by_id(cur ? cur->country_id : 1);
    if (!k) k = tc_country_at(0);
    tc_copy(c->local, sizeof(c->local), k->same); tc_append(c->local, sizeof(c->local), "$H");
    tc_copy(c->ld, sizeof(c->ld), k->ld); tc_append(c->ld, sizeof(c->ld), "$H");
    tc_copy(c->intl, sizeof(c->intl), k->intl); tc_append(c->intl, sizeof(c->intl), "$H");
    s->cards++;
    if (id) *id = c->id;
    return 0;
}
int tc_card_remove(struct tc_settings *s, uint32_t id)
{
    for (unsigned i = 0; i < s->cards; i++) if (s->card[i].id == id) {
        tc_move(&s->card[i], &s->card[i + 1], (s->cards - i - 1) * sizeof(s->card[0]));
        s->cards--;
        for (unsigned k = 0; k < s->locations; k++) if (s->location[k].card_id == id) {
            s->location[k].card_id = 0; s->location[k].flags &= ~TC_LOC_USE_CARD;
        }
        return 0;
    }
    return TC_ECARD;
}
static int id_from_key(const char *name, const char *prefix, uint32_t *id)
{
    if (!tc_starts_nocase(name, prefix)) return 0;
    return !tc_atou(name + tc_len(prefix), id) && *id;
}
static int load_locations(const struct tc_registry *r, int root, struct tc_settings *s)
{
    char name[64], key[160];
    s->locations = 0;
    for (unsigned i = 0; i < 256 && s->locations < TC_LOCATIONS; i++) {
        if (r->enum_keys(r->ctx, root, TC_KEY_LOCATIONS, i, name, sizeof(name))) break;
        uint32_t id;
        if (!id_from_key(name, "Location", &id)) continue;
        subkey(key, sizeof(key), TC_KEY_LOCATIONS, name);
        struct tc_location *l = &s->location[s->locations];
        tc_fill(l, 0, sizeof(*l));
        l->id = id;
        if (get_sz(r, root, key, "Name", l->name, sizeof(l->name))) continue;
        get_sz(r, root, key, "AreaCode", l->area, sizeof(l->area));
        if (get_dword(r, root, key, "Country", &l->country_id)) l->country_id = 1;
        get_sz(r, root, key, "OutsideAccess", l->local_access, sizeof(l->local_access));
        get_sz(r, root, key, "LongDistanceAccess", l->ld_access, sizeof(l->ld_access));
        get_sz(r, root, key, "DisableCallWaiting", l->cancel_waiting, sizeof(l->cancel_waiting));
        get_sz(r, root, key, "TollList", l->toll_prefixes, sizeof(l->toll_prefixes));
        get_sz(r, root, key, "NoPrefixAreaCodes", l->no_ld_areas, sizeof(l->no_ld_areas));
        get_dword(r, root, key, "Flags", &l->flags);
        get_dword(r, root, key, "CallingCard", &l->card_id);
        l->flags &= TC_LOC_KNOWN;
        if (!tc_location_valid(l)) continue;   /* a corrupt entry is skipped, not trusted */
        int duplicate = 0;
        for (unsigned k = 0; k < s->locations; k++) duplicate |= s->location[k].id == id;
        if (!duplicate) s->locations++;
    }
    if (get_dword(r, root, TC_KEY_LOCATIONS, "CurrentID", &s->current_id) || !tc_location_by_id(s, s->current_id))
        s->current_id = s->locations ? s->location[0].id : 0;
    uint32_t next = 0;
    get_dword(r, root, TC_KEY_LOCATIONS, "NextID", &next);
    s->next_location_id = next;
    for (unsigned k = 0; k < s->locations; k++) if (s->location[k].id >= s->next_location_id) s->next_location_id = s->location[k].id + 1;
    return s->locations ? 0 : TC_ENOENT;
}
int tc_load(const struct tc_registry *r, struct tc_settings *s, uint32_t default_country)
{
    tc_defaults(s, default_country);
    struct tc_location fallback = s->location[0];
    /* Per-user locations, else the machine's (seeded by Setup), else the
     * built-in default location for the regional settings' country. */
    if (load_locations(r, TC_HKCU, s) && load_locations(r, TC_HKLM, s)) {
        s->location[0] = fallback; s->locations = 1; s->current_id = 1; s->next_location_id = 2;
    }
    char name[64], key[160];
    s->cards = 0;
    for (unsigned i = 0; i < 256 && s->cards < TC_CARDS; i++) {
        if (r->enum_keys(r->ctx, TC_HKCU, TC_KEY_CARDS, i, name, sizeof(name))) break;
        uint32_t id;
        if (!id_from_key(name, "Card", &id)) continue;
        subkey(key, sizeof(key), TC_KEY_CARDS, name);
        struct tc_card *c = &s->card[s->cards];
        tc_fill(c, 0, sizeof(*c));
        c->id = id;
        if (get_sz(r, TC_HKCU, key, "Name", c->name, sizeof(c->name))) continue;
        get_sz(r, TC_HKCU, key, "PIN", c->number, sizeof(c->number));
        get_sz(r, TC_HKCU, key, "LocalRule", c->local, sizeof(c->local));
        get_sz(r, TC_HKCU, key, "LDRule", c->ld, sizeof(c->ld));
        get_sz(r, TC_HKCU, key, "InternationalRule", c->intl, sizeof(c->intl));
        get_dword(r, TC_HKCU, key, "Flags", &c->flags);
        if (!tc_card_valid(c) || tc_card_by_id(s, id)) continue;
        s->cards++;
    }
    uint32_t next = 0;
    get_dword(r, TC_HKCU, TC_KEY_CARDS, "NextID", &next);
    s->next_card_id = next ? next : 1;
    for (unsigned k = 0; k < s->cards; k++) if (s->card[k].id >= s->next_card_id) s->next_card_id = s->card[k].id + 1;
    for (unsigned k = 0; k < s->locations; k++) if (s->location[k].card_id && !tc_card_by_id(s, s->location[k].card_id)) {
        s->location[k].card_id = 0; s->location[k].flags &= ~TC_LOC_USE_CARD;
    }
    return 0;
}
static int prune(const struct tc_registry *r, const struct tc_settings *s)
{
    char name[64], key[160];
    for (int pass = 0; pass < 2; pass++) {
        const char *base = pass ? TC_KEY_CARDS : TC_KEY_LOCATIONS, *prefix = pass ? "Card" : "Location";
        for (unsigned i = 0; i < 256;) {
            if (r->enum_keys(r->ctx, TC_HKCU, base, i, name, sizeof(name))) break;
            uint32_t id = 0; int keep = 0;
            if (id_from_key(name, prefix, &id))
                keep = pass ? tc_card_by_id((struct tc_settings *)s, id) != 0 : tc_location_by_id((struct tc_settings *)s, id) != 0;
            if (keep) { i++; continue; }
            subkey(key, sizeof(key), base, name);
            int e = r->delete_tree(r->ctx, TC_HKCU, key);
            if (e && e != TC_ENOENT) return e;
        }
    }
    return 0;
}
int tc_save(const struct tc_registry *r, const struct tc_settings *s)
{
    char name[64], key[160];
    if (!s->locations || !tc_current(s)) return TC_EINVAL;
    for (unsigned i = 0; i < s->locations; i++) if (!tc_location_valid(&s->location[i])) return TC_ELOCATION;
    for (unsigned i = 0; i < s->cards; i++) if (!tc_card_valid(&s->card[i])) return TC_ECARD;
    int e;
    for (unsigned i = 0; i < s->locations; i++) {
        const struct tc_location *l = &s->location[i];
        numbered(name, sizeof(name), "Location", l->id);
        subkey(key, sizeof(key), TC_KEY_LOCATIONS, name);
        if ((e = set_dword(r, TC_HKCU, key, "ID", l->id)) || (e = set_sz(r, TC_HKCU, key, "Name", l->name)) ||
            (e = set_sz(r, TC_HKCU, key, "AreaCode", l->area)) || (e = set_dword(r, TC_HKCU, key, "Country", l->country_id)) ||
            (e = set_sz(r, TC_HKCU, key, "OutsideAccess", l->local_access)) ||
            (e = set_sz(r, TC_HKCU, key, "LongDistanceAccess", l->ld_access)) ||
            (e = set_sz(r, TC_HKCU, key, "DisableCallWaiting", l->cancel_waiting)) ||
            (e = set_sz(r, TC_HKCU, key, "TollList", l->toll_prefixes)) ||
            (e = set_sz(r, TC_HKCU, key, "NoPrefixAreaCodes", l->no_ld_areas)) ||
            (e = set_dword(r, TC_HKCU, key, "Flags", l->flags)) || (e = set_dword(r, TC_HKCU, key, "CallingCard", l->card_id)))
            return e;
    }
    if ((e = set_dword(r, TC_HKCU, TC_KEY_LOCATIONS, "CurrentID", tc_current(s)->id)) ||
        (e = set_dword(r, TC_HKCU, TC_KEY_LOCATIONS, "NextID", s->next_location_id)) ||
        (e = set_dword(r, TC_HKCU, TC_KEY_LOCATIONS, "NumEntries", s->locations)))
        return e;
    for (unsigned i = 0; i < s->cards; i++) {
        const struct tc_card *c = &s->card[i];
        numbered(name, sizeof(name), "Card", c->id);
        subkey(key, sizeof(key), TC_KEY_CARDS, name);
        if ((e = set_dword(r, TC_HKCU, key, "ID", c->id)) || (e = set_sz(r, TC_HKCU, key, "Name", c->name)) ||
            (e = set_sz(r, TC_HKCU, key, "PIN", c->number)) || (e = set_sz(r, TC_HKCU, key, "LocalRule", c->local)) ||
            (e = set_sz(r, TC_HKCU, key, "LDRule", c->ld)) || (e = set_sz(r, TC_HKCU, key, "InternationalRule", c->intl)) ||
            (e = set_dword(r, TC_HKCU, key, "Flags", c->flags)))
            return e;
    }
    if ((e = set_dword(r, TC_HKCU, TC_KEY_CARDS, "NextID", s->next_card_id)) ||
        (e = set_dword(r, TC_HKCU, TC_KEY_CARDS, "NumCards", s->cards)))
        return e;
    /* Entries are rewritten in place first; only then are removed ones
     * deleted, so an interrupted save never loses the kept entries. */
    return prune(r, s);
}

/* ---- modems ----------------------------------------------------------- */
static const char *const standard_names[] = {
    "Standard 300 bps Modem", "Standard 1200 bps Modem", "Standard 2400 bps Modem", "Standard 9600 bps Modem",
    "Standard 14400 bps Modem", "Standard 19200 bps Modem", "Standard 28800 bps Modem",
    "Standard 33600 bps Modem", "Standard 56000 bps Modem"};
static const uint32_t standard_speeds[] = {300, 1200, 2400, 9600, 14400, 19200, 28800, 33600, 56000};
unsigned tc_standard_count(void) { return sizeof(standard_speeds) / sizeof(standard_speeds[0]); }
const char *tc_standard_name(unsigned i) { return i < tc_standard_count() ? standard_names[i] : 0; }
uint32_t tc_standard_speed(unsigned i) { return i < tc_standard_count() ? standard_speeds[i] : 0; }

/* Windows 98 mdmgen.inf "Standard Modem Types": Hayes-compatible commands
 * without error-control/compression settings (RK ch. 21, "Standard Modem
 * Type": advanced settings are unavailable), default DTE rates and the
 * Unimodem default connection preferences. */
/* The Standard Modem Types command set (MDMGEN.INF). only_missing fills
 * just the commands an incomplete class key lacks (fx-bc-net7: no second
 * struct tc_modem on the stack, which exceeded the native 4 KiB frame). */
static void standard_commands(struct tc_modem *m, int only_missing)
{
    if (!only_missing || !m->inits) {
        tc_copy(m->init[0], TC_COMMAND, "AT<cr>");
        tc_copy(m->init[1], TC_COMMAND, "AT &F E0 V1 &D2 &C1 S0=0<cr>");
        m->inits = 2;
    }
    if (!only_missing) tc_copy(m->reset, TC_COMMAND, "AT&F<cr>");
    if (!only_missing || !m->hangup[0]) tc_copy(m->hangup, TC_COMMAND, "ATH<cr>");
    if (!only_missing || !m->answer[0]) tc_copy(m->answer, TC_COMMAND, "ATA<cr>");
    if (!only_missing || !m->monitor[0]) tc_copy(m->monitor, TC_COMMAND, "ATS0=0<cr>");
    static const struct { unsigned at; const char *v; } d[] = {
        {TC_SET_PREFIX, "AT"}, {TC_SET_TERMINATOR, "<cr>"}, {TC_SET_DIAL_PREFIX, "D"}, {TC_SET_TONE, "T"},
        {TC_SET_PULSE, "P"}, {TC_SET_BLIND_OFF, "X4"}, {TC_SET_BLIND_ON, "X3"}, {TC_SET_VOL_LOW, "L0"},
        {TC_SET_VOL_MED, "L2"}, {TC_SET_VOL_HIGH, "L3"}, {TC_SET_MODE_OFF, "M0"}, {TC_SET_MODE_DIAL, "M1"},
        {TC_SET_MODE_ON, "M2"}, {TC_SET_MODE_SETUP, "M3"}, {TC_SET_FLOW_OFF, "&K0"}, {TC_SET_FLOW_HARD, "&K3"},
        {TC_SET_FLOW_SOFT, "&K4"}, {TC_SET_MOD_CCITT, "B0"}, {TC_SET_MOD_BELL, "B1"}, {TC_SET_CALL_SETUP, "S7=<#>"}};
    for (unsigned i = 0; i < sizeof(d) / sizeof(d[0]); i++)
        if (!only_missing || !m->settings[d[i].at][0]) tc_copy(m->settings[d[i].at], TC_SHORT, d[i].v);
}
void tc_modem_standard(struct tc_modem *m, uint32_t dce)
{
    char key[8]; tc_copy(key, sizeof(key), m->key);
    char port[TC_SHORT]; tc_copy(port, sizeof(port), m->port);
    tc_fill(m, 0, sizeof(*m));
    tc_copy(m->key, sizeof(m->key), key); tc_copy(m->port, sizeof(m->port), port);
    unsigned pick = tc_standard_count() - 1;
    for (unsigned i = 0; i < tc_standard_count(); i++) if (standard_speeds[i] == dce) pick = i;
    tc_copy(m->name, sizeof(m->name), standard_names[pick]);
    tc_copy(m->model, sizeof(m->model), standard_names[pick]);
    tc_copy(m->manufacturer, sizeof(m->manufacturer), "(Standard Modem Types)");
    tc_copy(m->inf, sizeof(m->inf), "MDMGEN.INF");
    m->max_dce = standard_speeds[pick];
    m->max_dte = m->max_dce > 28800 ? 115200 : m->max_dce > 9600 ? 57600 : m->max_dce > 2400 ? 19200 : 9600;
    m->baud = m->max_dce > 14400 ? 57600 : m->max_dte;
    m->data_bits = 8; m->parity = 0; m->stop_bits = 0;
    m->call_setup_fail = 60; m->inactivity = 30 * 60; m->volume = 1; m->speaker_mode = 1;
    m->options = TC_MDM_FLOWCONTROL_HARD | TC_MDM_TONE_DIAL;
    m->dial_caps = 0x00000180u; m->max_call_setup = 255; m->max_inactivity = 255;
    m->volume_caps = 0x7; m->mode_caps = 0xf;
    m->option_caps = TC_MDM_FLOWCONTROL_HARD | TC_MDM_FLOWCONTROL_SOFT | TC_MDM_TONE_DIAL | TC_MDM_BLIND_DIAL | TC_MDM_CCITT_OVERRIDE;
    standard_commands(m, 0);
}
static int port_valid(const char *p)
{
    return tc_len(p) == 4 && tc_starts_nocase(p, "COM") && p[3] >= '1' && p[3] <= '4';
}
int tc_modem_valid(const struct tc_modem *m)
{
    if (tc_len(m->key) != 4 || !digits_only(m->key, "") || !m->name[0] || !printable(m->name) || !port_valid(m->port))
        return 0;
    if (!printable(m->extra) || !printable(m->model) || !printable(m->manufacturer)) return 0;
    for (const char *p = m->extra; *p; p++) if (*p == ';' || *p == '\r' || *p == '\n') return 0;
    if (m->baud < 110 || m->baud > 115200 || m->data_bits < 5 || m->data_bits > 8 || m->parity > 4 || m->stop_bits > 2)
        return 0;
    if (m->volume > 2 || m->speaker_mode > 3 || m->call_setup_fail > 255 || m->inactivity > 255 * 60) return 0;
    if (m->inits > 4 || m->responses > TC_RESPONSES) return 0;
    return 1;
}
static void modem_key(char *out, unsigned cap, const char *key) { subkey(out, cap, TC_KEY_MODEMS, key); }
int tc_modem_load(const struct tc_registry *r, const char *key, struct tc_modem *m)
{
    char base[96], k[128], name[64];
    if (tc_len(key) != 4 || !digits_only(key, "")) return TC_EINVAL;
    tc_fill(m, 0, sizeof(*m));
    tc_copy(m->key, sizeof(m->key), key);
    modem_key(base, sizeof(base), key);
    if (get_sz(r, TC_HKLM, base, "AttachedTo", m->port, sizeof(m->port))) return TC_ENOENT;
    if (get_sz(r, TC_HKLM, base, "FriendlyName", m->name, sizeof(m->name)) &&
        get_sz(r, TC_HKLM, base, "DriverDesc", m->name, sizeof(m->name))) return TC_ENOENT;
    get_sz(r, TC_HKLM, base, "DriverDesc", m->model, sizeof(m->model));
    get_sz(r, TC_HKLM, base, "Manufacturer", m->manufacturer, sizeof(m->manufacturer));
    get_sz(r, TC_HKLM, base, "UserInit", m->extra, sizeof(m->extra));
    get_sz(r, TC_HKLM, base, "InfPath", m->inf, sizeof(m->inf));
    get_sz(r, TC_HKLM, base, "Reset", m->reset, sizeof(m->reset));
    uint8_t b[32]; uint32_t type, size = sizeof(b);
    m->call_setup_fail = 60; m->inactivity = 1800; m->volume = 1; m->speaker_mode = 1;
    m->options = TC_MDM_FLOWCONTROL_HARD | TC_MDM_TONE_DIAL;
    if (!r->get(r->ctx, TC_HKLM, base, "Default", &type, b, &size) && type == TC_REG_BINARY && size >= 20) {
        m->call_setup_fail = le32(b); m->inactivity = le32(b + 4); m->volume = le32(b + 8);
        m->speaker_mode = le32(b + 12); m->options = le32(b + 16);
    }
    m->baud = 57600; m->data_bits = 8;
    size = sizeof(b);
    if (!r->get(r->ctx, TC_HKLM, base, "DCB", &type, b, &size) && type == TC_REG_BINARY && size >= 28 && le32(b) == 28) {
        m->baud = le32(b + 4); m->data_bits = b[18]; m->parity = b[19]; m->stop_bits = b[20];
    }
    size = sizeof(b);
    if (!r->get(r->ctx, TC_HKLM, base, "Properties", &type, b, &size) && type == TC_REG_BINARY && size >= 32) {
        m->dial_caps = le32(b); m->max_call_setup = le32(b + 4); m->max_inactivity = le32(b + 8);
        m->volume_caps = le32(b + 12); m->mode_caps = le32(b + 16); m->option_caps = le32(b + 20);
        m->max_dte = le32(b + 24); m->max_dce = le32(b + 28);
    }
    uint32_t v;
    if (!get_dword(r, TC_HKLM, base, "AppendLog", &v)) m->append_log = v ? 1 : 0;
    if (!get_dword(r, TC_HKLM, base, "ConfigOptions", &v)) { m->cfg_options = (uint16_t)v; m->wait_bong = (uint16_t)(v >> 16); }
    subkey(k, sizeof(k), base, "Init");
    for (unsigned i = 0; i < 4; i++) {
        tc_utoa(name, sizeof(name), i + 1);
        if (get_sz(r, TC_HKLM, k, name, m->init[m->inits], TC_COMMAND)) break;
        m->inits++;
    }
    subkey(k, sizeof(k), base, "Hangup"); get_sz(r, TC_HKLM, k, "1", m->hangup, TC_COMMAND);
    subkey(k, sizeof(k), base, "Answer"); get_sz(r, TC_HKLM, k, "1", m->answer, TC_COMMAND);
    subkey(k, sizeof(k), base, "Monitor"); get_sz(r, TC_HKLM, k, "1", m->monitor, TC_COMMAND);
    subkey(k, sizeof(k), base, "Settings");
    for (unsigned i = 0; i < TC_SETTINGS; i++) get_sz(r, TC_HKLM, k, tc_setting_names[i], m->settings[i], TC_SHORT);
    subkey(k, sizeof(k), base, "Responses");
    if (r->enum_values) for (unsigned i = 0; i < 256 && m->responses < TC_RESPONSES; i++) {
        char text[64]; uint8_t mss[16]; uint32_t t = 0, n = sizeof(mss);
        if (r->enum_values(r->ctx, TC_HKLM, k, i, text, sizeof(text), &t, mss, &n)) break;
        if (t != TC_REG_BINARY || n < 2 || mss[0] > TC_MSS_RING) continue;
        struct tc_response *x = &m->response[m->responses++];
        tc_copy(x->text, sizeof(x->text), text);
        x->state = mss[0]; x->options = mss[1];
        x->dce = n >= 6 ? le32(mss + 2) : 0; x->dte = n >= 10 ? le32(mss + 6) : 0;
    }
    if (!m->inits || !m->settings[TC_SET_PREFIX][0]) {
        /* An incomplete key (for example created by hand) gets the
         * standard Hayes command set instead of failing every call. */
        standard_commands(m, 1);
    }
    if (!m->hangup[0]) tc_copy(m->hangup, TC_COMMAND, "ATH<cr>");
    if (!m->answer[0]) tc_copy(m->answer, TC_COMMAND, "ATA<cr>");
    if (!m->settings[TC_SET_TERMINATOR][0]) tc_copy(m->settings[TC_SET_TERMINATOR], TC_SHORT, "<cr>");
    if (!m->settings[TC_SET_DIAL_PREFIX][0]) tc_copy(m->settings[TC_SET_DIAL_PREFIX], TC_SHORT, "D");
    if (!tc_modem_valid(m)) return TC_EINVAL;
    return 0;
}
int tc_modem_list(const struct tc_registry *r, struct tc_modem *out, unsigned cap)
{
    char name[16]; unsigned n = 0;
    for (unsigned i = 0; i < 1000 && n < cap; i++) {
        if (r->enum_keys(r->ctx, TC_HKLM, TC_KEY_MODEMS, i, name, sizeof(name))) break;
        if (!tc_modem_load(r, name, &out[n])) n++;
    }
    /* Device IDs follow the class key order, as Unimodem enumerates them. */
    for (unsigned i = 1; i < n; i++) for (unsigned j = i; j > 0; j--) {
        const char *a = out[j - 1].key, *b = out[j].key; int swap = 0;
        for (unsigned k = 0; k < 4; k++) if (a[k] != b[k]) { swap = a[k] > b[k]; break; }
        if (!swap) break;
        /* Swap in slices: a whole struct tc_modem exceeds the native 4 KiB frame. */
        uint8_t *x = (uint8_t *)&out[j], *y = (uint8_t *)&out[j - 1], slice[256];
        for (unsigned at = 0; at < sizeof(*out); at += sizeof(slice)) {
            unsigned n = sizeof(*out) - at < sizeof(slice) ? (unsigned)(sizeof(*out) - at) : (unsigned)sizeof(slice);
            tc_move(slice, x + at, n); tc_move(x + at, y + at, n); tc_move(y + at, slice, n);
        }
    }
    return (int)n;
}
int tc_modem_new_key(const struct tc_registry *r, char key[8])
{
    char name[16]; uint32_t used[4] = {0};
    for (unsigned i = 0; i < 1000; i++) {
        if (r->enum_keys(r->ctx, TC_HKLM, TC_KEY_MODEMS, i, name, sizeof(name))) break;
        uint32_t v;
        if (tc_len(name) == 4 && !tc_atou(name, &v) && v < 128) used[v / 32] |= 1u << (v % 32);
    }
    for (uint32_t v = 0; v < 128; v++) if (!(used[v / 32] & 1u << (v % 32))) {
        key[0] = '0'; key[1] = (char)('0' + v / 100); key[2] = (char)('0' + v / 10 % 10); key[3] = (char)('0' + v % 10); key[4] = 0;
        return 0;
    }
    return TC_ENOSPC;
}
int tc_modem_save(const struct tc_registry *r, const struct tc_modem *m)
{
    char base[96], k[128], name[64];
    if (!tc_modem_valid(m)) return TC_EINVAL;
    modem_key(base, sizeof(base), m->key);
    int e = r->delete_tree(r->ctx, TC_HKLM, base);
    if (e && e != TC_ENOENT) return e;
    uint8_t b[32];
    if ((e = set_sz(r, TC_HKLM, base, "FriendlyName", m->name)) || (e = set_sz(r, TC_HKLM, base, "DriverDesc", m->model[0] ? m->model : m->name)) ||
        (e = set_sz(r, TC_HKLM, base, "Manufacturer", m->manufacturer)) || (e = set_sz(r, TC_HKLM, base, "AttachedTo", m->port)) ||
        (e = set_sz(r, TC_HKLM, base, "UserInit", m->extra)) || (e = set_sz(r, TC_HKLM, base, "InfPath", m->inf)) ||
        (e = set_sz(r, TC_HKLM, base, "ProviderName", m->manufacturer)) ||
        (e = set_sz(r, TC_HKLM, base, "Reset", m->reset)) || (e = set_dword(r, TC_HKLM, base, "AppendLog", m->append_log)) ||
        (e = set_dword(r, TC_HKLM, base, "ConfigOptions", m->cfg_options | (uint32_t)m->wait_bong << 16)))
        return e;
    put32(b, m->call_setup_fail); put32(b + 4, m->inactivity); put32(b + 8, m->volume); put32(b + 12, m->speaker_mode); put32(b + 16, m->options);
    if ((e = r->set(r->ctx, TC_HKLM, base, "Default", TC_REG_BINARY, b, 20))) return e;
    tc_fill(b, 0, 28); put32(b, 28); put32(b + 4, m->baud);
    put32(b + 8, 1u | (m->parity ? 2u : 0) | 0x10u | ((m->options & TC_MDM_FLOWCONTROL_HARD) ? 0x2004u : 0x1000u) |
        ((m->options & TC_MDM_FLOWCONTROL_SOFT) ? 0x300u : 0));
    b[18] = m->data_bits; b[19] = m->parity; b[20] = m->stop_bits; b[21] = 17; b[22] = 19;
    if ((e = r->set(r->ctx, TC_HKLM, base, "DCB", TC_REG_BINARY, b, 28))) return e;
    put32(b, m->dial_caps); put32(b + 4, m->max_call_setup); put32(b + 8, m->max_inactivity); put32(b + 12, m->volume_caps);
    put32(b + 16, m->mode_caps); put32(b + 20, m->option_caps); put32(b + 24, m->max_dte); put32(b + 28, m->max_dce);
    if ((e = r->set(r->ctx, TC_HKLM, base, "Properties", TC_REG_BINARY, b, 32))) return e;
    subkey(k, sizeof(k), base, "Init");
    for (unsigned i = 0; i < m->inits; i++) { tc_utoa(name, sizeof(name), i + 1); if ((e = set_sz(r, TC_HKLM, k, name, m->init[i]))) return e; }
    subkey(k, sizeof(k), base, "Hangup"); if ((e = set_sz(r, TC_HKLM, k, "1", m->hangup))) return e;
    subkey(k, sizeof(k), base, "Answer"); if ((e = set_sz(r, TC_HKLM, k, "1", m->answer))) return e;
    if (m->monitor[0]) { subkey(k, sizeof(k), base, "Monitor"); if ((e = set_sz(r, TC_HKLM, k, "1", m->monitor))) return e; }
    subkey(k, sizeof(k), base, "Settings");
    for (unsigned i = 0; i < TC_SETTINGS; i++) if (m->settings[i][0] || i == TC_SET_DIAL_SUFFIX)
        if ((e = set_sz(r, TC_HKLM, k, tc_setting_names[i], m->settings[i]))) return e;
    subkey(k, sizeof(k), base, "Responses");
    for (unsigned i = 0; i < m->responses; i++) {
        const struct tc_response *x = &m->response[i];
        uint8_t mss[10] = {x->state, x->options}; put32(mss + 2, x->dce); put32(mss + 6, x->dte);
        if ((e = r->set(r->ctx, TC_HKLM, k, x->text, TC_REG_BINARY, mss, 10))) return e;
    }
    return 0;
}
int tc_modem_remove(const struct tc_registry *r, const char *key)
{
    char base[96];
    if (tc_len(key) != 4 || !digits_only(key, "")) return TC_EINVAL;
    modem_key(base, sizeof(base), key);
    return r->delete_tree(r->ctx, TC_HKLM, base);
}

/* ---- modem INF ("Have Disk") -------------------------------------------
 * Windows 98 DDK "INF File Sections and Directives" (AddReg HKR lines) and
 * the Unimodem modem INF registry keys: Init, Settings, Responses, Hangup,
 * Answer, Monitor and the Reset, Properties, Default and DCB values. */
struct inf { const char *text; unsigned length; };
struct cursor { const char *p, *end; };
/* One logical INF line: comments removed, trailing "\" joins the next
 * physical line. Iterative, so a crafted file cannot exhaust the stack;
 * an over-long logical line is truncated to CAP. */
static int line_next(struct cursor *c, char *out, unsigned cap)
{
    while (c->p < c->end) {
        unsigned n = 0; int more = 1;
        while (more && c->p < c->end) {
            int quoted = 0, comment = 0;
            unsigned start = n;
            while (c->p < c->end && *c->p != '\n') {
                char ch = *c->p++;
                if (ch == '\r') continue;
                if (ch == '"') quoted = !quoted;
                if (ch == ';' && !quoted) comment = 1;
                if (!comment && n + 1 < cap) out[n++] = ch;
            }
            if (c->p < c->end) c->p++;
            while (n > start && (out[n - 1] == ' ' || out[n - 1] == '\t')) n--;
            more = n > start && out[n - 1] == '\\';   /* continuation */
            if (more) n--;
        }
        out[n] = 0;
        unsigned s = 0; while (out[s] == ' ' || out[s] == '\t') s++;
        if (s) tc_move(out, out + s, n - s + 1);
        if (out[0]) return 1;
    }
    return 0;
}
static int section_find(const struct inf *f, const char *name, struct cursor *c)
{
    char line[512];
    c->p = f->text; c->end = f->text + f->length;
    while (line_next(c, line, sizeof(line))) {
        unsigned n = tc_len(line);
        if (line[0] == '[' && line[n - 1] == ']') {
            line[n - 1] = 0;
            if (tc_equal_nocase(line + 1, name)) return 1;
        }
    }
    return 0;
}
/* Next "key = value" or value-only line of the current section. */
static int entry_next(struct cursor *c, char *key, unsigned kcap, char *value, unsigned vcap)
{
    char line[512];
    const char *save = c->p;
    if (!line_next(c, line, sizeof(line))) return 0;
    if (line[0] == '[') { c->p = save; return 0; }
    int quoted = 0; unsigned eq = 0;
    for (unsigned i = 0; line[i]; i++) { if (line[i] == '"') quoted = !quoted; if (line[i] == '=' && !quoted) { eq = i + 1; break; } }
    if (eq) {
        unsigned k = eq - 1; while (k && (line[k - 1] == ' ' || line[k - 1] == '\t')) k--;
        line[k] = 0; tc_copy(key, kcap, line);
        const char *v = line + eq; while (*v == ' ' || *v == '\t') v++;
        tc_copy(value, vcap, v);
    } else { key[0] = 0; tc_copy(value, vcap, line); }
    return 1;
}
/* Field I of a comma list, unquoted, %strkey% substituted from [Strings]. */
static void substitute(const struct inf *f, const char *in, char *out, unsigned cap)
{
    unsigned n = 0;
    if (cap) out[0] = 0;
    while (*in && n + 1 < cap) {
        if (*in == '%' && in[1] == '%') { out[n++] = '%'; in += 2; continue; }
        if (*in == '%') {
            const char *end = in + 1; while (*end && *end != '%') end++;
            if (*end) {
                char name[64], key[64], value[128]; unsigned k = 0;
                for (const char *p = in + 1; p < end && k + 1 < sizeof(name); p++) name[k++] = *p;
                name[k] = 0;
                struct cursor c; int found = 0;
                if (section_find(f, "Strings", &c)) while (entry_next(&c, key, sizeof(key), value, sizeof(value))) {
                    if (tc_equal_nocase(key, name)) {
                        char *v = value; unsigned l = tc_len(v);
                        if (l >= 2 && v[0] == '"' && v[l - 1] == '"') { v[l - 1] = 0; v++; }
                        for (; *v && n + 1 < cap; v++) out[n++] = *v;
                        found = 1; break;
                    }
                }
                if (found) { in = end + 1; continue; }
            }
        }
        out[n++] = *in++;
    }
    out[n] = 0;
}
static int field(const struct inf *f, const char *list, unsigned index, char *out, unsigned cap)
{
    unsigned i = 0; int quoted = 0; const char *start = list;
    for (const char *p = list;; p++) {
        if (*p == '"') quoted = !quoted;
        if ((*p == ',' && !quoted) || !*p) {
            if (i == index) {
                char raw[256]; unsigned n = 0;
                while (start < p && (*start == ' ' || *start == '\t')) start++;
                const char *e = p; while (e > start && (e[-1] == ' ' || e[-1] == '\t')) e--;
                int q = e - start >= 2 && *start == '"' && e[-1] == '"';
                if (q) { start++; e--; }
                while (start < e && n + 1 < sizeof(raw)) raw[n++] = *start++;
                raw[n] = 0;
                if (q) { /* a quoted string keeps %% as the escape for % */
                    unsigned o = 0;
                    for (unsigned k = 0; raw[k] && o + 1 < cap; k++) { out[o++] = raw[k]; if (raw[k] == '%' && raw[k + 1] == '%') k++; }
                    out[o] = 0;
                } else substitute(f, raw, out, cap);
                return 1;
            }
            if (!*p) return 0;
            i++; start = p + 1;
        }
    }
}
static int version_is_modem(const struct inf *f)
{
    struct cursor c; char key[64], value[256], v[64];
    if (!section_find(f, "Version", &c)) return 0;
    int modem = 0;
    while (entry_next(&c, key, sizeof(key), value, sizeof(value)))
        if (tc_equal_nocase(key, "Class") && field(f, value, 0, v, sizeof(v)) && tc_equal_nocase(v, "Modem")) modem = 1;
    return modem;
}
/* Visit model I across [Manufacturer] sections. */
static int model_at(const struct inf *f, unsigned index, char *name, unsigned ncap, char *install, unsigned icap, char *maker, unsigned mcap)
{
    struct cursor m, s; char key[128], value[256], section[96];
    unsigned at = 0;
    if (!section_find(f, "Manufacturer", &m)) return 0;
    while (entry_next(&m, key, sizeof(key), value, sizeof(value))) {
        if (!field(f, value, 0, section, sizeof(section))) continue;
        char mk[TC_NAME]; substitute(f, key[0] ? key : value, mk, sizeof(mk));
        if (!section_find(f, section, &s)) continue;
        char k2[128], v2[256];
        while (entry_next(&s, k2, sizeof(k2), v2, sizeof(v2))) {
            if (!k2[0]) continue;
            if (at++ != index) continue;
            substitute(f, k2, name, ncap);
            unsigned l = tc_len(name);
            if (l >= 2 && name[0] == '"' && name[l - 1] == '"') { tc_move(name, name + 1, l - 2); name[l - 2] = 0; }
            if (!field(f, v2, 0, install, icap)) return 0;
            tc_copy(maker, mcap, mk);
            return 1;
        }
    }
    return 0;
}
int tc_inf_models(const char *text, unsigned length, char names[][TC_NAME], unsigned cap)
{
    struct inf f = {text, length};
    if (!text || !version_is_modem(&f)) return TC_EINVAL;
    char install[96], maker[TC_NAME]; unsigned n = 0;
    while (n < cap && model_at(&f, n, names[n], TC_NAME, install, sizeof(install), maker, sizeof(maker))) n++;
    return n ? (int)n : TC_ENOENT;
}
static int hexbytes(const char *list, unsigned first, uint8_t *out, unsigned cap)
{
    unsigned i = 0, n = 0; const char *p = list;
    while (*p) {
        if (i >= first) {
            while (*p == ' ' || *p == '\t') p++;
            uint32_t v = 0; unsigned d = 0;
            while (d < 2 && ((*p >= '0' && *p <= '9') || ((*p | 32) >= 'a' && (*p | 32) <= 'f'))) {
                v = v * 16 + (uint32_t)(*p <= '9' ? *p - '0' : (*p | 32) - 'a' + 10); p++; d++;
            }
            if (!d) return TC_EINVAL;
            if (n < cap) out[n] = (uint8_t)v;
            n++;
        }
        while (*p && *p != ',') p++;
        if (*p == ',') { p++; i++; }
    }
    return (int)n;
}
static void apply_addreg(const struct inf *f, const char *section, struct tc_modem *m)
{
    struct cursor c; char key[64], value[512];
    if (!section_find(f, section, &c)) return;
    while (entry_next(&c, key, sizeof(key), value, sizeof(value))) {
        char root[16], sub[64], name[64], flags[24], data[TC_COMMAND];
        if (key[0] || !field(f, value, 0, root, sizeof(root)) || !tc_equal_nocase(root, "HKR")) continue;
        field(f, value, 1, sub, sizeof(sub));
        if (!field(f, value, 2, name, sizeof(name))) name[0] = 0;
        if (!field(f, value, 3, flags, sizeof(flags))) flags[0] = 0;
        uint32_t fl = 0;
        if (flags[0]) {
            if (flags[0] == '0' && (flags[1] | 32) == 'x') { for (const char *p = flags + 2; *p; p++) fl = fl * 16 + (uint32_t)(*p <= '9' ? *p - '0' : (*p | 32) - 'a' + 10); }
            else tc_atou(flags, &fl);
        }
        int binary = (fl & 0x00010001u) == 1u;
        uint8_t b[32]; int bytes = binary ? hexbytes(value, 4, b, sizeof(b)) : 0;
        if (!binary && !field(f, value, 4, data, sizeof(data))) data[0] = 0;
        if (!sub[0]) {
            if (tc_equal_nocase(name, "Reset") && !binary) tc_copy(m->reset, TC_COMMAND, data);
            else if (tc_equal_nocase(name, "FriendlyName") && !binary && data[0]) tc_copy(m->name, TC_NAME, data);
            else if (tc_equal_nocase(name, "Properties") && bytes >= 32) {
                m->dial_caps = le32(b); m->max_call_setup = le32(b + 4); m->max_inactivity = le32(b + 8);
                m->volume_caps = le32(b + 12); m->mode_caps = le32(b + 16); m->option_caps = le32(b + 20);
                m->max_dte = le32(b + 24); m->max_dce = le32(b + 28);
            } else if (tc_equal_nocase(name, "Default") && bytes >= 20) {
                m->call_setup_fail = le32(b); m->inactivity = le32(b + 4); m->volume = le32(b + 8);
                m->speaker_mode = le32(b + 12); m->options = le32(b + 16);
            } else if (tc_equal_nocase(name, "DCB") && bytes >= 28 && le32(b) == 28) {
                m->baud = le32(b + 4); m->data_bits = b[18]; m->parity = b[19]; m->stop_bits = b[20];
            }
        } else if (tc_equal_nocase(sub, "Init") && !binary) {
            uint32_t i; if (!tc_atou(name, &i) && i >= 1 && i <= 4) { tc_copy(m->init[i - 1], TC_COMMAND, data); if (i > m->inits) m->inits = i; }
        } else if (tc_equal_nocase(sub, "Hangup") && !binary && tc_equal_nocase(name, "1")) tc_copy(m->hangup, TC_COMMAND, data);
        else if (tc_equal_nocase(sub, "Answer") && !binary && tc_equal_nocase(name, "1")) tc_copy(m->answer, TC_COMMAND, data);
        else if (tc_equal_nocase(sub, "Monitor") && !binary && tc_equal_nocase(name, "1")) tc_copy(m->monitor, TC_COMMAND, data);
        else if (tc_equal_nocase(sub, "Settings") && !binary) {
            for (unsigned i = 0; i < TC_SETTINGS; i++) if (tc_equal_nocase(name, tc_setting_names[i])) tc_copy(m->settings[i], TC_SHORT, data);
        } else if (tc_equal_nocase(sub, "Responses") && bytes >= 2 && b[0] <= TC_MSS_RING && m->responses < TC_RESPONSES) {
            struct tc_response *x = &m->response[m->responses++];
            tc_copy(x->text, sizeof(x->text), name);
            x->state = b[0]; x->options = b[1];
            x->dce = bytes >= 6 ? le32(b + 2) : 0; x->dte = bytes >= 10 ? le32(b + 6) : 0;
        }
    }
}
int tc_inf_install(const char *text, unsigned length, unsigned model, struct tc_modem *m)
{
    struct inf f = {text, length};
    char name[TC_NAME], install[96], maker[TC_NAME], key[64], value[512], list[256], part[96];
    if (!text || !version_is_modem(&f)) return TC_EINVAL;
    if (!model_at(&f, model, name, sizeof(name), install, sizeof(install), maker, sizeof(maker))) return TC_ENOENT;
    struct cursor c;
    /* Windows 98 installs the undecorated section; INFs written only for
     * NT-family systems provide just the .NT one. */
    if (!section_find(&f, install, &c)) {
        tc_append(install, sizeof(install), ".NT");
        if (!section_find(&f, install, &c)) return TC_ENOENT;
    }
    char port[TC_SHORT], k[8]; tc_copy(port, sizeof(port), m->port); tc_copy(k, sizeof(k), m->key);
    tc_modem_standard(m, 56000);
    m->inits = 0; tc_fill(m->init, 0, sizeof(m->init)); tc_fill(m->settings, 0, sizeof(m->settings));
    m->monitor[0] = m->reset[0] = 0;
    tc_copy(m->port, sizeof(m->port), port); tc_copy(m->key, sizeof(m->key), k);
    tc_copy(m->name, sizeof(m->name), name); tc_copy(m->model, sizeof(m->model), name);
    tc_copy(m->manufacturer, sizeof(m->manufacturer), maker);
    while (entry_next(&c, key, sizeof(key), value, sizeof(value))) {
        if (!tc_equal_nocase(key, "AddReg")) continue;
        tc_copy(list, sizeof(list), value);
        for (unsigned i = 0; field(&f, list, i, part, sizeof(part)); i++) if (part[0]) apply_addreg(&f, part, m);
    }
    if (!m->inits || !m->settings[TC_SET_PREFIX][0]) return TC_EINVAL;   /* not a Hayes command modem */
    if (!m->settings[TC_SET_TERMINATOR][0]) tc_copy(m->settings[TC_SET_TERMINATOR], TC_SHORT, "<cr>");
    if (!m->settings[TC_SET_DIAL_PREFIX][0]) tc_copy(m->settings[TC_SET_DIAL_PREFIX], TC_SHORT, "D");
    if (m->max_dte && m->baud > m->max_dte) m->baud = m->max_dte;
    return 0;
}
