/* tapi32.dll line and call functions over the Unimodem line devices.
 *
 * Behaviour follows the TAPI 2.1 reference (Microsoft "Line Device
 * Functions") with the capabilities of the Windows 98 Unimodem service
 * provider: one address, one call, outbound data and interactive voice
 * calls, inbound data calls answered by lineAnswer, partial dialing with
 * lineDial, and no PBX features (hold, transfer, conference, park,
 * forwarding: LINEERR_OPERATIONUNAVAIL, unsupported.c).
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "internal.h"
#include <stddef.h>

#define LINEMAPPER 0xffffffffu
#define MEDIA_MODES (LINEMEDIAMODE_DATAMODEM | LINEMEDIAMODE_INTERACTIVEVOICE)
#define CALL_STATES (LINECALLSTATE_IDLE | LINECALLSTATE_OFFERING | LINECALLSTATE_ACCEPTED | LINECALLSTATE_DIALTONE | \
                     LINECALLSTATE_DIALING | LINECALLSTATE_PROCEEDING | LINECALLSTATE_CONNECTED | LINECALLSTATE_DISCONNECTED | \
                     LINECALLSTATE_UNKNOWN)
#define DISCONNECT_MODES (LINEDISCONNECTMODE_NORMAL | LINEDISCONNECTMODE_UNKNOWN | LINEDISCONNECTMODE_BUSY | \
                          LINEDISCONNECTMODE_NOANSWER | LINEDISCONNECTMODE_BADADDRESS | LINEDISCONNECTMODE_UNAVAIL | \
                          LINEDISCONNECTMODE_NODIALTONE | LINEDISCONNECTMODE_OUTOFORDER)
static const char device_classes[] = "tapi/line\0comm\0comm/datamodem\0comm/datamodem/portname\0";

static LONG app_device(HLINEAPP h, DWORD device, DWORD version)
{
    if (!tapi_app_get(h)) return LINEERR_INVALAPPHANDLE;
    if (device >= tapi_device_count) return LINEERR_BADDEVICEID;
    return tapi_check_version(version);
}
static int busy_device(unsigned index)
{
    struct tapi_device *d = &tapi_devices[index];
    return d->active && d->active->used && d->active->state != LINECALLSTATE_IDLE;
}

/* ---- capabilities ---- */
static DWORD devcap_flags(const struct tc_modem *m)
{
    DWORD f = LINEDEVCAPFLAGS_CLOSEDROP;
    if (m->dial_caps & 0x40u) f |= LINEDEVCAPFLAGS_DIALBILLING;
    if (m->dial_caps & 0x80u) f |= LINEDEVCAPFLAGS_DIALQUIET;
    if (m->dial_caps & 0x100u) f |= LINEDEVCAPFLAGS_DIALDIALTONE;
    return f;
}
LONG W32API lineGetDevCapsA(HLINEAPP h, DWORD device, DWORD version, DWORD ext, LINEDEVCAPS *caps)
{
    tapi_init_once();
    EnterCriticalSection(&tapi_lock);
    LONG e = app_device(h, device, version);
    if (!e && ext) e = LINEERR_INCOMPATIBLEEXTVERSION;
    if (!e) e = tapi_var_check(caps, version >= 0x00020000u ? sizeof(*caps) : offsetof(LINEDEVCAPS, dwSettableDevStatus));
    if (e) { LeaveCriticalSection(&tapi_lock); return e; }
    struct tapi_device *d = &tapi_devices[device];
    const struct tc_modem *m = &d->modem;
    static const char provider[] = "Modem";
    tapi_var_add(caps, &caps->dwProviderInfoSize, &caps->dwProviderInfoOffset, provider, sizeof(provider));
    tapi_var_add(caps, &caps->dwLineNameSize, &caps->dwLineNameOffset, m->name, tc_len(m->name) + 1);
    /* Unimodem device-specific data: the modem's class key under HKLM */
    uint8_t spec[8 + 96];
    char key[96]; tc_copy(key, sizeof(key), TC_KEY_MODEMS "\\"); tc_append(key, sizeof(key), m->key);
    w32_put32(spec, 1); w32_put32(spec + 4, 8); w32_copy(spec + 8, key, tc_len(key) + 1);
    tapi_var_add(caps, &caps->dwDevSpecificSize, &caps->dwDevSpecificOffset, spec, 8 + tc_len(key) + 1);
    caps->dwPermanentLineID = 0x00010000u | (device & 0xffffu);
    caps->dwStringFormat = STRINGFORMAT_ASCII;
    caps->dwAddressModes = LINEADDRESSMODE_ADDRESSID;
    caps->dwNumAddresses = 1;
    caps->dwBearerModes = LINEBEARERMODE_VOICE | LINEBEARERMODE_PASSTHROUGH;
    caps->dwMaxRate = m->max_dce ? m->max_dce : m->baud;
    caps->dwMediaModes = MEDIA_MODES;
    caps->dwDevCapFlags = devcap_flags(m);
    caps->dwMaxNumActiveCalls = 1;
    caps->dwAnswerMode = LINEANSWERMODE_NONE;
    caps->dwRingModes = 1;
    caps->dwLineStates = LINEDEVSTATE_OTHER | LINEDEVSTATE_RINGING | LINEDEVSTATE_CONNECTED | LINEDEVSTATE_DISCONNECTED |
        LINEDEVSTATE_INSERVICE | LINEDEVSTATE_OUTOFSERVICE | LINEDEVSTATE_OPEN | LINEDEVSTATE_CLOSE | LINEDEVSTATE_NUMCALLS |
        LINEDEVSTATE_REINIT | LINEDEVSTATE_CONFIGCHANGE | LINEDEVSTATE_TRANSLATECHANGE | LINEDEVSTATE_CAPSCHANGE;
    caps->MinDialParams.dwDialSpeed = caps->MaxDialParams.dwDialSpeed = caps->DefaultDialParams.dwDialSpeed = 0;
    caps->MaxDialParams.dwDialPause = 255000; caps->DefaultDialParams.dwDialPause = 2000;
    caps->MaxDialParams.dwWaitForDialtone = 255000; caps->DefaultDialParams.dwWaitForDialtone = 60000;
    caps->dwLineFeatures = busy_device(device) ? 0 : LINEFEATURE_MAKECALL;
    if (version >= 0x00020000u)
        tapi_var_add(caps, &caps->dwDeviceClassesSize, &caps->dwDeviceClassesOffset, device_classes, sizeof(device_classes));
    LeaveCriticalSection(&tapi_lock);
    return 0;
}
LONG W32API lineGetDevCaps(HLINEAPP h, DWORD device, DWORD version, DWORD ext, LINEDEVCAPS *caps)
{ return lineGetDevCapsA(h, device, version, ext, caps); }
LONG W32API lineGetAddressCapsA(HLINEAPP h, DWORD device, DWORD address, DWORD version, DWORD ext, LINEADDRESSCAPS *caps)
{
    tapi_init_once();
    EnterCriticalSection(&tapi_lock);
    LONG e = app_device(h, device, version);
    if (!e && address) e = LINEERR_INVALADDRESSID;
    if (!e && ext) e = LINEERR_INCOMPATIBLEEXTVERSION;
    if (!e) e = tapi_var_check(caps, version >= 0x00020000u ? sizeof(*caps) : offsetof(LINEADDRESSCAPS, dwPredictiveAutoTransferStates));
    if (e) { LeaveCriticalSection(&tapi_lock); return e; }
    caps->dwLineDeviceID = device;
    caps->dwAddressSharing = LINEADDRESSSHARING_PRIVATE;
    caps->dwCallInfoStates = LINECALLINFOSTATE_APPSPECIFIC | LINECALLINFOSTATE_RATE | LINECALLINFOSTATE_MEDIAMODE;
    caps->dwCallerIDFlags = caps->dwConnectedIDFlags = caps->dwRedirectionIDFlags = caps->dwRedirectingIDFlags = LINECALLPARTYID_UNAVAIL;
    caps->dwCalledIDFlags = LINECALLPARTYID_ADDRESS | LINECALLPARTYID_UNAVAIL;
    caps->dwCallStates = CALL_STATES;
    caps->dwDialToneModes = LINEDIALTONEMODE_NORMAL | LINEDIALTONEMODE_UNAVAIL;
    caps->dwBusyModes = LINEBUSYMODE_UNAVAIL;
    caps->dwDisconnectModes = DISCONNECT_MODES;
    caps->dwMaxNumActiveCalls = 1;
    caps->dwAddrCapFlags = LINEADDRCAPFLAGS_DIALED | LINEADDRCAPFLAGS_PARTIALDIAL;
    caps->dwCallFeatures = LINECALLFEATURE_ACCEPT | LINECALLFEATURE_ANSWER | LINECALLFEATURE_DIAL | LINECALLFEATURE_DROP;
    caps->dwAddressFeatures = busy_device(device) ? 0 : LINEADDRFEATURE_MAKECALL;
    if (version >= 0x00020000u) {
        caps->dwAvailableMediaModes = MEDIA_MODES;
        caps->dwConnectedModes = LINECONNECTEDMODE_ACTIVE;
        caps->dwOfferingModes = LINEOFFERINGMODE_ACTIVE;
        tapi_var_add(caps, &caps->dwDeviceClassesSize, &caps->dwDeviceClassesOffset, device_classes, sizeof(device_classes));
    }
    LeaveCriticalSection(&tapi_lock);
    return 0;
}
LONG W32API lineGetAddressCaps(HLINEAPP h, DWORD device, DWORD address, DWORD version, DWORD ext, LINEADDRESSCAPS *caps)
{ return lineGetAddressCapsA(h, device, address, version, ext, caps); }

