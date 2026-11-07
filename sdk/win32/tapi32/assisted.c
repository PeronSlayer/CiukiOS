/* Assisted Telephony (tapiRequestMakeCall, tapiGetLocationInfo) and the
 * request-recipient side (lineRegisterRequestRecipient, lineGetRequest).
 *
 * Windows 98 TAPI queues a request for the registered request recipient and,
 * when none is running, starts the highest-priority application of the
 * HandoffPriorities "RequestMakeCall" list (Phone Dialer, DIALER.EXE), which
 * then registers and fetches the request (TAPI "Assisted Telephony
 * Services"). CiukiOS has no TAPISRV process, so the queue lives in the
 * user's registry under Telephony\Requests, serialised by a named mutex and
 * announced with a named event; the recipient's tapi32 waits on that event
 * and posts LINE_REQUEST. tapiRequestMediaCall and tapiRequestDrop are
 * obsolete since TAPI 1.4 and fail as there.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "internal.h"

#define QUEUE_MAX 16
#define EVENT_NAME "CiukiTapiRequestQueue"
#define MUTEX_NAME "CiukiTapiRequestLock"
HANDLE W32API CreateMutexA(SECURITY_ATTRIBUTES *, BOOL, const char *);
BOOL W32API ReleaseMutex(HANDLE);

static HANDLE queue_lock(void)
{
    HANDLE m = CreateMutexA(0, 0, MUTEX_NAME);
    if (m) WaitForSingleObject(m, 10000);
    return m;
}
static void queue_unlock(HANDLE m) { if (m) { ReleaseMutex(m); CloseHandle(m); } }
static int pending(const struct tc_registry *r, uint32_t *oldest)
{
    char name[32]; int n = 0; uint32_t low = 0xffffffffu;
    for (unsigned i = 0; i < 256; i++) {
        if (r->enum_keys(r->ctx, TC_HKCU, TC_KEY_REQUESTS, i, name, sizeof(name))) break;
        uint32_t id;
        if (tc_starts_nocase(name, "Request") && !tc_atou(name + 7, &id)) { n++; if (id < low) low = id; }
    }
    if (oldest) *oldest = low;
    return n;
}
static int get_dw(const struct tc_registry *r, const char *key, const char *name, uint32_t *v)
{
    uint8_t b[4]; uint32_t t = 0, n = 4;
    if (r->get(r->ctx, TC_HKCU, key, name, &t, b, &n) || t != TC_REG_DWORD || n != 4) return -1;
    *v = w32_u32(b); return 0;
}
static int set_dw(const struct tc_registry *r, const char *key, const char *name, uint32_t v)
{ uint8_t b[4]; w32_put32(b, v); return r->set(r->ctx, TC_HKCU, key, name, TC_REG_DWORD, b, 4); }
static int recipient_alive(const struct tc_registry *r)
{
    uint32_t pid;
    if (get_dw(r, TC_KEY_REQUESTS, "Recipient", &pid) || !pid) return 0;
    if (pid == GetCurrentProcessId()) {
        for (unsigned i = 0; i < TAPI_APPS; i++) if (tapi_apps[i].used && (tapi_apps[i].request_modes & LINEREQUESTMODE_MAKECALL)) return 1;
        return 0;
    }
    HANDLE p = OpenProcess(0x00100400u, 0, pid);
    if (!p) return 0;
    DWORD code = 0;
    int alive = GetExitCodeProcess(p, &code) && code == 259u;   /* STILL_ACTIVE */
    CloseHandle(p);
    return alive;
}
static int launch_recipient(void)
{
    struct tc_registry r; tapi_registry(&r);
    char list[260], app[260]; uint32_t type = 0, size = sizeof(list) - 1;
    list[0] = 0;
    if (r.get(r.ctx, TC_HKCU, TC_KEY_HANDOFF, "RequestMakeCall", &type, list, &size) || type != TC_REG_SZ) {
        size = sizeof(list) - 1;
        if (r.get(r.ctx, TC_HKLM, TC_KEY_HANDOFF, "RequestMakeCall", &type, list, &size) || type != TC_REG_SZ) size = 0;
    }
    list[size < sizeof(list) ? size : sizeof(list) - 1] = 0;
    if (!list[0]) tc_copy(list, sizeof(list), "DIALER.EXE");
    unsigned n = 0;
    while (list[n] && list[n] != ',') n++;
    list[n] = 0;
    int has_path = 0;
    for (const char *p = list; *p; p++) if (*p == '\\' || *p == ':') has_path = 1;
    app[0] = 0;
    if (!has_path) {
        DWORD k = GetWindowsDirectoryA(app, sizeof(app) - 16);
        if (!k || k >= sizeof(app) - 16) return 0;
        if (app[k - 1] != '\\') tc_append(app, sizeof(app), "\\");
    }
    tc_append(app, sizeof(app), list);
    TAPI_STARTUPINFO si; TAPI_PROCESS_INFORMATION pi;
    w32_fill(&si, 0, sizeof(si)); w32_fill(&pi, 0, sizeof(pi));
    si.cb = sizeof(si);
    char cmd[300]; tc_copy(cmd, sizeof(cmd), "\""); tc_append(cmd, sizeof(cmd), app); tc_append(cmd, sizeof(cmd), "\"");
    if (!CreateProcessA(app, cmd, 0, 0, 0, 0, 0, 0, &si, &pi)) return 0;
    if (pi.hThread) CloseHandle(pi.hThread);
    if (pi.hProcess) CloseHandle(pi.hProcess);
    return 1;
}
LONG W32API tapiRequestMakeCallA(const char *dest, const char *app, const char *party, const char *comment)
{
    tapi_init_once();
    if (!dest) return TAPIERR_INVALPOINTER;
    unsigned n = w32_strlen(dest);
    if (!n || n >= TAPIMAXDESTADDRESSSIZE) return TAPIERR_INVALDESTADDRESS;
    for (const char *p = dest; *p; p++) if ((unsigned char)*p < 32) return TAPIERR_INVALDESTADDRESS;
    struct tc_registry r; tapi_registry(&r);
    HANDLE m = queue_lock();
    uint32_t next = 1;
    get_dw(&r, TC_KEY_REQUESTS, "NextID", &next);
    if (!next) next = 1;
    if (pending(&r, 0) >= QUEUE_MAX) { queue_unlock(m); return TAPIERR_REQUESTQUEUEFULL; }
    char key[160], id[16]; tc_utoa(id, sizeof(id), next);
    tc_copy(key, sizeof(key), TC_KEY_REQUESTS "\\Request"); tc_append(key, sizeof(key), id);
    char a[TAPIMAXAPPNAMESIZE], pa[TAPIMAXCALLEDPARTYSIZE], c[TAPIMAXCOMMENTSIZE];
    tc_copy(a, sizeof(a), app ? app : ""); tc_copy(pa, sizeof(pa), party ? party : ""); tc_copy(c, sizeof(c), comment ? comment : "");
    int e = r.set(r.ctx, TC_HKCU, key, "DestAddress", TC_REG_SZ, dest, n + 1) ||
            r.set(r.ctx, TC_HKCU, key, "AppName", TC_REG_SZ, a, tc_len(a) + 1) ||
            r.set(r.ctx, TC_HKCU, key, "CalledParty", TC_REG_SZ, pa, tc_len(pa) + 1) ||
            r.set(r.ctx, TC_HKCU, key, "Comment", TC_REG_SZ, c, tc_len(c) + 1) ||
            set_dw(&r, TC_KEY_REQUESTS, "NextID", next + 1);
    int alive = !e && recipient_alive(&r);
    queue_unlock(m);
    if (e) { r.delete_tree(r.ctx, TC_HKCU, key); return TAPIERR_REQUESTFAILED; }
    if (!alive && !launch_recipient()) {
        HANDLE m2 = queue_lock(); r.delete_tree(r.ctx, TC_HKCU, key); queue_unlock(m2);
        return TAPIERR_NOREQUESTRECIPIENT;
    }
    HANDLE ev = CreateEventA(0, 0, 0, EVENT_NAME);
    if (ev) { SetEvent(ev); CloseHandle(ev); }
    return TAPIERR_CONNECTED;
}
LONG W32API tapiRequestMakeCall(const char *dest, const char *app, const char *party, const char *comment)
{ return tapiRequestMakeCallA(dest, app, party, comment); }
LONG W32API tapiRequestMakeCallW(const WCHAR *dest, const WCHAR *app, const WCHAR *party, const WCHAR *comment)
{
    char d[TAPIMAXDESTADDRESSSIZE * 2], a[TAPIMAXAPPNAMESIZE * 2], p[TAPIMAXCALLEDPARTYSIZE * 2], c[TAPIMAXCOMMENTSIZE * 2];
    if (!dest) return TAPIERR_INVALPOINTER;
    if (!tapi_wide_to_ansi(dest, d, sizeof(d))) return TAPIERR_INVALDESTADDRESS;
    tapi_wide_to_ansi(app, a, sizeof(a)); tapi_wide_to_ansi(party, p, sizeof(p)); tapi_wide_to_ansi(comment, c, sizeof(c));
    return tapiRequestMakeCallA(d, a, p, c);
}
LONG W32API tapiRequestMediaCall(HWND w, WPARAM id, const char *dc, const char *di, DWORD size, DWORD sec, const char *dest, const char *app, const char *party, const char *comment)
{ (void)w; (void)id; (void)dc; (void)di; (void)size; (void)sec; (void)dest; (void)app; (void)party; (void)comment; return TAPIERR_REQUESTFAILED; }
LONG W32API tapiRequestDrop(HWND w, WPARAM id) { (void)w; (void)id; return TAPIERR_REQUESTFAILED; }
LONG W32API tapiGetLocationInfoA(char *country, char *city)
{
    tapi_init_once();
    if (!country || !city) return TAPIERR_INVALPOINTER;
    struct tc_settings *s = tapi_alloc(sizeof(*s));
    if (!s) return TAPIERR_REQUESTFAILED;
    LONG e = TAPIERR_REQUESTFAILED;
    if (!tapi_settings_load(s)) {
        const struct tc_location *l = tc_current(s);
        const struct tc_country *k = l ? tc_country_by_id(l->country_id) : 0;
        if (k) { tc_utoa(country, 8, k->code); tc_copy(city, 8, l->area); e = 0; }
    }
    tapi_fill_secret(s, sizeof(*s)); tapi_free(s);
    return e;
}
LONG W32API tapiGetLocationInfo(char *country, char *city) { return tapiGetLocationInfoA(country, city); }
LONG W32API tapiGetLocationInfoW(WCHAR *country, WCHAR *city)
{
    char a[8], b[8];
    LONG e = tapiGetLocationInfoA(a, b);
    if (!e) { tapi_ansi_to_wide(a, country, 8); tapi_ansi_to_wide(b, city, 8); }
    return e;
}

