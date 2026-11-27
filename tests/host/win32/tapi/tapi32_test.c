/* tapi32.dll production sources over the host Win32 model, with the
 * simulated V.250 modem on COM2: the TAPI client fixture's data call, the
 * hidden-window callback path, voice/partial/inbound calls, failures,
 * lineGetID handles, DEVCFG, translation and location functions, assisted
 * telephony and the PBX functions Unimodem refuses.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#define _POSIX_C_SOURCE 200809L
#include "../../../../sdk/win32/tapi32/internal.h"
#include "../../../../src/probes/win32_tapi/client.h"
#include "memreg.h"
#include "modem_fixture.h"
#include "win32_fake.h"
#include <assert.h>
#include <pthread.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static struct memreg *reg;
static struct tc_registry r;
static struct fake_modem *modem;
static char dir[512];
static char transcript[16384];

static void print(const char *s) { printf("  client: %s\n", s); fflush(stdout); }

struct seen { DWORD id, device; DWORD_PTR p1, p2, p3, instance; };
static struct seen events[256]; static unsigned nevents;
static void W32API callback(DWORD device, DWORD id, DWORD_PTR instance, DWORD_PTR p1, DWORD_PTR p2, DWORD_PTR p3)
{
    if (nevents < 256) events[nevents++] = (struct seen){id, device, p1, p2, p3, instance};
}
static int saw_state(DWORD state) { for (unsigned i = 0; i < nevents; i++) if (events[i].id == LINE_CALLSTATE && events[i].p1 == state) return (int)i + 1; return 0; }
static int wait_state(DWORD state, unsigned ms)
{
    for (unsigned t = 0; t < ms; t += 50) { if (saw_state(state)) return 1; fake_pump(50); }
    return saw_state(state) != 0;
}
static int wait_event(HLINEAPP app, LINEMESSAGE *m, DWORD id, DWORD p1)
{
    for (unsigned i = 0; i < 64; i++) {
        if (lineGetMessage(app, m, 20000)) return 0;
        if (m->dwMessageID == id && (p1 == (DWORD)-1 || m->dwParam1 == p1)) return 1;
    }
    return 0;
}

static void install(void)
{
    struct tc_modem m = {0};
    strcpy(m.port, "COM2"); strcpy(m.key, "0000");
    tc_modem_standard(&m, 56000);
    assert(!tc_modem_save(&r, &m));
    struct tc_settings *s = calloc(1, sizeof(*s));
    tc_defaults(s, 1);
    struct tc_location *l = (struct tc_location *)tc_current(s);
    strcpy(l->name, "Office"); strcpy(l->area, "425"); strcpy(l->local_access, "9"); strcpy(l->ld_access, "9");
    assert(!tc_save(&r, s));
    free(s);
}

static void test_client(void)
{
    assert(tapi_client_run("+1 (206) 555-0100", print) == 0);
    fm_commands(modem, transcript, sizeof(transcript));
    assert(fm_saw(modem, "ATDT912065550100") && fm_saw(modem, "ATH"));
    assert(!fake_port_open(2));
    char path[600]; snprintf(path, sizeof(path), "%s/Standard 56000 bps Modem.txt", dir);
    FILE *f = fopen(path, "r"); assert(f);
    char log[4096]; size_t n = fread(log, 1, sizeof(log) - 1, f); log[n] = 0; fclose(f);
    assert(strstr(log, "Send: ATDT912065550100<cr>") && strstr(log, "Recv: CONNECT 28800") && strstr(log, "in use."));
    puts("PASS client fixture: event-mode data call, comm/datamodem handle, drop, deallocate, modem log");
}

static void test_hidden_window_voice(void)
{
    HLINEAPP app; DWORD devices = 0; HLINE line; HCALL call;
    nevents = 0;
    assert(!lineInitialize(&app, 0, callback, "Voice", &devices) && devices == 1);
    assert(!lineOpenA(app, 0, &line, 0x00010004, 0, 77, LINECALLPRIVILEGE_NONE, 0, 0));
    LONG req = lineMakeCallA(line, &call, "T5551212", 0, 0);   /* default call parameters: interactive voice */
    assert(req > 0);
    assert(wait_state(LINECALLSTATE_CONNECTED, 5000));
    assert(nevents && events[0].id == LINE_REPLY && events[0].p1 == (DWORD)req && events[0].p2 == 0 && events[0].instance == 77);
    assert(saw_state(LINECALLSTATE_DIALTONE) < saw_state(LINECALLSTATE_DIALING) && saw_state(LINECALLSTATE_DIALING) < saw_state(LINECALLSTATE_PROCEEDING) &&
           saw_state(LINECALLSTATE_PROCEEDING) < saw_state(LINECALLSTATE_CONNECTED));
    assert(!strcmp(fm_last_dial(modem), "T5551212;") && fm_offhook(modem) && !fm_online(modem));
    LINECALLSTATUS st = {.dwTotalSize = sizeof(st)};
    assert(!lineGetCallStatus(call, &st) && st.dwCallState == LINECALLSTATE_CONNECTED && (st.dwCallFeatures & LINECALLFEATURE_DROP));
    LINECALLINFO *info = calloc(1, 1024); info->dwTotalSize = 1024;
    assert(!lineGetCallInfoA(call, info) && info->dwMediaMode == LINEMEDIAMODE_INTERACTIVEVOICE && info->dwOrigin == LINECALLORIGIN_OUTBOUND);
    assert(!strcmp((char *)info + info->dwAppNameOffset, "Voice") && !strcmp((char *)info + info->dwCalledIDOffset, "T5551212"));
    free(info);
    assert(lineDeallocateCall(call) == (LONG)LINEERR_INVALCALLSTATE);
    assert(lineHold(call) == (LONG)LINEERR_OPERATIONUNAVAIL && lineHold((HCALL)(uintptr_t)0x1234) == (LONG)LINEERR_INVALCALLHANDLE);
    LONG drop = lineDrop(call, 0, 0);
    assert(drop > 0 && wait_state(LINECALLSTATE_IDLE, 5000));
    int replied = 0; for (unsigned i = 0; i < nevents; i++) replied |= events[i].id == LINE_REPLY && events[i].p1 == (DWORD)drop;
    for (unsigned t = 0; !replied && t < 2000; t += 50) { fake_pump(50); for (unsigned i = 0; i < nevents; i++) replied |= events[i].id == LINE_REPLY && events[i].p1 == (DWORD)drop; }
    assert(replied && !fm_offhook(modem));
    assert(!lineDeallocateCall(call));
    assert(lineGetCallStatus(call, &st) == (LONG)LINEERR_INVALCALLHANDLE);
    assert(!lineClose(line) && !lineShutdown(app));
    puts("PASS hidden window: callbacks from the message loop, voice call returns to command state, drop, unsupported features");
}