/* ---- open/close ---- */
LONG W32API lineOpenA(HLINEAPP h, DWORD device, HLINE *out, DWORD version, DWORD ext, DWORD_PTR instance,
                      DWORD privileges, DWORD media, LINECALLPARAMS *params)
{
    tapi_init_once();
    if (!out) return LINEERR_INVALPOINTER;
    EnterCriticalSection(&tapi_lock);
    struct tapi_app *a = tapi_app_get(h);
    LONG e = a ? 0 : (LONG)LINEERR_INVALAPPHANDLE;
    if (!e && device == LINEMAPPER) {
        /* LINEMAPPER: the first device that can take the requested media */
        e = LINEERR_NODEVICE;
        DWORD want = params ? params->dwMediaMode : media;
        for (unsigned i = 0; i < tapi_device_count; i++) if (!(want & ~MEDIA_MODES) && !busy_device(i)) { device = i; e = 0; break; }
    }
    if (!e && device >= tapi_device_count) e = LINEERR_BADDEVICEID;
    if (!e) e = tapi_check_version(version);
    if (!e && ext) e = LINEERR_INCOMPATIBLEEXTVERSION;
    DWORD privilege = privileges & 7u;
    if (!e && ((privileges & ~7u & ~0x40000000u) || (privilege & (privilege - 1) && privilege != (LINECALLPRIVILEGE_MONITOR | LINECALLPRIVILEGE_OWNER))))
        e = LINEERR_INVALPRIVSELECT;
    if (!e && (privilege & LINECALLPRIVILEGE_OWNER) && (!media || (media & ~(MEDIA_MODES | LINEMEDIAMODE_UNKNOWN))))
        e = LINEERR_INVALMEDIAMODE;
    struct tapi_line *l = 0;
    for (unsigned i = 0; !e && i < TAPI_LINES && !l; i++) if (!tapi_lines[i].used) l = &tapi_lines[i];
    if (!e && !l) e = LINEERR_NOMEM;
    if (!e) e = tapi_device_start(&tapi_devices[device]);
    if (e) { LeaveCriticalSection(&tapi_lock); return e; }
    w32_fill(l, 0, sizeof(*l));
    l->used = 1; l->handle = tapi_new_handle(TAPI_HANDLE_LINE); l->device = device; l->version = version;
    l->privileges = privilege ? privilege : LINECALLPRIVILEGE_NONE; l->media_modes = media; l->app = a; l->instance = instance;
    if ((privilege & LINECALLPRIVILEGE_OWNER) && (media & LINEMEDIAMODE_DATAMODEM)) tapi_device_monitor(&tapi_devices[device], 1);
    *out = (HLINE)(uintptr_t)l->handle;
    for (unsigned i = 0; i < TAPI_LINES; i++) {
        struct tapi_line *o = &tapi_lines[i];
        if (o != l && o->used && o->device == device && (o->line_states & LINEDEVSTATE_OPEN)) tapi_post_line(o, LINE_LINEDEVSTATE, LINEDEVSTATE_OPEN, 0, 0);
    }
    LeaveCriticalSection(&tapi_lock);
    return 0;
}
LONG W32API lineOpen(HLINEAPP h, DWORD device, HLINE *out, DWORD version, DWORD ext, DWORD_PTR instance, DWORD privileges, DWORD media, LINECALLPARAMS *params)
{ return lineOpenA(h, device, out, version, ext, instance, privileges, media, params); }
LONG W32API lineOpenW(HLINEAPP h, DWORD device, HLINE *out, DWORD version, DWORD ext, DWORD_PTR instance, DWORD privileges, DWORD media, LINECALLPARAMS *params)
{ return lineOpenA(h, device, out, version, ext, instance, privileges, media, params); }