/* ---- recipient ---- */
struct watch { struct tapi_app *app; DWORD handle; HANDLE stop; };
static void announce(DWORD handle)
{
    struct tc_registry r; tapi_registry(&r);
    HANDLE m = queue_lock();
    int n = pending(&r, 0);
    queue_unlock(m);
    if (!n) return;
    EnterCriticalSection(&tapi_lock);
    struct tapi_app *a = tapi_app_get((HLINEAPP)(uintptr_t)handle);
    if (a && (a->request_modes & LINEREQUESTMODE_MAKECALL)) tapi_post(a, 0, LINE_REQUEST, 0, LINEREQUESTMODE_MAKECALL, 0, 0);
    LeaveCriticalSection(&tapi_lock);
}
static DWORD W32API watcher(void *arg)
{
    struct watch *w = arg;
    HANDLE ev = CreateEventA(0, 0, 0, EVENT_NAME);
    announce(w->handle);
    for (;;) {
        HANDLE h[2] = {w->stop, ev};
        DWORD r = WaitForMultipleObjectsEx(ev ? 2 : 1, h, 0, ev ? 0xffffffffu : 1000, 0);
        if (r == 0) break;
        announce(w->handle);
    }
    if (ev) CloseHandle(ev);
    CloseHandle(w->stop);
    tapi_free(w);
    return 0;
}
void tapi_requests_stop(struct tapi_app *a)
{
    EnterCriticalSection(&tapi_lock);
    HANDLE thread = a->request_thread, stop = a->request_stop;
    int was = a->request_modes != 0;
    a->request_thread = 0; a->request_stop = 0; a->request_modes = 0;
    LeaveCriticalSection(&tapi_lock);
    if (stop) SetEvent(stop);
    if (thread) { WaitForSingleObject(thread, 5000); CloseHandle(thread); }
    if (stop) CloseHandle(stop);
    if (was) {
        struct tc_registry r; tapi_registry(&r);
        HANDLE m = queue_lock();
        uint32_t pid;
        if (!get_dw(&r, TC_KEY_REQUESTS, "Recipient", &pid) && pid == GetCurrentProcessId()) set_dw(&r, TC_KEY_REQUESTS, "Recipient", 0);
        queue_unlock(m);
    }
}
LONG W32API lineRegisterRequestRecipient(HLINEAPP h, DWORD instance, DWORD modes, DWORD enable)
{
    (void)instance;
    tapi_init_once();
    if (!modes || (modes & ~(LINEREQUESTMODE_MAKECALL | LINEREQUESTMODE_MEDIACALL))) return LINEERR_INVALREQUESTMODE;
    EnterCriticalSection(&tapi_lock);
    struct tapi_app *a = tapi_app_get(h);
    LeaveCriticalSection(&tapi_lock);
    if (!a) return LINEERR_INVALAPPHANDLE;
    if (!enable) {
        if (!a->request_modes) return LINEERR_NOTREGISTERED;
        tapi_requests_stop(a);
        return 0;
    }
    if (a->request_modes) { EnterCriticalSection(&tapi_lock); a->request_modes |= modes; LeaveCriticalSection(&tapi_lock); return 0; }
    struct tc_registry r; tapi_registry(&r);
    HANDLE m = queue_lock();
    int e = set_dw(&r, TC_KEY_REQUESTS, "Recipient", GetCurrentProcessId());
    queue_unlock(m);
    if (e) return LINEERR_OPERATIONFAILED;
    struct watch *w = tapi_alloc(sizeof(*w));
    HANDLE stop = CreateEventA(0, 1, 0, 0);
    if (!w || !stop) { tapi_free(w); if (stop) CloseHandle(stop); return LINEERR_NOMEM; }
    w->app = a; w->handle = a->handle; w->stop = stop;
    EnterCriticalSection(&tapi_lock);
    a->request_modes = modes;
    HANDLE copy = 0;
    DuplicateHandle(GetCurrentProcess(), stop, GetCurrentProcess(), &copy, 0, 0, 2);
    a->request_stop = copy;
    LeaveCriticalSection(&tapi_lock);
    HANDLE t = CreateThread(0, 0, watcher, w, 0, 0);
    if (!t) {
        EnterCriticalSection(&tapi_lock); a->request_modes = 0; a->request_stop = 0; LeaveCriticalSection(&tapi_lock);
        if (copy) CloseHandle(copy);
        CloseHandle(stop); tapi_free(w);
        return LINEERR_NOMEM;
    }
    EnterCriticalSection(&tapi_lock); a->request_thread = t; LeaveCriticalSection(&tapi_lock);
    return 0;
}
LONG W32API lineGetRequestA(HLINEAPP h, DWORD mode, void *buffer)
{
    tapi_init_once();
    if (!buffer) return LINEERR_INVALPOINTER;
    if (mode != LINEREQUESTMODE_MAKECALL && mode != LINEREQUESTMODE_MEDIACALL) return LINEERR_INVALREQUESTMODE;
    EnterCriticalSection(&tapi_lock);
    struct tapi_app *a = tapi_app_get(h);
    LONG e = !a ? (LONG)LINEERR_INVALAPPHANDLE : !(a->request_modes & mode) ? (LONG)LINEERR_NOTREGISTERED : 0;
    LeaveCriticalSection(&tapi_lock);
    if (e) return e;
    if (mode == LINEREQUESTMODE_MEDIACALL) return LINEERR_NOREQUEST;
    struct tc_registry r; tapi_registry(&r);
    LINEREQMAKECALL *out = buffer;
    HANDLE m = queue_lock();
    uint32_t oldest;
    if (!pending(&r, &oldest)) { queue_unlock(m); return LINEERR_NOREQUEST; }
    char key[160], id[16]; tc_utoa(id, sizeof(id), oldest);
    tc_copy(key, sizeof(key), TC_KEY_REQUESTS "\\Request"); tc_append(key, sizeof(key), id);
    w32_fill(out, 0, sizeof(*out));
    struct { const char *name; char *dst; unsigned cap; } f[] = {
        {"DestAddress", out->szDestAddress, sizeof(out->szDestAddress)}, {"AppName", out->szAppName, sizeof(out->szAppName)},
        {"CalledParty", out->szCalledParty, sizeof(out->szCalledParty)}, {"Comment", out->szComment, sizeof(out->szComment)}};
    for (unsigned i = 0; i < 4; i++) {
        uint32_t t = 0, n = f[i].cap - 1;
        if (r.get(r.ctx, TC_HKCU, key, f[i].name, &t, f[i].dst, &n) || t != TC_REG_SZ) n = 0;
        f[i].dst[n] = 0;
    }
    r.delete_tree(r.ctx, TC_HKCU, key);
    queue_unlock(m);
    return out->szDestAddress[0] ? 0 : (LONG)LINEERR_NOREQUEST;
}
LONG W32API lineGetRequest(HLINEAPP h, DWORD mode, void *buffer) { return lineGetRequestA(h, mode, buffer); }