static HLINEAPP event_app(DWORD *version)
{
    HLINEAPP app; DWORD devices; *version = 0x00020001;
    LINEINITIALIZEEXPARAMS p = {.dwTotalSize = sizeof(p), .dwOptions = LINEINITIALIZEEXOPTION_USEEVENT};
    assert(!lineInitializeExA(&app, 0, 0, "Events", &devices, version, &p) && devices == 1 && p.Handles.hEvent);
    return app;
}
static void test_failures_and_partial(void)
{
    DWORD v; HLINEAPP app = event_app(&v); HLINE line; HCALL call; LINEMESSAGE m;
    assert(!lineOpenA(app, 0, &line, v, 0, 5, LINECALLPRIVILEGE_NONE, 0, 0));
    LINECALLPARAMS cp = {.dwTotalSize = sizeof(cp), .dwMediaMode = LINEMEDIAMODE_DATAMODEM};
    /* the dial string guard and Unimodem dial capabilities */
    assert(lineMakeCallA(line, &call, "555;ATZ", 0, &cp) == (LONG)LINEERR_INVALADDRESS);
    assert(lineMakeCallA(line, &call, "+1 (425) 555-1212", 0, &cp) == (LONG)LINEERR_INVALADDRESS);
    assert(lineMakeCallA(line, &call, "555$1234", 0, &cp) == (LONG)LINEERR_DIALBILLING);
    assert(lineMakeCallA(line, &call, "555?1234", 0, &cp) == (LONG)LINEERR_DIALPROMPT);
    /* busy */
    fm_outcome(modem, FM_OUTCOME_BUSY, 0);
    assert(lineMakeCallA(line, &call, "T5551212", 0, &cp) > 0);
    assert(wait_event(app, &m, LINE_CALLSTATE, LINECALLSTATE_DISCONNECTED) && m.dwParam2 == LINEDISCONNECTMODE_BUSY);
    LINEDEVSTATUS ds = {.dwTotalSize = sizeof(ds)};
    assert(!lineGetLineDevStatusA(line, &ds) && ds.dwNumOpens == 1 && ds.dwNumActiveCalls == 1);
    assert(lineDrop(call, 0, 0) > 0 && wait_event(app, &m, LINE_CALLSTATE, LINECALLSTATE_IDLE) && !lineDeallocateCall(call));
    /* the port is leased by another program: refused at once */
    fm_outcome(modem, FM_OUTCOME_CONNECT, 0);
    for (unsigned t = 0; t < 100 && fake_port_open(2); t++) fake_pump(20);
    HANDLE other = CreateFileA("\\\\.\\COM2", 0xc0000000u, 0, 0, 3, 0, 0);
    assert(other != (HANDLE)(intptr_t)-1);
    /* the worker opens the port, so the refusal arrives as the LINE_REPLY */
    LONG busy = lineMakeCallA(line, &call, "T5551212", 0, &cp);
    assert(busy > 0 && wait_event(app, &m, LINE_REPLY, (DWORD)busy) && m.dwParam2 == LINEERR_RESOURCEUNAVAIL);
    LINECALLSTATUS gone = {.dwTotalSize = sizeof(gone)};
    assert(lineGetCallStatus(call, &gone) == (LONG)LINEERR_INVALCALLHANDLE);
    CloseHandle(other);
    /* partial dialing: dial tone first, then lineDial in two steps */
    LONG req = lineMakeCallA(line, &call, 0, 0, &cp);
    assert(req > 0 && wait_event(app, &m, LINE_CALLSTATE, LINECALLSTATE_DIALTONE));
    LINECALLSTATUS st = {.dwTotalSize = sizeof(st)};
    for (unsigned t = 0; t < 100; t++) { assert(!lineGetCallStatus(call, &st)); if (st.dwCallFeatures & LINECALLFEATURE_DIAL) break; Sleep(20); }
    assert(st.dwCallFeatures & LINECALLFEATURE_DIAL);
    assert(lineDialA(call, "555;", 0) > 0);
    for (unsigned t = 0; t < 100; t++) { lineGetCallStatus(call, &st); if (st.dwCallFeatures & LINECALLFEATURE_DIAL) break; Sleep(20); }
    assert(lineDialA(call, "1212", 0) > 0);
    assert(wait_event(app, &m, LINE_CALLSTATE, LINECALLSTATE_CONNECTED));
    assert(fm_saw(modem, "ATD;") && fm_saw(modem, "ATD555;") && fm_saw(modem, "ATD1212") && fm_online(modem));
    /* comm handles and identifiers */
    uint8_t buf[256]; VARSTRING *vs = (VARSTRING *)buf;
    vs->dwTotalSize = sizeof(buf);
    assert(!lineGetIDA(line, 0, 0, LINECALLSELECT_LINE, vs, "comm/datamodem/portname") && !strcmp((char *)buf + vs->dwStringOffset, "COM2"));
    vs->dwTotalSize = sizeof(buf);
    assert(!lineGetIDA(line, 0, 0, LINECALLSELECT_LINE, vs, "tapi/line") && *(DWORD *)(buf + vs->dwStringOffset) == 0);
    vs->dwTotalSize = sizeof(buf);
    assert(lineGetIDA(line, 0, 0, LINECALLSELECT_LINE, vs, "wave/in") == (LONG)LINEERR_INVALDEVICECLASS);
    vs->dwTotalSize = 12;
    assert(lineGetIDA(0, 0, call, LINECALLSELECT_CALL, vs, "comm/datamodem") == (LONG)LINEERR_STRUCTURETOOSMALL && vs->dwNeededSize == sizeof(VARSTRING));
    vs->dwTotalSize = sizeof(VARSTRING) + 4;
    assert(!lineGetIDA(0, 0, call, LINECALLSELECT_CALL, vs, "comm/datamodem") && vs->dwStringSize == 0 && vs->dwNeededSize > vs->dwTotalSize);
    /* remote hang-up: carrier loss reported, then the application drops */
    fm_remote_hangup(modem);
    assert(wait_event(app, &m, LINE_CALLSTATE, LINECALLSTATE_DISCONNECTED) && m.dwParam2 == LINEDISCONNECTMODE_NORMAL);
    assert(lineDrop(call, 0, 0) > 0 && wait_event(app, &m, LINE_CALLSTATE, LINECALLSTATE_IDLE) && !lineDeallocateCall(call));
    assert(!lineShutdown(app));
    assert(lineGetMessage(app, &m, 0) == (LONG)LINEERR_INVALAPPHANDLE);
    puts("PASS failures: busy, leased port, dial-string guard, partial dial, lineGetID classes and sizes, carrier loss");
}

