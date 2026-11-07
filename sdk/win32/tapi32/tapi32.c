/* tapi32.dll: application registration, handles, message delivery and the
 * Unimodem line-device table.
 *
 * Message delivery follows TAPI 2.1 (Microsoft "Line Device Messages",
 * lineInitializeEx): the hidden-window mechanism calls the application's
 * callback from its own message loop; the event mechanism queues LINEMESSAGE
 * records for lineGetMessage and signals a manual-reset event while the
 * queue is non-empty. Windows 98 has no I/O completion ports, so
 * LINEINITIALIZEEXOPTION_USECOMPLETIONPORT fails as it does there.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "internal.h"

TAPI_CS tapi_lock;
struct tapi_app tapi_apps[TAPI_APPS];
struct tapi_line tapi_lines[TAPI_LINES];
struct tapi_call tapi_calls[TAPI_CALLS];
struct tapi_device tapi_devices[TC_MODEMS];
unsigned tapi_device_count;
HANDLE tapi_module;
static volatile LONG initialized;
static DWORD next_request = 1, next_handle = 1;
static ATOM window_class;

void tapi_init_once(void)
{
    /* first use: no DllMain in a /noentry DLL */
    if (__atomic_load_n(&initialized, __ATOMIC_ACQUIRE) == 2) return;
    LONG expected = 0;
    if (__atomic_compare_exchange_n(&initialized, &expected, 1, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
        InitializeCriticalSection(&tapi_lock);
        __atomic_store_n(&initialized, 2, __ATOMIC_RELEASE);
    } else while (__atomic_load_n(&initialized, __ATOMIC_ACQUIRE) != 2) Sleep(1);
}
void *tapi_alloc(DWORD n) { void *p = HeapAlloc(GetProcessHeap(), 8, n ? n : 1); return p; }
void tapi_free(void *p) { if (p) HeapFree(GetProcessHeap(), 0, p); }
DWORD tapi_next_request(void)
{
    DWORD r = next_request++;
    if (!(next_request & 0x7fffffffu)) next_request = 1;
    return r & 0x7fffffffu;
}
DWORD tapi_new_handle(DWORD kind)
{
    DWORD h = kind | (next_handle++ & 0xffffu);
    if (!(next_handle & 0xffffu)) next_handle = 1;
    return h;
}
struct tapi_app *tapi_app_get(HLINEAPP h)
{
    DWORD v = (DWORD)(uintptr_t)h;
    for (unsigned i = 0; v && i < TAPI_APPS; i++) if (tapi_apps[i].used && tapi_apps[i].handle == v) return &tapi_apps[i];
    return 0;
}
struct tapi_line *tapi_line_get(HLINE h)
{
    DWORD v = (DWORD)(uintptr_t)h;
    for (unsigned i = 0; v && i < TAPI_LINES; i++) if (tapi_lines[i].used && tapi_lines[i].handle == v) return &tapi_lines[i];
    return 0;
}
struct tapi_call *tapi_call_get(HCALL h)
{
    DWORD v = (DWORD)(uintptr_t)h;
    for (unsigned i = 0; v && i < TAPI_CALLS; i++)
        if (tapi_calls[i].used && !tapi_calls[i].deallocated && tapi_calls[i].handle == v) return &tapi_calls[i];
    return 0;
}
LONG tapi_check_version(DWORD v)
{ return v < TAPI_LOW_VERSION || v > TAPI_HIGH_VERSION ? (LONG)LINEERR_INCOMPATIBLEAPIVERSION : 0; }

