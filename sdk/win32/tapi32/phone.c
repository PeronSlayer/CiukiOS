/* TAPI phone devices. Windows 98 Unimodem exposes phone devices only for
 * voice modems with a handset (Unimodem V); the supported data/fax modems
 * have none, so phone applications initialize successfully with zero
 * devices and every device or handle function reports the matching
 * PHONEERR code.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "internal.h"

static DWORD phone_apps[8];
static DWORD next_phone_app = 1;
static LONG initialize(HPHONEAPP *app, DWORD *devices, DWORD *version, PHONEINITIALIZEEXPARAMS *params)
{
    tapi_init_once();
    if (!app || !devices) return PHONEERR_INVALPOINTER;
    if (version && *version < TAPI_LOW_VERSION) return PHONEERR_INCOMPATIBLEAPIVERSION;
    if (params && params->dwOptions != 1 && params->dwOptions != 2) return PHONEERR_INVALPARAM;
    EnterCriticalSection(&tapi_lock);
    LONG e = PHONEERR_NOMEM;
    for (unsigned i = 0; i < 8; i++) if (!phone_apps[i]) {
        phone_apps[i] = 0x00050000u | (next_phone_app++ & 0xffffu);
        *app = (HPHONEAPP)(uintptr_t)phone_apps[i]; *devices = 0; e = 0;
        if (version) *version = TAPI_HIGH_VERSION;
        break;
    }
    LeaveCriticalSection(&tapi_lock);
    if (!e && params && params->dwOptions == 2) {
        /* the event never signals: there are no phone devices */
        params->Handles.hEvent = CreateEventA(0, 1, 0, 0);
    }
    return e;
}
LONG W32API phoneInitialize(HPHONEAPP *app, HANDLE inst, PHONECALLBACK cb, const char *name, DWORD *devices)
{ (void)inst; (void)name; if (!cb) return PHONEERR_INVALPOINTER; return initialize(app, devices, 0, 0); }
LONG W32API phoneInitializeExA(HPHONEAPP *app, HANDLE inst, PHONECALLBACK cb, const char *name, DWORD *devices, DWORD *version, PHONEINITIALIZEEXPARAMS *p)
{ (void)inst; (void)cb; (void)name; if (!version) return PHONEERR_INVALPOINTER; return initialize(app, devices, version, p); }
LONG W32API phoneInitializeExW(HPHONEAPP *app, HANDLE inst, PHONECALLBACK cb, const WCHAR *name, DWORD *devices, DWORD *version, PHONEINITIALIZEEXPARAMS *p)
{ (void)name; return phoneInitializeExA(app, inst, cb, 0, devices, version, p); }
static int known(HPHONEAPP h)
{
    DWORD v = (DWORD)(uintptr_t)h;
    for (unsigned i = 0; v && i < 8; i++) if (phone_apps[i] == v) return (int)i + 1;
    return 0;
}
LONG W32API phoneShutdown(HPHONEAPP h)
{
    tapi_init_once();
    EnterCriticalSection(&tapi_lock);
    int i = known(h);
    if (i) phone_apps[i - 1] = 0;
    LeaveCriticalSection(&tapi_lock);
    return i ? 0 : (LONG)PHONEERR_INVALAPPHANDLE;
}
static LONG device(HPHONEAPP h)
{
    tapi_init_once();
    EnterCriticalSection(&tapi_lock);
    LONG e = known(h) ? (LONG)PHONEERR_BADDEVICEID : (LONG)PHONEERR_INVALAPPHANDLE;
    LeaveCriticalSection(&tapi_lock);
    return e;
}
LONG W32API phoneNegotiateAPIVersion(HPHONEAPP h, DWORD d, DWORD lo, DWORD hi, DWORD *v, PHONEEXTENSIONID *x) { (void)d; (void)lo; (void)hi; (void)v; (void)x; return device(h); }
LONG W32API phoneNegotiateExtVersion(HPHONEAPP h, DWORD d, DWORD api, DWORD lo, DWORD hi, DWORD *v) { (void)d; (void)api; (void)lo; (void)hi; (void)v; return device(h); }
LONG W32API phoneOpen(HPHONEAPP h, DWORD d, HPHONE *p, DWORD api, DWORD ext, DWORD_PTR inst, DWORD priv) { (void)d; (void)p; (void)api; (void)ext; (void)inst; (void)priv; return device(h); }
LONG W32API phoneGetDevCapsA(HPHONEAPP h, DWORD d, DWORD api, DWORD ext, PHONECAPS *c) { (void)d; (void)api; (void)ext; (void)c; return device(h); }
LONG W32API phoneGetDevCaps(HPHONEAPP h, DWORD d, DWORD api, DWORD ext, PHONECAPS *c) { return phoneGetDevCapsA(h, d, api, ext, c); }
LONG W32API phoneConfigDialogA(DWORD d, HWND w, const char *c) { (void)d; (void)w; (void)c; return PHONEERR_BADDEVICEID; }
LONG W32API phoneConfigDialog(DWORD d, HWND w, const char *c) { return phoneConfigDialogA(d, w, c); }
LONG W32API phoneGetIconA(DWORD d, const char *c, HICON *i) { (void)d; (void)c; (void)i; return PHONEERR_BADDEVICEID; }
LONG W32API phoneGetIcon(DWORD d, const char *c, HICON *i) { return phoneGetIconA(d, c, i); }
LONG W32API phoneGetMessage(HPHONEAPP h, PHONEMESSAGE *m, DWORD timeout)
{
    tapi_init_once();
    if (!m) return PHONEERR_INVALPOINTER;
    EnterCriticalSection(&tapi_lock);
    int ok = known(h);
    LeaveCriticalSection(&tapi_lock);
    if (!ok) return PHONEERR_INVALAPPHANDLE;
    if (timeout && timeout != 0xffffffffu) Sleep(timeout > 60000 ? 60000 : timeout);
    return PHONEERR_OPERATIONFAILED;   /* no device can post a message */
}
LONG W32API phoneClose(HPHONE h) { (void)h; return PHONEERR_INVALPHONEHANDLE; }
LONG W32API phoneDevSpecific(HPHONE h, void *p, DWORD n) { (void)h; (void)p; (void)n; return PHONEERR_INVALPHONEHANDLE; }
LONG W32API phoneGetButtonInfoA(HPHONE h, DWORD b, PHONEBUTTONINFO *i) { (void)h; (void)b; (void)i; return PHONEERR_INVALPHONEHANDLE; }
LONG W32API phoneGetButtonInfo(HPHONE h, DWORD b, PHONEBUTTONINFO *i) { return phoneGetButtonInfoA(h, b, i); }
LONG W32API phoneGetData(HPHONE h, DWORD id, void *p, DWORD n) { (void)h; (void)id; (void)p; (void)n; return PHONEERR_INVALPHONEHANDLE; }
LONG W32API phoneGetDisplay(HPHONE h, VARSTRING *v) { (void)h; (void)v; return PHONEERR_INVALPHONEHANDLE; }
LONG W32API phoneGetGain(HPHONE h, DWORD d, DWORD *g) { (void)h; (void)d; (void)g; return PHONEERR_INVALPHONEHANDLE; }
LONG W32API phoneGetHookSwitch(HPHONE h, DWORD *d) { (void)h; (void)d; return PHONEERR_INVALPHONEHANDLE; }
LONG W32API phoneGetIDA(HPHONE h, VARSTRING *v, const char *c) { (void)h; (void)v; (void)c; return PHONEERR_INVALPHONEHANDLE; }
LONG W32API phoneGetID(HPHONE h, VARSTRING *v, const char *c) { return phoneGetIDA(h, v, c); }
LONG W32API phoneGetLamp(HPHONE h, DWORD b, DWORD *m) { (void)h; (void)b; (void)m; return PHONEERR_INVALPHONEHANDLE; }
LONG W32API phoneGetRing(HPHONE h, DWORD *m, DWORD *v) { (void)h; (void)m; (void)v; return PHONEERR_INVALPHONEHANDLE; }
LONG W32API phoneGetStatusA(HPHONE h, PHONESTATUS *s) { (void)h; (void)s; return PHONEERR_INVALPHONEHANDLE; }
LONG W32API phoneGetStatus(HPHONE h, PHONESTATUS *s) { return phoneGetStatusA(h, s); }
LONG W32API phoneGetStatusMessages(HPHONE h, DWORD *a, DWORD *b, DWORD *c) { (void)h; (void)a; (void)b; (void)c; return PHONEERR_INVALPHONEHANDLE; }
LONG W32API phoneGetVolume(HPHONE h, DWORD d, DWORD *v) { (void)h; (void)d; (void)v; return PHONEERR_INVALPHONEHANDLE; }
LONG W32API phoneSetButtonInfoA(HPHONE h, DWORD b, PHONEBUTTONINFO *i) { (void)h; (void)b; (void)i; return PHONEERR_INVALPHONEHANDLE; }
LONG W32API phoneSetButtonInfo(HPHONE h, DWORD b, PHONEBUTTONINFO *i) { return phoneSetButtonInfoA(h, b, i); }
LONG W32API phoneSetData(HPHONE h, DWORD id, void *p, DWORD n) { (void)h; (void)id; (void)p; (void)n; return PHONEERR_INVALPHONEHANDLE; }
LONG W32API phoneSetDisplay(HPHONE h, DWORD r, DWORD c, const char *d, DWORD n) { (void)h; (void)r; (void)c; (void)d; (void)n; return PHONEERR_INVALPHONEHANDLE; }
LONG W32API phoneSetGain(HPHONE h, DWORD d, DWORD g) { (void)h; (void)d; (void)g; return PHONEERR_INVALPHONEHANDLE; }
LONG W32API phoneSetHookSwitch(HPHONE h, DWORD d, DWORD m) { (void)h; (void)d; (void)m; return PHONEERR_INVALPHONEHANDLE; }
LONG W32API phoneSetLamp(HPHONE h, DWORD b, DWORD m) { (void)h; (void)b; (void)m; return PHONEERR_INVALPHONEHANDLE; }
LONG W32API phoneSetRing(HPHONE h, DWORD m, DWORD v) { (void)h; (void)m; (void)v; return PHONEERR_INVALPHONEHANDLE; }
LONG W32API phoneSetStatusMessages(HPHONE h, DWORD a, DWORD b, DWORD c) { (void)h; (void)a; (void)b; (void)c; return PHONEERR_INVALPHONEHANDLE; }
LONG W32API phoneSetVolume(HPHONE h, DWORD d, DWORD v) { (void)h; (void)d; (void)v; return PHONEERR_INVALPHONEHANDLE; }