static void test_inbound(void)
{
    DWORD v; HLINEAPP app = event_app(&v); HLINE line; LINEMESSAGE m;
    assert(lineOpenA(app, 0, &line, v, 0, 9, LINECALLPRIVILEGE_OWNER, 0, 0) == (LONG)LINEERR_INVALMEDIAMODE);
    assert(!lineOpenA(app, 0, &line, v, 0, 9, LINECALLPRIVILEGE_OWNER, LINEMEDIAMODE_DATAMODEM, 0));
    assert(!lineSetStatusMessages(line, LINEDEVSTATE_RINGING, 0));
    for (unsigned t = 0; t < 100 && !fm_saw(modem, "ATS0=0"); t++) Sleep(20);
    assert(fm_saw(modem, "ATS0=0"));
    fm_ring(modem);
    assert(wait_event(app, &m, LINE_APPNEWCALL, (DWORD)-1) && m.dwParam3 == LINECALLPRIVILEGE_OWNER);
    HCALL call = (HCALL)(uintptr_t)m.dwParam2;
    assert(wait_event(app, &m, LINE_CALLSTATE, LINECALLSTATE_OFFERING) && m.dwParam3 == LINECALLPRIVILEGE_OWNER && m.hDevice == (DWORD)(uintptr_t)call);
    assert(wait_event(app, &m, LINE_LINEDEVSTATE, LINEDEVSTATE_RINGING) && m.dwParam3 == 1);
    LINECALLINFO info = {.dwTotalSize = sizeof(info)};
    assert(!lineGetCallInfoA(call, &info) && info.dwOrigin == LINECALLORIGIN_INBOUND);
    assert(lineAnswer(call, 0, 0) > 0 && wait_event(app, &m, LINE_CALLSTATE, LINECALLSTATE_CONNECTED));
    assert(fm_saw(modem, "ATA") && fm_online(modem));
    assert(lineDrop(call, 0, 0) > 0 && wait_event(app, &m, LINE_CALLSTATE, LINECALLSTATE_IDLE) && !lineDeallocateCall(call));
    assert(!lineClose(line));
    for (unsigned t = 0; t < 100 && fake_port_open(2); t++) Sleep(20);
    assert(!fake_port_open(2));
    assert(!lineShutdown(app));
    puts("PASS inbound: owner monitoring (S0=0), RING offers a call (LINE_APPNEWCALL, OFFERING, RINGING), lineAnswer, close releases the port");
}