static void request_drop(struct tapi_device *d, struct tapi_call *c, DWORD request)
{
    c->drop_requested = 1; c->drop_request = request;
    d->command = CMD_DROP;
    tapi_device_wake(d);
}
LONG W32API lineClose(HLINE h)
{
    tapi_init_once();
    EnterCriticalSection(&tapi_lock);
    struct tapi_line *l = tapi_line_get(h);
    if (!l) { LeaveCriticalSection(&tapi_lock); return LINEERR_INVALLINEHANDLE; }
    struct tapi_device *d = &tapi_devices[l->device];
    /* LINEDEVCAPFLAGS_CLOSEDROP: the line's calls are dropped */
    struct tapi_call *pending = 0;
    for (unsigned i = 0; i < TAPI_CALLS; i++) {
        struct tapi_call *c = &tapi_calls[i];
        if (!c->used || c->line != l) continue;
        c->deallocated = 1;
        if (c->state != LINECALLSTATE_IDLE && d->active == c) { request_drop(d, c, 0); pending = c; }
        else { if (d->active == c) d->active = 0; w32_fill(c, 0, sizeof(*c)); }
    }
    if ((l->privileges & LINECALLPRIVILEGE_OWNER) && (l->media_modes & LINEMEDIAMODE_DATAMODEM)) tapi_device_monitor(d, 0);
    unsigned index = l->device;
    w32_fill(l, 0, sizeof(*l));
    int others = 0;
    for (unsigned i = 0; i < TAPI_LINES; i++) if (tapi_lines[i].used && tapi_lines[i].device == index) others = 1;
    LeaveCriticalSection(&tapi_lock);
    /* wait (bounded) for the hang-up, never holding the lock */
    for (unsigned waited = 0; pending && waited < 10000; waited += 20) {
        EnterCriticalSection(&tapi_lock);
        int done = d->active != pending;
        LeaveCriticalSection(&tapi_lock);
        if (done) break;
        Sleep(20);
    }
    if (!others) tapi_device_stop(d);
    return 0;
}

