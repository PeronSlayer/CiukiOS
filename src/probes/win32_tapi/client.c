/* Authored Win32 TAPI client fixture (fx-tapi): a Windows 98-style data
 * call through tapi32.dll exactly as a communications program makes it:
 * lineInitializeEx (event mechanism), lineNegotiateAPIVersion,
 * lineGetDevCaps, lineGetTranslateCaps, tapiGetLocationInfo,
 * lineTranslateAddress, lineOpen, lineMakeCall, LINE_REPLY/LINE_CALLSTATE
 * through lineGetMessage, lineGetID("comm/datamodem"), lineDrop,
 * lineDeallocateCall, lineClose, lineShutdown and phoneInitializeEx.
 * The same source runs in the host model (tests/host/win32/tapi) and as
 * TAPICLIENT.EXE in the guest: "tapiclient [number]" prints one line per
 * step and "PASS tapi client" or "FAIL ...".
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <w32/tapi.h>
#include "client.h"

static void (*out)(const char *);
static char line_buf[512];
static void say(const char *a, const char *b)
{
    unsigned n = 0;
    for (const char *p = a; p && *p && n + 1 < sizeof(line_buf); p++) line_buf[n++] = *p;
    for (const char *p = b; p && *p && n + 1 < sizeof(line_buf); p++) line_buf[n++] = *p;
    line_buf[n] = 0;
    out(line_buf);
}
static void hex(char *s, uint32_t v) { static const char d[] = "0123456789abcdef"; s[0] = '0'; s[1] = 'x'; for (int i = 0; i < 8; i++) s[2 + i] = d[(v >> (28 - 4 * i)) & 15]; s[10] = 0; }
static void dec(char *s, uint32_t v) { char t[12]; int n = 0; do { t[n++] = (char)('0' + v % 10); v /= 10; } while (v); int i = 0; while (n) s[i++] = t[--n]; s[i] = 0; }
static int fail(const char *what, LONG e) { char h[12]; hex(h, (uint32_t)e); say("FAIL ", what); say("  error ", h); return 1; }
static uint8_t caps_buf[2048], trans_buf[4096], out_buf[1024], id_buf[512];

int tapi_client_run(const char *number, void (*print)(const char *))
{
    out = print;
    HLINEAPP app = 0; DWORD devices = 0, version = TAPI_CURRENT_VERSION;
    LINEINITIALIZEEXPARAMS params;
    for (unsigned i = 0; i < sizeof(params); i++) ((uint8_t *)&params)[i] = 0;
    params.dwTotalSize = sizeof(params); params.dwOptions = LINEINITIALIZEEXOPTION_USEEVENT;
    LONG e = lineInitializeExA(&app, 0, 0, "TAPI client fixture", &devices, &version, &params);
    if (e) return fail("lineInitializeEx", e);
    char n[16]; dec(n, devices); say("lines: ", n); hex(n, version); say("api version: ", n);
    if (!devices) { lineShutdown(app); return fail("no modem installed", 0); }
    DWORD api = 0; LINEEXTENSIONID ext;
    if ((e = lineNegotiateAPIVersion(app, 0, 0x00010003, 0x00020001, &api, &ext))) return fail("lineNegotiateAPIVersion", e);
    LINEDEVCAPS *caps = (LINEDEVCAPS *)caps_buf; caps->dwTotalSize = sizeof(caps_buf);
    if ((e = lineGetDevCapsA(app, 0, api, 0, caps))) return fail("lineGetDevCaps", e);
    say("line name: ", caps->dwLineNameSize ? (const char *)caps_buf + caps->dwLineNameOffset : "");
    dec(n, caps->dwMaxRate); say("max rate: ", n);
    if (!(caps->dwMediaModes & LINEMEDIAMODE_DATAMODEM)) return fail("no datamodem media mode", 0);
    LINETRANSLATECAPS *tc = (LINETRANSLATECAPS *)trans_buf; tc->dwTotalSize = sizeof(trans_buf);
    if ((e = lineGetTranslateCapsA(app, api, tc))) return fail("lineGetTranslateCaps", e);
    dec(n, tc->dwNumLocations); say("locations: ", n);
    char country[8], city[8];
    if ((e = tapiGetLocationInfoA(country, city))) return fail("tapiGetLocationInfo", e);
    say("country code: ", country); say("area code: ", city);
    LINETRANSLATEOUTPUT *t = (LINETRANSLATEOUTPUT *)out_buf; t->dwTotalSize = sizeof(out_buf);
    if ((e = lineTranslateAddressA(app, 0, api, number, 0, 0, t))) return fail("lineTranslateAddress", e);
    const char *dialable = (const char *)out_buf + t->dwDialableStringOffset;
    say("dialable: ", dialable); say("displayable: ", (const char *)out_buf + t->dwDisplayableStringOffset);
    HLINE line = 0;
    if ((e = lineOpenA(app, 0, &line, api, 0, 0x1234, LINECALLPRIVILEGE_NONE, LINEMEDIAMODE_DATAMODEM, 0))) return fail("lineOpen", e);
    LINECALLPARAMS cp;
    for (unsigned i = 0; i < sizeof(cp); i++) ((uint8_t *)&cp)[i] = 0;
    cp.dwTotalSize = sizeof(cp); cp.dwBearerMode = LINEBEARERMODE_VOICE; cp.dwMediaMode = LINEMEDIAMODE_DATAMODEM;
    HCALL call = 0;
    LONG request = lineMakeCallA(line, &call, dialable, 0, &cp);
    if (request <= 0) return fail("lineMakeCall", request);
    LONG drop = 0; int connected = 0, idle = 0, replied = 0, handle = 0, result = 1;
    for (unsigned steps = 0; steps < 64 && !idle; steps++) {
        LINEMESSAGE m;
        if ((e = lineGetMessage(app, &m, 120000))) { fail("lineGetMessage", e); break; }
        if (m.dwMessageID == LINE_REPLY) {
            hex(n, (uint32_t)m.dwParam2); say("LINE_REPLY ", n);
            if ((LONG)m.dwParam1 == request) { replied = 1; if (m.dwParam2) { fail("lineMakeCall reply", (LONG)m.dwParam2); break; } }
            continue;
        }
        if (m.dwMessageID == LINE_CALLINFO) { say("LINE_CALLINFO", ""); continue; }
        if (m.dwMessageID != LINE_CALLSTATE) continue;
        hex(n, (uint32_t)m.dwParam1); say("LINE_CALLSTATE ", n);
        if (m.dwParam1 == LINECALLSTATE_CONNECTED && !connected) {
            connected = 1;
            VARSTRING *v = (VARSTRING *)id_buf; v->dwTotalSize = sizeof(id_buf);
            if ((e = lineGetIDA(0, 0, call, LINECALLSELECT_CALL, v, "comm/datamodem"))) { fail("lineGetID", e); break; }
            if (v->dwStringFormat == STRINGFORMAT_BINARY && v->dwStringSize > sizeof(HANDLE)) {
                HANDLE port; uint8_t *src = id_buf + v->dwStringOffset;
                for (unsigned i = 0; i < sizeof(HANDLE); i++) ((uint8_t *)&port)[i] = src[i];
                say("comm handle for: ", (const char *)src + sizeof(HANDLE));
                handle = port != 0;
                CloseHandle(port);
            }
            LINECALLINFO *info = (LINECALLINFO *)caps_buf; info->dwTotalSize = sizeof(caps_buf);
            if (!lineGetCallInfoA(call, info)) { dec(n, info->dwRate); say("rate: ", n); }
            drop = lineDrop(call, 0, 0);
            if (drop <= 0) { fail("lineDrop", drop); break; }
        } else if (m.dwParam1 == LINECALLSTATE_DISCONNECTED) {
            dec(n, (uint32_t)m.dwParam2); say("disconnect mode: ", n);
            drop = lineDrop(call, 0, 0);
            if (drop <= 0) { fail("lineDrop", drop); break; }
        } else if (m.dwParam1 == LINECALLSTATE_IDLE) idle = 1;
    }
    if (idle) {
        if ((e = lineDeallocateCall(call))) fail("lineDeallocateCall", e);
        else result = connected && handle && replied ? 0 : 1;
    }
    lineClose(line);
    HPHONEAPP phone; DWORD phones = 99, pv = TAPI_CURRENT_VERSION;
    PHONEINITIALIZEEXPARAMS pp;
    for (unsigned i = 0; i < sizeof(pp); i++) ((uint8_t *)&pp)[i] = 0;
    pp.dwTotalSize = sizeof(pp); pp.dwOptions = 2;
    if (!phoneInitializeExA(&phone, 0, 0, "TAPI client fixture", &phones, &pv, &pp)) {
        dec(n, phones); say("phones: ", n);
        if (pp.Handles.hEvent) CloseHandle(pp.Handles.hEvent);
        phoneShutdown(phone);
    }
    lineShutdown(app);
    say(result ? "FAIL tapi client: no complete data call" : "PASS tapi client", "");
    return result;
}

#ifndef W32_HOST_MODEL
extern char *W32API GetCommandLineA(void);
extern HANDLE W32API GetStdHandle(DWORD);
extern void W32API ExitProcess(uint32_t);
static void console(const char *s)
{
    DWORD done; HANDLE h = GetStdHandle((DWORD)-11);
    unsigned n = 0; while (s[n]) n++;
    WriteFile(h, s, n, &done, 0); WriteFile(h, "\r\n", 2, &done, 0);
}
void W32API entry(void)
{
    const char *c = GetCommandLineA();
    /* skip the program name, quoted or not */
    if (*c == '"') { c++; while (*c && *c != '"') c++; if (*c) c++; } else while (*c && *c != ' ') c++;
    while (*c == ' ') c++;
    ExitProcess((uint32_t)tapi_client_run(*c ? c : "+1 (425) 555-0100", console));
}
#endif