/* Caller holds tapi_lock. */
void tapi_post(struct tapi_app *a, DWORD device, DWORD id, DWORD_PTR instance, DWORD_PTR p1, DWORD_PTR p2, DWORD_PTR p3)
{
    if (!a || !a->used) return;
    if (a->tail - a->head >= TAPI_QUEUE) return;   /* the application stopped draining its queue */
    struct tapi_message *m = &a->queue[a->tail++ % TAPI_QUEUE];
    m->device = device; m->id = id; m->instance = instance; m->p1 = p1; m->p2 = p2; m->p3 = p3;
    if (a->options == LINEINITIALIZEEXOPTION_USEEVENT) SetEvent(a->event);
    else if (a->window) PostMessageA(a->window, WM_TAPI_MESSAGE, a->handle, 0);
}
void tapi_post_line(struct tapi_line *l, DWORD id, DWORD_PTR p1, DWORD_PTR p2, DWORD_PTR p3)
{ if (l && l->used) tapi_post(l->app, l->handle, id, l->instance, p1, p2, p3); }
void tapi_reply(struct tapi_line *l, DWORD request, LONG result)
{ if (l && l->used && request) tapi_post(l->app, 0, LINE_REPLY, l->instance, request, (DWORD)result, 0); }
void tapi_call_state(struct tapi_call *c, DWORD state, DWORD mode)
{
    if (!c->used) return;
    if (c->state == state && c->state_mode == mode) return;
    c->state = state; c->state_mode = mode;
    GetLocalTime(&c->entered);
    if (!c->deallocated && c->line) tapi_post(c->line->app, c->handle, LINE_CALLSTATE, c->line->instance, state, mode, 0);
}
static LRESULT W32API hidden_proc(HWND w, UINT message, WPARAM wp, LPARAM lp)
{
    if (message != WM_TAPI_MESSAGE) return DefWindowProcA(w, message, wp, lp);
    for (;;) {
        struct tapi_message m; LINECALLBACK callback = 0;
        EnterCriticalSection(&tapi_lock);
        struct tapi_app *a = tapi_app_get((HLINEAPP)(uintptr_t)wp);
        if (a && a->window == w && a->head != a->tail) { m = a->queue[a->head++ % TAPI_QUEUE]; callback = a->callback; }
        LeaveCriticalSection(&tapi_lock);
        if (!callback) break;
        callback(m.device, m.id, m.instance, m.p1, m.p2, m.p3);
    }
    return 0;
}
static HWND hidden_window(void)
{
    if (!window_class) {
        WNDCLASSA wc = {0};
        wc.lpfnWndProc = hidden_proc; wc.hInstance = GetModuleHandleA(0); wc.lpszClassName = "TapiHiddenWndClass";
        window_class = RegisterClassA(&wc);
        if (!window_class) return 0;
    }
    return CreateWindowExA(0, "TapiHiddenWndClass", "TAPI", 0, 0, 0, 0, 0, 0, 0, GetModuleHandleA(0), 0);
}

void tapi_load_devices(void)
{
    /* Caller holds the lock; only reloaded while no line is open. */
    for (unsigned i = 0; i < TAPI_LINES; i++) if (tapi_lines[i].used) return;
    for (unsigned i = 0; i < tapi_device_count; i++) if (tapi_devices[i].worker) return;
    struct tc_registry r; tapi_registry(&r);
    struct tc_modem *list = tapi_alloc(sizeof(struct tc_modem) * TC_MODEMS);
    if (!list) return;
    int n = tc_modem_list(&r, list, TC_MODEMS);
    /* lineSetDevConfig overrides last for the process while the same
     * modem (class key and port) stays installed */
    struct tc_modem *keep = tapi_alloc(sizeof(struct tc_modem) * TC_MODEMS);
    int kept[TC_MODEMS] = {0};
    for (unsigned i = 0; keep && i < tapi_device_count; i++) if (tapi_devices[i].has_config) { keep[i] = tapi_devices[i].config; kept[i] = 1; }
    unsigned old = tapi_device_count;
    tapi_device_count = n > 0 ? (unsigned)n : 0;
    for (unsigned i = 0; i < tapi_device_count; i++) {
        w32_fill(&tapi_devices[i], 0, sizeof(tapi_devices[i]));
        w32_copy(&tapi_devices[i].modem, &list[i], sizeof(list[i]));
        for (unsigned k = 0; keep && k < old; k++)
            if (kept[k] && tc_equal_nocase(keep[k].key, list[i].key) && tc_equal_nocase(keep[k].port, list[i].port)) {
                tapi_devices[i].config = keep[k]; tapi_devices[i].has_config = 1;
            }
    }
    tapi_free(keep);
    tapi_free(list);
}