static void test_devconfig_and_caps(void)
{
    DWORD v; HLINEAPP app = event_app(&v);
    uint8_t buf[1024]; LINEDEVCAPS *caps = (LINEDEVCAPS *)buf;
    caps->dwTotalSize = sizeof(buf);
    assert(!lineGetDevCapsA(app, 0, v, 0, caps) && caps->dwNumAddresses == 1 && caps->dwMaxRate == 56000);
    assert(!strcmp((char *)buf + caps->dwLineNameOffset, "Standard 56000 bps Modem"));
    assert(*(DWORD *)(buf + caps->dwDevSpecificOffset) == 1 && !strcmp((char *)buf + caps->dwDevSpecificOffset + 8, TC_KEY_MODEMS "\\0000"));
    assert(caps->dwDevCapFlags & LINEDEVCAPFLAGS_DIALDIALTONE && !(caps->dwDevCapFlags & LINEDEVCAPFLAGS_DIALBILLING));
    assert(!memcmp(buf + caps->dwDeviceClassesOffset, "tapi/line\0comm\0", 15));
    DWORD v2_needed = caps->dwNeededSize;
    caps->dwTotalSize = sizeof(buf);
    assert(!lineGetDevCapsA(app, 0, 0x00010004, 0, caps) && caps->dwNeededSize < v2_needed && caps->dwProviderInfoOffset >= 240);
    caps->dwTotalSize = sizeof(buf);
    assert(!lineGetDevCapsW(app, 0, v, 0, caps) && caps->dwStringFormat == STRINGFORMAT_UNICODE);
    WCHAR *wname = (WCHAR *)(buf + caps->dwLineNameOffset); assert(wname[0] == 'S' && wname[1] == 't');
    caps->dwTotalSize = 16;
    assert(lineGetDevCapsA(app, 0, v, 0, caps) == (LONG)LINEERR_STRUCTURETOOSMALL);
    assert(lineGetDevCapsA(app, 1, v, 0, caps) == (LONG)LINEERR_BADDEVICEID);
    DWORD api; LINEEXTENSIONID ext;
    assert(lineNegotiateAPIVersion(app, 0, 0x00030000, 0x00040000, &api, &ext) == (LONG)LINEERR_INCOMPATIBLEAPIVERSION);
    assert(!lineNegotiateAPIVersion(app, 0, 0x00010003, 0x00030000, &api, &ext) && api == 0x00020001);
    /* DEVCFG round trip: the edited call-setup timer reaches the modem */
    VARSTRING *vs = (VARSTRING *)buf; vs->dwTotalSize = sizeof(buf);
    assert(!lineGetDevConfigA(0, vs, "comm/datamodem") && vs->dwStringFormat == STRINGFORMAT_BINARY && vs->dwStringSize == 104);
    uint8_t cfg[104]; memcpy(cfg, buf + vs->dwStringOffset, 104);
    assert(w32_u32(cfg + 4) == 0x00010003 && w32_u32(cfg + 12 + 36) == 6 && w32_u32(cfg + 12 + 48 + 16) == 60);
    w32_put32(cfg + 12 + 48 + 16, 30);
    assert(!lineSetDevConfigA(0, cfg, sizeof(cfg), "comm/datamodem"));
    uint8_t bad[104]; memcpy(bad, cfg, 104); w32_put32(bad + 4, 1);
    assert(lineSetDevConfigA(0, bad, sizeof(bad), "comm/datamodem") == (LONG)LINEERR_INVALPARAM);
    assert(lineSetDevConfigA(0, cfg, sizeof(cfg), "wave/out") == (LONG)LINEERR_INVALDEVICECLASS);
    HLINE line; HCALL call; LINEMESSAGE m;
    LINECALLPARAMS cp = {.dwTotalSize = sizeof(cp), .dwMediaMode = LINEMEDIAMODE_DATAMODEM};
    assert(!lineOpenA(app, 0, &line, v, 0, 0, LINECALLPRIVILEGE_NONE, 0, 0));
    assert(lineMakeCallA(line, &call, "T5551212", 0, &cp) > 0 && wait_event(app, &m, LINE_CALLSTATE, LINECALLSTATE_CONNECTED));
    if (!fm_saw(modem, "ATX4L2M1&K3B1S7=30")) { fm_commands(modem, transcript, sizeof(transcript)); fprintf(stderr, "%s", transcript + (strlen(transcript) > 400 ? strlen(transcript) - 400 : 0)); }
    assert(fm_saw(modem, "ATX4L2M1&K3B1S7=30"));
    assert(lineDrop(call, 0, 0) > 0 && wait_event(app, &m, LINE_CALLSTATE, LINECALLSTATE_IDLE) && !lineDeallocateCall(call));
    LINEPROVIDERLIST *pl = (LINEPROVIDERLIST *)buf; pl->dwTotalSize = sizeof(buf);
    assert(!lineGetProviderListA(v, pl) && pl->dwNumProviders == 1);
    LINEPROVIDERENTRY *pe = (LINEPROVIDERENTRY *)(buf + pl->dwProviderListOffset);
    assert(!strcmp((char *)buf + pe->dwProviderFilenameOffset, "UNIMDM.TSP"));
    assert(!lineShutdown(app));
    puts("PASS caps and DEVCFG: Unimodem caps/devspecific key, version negotiation, W strings, DEVCFG round trip applied to the dial");
}