/* ---- calls ---- */
static LONG dial_check(const struct tc_modem *m, const char *address)
{
    char digits[TC_ADDRESS];
    if (tc_dial_digits(address, digits, sizeof(digits))) return LINEERR_INVALADDRESS;
    DWORD flags = devcap_flags(m);
    for (const char *p = digits; *p; p++) {
        if (*p == '?') return LINEERR_DIALPROMPT;
        if (*p == '$' && !(flags & LINEDEVCAPFLAGS_DIALBILLING)) return LINEERR_DIALBILLING;
        if (*p == '@' && !(flags & LINEDEVCAPFLAGS_DIALQUIET)) return LINEERR_DIALQUIET;
        if (*p == 'W' && !(flags & LINEDEVCAPFLAGS_DIALDIALTONE)) return LINEERR_DIALDIALTONE;
    }
    return 0;
}
static const char *param_string(const LINECALLPARAMS *p, DWORD size, DWORD offset)
{
    /* no 32-bit wrap: size and offset each checked against the total */
    if (!p || !size || offset < sizeof(*p) || size > p->dwTotalSize || offset > p->dwTotalSize - size) return 0;
    const char *s = (const char *)p + offset;
    return s[size - 1] ? 0 : s;
}
LONG W32API lineMakeCallA(HLINE h, HCALL *out, const char *address, DWORD country, LINECALLPARAMS *params)
{
    (void)country;
    tapi_init_once();
    if (!out) return LINEERR_INVALPOINTER;
    if (address && w32_strlen(address) >= TC_ADDRESS) return LINEERR_INVALADDRESS;
    EnterCriticalSection(&tapi_lock);
    struct tapi_line *l = tapi_line_get(h);
    LONG e = l ? 0 : (LONG)LINEERR_INVALLINEHANDLE;
    DWORD media = LINEMEDIAMODE_INTERACTIVEVOICE, bearer = LINEBEARERMODE_VOICE;
    if (!e && params) {
        /* every field read below (to the called party and comment) must be inside dwTotalSize */
        if (params->dwTotalSize < sizeof(LINECALLPARAMS)) e = LINEERR_STRUCTURETOOSMALL;
        else {
            if (params->dwMediaMode) media = params->dwMediaMode;
            if (params->dwBearerMode) bearer = params->dwBearerMode;
            if (media != LINEMEDIAMODE_DATAMODEM && media != LINEMEDIAMODE_INTERACTIVEVOICE) e = LINEERR_INVALMEDIAMODE;
            else if (bearer & ~(LINEBEARERMODE_VOICE | LINEBEARERMODE_PASSTHROUGH)) e = LINEERR_INVALBEARERMODE;
            else if (params->dwAddressMode == LINEADDRESSMODE_ADDRESSID && params->dwAddressID) e = LINEERR_INVALADDRESSID;
        }
    }
    struct tapi_device *d = l ? &tapi_devices[l->device] : 0;
    if (!e && busy_device(l->device)) e = LINEERR_CALLUNAVAIL;
    if (!e && address && address[0]) e = dial_check(tapi_device_modem(d), address);
    struct tapi_call *c = 0;
    for (unsigned i = 0; !e && i < TAPI_CALLS && !c; i++) if (!tapi_calls[i].used) c = &tapi_calls[i];
    if (!e && !c) e = LINEERR_NOMEM;
    if (e) { LeaveCriticalSection(&tapi_lock); return e; }
    if (d->active && d->active->used && d->active->state == LINECALLSTATE_IDLE) d->active = 0;
    w32_fill(c, 0, sizeof(*c));
    c->used = 1; c->handle = tapi_new_handle(TAPI_HANDLE_CALL); c->line = l;
    c->media_mode = media; c->bearer_mode = bearer; c->voice = media == LINEMEDIAMODE_INTERACTIVEVOICE;
    c->origin = LINECALLORIGIN_OUTBOUND; c->reason = LINECALLREASON_DIRECT; c->privilege = LINECALLPRIVILEGE_OWNER;
    c->state = 0;
    tc_copy(c->dialable, sizeof(c->dialable), address ? address : "");
    const char *party = params ? param_string(params, params->dwCalledPartySize, params->dwCalledPartyOffset) : 0;
    const char *comment = params ? param_string(params, params->dwCommentSize, params->dwCommentOffset) : 0;
    const char *display = params ? param_string(params, params->dwDisplayableAddressSize, params->dwDisplayableAddressOffset) : 0;
    tc_copy(c->called, sizeof(c->called), party ? party : display ? display : "");
    tc_copy(c->comment, sizeof(c->comment), comment ? comment : "");
    DWORD request = tapi_next_request();
    c->dial_request = request;
    d->active = c; d->state = DEV_DIALING;
    tc_copy(d->command_digits, sizeof(d->command_digits), c->dialable);
    d->command = CMD_DIAL;
    *out = (HCALL)(uintptr_t)c->handle;
    /* the worker opens the port (the COM lease decides) and then replies:
     * LINE_REPLY 0 before the call states, or LINEERR_RESOURCEUNAVAIL */
    tapi_device_wake(d);
    LeaveCriticalSection(&tapi_lock);
    return (LONG)request;
}
LONG W32API lineMakeCall(HLINE h, HCALL *out, const char *address, DWORD country, LINECALLPARAMS *params)
{ return lineMakeCallA(h, out, address, country, params); }
LONG W32API lineMakeCallW(HLINE h, HCALL *out, const WCHAR *address, DWORD country, LINECALLPARAMS *params)
{
    char a[TC_ADDRESS];
    if (address && !tapi_wide_to_ansi(address, a, sizeof(a))) return LINEERR_INVALADDRESS;
    return lineMakeCallA(h, out, address ? a : 0, country, params);
}
LONG W32API lineDialA(HCALL h, const char *address, DWORD country)
{
    (void)country;
    tapi_init_once();
    if (!address || !address[0] || w32_strlen(address) >= TC_ADDRESS) return LINEERR_INVALADDRESS;
    EnterCriticalSection(&tapi_lock);
    struct tapi_call *c = tapi_call_get(h);
    LONG e = c ? 0 : (LONG)LINEERR_INVALCALLHANDLE;
    struct tapi_device *d = c ? &tapi_devices[c->line->device] : 0;
    if (!e && c->privilege != LINECALLPRIVILEGE_OWNER) e = LINEERR_NOTOWNER;
    if (!e && (c->state != LINECALLSTATE_DIALTONE && c->state != LINECALLSTATE_DIALING)) e = LINEERR_INVALCALLSTATE;
    if (!e && (d->state != DEV_OFFHOOK || d->command)) e = LINEERR_INVALCALLSTATE;
    if (!e) { char tmp[TC_ADDRESS]; tc_copy(tmp, sizeof(tmp), address); unsigned n = tc_len(tmp); if (n && tmp[n - 1] == ';') tmp[n - 1] = 0; e = tmp[0] ? dial_check(tapi_device_modem(d), tmp) : 0; }
    if (e) { LeaveCriticalSection(&tapi_lock); return e; }
    DWORD request = tapi_next_request();
    tc_copy(d->command_digits, sizeof(d->command_digits), address);
    tc_append(c->dialable, sizeof(c->dialable), address);
    d->command = CMD_DIALMORE; d->state = DEV_DIALING;
    tapi_reply(c->line, request, 0);
    tapi_device_wake(d);
    LeaveCriticalSection(&tapi_lock);
    return (LONG)request;
}
LONG W32API lineDial(HCALL h, const char *address, DWORD country) { return lineDialA(h, address, country); }
LONG W32API lineDialW(HCALL h, const WCHAR *address, DWORD country)
{
    char a[TC_ADDRESS];
    if (!address || !tapi_wide_to_ansi(address, a, sizeof(a))) return LINEERR_INVALADDRESS;
    return lineDialA(h, a, country);
}
LONG W32API lineDrop(HCALL h, const char *info, DWORD size)
{
    (void)info; (void)size;
    tapi_init_once();
    EnterCriticalSection(&tapi_lock);
    struct tapi_call *c = tapi_call_get(h);
    LONG e = c ? 0 : (LONG)LINEERR_INVALCALLHANDLE;
    if (!e && c->privilege != LINECALLPRIVILEGE_OWNER) e = LINEERR_NOTOWNER;
    if (!e && (c->state == LINECALLSTATE_IDLE || c->drop_request)) e = LINEERR_INVALCALLSTATE;
    if (e) { LeaveCriticalSection(&tapi_lock); return e; }
    struct tapi_device *d = &tapi_devices[c->line->device];
    DWORD request = tapi_next_request();
    if (d->active == c) request_drop(d, c, request);
    else { tapi_call_state(c, LINECALLSTATE_IDLE, 0); tapi_reply(c->line, request, 0); }
    LeaveCriticalSection(&tapi_lock);
    return (LONG)request;
}
LONG W32API lineAnswer(HCALL h, const char *info, DWORD size)
{
    (void)info; (void)size;
    tapi_init_once();
    EnterCriticalSection(&tapi_lock);
    struct tapi_call *c = tapi_call_get(h);
    LONG e = c ? 0 : (LONG)LINEERR_INVALCALLHANDLE;
    if (!e && c->privilege != LINECALLPRIVILEGE_OWNER) e = LINEERR_NOTOWNER;
    if (!e && c->state != LINECALLSTATE_OFFERING && c->state != LINECALLSTATE_ACCEPTED) e = LINEERR_INVALCALLSTATE;
    struct tapi_device *d = c ? &tapi_devices[c->line->device] : 0;
    if (!e && d->command) e = LINEERR_INVALCALLSTATE;
    if (e) { LeaveCriticalSection(&tapi_lock); return e; }
    DWORD request = tapi_next_request();
    d->command = CMD_ANSWER; d->state = DEV_DIALING;
    tapi_reply(c->line, request, 0);
    tapi_device_wake(d);
    LeaveCriticalSection(&tapi_lock);
    return (LONG)request;
}
LONG W32API lineAccept(HCALL h, const char *info, DWORD size)
{
    (void)info; (void)size;
    tapi_init_once();
    EnterCriticalSection(&tapi_lock);
    struct tapi_call *c = tapi_call_get(h);
    LONG e = c ? 0 : (LONG)LINEERR_INVALCALLHANDLE;
    if (!e && c->privilege != LINECALLPRIVILEGE_OWNER) e = LINEERR_NOTOWNER;
    if (!e && c->state != LINECALLSTATE_OFFERING) e = LINEERR_INVALCALLSTATE;
    if (e) { LeaveCriticalSection(&tapi_lock); return e; }
    DWORD request = tapi_next_request();
    tapi_call_state(c, LINECALLSTATE_ACCEPTED, 0);
    tapi_reply(c->line, request, 0);
    LeaveCriticalSection(&tapi_lock);
    return (LONG)request;
}
LONG W32API lineDeallocateCall(HCALL h)
{
    tapi_init_once();
    EnterCriticalSection(&tapi_lock);
    struct tapi_call *c = tapi_call_get(h);
    LONG e = c ? 0 : (LONG)LINEERR_INVALCALLHANDLE;
    if (!e && c->state != LINECALLSTATE_IDLE && c->privilege == LINECALLPRIVILEGE_OWNER) e = LINEERR_INVALCALLSTATE;
    if (!e) {
        struct tapi_device *d = &tapi_devices[c->line->device];
        if (d->active == c) d->active = 0;
        w32_fill(c, 0, sizeof(*c));
    }
    LeaveCriticalSection(&tapi_lock);
    return e;
}
LONG W32API lineSetCallPrivilege(HCALL h, DWORD privilege)
{
    tapi_init_once();
    if (privilege != LINECALLPRIVILEGE_MONITOR && privilege != LINECALLPRIVILEGE_OWNER) return LINEERR_INVALCALLPRIVILEGE;
    EnterCriticalSection(&tapi_lock);
    struct tapi_call *c = tapi_call_get(h);
    LONG e = c ? 0 : (LONG)LINEERR_INVALCALLHANDLE;
    /* the single owner of a call cannot give ownership away while it is active */
    if (!e && privilege == LINECALLPRIVILEGE_MONITOR && c->state != LINECALLSTATE_IDLE) e = LINEERR_INVALCALLSTATE;
    if (!e) c->privilege = privilege;
    LeaveCriticalSection(&tapi_lock);
    return e;
}
LONG W32API lineSetAppSpecific(HCALL h, DWORD value)
{
    tapi_init_once();
    EnterCriticalSection(&tapi_lock);
    struct tapi_call *c = tapi_call_get(h);
    LONG e = c ? 0 : (LONG)LINEERR_INVALCALLHANDLE;
    if (!e && c->privilege != LINECALLPRIVILEGE_OWNER) e = LINEERR_NOTOWNER;
    if (!e && c->app_specific != value) {
        c->app_specific = value;
        tapi_post(c->line->app, c->handle, LINE_CALLINFO, c->line->instance, LINECALLINFOSTATE_APPSPECIFIC, 0, 0);
    }
    LeaveCriticalSection(&tapi_lock);
    return e;
}
LONG W32API lineSetMediaMode(HCALL h, DWORD media)
{
    tapi_init_once();
    if (!media || (media & ~(MEDIA_MODES | LINEMEDIAMODE_UNKNOWN))) return LINEERR_INVALMEDIAMODE;
    EnterCriticalSection(&tapi_lock);
    struct tapi_call *c = tapi_call_get(h);
    LONG e = c ? 0 : (LONG)LINEERR_INVALCALLHANDLE;
    if (!e && c->media_mode != media) {
        c->media_mode = media;
        tapi_post(c->line->app, c->handle, LINE_CALLINFO, c->line->instance, LINECALLINFOSTATE_MEDIAMODE, 0, 0);
    }
    LeaveCriticalSection(&tapi_lock);
    return e;
}
LONG W32API lineMonitorMedia(HCALL h, DWORD media)
{
    tapi_init_once();
    EnterCriticalSection(&tapi_lock);
    LONG e = tapi_call_get(h) ? 0 : (LONG)LINEERR_INVALCALLHANDLE;
    LeaveCriticalSection(&tapi_lock);
    /* Unimodem detects no media type on a data-only modem. */
    return e ? e : media ? (LONG)LINEERR_INVALMEDIAMODE : 0;
}

