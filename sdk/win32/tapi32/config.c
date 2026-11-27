/* tapi32.dll device configuration: Unimodem "comm/datamodem" DEVCFG blobs
 * (lineGetDevConfig, lineSetDevConfig, lineConfigDialogEdit), the modem
 * properties dialog (lineConfigDialog), the provider list (UNIMDM.TSP),
 * handoff priorities and the line icon.
 *
 * DEVCFG layout (Windows 95/98 Unimodem, umdmspi.h): UMDEVCFGHDR {dwSize,
 * dwVersion 0x00010003, fwOptions, wWaitBong} followed by COMMCONFIG
 * {dwSize, wVersion, wReserved, DCB, dwProviderSubType = PST_MODEM,
 * dwProviderOffset, dwProviderSize} and the MODEMSETTINGS provider data
 * {dwActualSize, dwRequiredSize, dwDevSpecificOffset, dwDevSpecificSize,
 * dwCallSetupFailTimer, dwInactivityTimeout, dwSpeakerVolume, dwSpeakerMode,
 * dwPreferredModemOptions, dwNegotiatedModemOptions, dwNegotiatedDCERate}
 * (Microsoft "MODEMSETTINGS structure", "COMMCONFIG structure").
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "internal.h"

#define CFG_VERSION 0x00010003u
#define HDR 12u
#define COMMCONFIG_FIXED 48u
#define SETTINGS 44u
#define CFG_SIZE (HDR + COMMCONFIG_FIXED + SETTINGS)
#define PST_MODEM 6u

static int valid_class(const char *c) { return !c || !c[0] || tc_equal_nocase(c, "comm/datamodem") || tc_equal_nocase(c, "comm"); }
static void encode(const struct tc_modem *m, uint8_t *b)
{
    w32_fill(b, 0, CFG_SIZE);
    w32_put32(b, CFG_SIZE); w32_put32(b + 4, CFG_VERSION); w32_put16(b + 8, m->cfg_options); w32_put16(b + 10, m->wait_bong);
    uint8_t *cc = b + HDR;
    w32_put32(cc, COMMCONFIG_FIXED + SETTINGS); w32_put16(cc + 4, 1);
    uint8_t *dcb = cc + 8;
    w32_put32(dcb, 28); w32_put32(dcb + 4, m->baud);
    w32_put32(dcb + 8, 1u | (m->parity ? 2u : 0) | 0x10u | ((m->options & TC_MDM_FLOWCONTROL_HARD) ? 0x2004u : 0x1000u) |
        ((m->options & TC_MDM_FLOWCONTROL_SOFT) ? 0x300u : 0));
    dcb[18] = m->data_bits; dcb[19] = m->parity; dcb[20] = m->stop_bits; dcb[21] = 17; dcb[22] = 19;
    w32_put32(cc + 36, PST_MODEM); w32_put32(cc + 40, COMMCONFIG_FIXED); w32_put32(cc + 44, SETTINGS);
    uint8_t *ms = cc + COMMCONFIG_FIXED;
    w32_put32(ms, SETTINGS); w32_put32(ms + 4, SETTINGS);
    w32_put32(ms + 16, m->call_setup_fail); w32_put32(ms + 20, m->inactivity); w32_put32(ms + 24, m->volume);
    w32_put32(ms + 28, m->speaker_mode); w32_put32(ms + 32, m->options);
}
static LONG decode(const uint8_t *b, DWORD size, struct tc_modem *m)
{
    if (!b) return LINEERR_INVALPOINTER;
    if (size < CFG_SIZE || w32_u32(b) < CFG_SIZE || w32_u32(b) > size || w32_u32(b + 4) != CFG_VERSION) return LINEERR_INVALPARAM;
    const uint8_t *cc = b + HDR, *dcb = cc + 8;
    DWORD offset = w32_u32(cc + 40);
    if (w32_u32(dcb) != 28 || w32_u32(cc + 36) != PST_MODEM || offset < COMMCONFIG_FIXED ||
        w32_u32(cc + 44) < SETTINGS || offset > size - HDR - SETTINGS) return LINEERR_INVALPARAM;   /* no 32-bit wrap */
    const uint8_t *ms = cc + w32_u32(cc + 40);
    struct tc_modem t = *m;
    t.cfg_options = w32_u16(b + 8) & 0xfu; t.wait_bong = w32_u16(b + 10);
    t.baud = w32_u32(dcb + 4); t.data_bits = dcb[18]; t.parity = dcb[19]; t.stop_bits = dcb[20];
    t.call_setup_fail = w32_u32(ms + 16); t.inactivity = w32_u32(ms + 20); t.volume = w32_u32(ms + 24);
    t.speaker_mode = w32_u32(ms + 28); t.options = w32_u32(ms + 32);
    if (!tc_modem_valid(&t)) return LINEERR_INVALPARAM;
    *m = t;
    return 0;
}
static LONG device_check(DWORD device)
{
    tapi_init_once();
    EnterCriticalSection(&tapi_lock);
    tapi_load_devices();
    LONG e = device < tapi_device_count ? 0 : (LONG)LINEERR_BADDEVICEID;
    LeaveCriticalSection(&tapi_lock);
    return e;
}
LONG W32API lineGetDevConfigA(DWORD device, VARSTRING *out, const char *klass)
{
    LONG e = device_check(device);
    if (e) return e;
    if (!valid_class(klass)) return LINEERR_INVALDEVICECLASS;
    if ((e = tapi_var_check(out, sizeof(*out)))) return e;
    uint8_t b[CFG_SIZE];
    EnterCriticalSection(&tapi_lock);
    encode(tapi_device_modem(&tapi_devices[device]), b);
    LeaveCriticalSection(&tapi_lock);
    out->dwStringFormat = STRINGFORMAT_BINARY;
    tapi_var_add(out, &out->dwStringSize, &out->dwStringOffset, b, CFG_SIZE);
    return 0;
}
LONG W32API lineGetDevConfig(DWORD device, VARSTRING *out, const char *klass) { return lineGetDevConfigA(device, out, klass); }
LONG W32API lineGetDevConfigW(DWORD device, VARSTRING *out, const WCHAR *klass)
{ char k[64]; if (klass && !tapi_wide_to_ansi(klass, k, sizeof(k))) return LINEERR_INVALDEVICECLASS; return lineGetDevConfigA(device, out, klass ? k : 0); }
LONG W32API lineSetDevConfigA(DWORD device, const void *config, DWORD size, const char *klass)
{
    LONG e = device_check(device);
    if (e) return e;
    if (!valid_class(klass)) return LINEERR_INVALDEVICECLASS;
    EnterCriticalSection(&tapi_lock);
    struct tapi_device *d = &tapi_devices[device];
    struct tc_modem m = *tapi_device_modem(d);
    e = decode(config, size, &m);
    if (!e) { d->config = m; d->has_config = 1; }
    LeaveCriticalSection(&tapi_lock);
    return e;
}
LONG W32API lineSetDevConfig(DWORD device, const void *config, DWORD size, const char *klass) { return lineSetDevConfigA(device, config, size, klass); }
LONG W32API lineSetDevConfigW(DWORD device, const void *config, DWORD size, const WCHAR *klass)
{ char k[64]; if (klass && !tapi_wide_to_ansi(klass, k, sizeof(k))) return LINEERR_INVALDEVICECLASS; return lineSetDevConfigA(device, config, size, klass ? k : 0); }
LONG W32API lineConfigDialogA(DWORD device, HWND owner, const char *klass)
{
    LONG e = device_check(device);
    if (e) return e;
    if (!valid_class(klass) && !tc_equal_nocase(klass, "tapi/line")) return LINEERR_INVALDEVICECLASS;
    struct tc_modem *m = tapi_alloc(sizeof(*m));
    if (!m) return LINEERR_NOMEM;
    EnterCriticalSection(&tapi_lock);
    *m = tapi_devices[device].modem;
    LeaveCriticalSection(&tapi_lock);
    e = tapi_modem_dialog(owner, m, 1);
    if (e > 0) e = 0;   /* Cancel */
    else if (!e) {
        EnterCriticalSection(&tapi_lock);
        tapi_devices[device].modem = *m;
        for (unsigned i = 0; i < TAPI_LINES; i++)
            if (tapi_lines[i].used && tapi_lines[i].device == device && (tapi_lines[i].line_states & LINEDEVSTATE_CONFIGCHANGE))
                tapi_post_line(&tapi_lines[i], LINE_LINEDEVSTATE, LINEDEVSTATE_CONFIGCHANGE, 0, 0);
        LeaveCriticalSection(&tapi_lock);
    }
    tapi_free(m);
    return e;
}
LONG W32API lineConfigDialog(DWORD device, HWND owner, const char *klass) { return lineConfigDialogA(device, owner, klass); }
LONG W32API lineConfigDialogW(DWORD device, HWND owner, const WCHAR *klass)
{ char k[64]; if (klass && !tapi_wide_to_ansi(klass, k, sizeof(k))) return LINEERR_INVALDEVICECLASS; return lineConfigDialogA(device, owner, klass ? k : 0); }
LONG W32API lineConfigDialogEditA(DWORD device, HWND owner, const char *klass, const void *in, DWORD size, VARSTRING *out)
{
    LONG e = device_check(device);
    if (e) return e;
    if (!valid_class(klass)) return LINEERR_INVALDEVICECLASS;
    if ((e = tapi_var_check(out, sizeof(*out)))) return e;
    struct tc_modem *m = tapi_alloc(sizeof(*m));
    if (!m) return LINEERR_NOMEM;
    EnterCriticalSection(&tapi_lock);
    *m = tapi_devices[device].modem;
    LeaveCriticalSection(&tapi_lock);
    e = decode(in, size, m);
    if (!e) e = tapi_modem_dialog(owner, m, 0);
    if (e > 0) e = 0;   /* Cancel returns the configuration it was given */
    if (!e) {
        uint8_t b[CFG_SIZE]; encode(m, b);
        out->dwStringFormat = STRINGFORMAT_BINARY;
        tapi_var_add(out, &out->dwStringSize, &out->dwStringOffset, b, CFG_SIZE);
    }
    tapi_free(m);
    return e;
}
LONG W32API lineConfigDialogEdit(DWORD device, HWND owner, const char *klass, const void *in, DWORD size, VARSTRING *out)
{ return lineConfigDialogEditA(device, owner, klass, in, size, out); }
LONG W32API lineConfigDialogEditW(DWORD device, HWND owner, const WCHAR *klass, const void *in, DWORD size, VARSTRING *out)
{ char k[64]; if (klass && !tapi_wide_to_ansi(klass, k, sizeof(k))) return LINEERR_INVALDEVICECLASS; return lineConfigDialogEditA(device, owner, klass ? k : 0, in, size, out); }
LONG W32API lineGetIconA(DWORD device, const char *klass, HICON *icon)
{
    LONG e = device_check(device);
    if (e) return e;
    if (!icon) return LINEERR_INVALPOINTER;
    if (klass && klass[0] && !valid_class(klass) && !tc_equal_nocase(klass, "tapi/line")) return LINEERR_INVALDEVICECLASS;
    *icon = LoadIconA(0, (const char *)(uintptr_t)32512);   /* IDI_APPLICATION: no modem icon resource */
    return 0;
}
LONG W32API lineGetIcon(DWORD device, const char *klass, HICON *icon) { return lineGetIconA(device, klass, icon); }
LONG W32API lineGetIconW(DWORD device, const WCHAR *klass, HICON *icon)
{ char k[64]; if (klass && !tapi_wide_to_ansi(klass, k, sizeof(k))) return LINEERR_INVALDEVICECLASS; return lineGetIconA(device, klass ? k : 0, icon); }