static void test_translation_api(void)
{
    DWORD v; HLINEAPP app = event_app(&v);
    uint8_t buf[8192]; LINETRANSLATEOUTPUT *t = (LINETRANSLATEOUTPUT *)buf;
    t->dwTotalSize = sizeof(buf);
    assert(!lineTranslateAddressA(app, 0, v, "+1 (425) 882-8080", 0, 0, t));
    assert(!strcmp((char *)buf + t->dwDialableStringOffset, "T98828080") && t->dwTranslateResults == (LINETRANSLATERESULT_CANONICAL | LINETRANSLATERESULT_LOCAL));
    assert(t->dwCurrentCountry == 1 && t->dwDestCountry == 1);
    t->dwTotalSize = sizeof(buf);
    assert(!lineTranslateAddressA(0, 0, v, "+44 (20) 7946 0000", 0, 0, t) && !strcmp((char *)buf + t->dwDialableStringOffset, "T9011442079460000"));
    t->dwTotalSize = sizeof(buf);
    assert(lineTranslateAddressA(0, 0, 0x00010004, "+44 (20) 7946 0000", 0, 0, t) == (LONG)LINEERR_INVALAPPHANDLE);
    assert(lineTranslateAddressA(app, 0, v, "+1 (", 0, 0, t) == (LONG)LINEERR_INVALADDRESS);
    assert(lineTranslateAddressA(app, 0, v, "+1 (425) 882-8080", 5, LINETRANSLATEOPTION_CARDOVERRIDE, t) == (LONG)LINEERR_INVALCARD);
    t->dwTotalSize = sizeof(buf);
    assert(!lineTranslateAddressW(app, 0, v, (const WCHAR[]){'+','1',' ','(','4','2','5',')',' ','8','8','2','8','0','8','0',0}, 0, 0, t));
    assert(((WCHAR *)(buf + t->dwDialableStringOffset))[0] == 'T');
    LINETRANSLATECAPS *c = (LINETRANSLATECAPS *)buf; c->dwTotalSize = sizeof(buf);
    assert(!lineGetTranslateCapsA(app, v, c) && c->dwNumLocations == 1 && c->dwNumCards == 0);
    LINELOCATIONENTRY *le = (LINELOCATIONENTRY *)(buf + c->dwLocationListOffset);
    assert(!strcmp((char *)buf + le->dwLocationNameOffset, "Office") && !strcmp((char *)buf + le->dwCityCodeOffset, "425") && le->dwCountryCode == 1);
    c->dwTotalSize = sizeof(*c) - 4;
    assert(lineGetTranslateCapsA(app, v, c) == (LONG)LINEERR_STRUCTURETOOSMALL);
    c->dwTotalSize = sizeof(*c);
    assert(!lineGetTranslateCapsA(app, v, c) && c->dwNeededSize > sizeof(*c) && c->dwUsedSize == sizeof(*c) && !c->dwLocationListSize);
    char country[8], city[8];
    assert(!tapiGetLocationInfoA(country, city) && !strcmp(country, "1") && !strcmp(city, "425"));
    /* toll list and current location persist in the user's registry */
    assert(!lineSetTollListA(app, 0, "+1 (425) 882-8080", LINETOLLLISTOPTION_ADD));
    t->dwTotalSize = sizeof(buf);
    assert(!lineTranslateAddressA(app, 0, v, "+1 (425) 882-8080", 0, 0, t) && (t->dwTranslateResults & LINETRANSLATERESULT_INTOLLLIST));
    assert(!lineSetTollListA(app, 0, "+1 (425) 882-8080", LINETOLLLISTOPTION_REMOVE));
    struct tc_settings *s = calloc(1, sizeof(*s));
    assert(!tc_load(&r, s, 1) && !s->location[0].toll_prefixes[0]);
    assert(!tc_location_add(s, "Home", 0) && !tc_save(&r, s));
    uint32_t home = s->location[1].id;
    assert(!lineSetCurrentLocation(app, home) && lineSetCurrentLocation(app, 999) == (LONG)LINEERR_INVALLOCATION);
    assert(!tc_load(&r, s, 1) && s->current_id == home);
    s->current_id = s->location[0].id; assert(!tc_save(&r, s));
    free(s);
    LINECOUNTRYLIST *cl = (LINECOUNTRYLIST *)buf; cl->dwTotalSize = sizeof(buf);
    assert(!lineGetCountryA(39, v, cl) && cl->dwNumCountries == 1);
    LINECOUNTRYENTRY *ce = (LINECOUNTRYENTRY *)(buf + cl->dwCountryListOffset);
    assert(ce->dwCountryCode == 39 && !strcmp((char *)buf + ce->dwCountryNameOffset, "Italy") && !strcmp((char *)buf + ce->dwSameAreaRuleOffset, "FG"));
    cl->dwTotalSize = sizeof(buf);
    assert(!lineGetCountryA(0, v, cl) && cl->dwNumCountries == tc_country_count());
    assert(lineGetCountryA(4242, v, cl) == (LONG)LINEERR_INVALCOUNTRYCODE);
    assert(!lineShutdown(app));
    puts("PASS translation API: lineTranslateAddress(A/W), lineGetTranslateCaps, tapiGetLocationInfo, toll list, current location, lineGetCountry");
}

