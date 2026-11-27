/* TAPI functions that the Windows 98 Unimodem service provider does not
 * support (supplementary PBX/ISDN features: hold, transfer, conference,
 * park, pickup, forwarding, user-user information, media control, digit
 * and tone generation or monitoring). As with Unimodem, valid handles get
 * LINEERR_OPERATIONUNAVAIL; invalid handles get the handle error first.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "internal.h"

static LONG call(HCALL h)
{
    tapi_init_once();
    EnterCriticalSection(&tapi_lock);
    LONG e = tapi_call_get(h) ? (LONG)LINEERR_OPERATIONUNAVAIL : (LONG)LINEERR_INVALCALLHANDLE;
    LeaveCriticalSection(&tapi_lock);
    return e;
}
static LONG line(HLINE h)
{
    tapi_init_once();
    EnterCriticalSection(&tapi_lock);
    LONG e = tapi_line_get(h) ? (LONG)LINEERR_OPERATIONUNAVAIL : (LONG)LINEERR_INVALLINEHANDLE;
    LeaveCriticalSection(&tapi_lock);
    return e;
}
LONG W32API lineAddToConference(HCALL conf, HCALL consult) { (void)consult; return call(conf); }
LONG W32API lineBlindTransferA(HCALL h, const char *a, DWORD c) { (void)a; (void)c; return call(h); }
LONG W32API lineBlindTransfer(HCALL h, const char *a, DWORD c) { return lineBlindTransferA(h, a, c); }
LONG W32API lineCompleteCall(HCALL h, DWORD *id, DWORD mode, DWORD msg) { (void)id; (void)mode; (void)msg; return call(h); }
LONG W32API lineCompleteTransfer(HCALL h, HCALL c, HCALL *conf, DWORD mode) { (void)c; (void)conf; (void)mode; return call(h); }
LONG W32API lineDevSpecific(HLINE h, DWORD a, HCALL c, void *p, DWORD n) { (void)a; (void)c; (void)p; (void)n; return line(h); }
LONG W32API lineDevSpecificFeature(HLINE h, DWORD f, void *p, DWORD n) { (void)f; (void)p; (void)n; return line(h); }
LONG W32API lineForwardA(HLINE h, DWORD all, DWORD a, LINEFORWARDLIST *f, DWORD rings, HCALL *c, LINECALLPARAMS *p)
{ (void)all; (void)a; (void)f; (void)rings; (void)c; (void)p; return line(h); }
LONG W32API lineForward(HLINE h, DWORD all, DWORD a, LINEFORWARDLIST *f, DWORD rings, HCALL *c, LINECALLPARAMS *p)
{ return lineForwardA(h, all, a, f, rings, c, p); }
LONG W32API lineGatherDigitsA(HCALL h, DWORD m, char *b, DWORD n, const char *t, DWORD ft, DWORD it)
{ (void)m; (void)b; (void)n; (void)t; (void)ft; (void)it; return call(h); }
LONG W32API lineGatherDigits(HCALL h, DWORD m, char *b, DWORD n, const char *t, DWORD ft, DWORD it) { return lineGatherDigitsA(h, m, b, n, t, ft, it); }
LONG W32API lineGenerateDigitsA(HCALL h, DWORD m, const char *d, DWORD dur) { (void)m; (void)d; (void)dur; return call(h); }
LONG W32API lineGenerateDigits(HCALL h, DWORD m, const char *d, DWORD dur) { return lineGenerateDigitsA(h, m, d, dur); }
LONG W32API lineGenerateTone(HCALL h, DWORD m, DWORD dur, DWORD n, LINEGENERATETONE *t) { (void)m; (void)dur; (void)n; (void)t; return call(h); }
LONG W32API lineGetConfRelatedCalls(HCALL h, LINECALLLIST *l) { (void)l; return call(h); }
LONG W32API lineHold(HCALL h) { return call(h); }
LONG W32API lineMonitorDigits(HCALL h, DWORD m) { (void)m; return call(h); }
LONG W32API lineMonitorTones(HCALL h, LINEMONITORTONE *t, DWORD n) { (void)t; (void)n; return call(h); }
LONG W32API lineParkA(HCALL h, DWORD m, const char *a, VARSTRING *v) { (void)m; (void)a; (void)v; return call(h); }
LONG W32API linePark(HCALL h, DWORD m, const char *a, VARSTRING *v) { return lineParkA(h, m, a, v); }
LONG W32API linePickupA(HLINE h, DWORD a, HCALL *c, const char *d, const char *g) { (void)a; (void)c; (void)d; (void)g; return line(h); }
LONG W32API linePickup(HLINE h, DWORD a, HCALL *c, const char *d, const char *g) { return linePickupA(h, a, c, d, g); }
LONG W32API linePrepareAddToConferenceA(HCALL h, HCALL *c, LINECALLPARAMS *p) { (void)c; (void)p; return call(h); }
LONG W32API linePrepareAddToConference(HCALL h, HCALL *c, LINECALLPARAMS *p) { return linePrepareAddToConferenceA(h, c, p); }
LONG W32API lineRedirectA(HCALL h, const char *a, DWORD c) { (void)a; (void)c; return call(h); }
LONG W32API lineRedirect(HCALL h, const char *a, DWORD c) { return lineRedirectA(h, a, c); }
LONG W32API lineReleaseUserUserInfo(HCALL h) { return call(h); }
LONG W32API lineRemoveFromConference(HCALL h) { return call(h); }
LONG W32API lineSecureCall(HCALL h) { return call(h); }
LONG W32API lineSendUserUserInfo(HCALL h, const char *u, DWORD n) { (void)u; (void)n; return call(h); }
LONG W32API lineSetCallParams(HCALL h, DWORD b, DWORD min, DWORD max, LINEDIALPARAMS *d) { (void)b; (void)min; (void)max; (void)d; return call(h); }
LONG W32API lineSetMediaControl(HLINE h, DWORD a, HCALL c, DWORD s, LINEMEDIACONTROLDIGIT *d, DWORD dn, LINEMEDIACONTROLMEDIA *m, DWORD mn,
                                LINEMEDIACONTROLTONE *t, DWORD tn, LINEMEDIACONTROLCALLSTATE *cs, DWORD csn)
{ (void)a; (void)c; (void)s; (void)d; (void)dn; (void)m; (void)mn; (void)t; (void)tn; (void)cs; (void)csn; return line(h); }
LONG W32API lineSetTerminal(HLINE h, DWORD a, HCALL c, DWORD s, DWORD m, DWORD id, DWORD e) { (void)a; (void)c; (void)s; (void)m; (void)id; (void)e; return line(h); }
LONG W32API lineSetupConferenceA(HCALL h, HLINE l, HCALL *c, HCALL *cc, DWORD n, LINECALLPARAMS *p) { (void)l; (void)c; (void)cc; (void)n; (void)p; return h ? call(h) : line(l); }
LONG W32API lineSetupConference(HCALL h, HLINE l, HCALL *c, HCALL *cc, DWORD n, LINECALLPARAMS *p) { return lineSetupConferenceA(h, l, c, cc, n, p); }
LONG W32API lineSetupTransferA(HCALL h, HCALL *c, LINECALLPARAMS *p) { (void)c; (void)p; return call(h); }
LONG W32API lineSetupTransfer(HCALL h, HCALL *c, LINECALLPARAMS *p) { return lineSetupTransferA(h, c, p); }
LONG W32API lineSwapHold(HCALL a, HCALL b) { (void)b; return call(a); }
LONG W32API lineUncompleteCall(HLINE h, DWORD id) { (void)id; return line(h); }
LONG W32API lineUnhold(HCALL h) { return call(h); }
LONG W32API lineUnparkA(HLINE h, DWORD a, HCALL *c, const char *d) { (void)a; (void)c; (void)d; return line(h); }
LONG W32API lineUnpark(HLINE h, DWORD a, HCALL *c, const char *d) { return lineUnparkA(h, a, c, d); }