/* ---- providers ---- */
static const char provider_file[] = "UNIMDM.TSP";
LONG W32API lineGetProviderListA(DWORD version, LINEPROVIDERLIST *list)
{
    tapi_init_once();
    LONG e = tapi_check_version(version);
    if (e) return e;
    if ((e = tapi_var_check(list, sizeof(*list)))) return e;
    LINEPROVIDERENTRY entry = {1, 0, 0};
    list->dwNumProviders = 1;
    if (tapi_var_add(list, &list->dwProviderListSize, &list->dwProviderListOffset, &entry, sizeof(entry))) {
        LINEPROVIDERENTRY *x = (LINEPROVIDERENTRY *)((uint8_t *)list + list->dwProviderListOffset);
        tapi_var_add(list, &x->dwProviderFilenameSize, &x->dwProviderFilenameOffset, provider_file, sizeof(provider_file));
    } else list->dwNeededSize += sizeof(provider_file);
    return 0;
}
LONG W32API lineGetProviderList(DWORD version, LINEPROVIDERLIST *list) { return lineGetProviderListA(version, list); }
LONG W32API lineGetProviderListW(DWORD version, LINEPROVIDERLIST *list)
{
    LONG e = lineGetProviderListA(version, list);
    if (e) return e;   /* not fitting: the widening reports the Unicode upper bound */
    static const DWORD f[] = {4};   /* offsetof(LINEPROVIDERENTRY, dwProviderFilenameSize) */
    return tapi_widen_entries(list, list->dwProviderListOffset, 1, sizeof(LINEPROVIDERENTRY), f, 1, 0, 0, 0, 0, 0);
}
/* The universal modem driver is the only provider; others cannot be loaded. */
LONG W32API lineAddProviderA(const char *file, HWND owner, DWORD *id)
{
    (void)owner;
    if (!file || !id) return LINEERR_INVALPOINTER;
    return tc_equal_nocase(file, provider_file) ? (LONG)LINEERR_NOMULTIPLEINSTANCE : (LONG)LINEERR_INVALPARAM;
}
LONG W32API lineAddProvider(const char *file, HWND owner, DWORD *id) { return lineAddProviderA(file, owner, id); }
LONG W32API lineAddProviderW(const WCHAR *file, HWND owner, DWORD *id)
{ char f[260]; if (!file || !tapi_wide_to_ansi(file, f, sizeof(f))) return LINEERR_INVALPOINTER; return lineAddProviderA(f, owner, id); }
LONG W32API lineRemoveProvider(DWORD id, HWND owner) { (void)owner; return id == 1 ? (LONG)LINEERR_OPERATIONFAILED : (LONG)LINEERR_INVALPARAM; }
LONG W32API lineConfigProvider(HWND owner, DWORD id)
{
    if (id != 1) return LINEERR_INVALPARAM;
    tapi_init_once();
    return tapi_modems_dialog(owner);   /* Unimodem's provider configuration is the Modems applet */
}