static void test_assisted(void)
{
    unsigned launches;
    fake_set_alive(0);
    assert(tapiRequestMakeCallA("", 0, 0, 0) == TAPIERR_INVALDESTADDRESS);
    assert(tapiRequestMakeCallA("+1 (425) 555-0100", "Address Book", "Ciuki", "walk") == TAPIERR_CONNECTED);
    const char *app_path = fake_launched(&launches);
    assert(launches == 1 && !strcmp(app_path, "C:\\WINDOWS\\DIALER.EXE"));
    DWORD v; HLINEAPP app = event_app(&v); LINEMESSAGE m;
    LINEREQMAKECALL req;
    assert(lineGetRequestA(app, LINEREQUESTMODE_MAKECALL, &req) == (LONG)LINEERR_NOTREGISTERED);
    assert(!lineRegisterRequestRecipient(app, 0, LINEREQUESTMODE_MAKECALL, 1));
    assert(wait_event(app, &m, LINE_REQUEST, LINEREQUESTMODE_MAKECALL));
    assert(!lineGetRequestA(app, LINEREQUESTMODE_MAKECALL, &req));
    assert(!strcmp(req.szDestAddress, "+1 (425) 555-0100") && !strcmp(req.szAppName, "Address Book") && !strcmp(req.szCalledParty, "Ciuki") && !strcmp(req.szComment, "walk"));
    assert(lineGetRequestA(app, LINEREQUESTMODE_MAKECALL, &req) == (LONG)LINEERR_NOREQUEST);
    /* a running recipient gets the request without a new launch */
    assert(tapiRequestMakeCallA("555-0101", 0, 0, 0) == TAPIERR_CONNECTED);
    fake_launched(&launches); assert(launches == 1);
    assert(wait_event(app, &m, LINE_REQUEST, LINEREQUESTMODE_MAKECALL));
    assert(!lineGetRequestA(app, LINEREQUESTMODE_MAKECALL, &req) && !strcmp(req.szDestAddress, "555-0101"));
    for (unsigned i = 0; i < 16; i++) assert(tapiRequestMakeCallA("555-0102", 0, 0, 0) == TAPIERR_CONNECTED);
    assert(tapiRequestMakeCallA("555-0103", 0, 0, 0) == TAPIERR_REQUESTQUEUEFULL);
    while (!lineGetRequestA(app, LINEREQUESTMODE_MAKECALL, &req)) {}
    assert(!lineRegisterRequestRecipient(app, 0, LINEREQUESTMODE_MAKECALL, 0));
    assert(lineRegisterRequestRecipient(app, 0, LINEREQUESTMODE_MAKECALL, 0) == (LONG)LINEERR_NOTREGISTERED);
    DWORD priority = 9;
    assert(!lineGetAppPriorityA("C:\\WINDOWS\\DIALER.EXE", 0, 0, LINEREQUESTMODE_MAKECALL, 0, &priority) && priority == 1);
    assert(!lineSetAppPriorityA("MYDIAL.EXE", 0, 0, LINEREQUESTMODE_MAKECALL, 0, 1));
    assert(!lineGetAppPriorityA("dialer.exe", 0, 0, LINEREQUESTMODE_MAKECALL, 0, &priority) && priority == 2);
    assert(!lineSetAppPriorityA("MYDIAL.EXE", 0, 0, LINEREQUESTMODE_MAKECALL, 0, 0));
    assert(!lineShutdown(app));
    HPHONEAPP phone; DWORD phones = 7, pv = 0x00020001;
    PHONEINITIALIZEEXPARAMS pp = {.dwTotalSize = sizeof(pp), .dwOptions = 2};
    assert(!phoneInitializeExA(&phone, 0, 0, "x", &phones, &pv, &pp) && phones == 0);
    CloseHandle(pp.Handles.hEvent);
    assert(!phoneShutdown(phone) && phoneShutdown(phone) == (LONG)PHONEERR_INVALAPPHANDLE);
    puts("PASS assisted telephony: request queue, Phone Dialer launch, LINE_REQUEST, lineGetRequest, queue limit, handoff priorities, no phone devices");
}