static LONG initialize(HLINEAPP *out, HANDLE instance, LINECALLBACK callback, const char *name, DWORD *devices,
                       DWORD *version, LINEINITIALIZEEXPARAMS *params)
{
    tapi_init_once();
    if (!out || !devices) return LINEERR_INVALPOINTER;
    DWORD options = LINEINITIALIZEEXOPTION_USEHIDDENWINDOW, api = TAPI_LOW_VERSION;
    if (version) {
        api = *version;
        if (api < TAPI_LOW_VERSION) return LINEERR_INCOMPATIBLEAPIVERSION;
        if (api >= 0x00020000u && params) {
            if (params->dwTotalSize < sizeof(*params) - sizeof(params->dwCompletionKey)) return LINEERR_STRUCTURETOOSMALL;
            options = params->dwOptions & ~LINEINITIALIZEEXOPTION_CALLHUBTRACKING;
            if (options != LINEINITIALIZEEXOPTION_USEHIDDENWINDOW && options != LINEINITIALIZEEXOPTION_USEEVENT) return LINEERR_INVALPARAM;
        }
    }
    if (options == LINEINITIALIZEEXOPTION_USEHIDDENWINDOW && !callback) return LINEERR_INVALPOINTER;
    if (name && w32_strlen(name) >= TAPIMAXAPPNAMESIZE) return LINEERR_INVALAPPNAME;
    EnterCriticalSection(&tapi_lock);
    struct tapi_app *a = 0;
    for (unsigned i = 0; i < TAPI_APPS && !a; i++) if (!tapi_apps[i].used) a = &tapi_apps[i];
    if (!a) { LeaveCriticalSection(&tapi_lock); return LINEERR_NOMEM; }
    w32_fill(a, 0, sizeof(*a));
    /* reserved (used 2, handle 0: not found by tapi_app_get) while the lock
     * is released to create the window or event, so no other thread takes it */
    a->used = 2;
    a->options = options; a->callback = callback; a->instance = instance;
    a->version = api > TAPI_HIGH_VERSION ? TAPI_HIGH_VERSION : api;
    tc_copy(a->name, sizeof(a->name), name && name[0] ? name : "TAPI application");
    LeaveCriticalSection(&tapi_lock);
    /* window and event creation outside the lock (they may block in USER) */
    HWND window = 0; HANDLE event = 0;
    if (options == LINEINITIALIZEEXOPTION_USEEVENT) { event = CreateEventA(0, 1, 0, 0); if (!event) goto nomem; }
    else { window = hidden_window(); if (!window) goto nomem; }
    EnterCriticalSection(&tapi_lock);
    a->window = window; a->event = event;
    a->handle = tapi_new_handle(TAPI_HANDLE_APP);
    a->used = 1;
    tapi_load_devices();
    *devices = tapi_device_count;
    *out = (HLINEAPP)(uintptr_t)a->handle;
    if (version) *version = TAPI_HIGH_VERSION;
    if (params && options == LINEINITIALIZEEXOPTION_USEEVENT) {
        params->Handles.hEvent = event;
        params->dwNeededSize = params->dwUsedSize = params->dwTotalSize < sizeof(*params) ? params->dwTotalSize : sizeof(*params);
    }
    LeaveCriticalSection(&tapi_lock);
    return 0;
nomem:
    EnterCriticalSection(&tapi_lock); a->used = 0; LeaveCriticalSection(&tapi_lock);
    return LINEERR_NOMEM;
}
LONG W32API lineInitialize(HLINEAPP *app, HANDLE instance, LINECALLBACK callback, const char *name, DWORD *devices)
{ return initialize(app, instance, callback, name, devices, 0, 0); }
LONG W32API lineInitializeExA(HLINEAPP *app, HANDLE instance, LINECALLBACK callback, const char *name, DWORD *devices,
                              DWORD *version, LINEINITIALIZEEXPARAMS *params)
{
    if (!version) return LINEERR_INVALPOINTER;
    return initialize(app, instance, callback, name, devices, version, params);
}
LONG W32API lineInitializeExW(HLINEAPP *app, HANDLE instance, LINECALLBACK callback, const WCHAR *name, DWORD *devices,
                              DWORD *version, LINEINITIALIZEEXPARAMS *params)
{
    char a[TAPIMAXAPPNAMESIZE * 2];
    if (name && !tapi_wide_to_ansi(name, a, sizeof(a))) return LINEERR_INVALAPPNAME;
    return lineInitializeExA(app, instance, callback, name ? a : 0, devices, version, params);
}
LONG W32API lineClose(HLINE);
LONG W32API lineShutdown(HLINEAPP h)
{
    tapi_init_once();
    EnterCriticalSection(&tapi_lock);
    struct tapi_app *a = tapi_app_get(h);
    if (!a) { LeaveCriticalSection(&tapi_lock); return LINEERR_INVALAPPHANDLE; }
    HLINE open[TAPI_LINES]; unsigned n = 0;
    for (unsigned i = 0; i < TAPI_LINES; i++) if (tapi_lines[i].used && tapi_lines[i].app == a) open[n++] = (HLINE)(uintptr_t)tapi_lines[i].handle;
    LeaveCriticalSection(&tapi_lock);
    for (unsigned i = 0; i < n; i++) lineClose(open[i]);
    tapi_requests_stop(a);
    EnterCriticalSection(&tapi_lock);
    HWND window = a->window; HANDLE event = a->event;
    a->used = 0; a->handle = 0; a->window = 0; a->event = 0;
    LeaveCriticalSection(&tapi_lock);
    if (window) DestroyWindow(window);
    if (event) CloseHandle(event);
    return 0;
}
LONG W32API lineGetMessage(HLINEAPP h, LINEMESSAGE *out, DWORD timeout)
{
    tapi_init_once();
    if (!out) return LINEERR_INVALPOINTER;
    DWORD start = GetTickCount();
    for (;;) {
        EnterCriticalSection(&tapi_lock);
        struct tapi_app *a = tapi_app_get(h);
        if (!a || a->options != LINEINITIALIZEEXOPTION_USEEVENT) { LeaveCriticalSection(&tapi_lock); return LINEERR_INVALAPPHANDLE; }
        if (a->head != a->tail) {
            struct tapi_message *m = &a->queue[a->head++ % TAPI_QUEUE];
            out->hDevice = m->device; out->dwMessageID = m->id; out->dwCallbackInstance = m->instance;
            out->dwParam1 = m->p1; out->dwParam2 = m->p2; out->dwParam3 = m->p3;
            if (a->head == a->tail) ResetEvent(a->event);
            LeaveCriticalSection(&tapi_lock);
            return 0;
        }
        ResetEvent(a->event);
        HANDLE event = a->event;
        LeaveCriticalSection(&tapi_lock);
        DWORD elapsed = GetTickCount() - start;
        if (timeout != 0xffffffffu && elapsed >= timeout) return LINEERR_OPERATIONFAILED;
        DWORD wait = timeout == 0xffffffffu ? 0xffffffffu : timeout - elapsed;
        if (WaitForSingleObject(event, wait) == 0xffffffffu) return LINEERR_OPERATIONFAILED;
    }
}
LONG W32API lineNegotiateAPIVersion(HLINEAPP h, DWORD device, DWORD low, DWORD high, DWORD *version, LINEEXTENSIONID *ext)
{
    tapi_init_once();
    if (!version || !ext) return LINEERR_INVALPOINTER;
    EnterCriticalSection(&tapi_lock);
    struct tapi_app *a = tapi_app_get(h);
    LONG e = !a ? (LONG)LINEERR_INVALAPPHANDLE : device >= tapi_device_count ? (LONG)LINEERR_BADDEVICEID : 0;
    LeaveCriticalSection(&tapi_lock);
    if (e) return e;
    if (low > high) return LINEERR_INCOMPATIBLEAPIVERSION;
    if (high < TAPI_LOW_VERSION || low > TAPI_HIGH_VERSION) return LINEERR_INCOMPATIBLEAPIVERSION;
    *version = high > TAPI_HIGH_VERSION ? TAPI_HIGH_VERSION : high;
    w32_fill(ext, 0, sizeof(*ext));   /* Unimodem has no provider extensions */
    return 0;
}
LONG W32API lineNegotiateExtVersion(HLINEAPP h, DWORD device, DWORD api, DWORD low, DWORD high, DWORD *ext)
{
    (void)low; (void)high;
    tapi_init_once();
    if (!ext) return LINEERR_INVALPOINTER;
    EnterCriticalSection(&tapi_lock);
    LONG e = !tapi_app_get(h) ? (LONG)LINEERR_INVALAPPHANDLE : device >= tapi_device_count ? (LONG)LINEERR_BADDEVICEID : tapi_check_version(api);
    LeaveCriticalSection(&tapi_lock);
    return e ? e : (LONG)LINEERR_OPERATIONUNAVAIL;
}