/* ---- handoff priorities ---- */
static const char *const media_names[] = {"unknown", "interactivevoice", "automatedvoice", "datamodem", "g3fax", "tdd", "g4fax",
    "digitaldata", "teletex", "videotex", "telex", "mixed", "adsi", "voiceview"};
static const char *priority_value(DWORD media, DWORD request)
{
    if (request == LINEREQUESTMODE_MAKECALL && !media) return "RequestMakeCall";
    if (request == LINEREQUESTMODE_MEDIACALL && !media) return "RequestMediaCall";
    if (request) return 0;
    for (unsigned i = 0; i < 14; i++) if (media == (2u << i)) return media_names[i];
    return 0;
}
static void list_read(const char *value, char *out, unsigned cap)
{
    struct tc_registry r; tapi_registry(&r);
    uint32_t t = 0, n = cap - 1;
    out[0] = 0;
    if (!r.get(r.ctx, TC_HKCU, TC_KEY_HANDOFF, value, &t, out, &n) && t == TC_REG_SZ) { out[n] = 0; return; }
    n = cap - 1;
    if (!r.get(r.ctx, TC_HKLM, TC_KEY_HANDOFF, value, &t, out, &n) && t == TC_REG_SZ) { out[n] = 0; return; }
    out[0] = 0;
    if (tc_equal_nocase(value, "RequestMakeCall")) tc_copy(out, cap, "DIALER.EXE");
}
static unsigned position(const char *list, const char *app)
{
    unsigned index = 1;
    for (const char *p = list; *p; index++) {
        const char *e = p; while (*e && *e != ',') e++;
        char item[260]; unsigned n = 0;
        for (const char *x = p; x < e && n + 1 < sizeof(item); x++) item[n++] = *x;
        item[n] = 0;
        if (tc_equal_nocase(item, app)) return index;
        p = *e ? e + 1 : e;
    }
    return 0;
}
static const char *leaf(const char *app)
{
    const char *l = app;
    for (const char *p = app; *p; p++) if (*p == '\\' || *p == '/' || *p == ':') l = p + 1;
    return l;
}
LONG W32API lineGetAppPriorityA(const char *app, DWORD media, LINEEXTENSIONID *ext, DWORD request, VARSTRING *extname, DWORD *priority)
{
    (void)ext; (void)extname;
    tapi_init_once();
    if (!app || !priority) return LINEERR_INVALPOINTER;
    const char *value = priority_value(media, request);
    if (!value) return request ? (LONG)LINEERR_INVALREQUESTMODE : (LONG)LINEERR_INVALMEDIAMODE;
    char list[1024]; list_read(value, list, sizeof(list));
    *priority = position(list, leaf(app));
    return 0;
}
LONG W32API lineGetAppPriority(const char *app, DWORD media, LINEEXTENSIONID *ext, DWORD request, VARSTRING *extname, DWORD *priority)
{ return lineGetAppPriorityA(app, media, ext, request, extname, priority); }
LONG W32API lineSetAppPriorityA(const char *app, DWORD media, LINEEXTENSIONID *ext, DWORD request, const char *extname, DWORD priority)
{
    (void)ext; (void)extname;
    tapi_init_once();
    if (!app || !app[0]) return LINEERR_INVALAPPNAME;
    if (priority > 1) return LINEERR_INVALPARAM;   /* TAPI: 0 removes, 1 makes it the highest */
    const char *value = priority_value(media, request);
    if (!value) return request ? (LONG)LINEERR_INVALREQUESTMODE : (LONG)LINEERR_INVALMEDIAMODE;
    char list[1024], out[1024]; list_read(value, list, sizeof(list));
    const char *name = leaf(app);
    out[0] = 0;
    if (priority) tc_copy(out, sizeof(out), name);
    for (const char *p = list; *p;) {
        const char *e = p; while (*e && *e != ',') e++;
        char item[260]; unsigned n = 0;
        for (const char *x = p; x < e && n + 1 < sizeof(item); x++) item[n++] = *x;
        item[n] = 0;
        if (item[0] && !tc_equal_nocase(item, name)) { if (out[0]) tc_append(out, sizeof(out), ","); tc_append(out, sizeof(out), item); }
        p = *e ? e + 1 : e;
    }
    struct tc_registry r; tapi_registry(&r);
    return r.set(r.ctx, TC_HKCU, TC_KEY_HANDOFF, value, TC_REG_SZ, out, tc_len(out) + 1) ? (LONG)LINEERR_OPERATIONFAILED : 0;
}
LONG W32API lineSetAppPriority(const char *app, DWORD media, LINEEXTENSIONID *ext, DWORD request, const char *extname, DWORD priority)
{ return lineSetAppPriorityA(app, media, ext, request, extname, priority); }
LONG W32API lineHandoffA(HCALL h, const char *file, DWORD media)
{
    (void)file; (void)media;
    tapi_init_once();
    EnterCriticalSection(&tapi_lock);
    struct tapi_call *c = tapi_call_get(h);
    LONG e = !c ? (LONG)LINEERR_INVALCALLHANDLE : c->privilege != LINECALLPRIVILEGE_OWNER ? (LONG)LINEERR_NOTOWNER : 0;
    LeaveCriticalSection(&tapi_lock);
    /* TAPI state is per process here, so no other application has this
     * line open to receive the call. */
    return e ? e : (LONG)LINEERR_TARGETNOTFOUND;
}
LONG W32API lineHandoff(HCALL h, const char *file, DWORD media) { return lineHandoffA(h, file, media); }