static void read_log(char *out, size_t cap)
{
    char path[600]; snprintf(path, sizeof(path), "%s/Standard 56000 bps Modem.txt", dir);
    FILE *f = fopen(path, "r"); assert(f);
    size_t n = fread(out, 1, cap - 1, f); out[n] = 0; fclose(f);
}
/* Review fixes of a53386863 (fx-tapi second commit). */
static void test_review_fixes(void)
{
    DWORD v; HLINEAPP app = event_app(&v); HLINE line; HCALL call; LINEMESSAGE m;
    /* 2: a calling-card number never reaches the modem log, not even split
     * over two 40-digit dial commands or echoed back by the modem */
    struct tc_settings *s = calloc(1, sizeof(*s));
    assert(!tc_load(&r, s, 1));
    uint32_t card; assert(!tc_card_add(s, "Travel", &card));
    struct tc_card *k = tc_card_by_id(s, card);
    strcpy(k->number, "44556677889900112233"); strcpy(k->ld, "18005550000W1FG,,H");   /* the standard modem has no "$" billing-tone wait */
    struct tc_location *l = (struct tc_location *)tc_current(s); l->card_id = card; l->flags |= TC_LOC_USE_CARD;
    assert(!tc_save(&r, s));
    uint8_t buf[2048]; LINETRANSLATEOUTPUT *t = (LINETRANSLATEOUTPUT *)buf; t->dwTotalSize = sizeof(buf);
    assert(!lineTranslateAddressA(app, 0, v, "+1 (206) 555-1212", 0, 0, t));
    const char *dialable = (const char *)buf + t->dwDialableStringOffset;
    assert(strstr(dialable, "44556677889900112233") && strlen(dialable) > 41);
    LINECALLPARAMS cp = {.dwTotalSize = sizeof(cp), .dwMediaMode = LINEMEDIAMODE_DATAMODEM};
    assert(!lineOpenA(app, 0, &line, v, 0, 0, LINECALLPRIVILEGE_NONE, 0, 0));
    assert(lineMakeCallA(line, &call, dialable, 0, &cp) > 0 && wait_event(app, &m, LINE_CALLSTATE, LINECALLSTATE_CONNECTED));
    assert(lineDrop(call, 0, 0) > 0 && wait_event(app, &m, LINE_CALLSTATE, LINECALLSTATE_IDLE) && !lineDeallocateCall(call));
    char log[8192]; read_log(log, sizeof(log));
    assert(strstr(log, "Send: ATD<number withheld: calling card>;<cr>") && strstr(log, "Send: ATD<number withheld: calling card><cr>"));
    assert(!strstr(log, "4455667788") && !strstr(log, "9900112233") && !strstr(log, "778899"));
    tc_card_remove(s, card); assert(!tc_save(&r, s)); free(s);
    /* 6: offsets that wrap 32 bits or point past dwTotalSize are refused */
    static uint8_t raw[sizeof(LINECALLPARAMS) + 32];
    LINECALLPARAMS *wrap = (LINECALLPARAMS *)raw;
    memset(raw, 0, sizeof(raw));
    wrap->dwTotalSize = sizeof(raw); wrap->dwMediaMode = LINEMEDIAMODE_DATAMODEM;
    wrap->dwCalledPartySize = 0x20; wrap->dwCalledPartyOffset = 0xfffffff0u;
    wrap->dwCommentSize = 0xfffffff0u; wrap->dwCommentOffset = sizeof(LINECALLPARAMS);
    assert(lineMakeCallA(line, &call, "T5551212", 0, wrap) > 0 && wait_event(app, &m, LINE_CALLSTATE, LINECALLSTATE_CONNECTED));
    LINECALLINFO info = {.dwTotalSize = sizeof(info)};
    assert(!lineGetCallInfoA(call, &info) && !info.dwCalledPartySize && !info.dwCommentSize);
    assert(lineDrop(call, 0, 0) > 0 && wait_event(app, &m, LINE_CALLSTATE, LINECALLSTATE_IDLE) && !lineDeallocateCall(call));
    LINECALLPARAMS short_params = {.dwTotalSize = offsetof(LINECALLPARAMS, dwOrigAddressSize), .dwMediaMode = LINEMEDIAMODE_DATAMODEM};
    assert(lineMakeCallA(line, &call, "T5551212", 0, &short_params) == (LONG)LINEERR_STRUCTURETOOSMALL);
    VARSTRING *vs = (VARSTRING *)buf; vs->dwTotalSize = sizeof(buf);
    assert(!lineGetDevConfigA(0, vs, "comm/datamodem"));
    uint8_t cfg[104]; memcpy(cfg, buf + vs->dwStringOffset, 104);
    w32_put32(cfg + 12 + 40, 0xfffffff0u);
    assert(lineSetDevConfigA(0, cfg, sizeof(cfg), "comm/datamodem") == (LONG)LINEERR_INVALPARAM);
    /* lineGetIDW: the port name in UTF-16 */
    vs->dwTotalSize = sizeof(buf);
    assert(!lineGetIDW(line, 0, 0, LINECALLSELECT_LINE, vs, (const WCHAR[]){'c','o','m','m','/','d','a','t','a','m','o','d','e','m','/','p','o','r','t','n','a','m','e',0}));
    WCHAR *port = (WCHAR *)(buf + vs->dwStringOffset);
    assert(vs->dwStringFormat == STRINGFORMAT_UNICODE && vs->dwStringSize == 10 && port[0] == 'C' && port[3] == '2' && !port[4]);
    /* 5: the W needed size covers the UTF-16 strings */
    static uint8_t caps_buf[8192];
    LINETRANSLATECAPS *c = (LINETRANSLATECAPS *)caps_buf; c->dwTotalSize = sizeof(*c);
    assert(!lineGetTranslateCapsW(app, v, c) && c->dwNeededSize > sizeof(*c));
    DWORD need = c->dwNeededSize;
    memset(caps_buf, 0, sizeof(caps_buf)); c->dwTotalSize = need;
    assert(!lineGetTranslateCapsW(app, v, c) && c->dwUsedSize <= need && c->dwLocationListOffset);
    LINELOCATIONENTRY *le = (LINELOCATIONENTRY *)(caps_buf + c->dwLocationListOffset);
    assert(le->dwLocationNameOffset && ((WCHAR *)(caps_buf + le->dwLocationNameOffset))[0] == 'O');
    LINECOUNTRYLIST *cl = (LINECOUNTRYLIST *)caps_buf; memset(caps_buf, 0, sizeof(caps_buf)); cl->dwTotalSize = sizeof(*cl);
    assert(!lineGetCountryW(39, v, cl)); need = cl->dwNeededSize;
    memset(caps_buf, 0, sizeof(caps_buf)); cl->dwTotalSize = need;
    assert(!lineGetCountryW(39, v, cl));
    LINECOUNTRYENTRY *ce = (LINECOUNTRYENTRY *)(caps_buf + cl->dwCountryListOffset);
    assert(ce->dwCountryNameOffset && ((WCHAR *)(caps_buf + ce->dwCountryNameOffset))[0] == 'I');
    LINEPROVIDERLIST *pl = (LINEPROVIDERLIST *)caps_buf; memset(caps_buf, 0, sizeof(caps_buf)); pl->dwTotalSize = sizeof(*pl);
    assert(!lineGetProviderListW(v, pl)); need = pl->dwNeededSize;
    memset(caps_buf, 0, sizeof(caps_buf)); pl->dwTotalSize = need;
    assert(!lineGetProviderListW(v, pl));
    LINEPROVIDERENTRY *pe = (LINEPROVIDERENTRY *)(caps_buf + pl->dwProviderListOffset);
    assert(pe->dwProviderFilenameOffset && ((WCHAR *)(caps_buf + pe->dwProviderFilenameOffset))[0] == 'U');
    /* 7: a worker still hanging up after the stop timeout keeps the device
     * stopping: no second worker, and it releases the device itself */
    assert(lineMakeCallA(line, &call, "T5551212", 0, &cp) > 0 && wait_event(app, &m, LINE_CALLSTATE, LINECALLSTATE_CONNECTED));
    fm_mute(modem, 1);
    tapi_stop_timeout = 50;
    assert(!lineShutdown(app));
    app = event_app(&v);
    assert(lineOpenA(app, 0, &line, v, 0, 0, LINECALLPRIVILEGE_NONE, 0, 0) == (LONG)LINEERR_RESOURCEUNAVAIL);
    fm_mute(modem, 0);
    LONG e = -1;
    for (unsigned i = 0; i < 400 && e; i++) { Sleep(50); e = lineOpenA(app, 0, &line, v, 0, 0, LINECALLPRIVILEGE_NONE, 0, 0); }
    assert(!e);
    tapi_stop_timeout = 15000;
    assert(!lineClose(line) && !lineShutdown(app));
    puts("PASS review fixes: card number withheld from the modem log, wrapped offsets refused, W sizes and port name, stop timeout keeps one worker");
}