/* ---- status ---- */
static DWORD call_features(const struct tapi_call *c, const struct tapi_device *d)
{
    if (c->privilege != LINECALLPRIVILEGE_OWNER) return 0;
    switch (c->state) {
    case LINECALLSTATE_OFFERING: return LINECALLFEATURE_ACCEPT | LINECALLFEATURE_ANSWER | LINECALLFEATURE_DROP;
    case LINECALLSTATE_ACCEPTED: return LINECALLFEATURE_ANSWER | LINECALLFEATURE_DROP;
    case LINECALLSTATE_DIALTONE: case LINECALLSTATE_DIALING:
        return LINECALLFEATURE_DROP | (d->state == DEV_OFFHOOK ? LINECALLFEATURE_DIAL : 0);
    case LINECALLSTATE_PROCEEDING: case LINECALLSTATE_CONNECTED: case LINECALLSTATE_DISCONNECTED: return LINECALLFEATURE_DROP;
    default: return 0;
    }
}
LONG W32API lineGetCallStatus(HCALL h, LINECALLSTATUS *s)
{
    tapi_init_once();
    EnterCriticalSection(&tapi_lock);
    struct tapi_call *c = tapi_call_get(h);
    LONG e = c ? 0 : (LONG)LINEERR_INVALCALLHANDLE;
    if (!e) e = tapi_var_check(s, c->line->version >= 0x00020000u ? sizeof(*s) : offsetof(LINECALLSTATUS, dwCallFeatures2));
    if (!e) {
        s->dwCallState = c->state ? c->state : LINECALLSTATE_UNKNOWN; s->dwCallStateMode = c->state_mode;
        s->dwCallPrivilege = c->privilege; s->dwCallFeatures = call_features(c, &tapi_devices[c->line->device]);
        if (c->line->version >= 0x00020000u) s->tStateEntryTime = c->entered;
    }
    LeaveCriticalSection(&tapi_lock);
    return e;
}
LONG W32API lineGetCallInfoA(HCALL h, LINECALLINFO *info)
{
    tapi_init_once();
    EnterCriticalSection(&tapi_lock);
    struct tapi_call *c = tapi_call_get(h);
    LONG e = c ? 0 : (LONG)LINEERR_INVALCALLHANDLE;
    if (!e) e = tapi_var_check(info, c->line->version >= 0x00020000u ? sizeof(*info) : offsetof(LINECALLINFO, dwCallTreatment));
    if (e) { LeaveCriticalSection(&tapi_lock); return e; }
    info->hLine = (HLINE)(uintptr_t)c->line->handle;
    info->dwLineDeviceID = c->line->device;
    info->dwBearerMode = c->bearer_mode; info->dwRate = c->rate; info->dwMediaMode = c->media_mode;
    info->dwAppSpecific = c->app_specific; info->dwCallID = c->handle & 0xffffu;
    info->dwCallStates = CALL_STATES; info->dwOrigin = c->origin; info->dwReason = c->reason;
    info->dwNumOwners = c->privilege == LINECALLPRIVILEGE_OWNER; info->dwNumMonitors = c->privilege == LINECALLPRIVILEGE_MONITOR;
    info->dwTrunk = 0xffffffffu;
    info->dwCallerIDFlags = c->inbound ? LINECALLPARTYID_UNKNOWN : LINECALLPARTYID_UNAVAIL;
    info->dwConnectedIDFlags = info->dwRedirectionIDFlags = info->dwRedirectingIDFlags = LINECALLPARTYID_UNAVAIL;
    info->dwCalledIDFlags = !c->inbound && c->dialable[0] ? LINECALLPARTYID_ADDRESS : LINECALLPARTYID_UNAVAIL;
    if (info->dwCalledIDFlags == LINECALLPARTYID_ADDRESS)
        tapi_var_add(info, &info->dwCalledIDSize, &info->dwCalledIDOffset, c->dialable, tc_len(c->dialable) + 1);
    const char *app = c->line->app ? c->line->app->name : "";
    tapi_var_add(info, &info->dwAppNameSize, &info->dwAppNameOffset, app, tc_len(app) + 1);
    if (c->called[0]) tapi_var_add(info, &info->dwCalledPartySize, &info->dwCalledPartyOffset, c->called, tc_len(c->called) + 1);
    if (c->comment[0]) tapi_var_add(info, &info->dwCommentSize, &info->dwCommentOffset, c->comment, tc_len(c->comment) + 1);
    LeaveCriticalSection(&tapi_lock);
    return 0;
}
LONG W32API lineGetCallInfo(HCALL h, LINECALLINFO *info) { return lineGetCallInfoA(h, info); }
LONG W32API lineGetLineDevStatusA(HLINE h, LINEDEVSTATUS *s)
{
    tapi_init_once();
    EnterCriticalSection(&tapi_lock);
    struct tapi_line *l = tapi_line_get(h);
    LONG e = l ? 0 : (LONG)LINEERR_INVALLINEHANDLE;
    if (!e) e = tapi_var_check(s, l->version >= 0x00020000u ? sizeof(*s) : offsetof(LINEDEVSTATUS, dwAvailableMediaModes));
    if (!e) {
        for (unsigned i = 0; i < TAPI_LINES; i++) if (tapi_lines[i].used && tapi_lines[i].device == l->device) {
            s->dwNumOpens++;
            if (tapi_lines[i].privileges & LINECALLPRIVILEGE_OWNER) s->dwOpenMediaModes |= tapi_lines[i].media_modes;
        }
        int busy = busy_device(l->device);
        s->dwNumActiveCalls = busy;
        s->dwLineFeatures = busy ? 0 : LINEFEATURE_MAKECALL;
        s->dwDevStatusFlags = LINEDEVSTATUSFLAGS_CONNECTED | LINEDEVSTATUSFLAGS_INSERVICE;
        if (l->version >= 0x00020000u) s->dwAvailableMediaModes = MEDIA_MODES;
    }
    LeaveCriticalSection(&tapi_lock);
    return e;
}
LONG W32API lineGetLineDevStatus(HLINE h, LINEDEVSTATUS *s) { return lineGetLineDevStatusA(h, s); }
LONG W32API lineGetAddressStatusA(HLINE h, DWORD address, LINEADDRESSSTATUS *s)
{
    tapi_init_once();
    EnterCriticalSection(&tapi_lock);
    struct tapi_line *l = tapi_line_get(h);
    LONG e = l ? 0 : (LONG)LINEERR_INVALLINEHANDLE;
    if (!e && address) e = LINEERR_INVALADDRESSID;
    if (!e) e = tapi_var_check(s, sizeof(*s));
    if (!e) {
        int busy = busy_device(l->device);
        s->dwNumInUse = busy; s->dwNumActiveCalls = busy;
        s->dwAddressFeatures = busy ? 0 : LINEADDRFEATURE_MAKECALL;
        s->dwNumRingsNoAnswer = l->num_rings;
    }
    LeaveCriticalSection(&tapi_lock);
    return e;
}
LONG W32API lineGetAddressStatus(HLINE h, DWORD a, LINEADDRESSSTATUS *s) { return lineGetAddressStatusA(h, a, s); }
LONG W32API lineGetAddressIDA(HLINE h, DWORD *id, DWORD mode, const char *address, DWORD size)
{
    tapi_init_once();
    if (!id || !address) return LINEERR_INVALPOINTER;
    if (mode != LINEADDRESSMODE_DIALABLEADDR) return LINEERR_INVALADDRESSMODE;
    (void)size;
    EnterCriticalSection(&tapi_lock);
    LONG e = tapi_line_get(h) ? 0 : (LONG)LINEERR_INVALLINEHANDLE;
    LeaveCriticalSection(&tapi_lock);
    if (!e) *id = 0;   /* the modem's single address */
    return e;
}
LONG W32API lineGetAddressID(HLINE h, DWORD *id, DWORD mode, const char *address, DWORD size) { return lineGetAddressIDA(h, id, mode, address, size); }
LONG W32API lineSetStatusMessages(HLINE h, DWORD line_states, DWORD address_states)
{
    tapi_init_once();
    EnterCriticalSection(&tapi_lock);
    struct tapi_line *l = tapi_line_get(h);
    LONG e = l ? 0 : (LONG)LINEERR_INVALLINEHANDLE;
    if (!e && (line_states & ~0x01ffffffu)) e = LINEERR_INVALLINESTATE;
    if (!e && (address_states & ~0x1ffu)) e = LINEERR_INVALADDRESSSTATE;
    if (!e) { l->line_states = line_states; l->address_states = address_states; }
    LeaveCriticalSection(&tapi_lock);
    return e;
}
LONG W32API lineGetStatusMessages(HLINE h, DWORD *line_states, DWORD *address_states)
{
    tapi_init_once();
    if (!line_states || !address_states) return LINEERR_INVALPOINTER;
    EnterCriticalSection(&tapi_lock);
    struct tapi_line *l = tapi_line_get(h);
    LONG e = l ? 0 : (LONG)LINEERR_INVALLINEHANDLE;
    if (!e) { *line_states = l->line_states; *address_states = l->address_states; }
    LeaveCriticalSection(&tapi_lock);
    return e;
}
LONG W32API lineSetNumRings(HLINE h, DWORD address, DWORD rings)
{
    tapi_init_once();
    EnterCriticalSection(&tapi_lock);
    struct tapi_line *l = tapi_line_get(h);
    LONG e = l ? 0 : (LONG)LINEERR_INVALLINEHANDLE;
    if (!e && address) e = LINEERR_INVALADDRESSID;
    if (!e) l->num_rings = rings;
    LeaveCriticalSection(&tapi_lock);
    return e;
}
LONG W32API lineGetNumRings(HLINE h, DWORD address, DWORD *rings)
{
    tapi_init_once();
    if (!rings) return LINEERR_INVALPOINTER;
    EnterCriticalSection(&tapi_lock);
    struct tapi_line *l = tapi_line_get(h);
    LONG e = l ? 0 : (LONG)LINEERR_INVALLINEHANDLE;
    if (!e && address) e = LINEERR_INVALADDRESSID;
    if (!e) {
        /* the minimum over all applications that set a value, else 0xFFFFFFFF */
        DWORD best = 0xffffffffu;
        for (unsigned i = 0; i < TAPI_LINES; i++) if (tapi_lines[i].used && tapi_lines[i].device == l->device && tapi_lines[i].num_rings && tapi_lines[i].num_rings < best) best = tapi_lines[i].num_rings;
        *rings = best;
    }
    LeaveCriticalSection(&tapi_lock);
    return e;
}
LONG W32API lineGetNewCalls(HLINE h, DWORD address, DWORD select, LINECALLLIST *list)
{
    tapi_init_once();
    if (select != LINECALLSELECT_LINE && select != LINECALLSELECT_ADDRESS) return LINEERR_INVALCALLSELECT;
    EnterCriticalSection(&tapi_lock);
    struct tapi_line *l = tapi_line_get(h);
    LONG e = l ? 0 : (LONG)LINEERR_INVALLINEHANDLE;
    if (!e && select == LINECALLSELECT_ADDRESS && address) e = LINEERR_INVALADDRESSID;
    if (!e) e = tapi_var_check(list, sizeof(*list));
    if (!e) {
        /* calls of this device that the application does not own yet: none,
         * a call is created for one owner line (monitor lines see none) */
        HCALL calls[1]; DWORD n = 0;
        list->dwCallsNumEntries = n;
        if (n) tapi_var_add(list, &list->dwCallsSize, &list->dwCallsOffset, calls, n * sizeof(HCALL));
    }
    LeaveCriticalSection(&tapi_lock);
    return e;
}