/* ---- variable-size structure helpers ---- */
LONG tapi_var_check(void *p, DWORD fixed)
{
    DWORD *d = p;
    if (!p) return LINEERR_INVALPOINTER;
    if (d[0] < fixed) { if (d[0] >= 12) { d[1] = fixed; d[2] = 12; } return LINEERR_STRUCTURETOOSMALL; }
    DWORD total = d[0];
    w32_fill(d, 0, fixed);
    d[0] = total; d[1] = fixed; d[2] = fixed;
    return 0;
}
int tapi_var_add(void *base, DWORD *size, DWORD *offset, const void *data, DWORD bytes)
{
    DWORD *d = base;
    DWORD at = (d[1] + 3u) & ~3u;
    d[1] = at + bytes;
    if (at + bytes <= d[0]) {
        w32_copy((uint8_t *)base + at, data, bytes);
        *size = bytes; *offset = at; d[2] = at + bytes;
        return 1;
    }
    *size = 0; *offset = 0;
    return 0;
}
int tapi_wide_to_ansi(const WCHAR *w, char *out, unsigned cap)
{
    if (!w) { if (cap) out[0] = 0; return 1; }
    return WideCharToMultiByte(1252, 0, w, -1, out, (int)cap, 0, 0) > 0;
}
int tapi_ansi_to_wide(const char *a, WCHAR *out, unsigned cap)
{ return MultiByteToWideChar(1252, 0, a ? a : "", -1, out, (int)cap) > 0; }