/* 4: concurrent lineInitializeEx never shares an application slot */
static HLINEAPP raced[8];
static void *init_thread(void *arg)
{
    DWORD v = 0x00020001, devices;
    LINEINITIALIZEEXPARAMS p = {.dwTotalSize = sizeof(p), .dwOptions = LINEINITIALIZEEXOPTION_USEEVENT};
    assert(!lineInitializeExA(&raced[(uintptr_t)arg], 0, 0, "Race", &devices, &v, &p));
    return 0;
}
static void test_initialize_race(void)
{
    fake_slow_events(30);
    pthread_t t[8];
    for (uintptr_t i = 0; i < 8; i++) pthread_create(&t[i], 0, init_thread, (void *)i);
    for (unsigned i = 0; i < 8; i++) pthread_join(t[i], 0);
    fake_slow_events(0);
    for (unsigned i = 0; i < 8; i++) for (unsigned k = 0; k < i; k++) assert(raced[i] != raced[k]);
    for (unsigned i = 0; i < 8; i++) assert(!lineShutdown(raced[i]));
    puts("PASS lineInitializeEx race: eight concurrent applications get eight slots");
}

/* fx-areafix2 item 5 (upd12j cp.modems process_lingers): Control Panel >
 * Modems with no modem starts the Install New Modem wizard; cancelling it
 * ends the applet without opening Modems Properties after it, as a program
 * whose last window closed. With a modem, Modems Properties opens directly. */
static void test_modems_applet(int installed)
{
    unsigned dialogs, sheets, dialogs_after, sheets_after;
    fake_ui_counts(&dialogs, &sheets);
    LONG e = internalConfig(0, "modems", 0, 0);   /* the host sheet fails to open (-1) */
    fake_ui_counts(&dialogs_after, &sheets_after);
    if (!installed) assert(!e && dialogs_after == dialogs + 1 && sheets_after == sheets);
    else assert(dialogs_after == dialogs && sheets_after == sheets + 1);
    printf("PASS modems applet %s\n", installed ? "opens Modems Properties" : "ends with the cancelled wizard");
}
int main(void)
{
    const char *base = getenv("TAPI_TEST_DIR");
    snprintf(dir, sizeof(dir), "%s", base ? base : "/tmp");
    reg = memreg_new(); memreg_bind(reg, &r);
    modem = fm_new();
    fake_setup(reg, dir);
    fake_attach_modem(2, modem);
    test_modems_applet(0);
    install();
    test_modems_applet(1);
    /* TAPI_ONLY=review|race runs one regression (baseline checks against old sources) */
    const char *only = getenv("TAPI_ONLY");
    if (only && !strcmp(only, "review")) { test_review_fixes(); return 0; }
    if (only && !strcmp(only, "race")) { test_initialize_race(); return 0; }
    test_client();
    test_hidden_window_voice();
    test_failures_and_partial();
    test_inbound();
    test_devconfig_and_caps();
    test_translation_api();
    test_assisted();
    test_review_fixes();
    test_initialize_race();
    fm_free(modem);
    memreg_free(reg);
    puts("PASS tapi32");
    return 0;
}