/* ---- comm handle (lineGetID) ---- */
LONG W32API lineGetIDA(HLINE hl, DWORD address, HCALL hc, DWORD select, VARSTRING *out, const char *klass)
{
    tapi_init_once();
    if (!klass) return LINEERR_INVALPOINTER;
    EnterCriticalSection(&tapi_lock);
    struct tapi_line *l = 0; struct tapi_call *c = 0; LONG e = 0;
    if (select == LINECALLSELECT_CALL) { c = tapi_call_get(hc); if (!c) e = LINEERR_INVALCALLHANDLE; else l = c->line; }
    else if (select == LINECALLSELECT_LINE || select == LINECALLSELECT_ADDRESS) {
        l = tapi_line_get(hl);
        if (!l) e = LINEERR_INVALLINEHANDLE;
        else if (select == LINECALLSELECT_ADDRESS && address) e = LINEERR_INVALADDRESSID;
    } else e = LINEERR_INVALCALLSELECT;
    if (!e) e = tapi_var_check(out, sizeof(*out));
    if (e) { LeaveCriticalSection(&tapi_lock); return e; }
    struct tapi_device *d = &tapi_devices[l->device];
    if (tc_equal_nocase(klass, "tapi/line")) {
        DWORD id = l->device;
        out->dwStringFormat = STRINGFORMAT_BINARY;
        tapi_var_add(out, &out->dwStringSize, &out->dwStringOffset, &id, sizeof(id));
    } else if (tc_equal_nocase(klass, "comm/datamodem/portname") || tc_equal_nocase(klass, "comm")) {
        out->dwStringFormat = STRINGFORMAT_ASCII;
        tapi_var_add(out, &out->dwStringSize, &out->dwStringOffset, d->modem.port, tc_len(d->modem.port) + 1);
    } else if (tc_equal_nocase(klass, "comm/datamodem")) {
        /* a duplicate of the open port, followed by the modem name; the
         * application closes the handle (Unimodem, lineGetID remarks) */
        if (!d->port) e = LINEERR_OPERATIONFAILED;
        else {
            HANDLE dup = 0;
            if (!DuplicateHandle(GetCurrentProcess(), d->port, GetCurrentProcess(), &dup, 0, 0, 2)) e = LINEERR_OPERATIONFAILED;
            else {
                unsigned n = tc_len(d->modem.name) + 1;
                uint8_t *buf = tapi_alloc(sizeof(HANDLE) + n);
                if (!buf) { CloseHandle(dup); e = LINEERR_NOMEM; }
                else {
                    w32_copy(buf, &dup, sizeof(HANDLE)); w32_copy(buf + sizeof(HANDLE), d->modem.name, n);
                    out->dwStringFormat = STRINGFORMAT_BINARY;
                    if (!tapi_var_add(out, &out->dwStringSize, &out->dwStringOffset, buf, sizeof(HANDLE) + n)) CloseHandle(dup);
                    tapi_free(buf);
                }
            }
        }
    } else e = LINEERR_INVALDEVICECLASS;   /* wave/in, wave/out: no voice modem */
    LeaveCriticalSection(&tapi_lock);
    return e;
}
LONG W32API lineGetID(HLINE hl, DWORD address, HCALL hc, DWORD select, VARSTRING *out, const char *klass)
{ return lineGetIDA(hl, address, hc, select, out, klass); }
LONG W32API lineGetIDW(HLINE hl, DWORD address, HCALL hc, DWORD select, VARSTRING *out, const WCHAR *klass)
{
    char k[64];
    if (!klass || !tapi_wide_to_ansi(klass, k, sizeof(k))) return LINEERR_INVALDEVICECLASS;
    LONG e = lineGetIDA(hl, address, hc, select, out, k);
    if (!e && out->dwStringFormat == STRINGFORMAT_ASCII) {
        /* text identifiers (the port name) are UTF-16 for the W caller */
        static const DWORD field[] = {offsetof(VARSTRING, dwStringSize)};
        e = tapi_widen(out, sizeof(*out), field, 1);
        out->dwStringFormat = STRINGFORMAT_UNICODE;
    }
    return e;
}
