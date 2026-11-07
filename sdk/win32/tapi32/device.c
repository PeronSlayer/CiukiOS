/* Unimodem line device: one worker thread per modem owns the COM port
 * conversation (dial, partial dial, answer, hang-up, inbound monitoring and
 * carrier supervision). Application threads only queue commands and read
 * state, so no TAPI call blocks on the modem.
 *
 * The worker is the only thread that opens or closes the port; it publishes
 * the handle under tapi_lock, so lineGetID can duplicate it safely. Each
 * command runs on a configuration snapshot taken under the lock.
 *
 * The port is opened through kernel32 (VCOMM's role in Windows 98, RK
 * ch. 29 "Communications Architecture"), so the CiukiOS COM lease decides
 * which process owns it. The modem log follows RK ch. 21: "<modem name>.txt"
 * in the Windows folder, rewritten per call unless "Append to log" is set.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "internal.h"

#define SETDTR 5u
#define CLRDTR 6u
#define MS_RLSD_ON 0x80u

const struct tc_modem *tapi_device_modem(struct tapi_device *d) { return d->has_config ? &d->config : &d->modem; }

/* Open the snapshot's port; the handle is published under the lock. */
static LONG port_open(struct tapi_device *d)
{
    if (d->port) return 0;
    const struct tc_modem *m = &d->snap;
    char name[16] = "\\\\.\\";
    tc_append(name, sizeof(name), m->port);
    HANDLE h = CreateFileA(name, 0xc0000000u, 0, 0, 3, 0, 0);
    if (!h || h == (HANDLE)(intptr_t)-1) return LINEERR_RESOURCEUNAVAIL;
    uint8_t dcb[28] = {0};
    w32_put32(dcb, 28); w32_put32(dcb + 4, m->baud ? m->baud : 57600);
    w32_put32(dcb + 8, 1u | 0x10u | 0x1000u | (m->parity ? 2u : 0));   /* binary, DTR on, RTS on */
    dcb[18] = m->data_bits ? m->data_bits : 8; dcb[19] = m->parity; dcb[20] = m->stop_bits; dcb[21] = 17; dcb[22] = 19;
    (void)SetCommState(h, dcb);   /* a port refusing the modem's rate keeps its own settings */
    EnterCriticalSection(&tapi_lock);
    d->port = h; d->pending_used = 0; d->port_timeout = 0;
    LeaveCriticalSection(&tapi_lock);
    return 0;
}
static void port_close(struct tapi_device *d)
{
    EnterCriticalSection(&tapi_lock);
    HANDLE h = d->port; d->port = 0;
    LeaveCriticalSection(&tapi_lock);
    if (h) { EscapeCommFunction(h, CLRDTR); CloseHandle(h); }
    if (d->log) { CloseHandle(d->log); d->log = 0; }
}
static void snapshot(struct tapi_device *d)
{
    EnterCriticalSection(&tapi_lock);
    d->snap = *tapi_device_modem(d);
    LeaveCriticalSection(&tapi_lock);
}
/* ---- tc_io over the COM handle ---- */
static void port_timeout(struct tapi_device *d, DWORD ms)
{
    uint8_t t[20] = {0};
    w32_put32(t, 0xffffffffu); w32_put32(t + 8, ms); w32_put32(t + 16, 2000);
    if (d->port_timeout != ms + 1) { SetCommTimeouts(d->port, t); d->port_timeout = ms + 1; }
}
static int io_write(void *ctx, const char *s, unsigned n)
{
    struct tapi_device *d = ctx; DWORD done = 0;
    return d->port && WriteFile(d->port, s, n, &done, 0) && done == n ? (int)n : -1;
}
static int io_read_line(void *ctx, char *out, unsigned cap, uint32_t timeout)
{
    struct tapi_device *d = ctx;
    DWORD start = GetTickCount();
    for (;;) {
        for (unsigned i = 0; i < d->pending_used; i++) if (d->pending[i] == '\r' || d->pending[i] == '\n') {
            unsigned n = i < cap - 1 ? i : cap - 1;
            w32_copy(out, d->pending, n); out[n] = 0;
            tc_move(d->pending, d->pending + i + 1, d->pending_used - i - 1); d->pending_used -= i + 1;
            if (n) return 1;
            i = (unsigned)-1;
        }
        if (d->pending_used >= sizeof(d->pending)) d->pending_used = 0;   /* a runaway line is discarded */
        DWORD elapsed = GetTickCount() - start;
        if (timeout && elapsed >= timeout) return 0;
        port_timeout(d, timeout ? (timeout - elapsed > 250 ? 250 : timeout - elapsed) : 0);
        DWORD got = 0;
        if (!d->port || !ReadFile(d->port, d->pending + d->pending_used, sizeof(d->pending) - d->pending_used, &got, 0)) return -1;
        d->pending_used += got;
        if (!got && !timeout) return 0;
    }
}
static int io_cancelled(void *ctx)
{
    struct tapi_device *d = ctx;
    EnterCriticalSection(&tapi_lock);
    int c = d->stopping || (!d->hanging_up && d->active && d->active->drop_requested);
    LeaveCriticalSection(&tapi_lock);
    return c;
}
static int io_dtr(void *ctx, int on) { struct tapi_device *d = ctx; return d->port && EscapeCommFunction(d->port, on ? SETDTR : CLRDTR) ? 0 : -1; }
static void log_line(struct tapi_device *d, const char *text)
{
    if (!d->log) return;
    DWORD done;
    WriteFile(d->log, text, w32_strlen(text), &done, 0);
}
/* A calling-card number never reaches the log: a dial command of a call
 * that uses a card is logged without its digits (the number may be split
 * over several 40-digit commands), and any card number is starred out. */
static void mask(struct tapi_device *d, const char *in, char *out, unsigned cap)
{
    unsigned s = 0; while (in[s] == ' ') s++;
    if (d->withhold && (in[s] | 32) == 'a' && (in[s + 1] | 32) == 't' && (in[s + 2] | 32) == 'd') {
        tc_copy(out, cap, "ATD<number withheld: calling card>");
        for (const char *p = in; *p; p++) if (*p == ';') { tc_append(out, cap, ";"); break; }
        for (const char *p = in; *p; p++) if (*p == '\r') { tc_append(out, cap, "\r"); break; }
        return;
    }
    tc_copy(out, cap, in);
    for (unsigned k = 0; k < d->secret_count; k++) {
        unsigned n = tc_len(d->secrets[k]);
        if (n < 4) continue;
        for (char *p = out; *p; p++) {
            unsigned i = 0; while (i < n && p[i] == d->secrets[k][i]) i++;
            if (i == n) { for (unsigned j = 0; j < n; j++) p[j] = '*'; p += n - 1; }
        }
    }
}
static void io_log(void *ctx, int outgoing, const char *raw)
{
    struct tapi_device *d = ctx;
    if (!d->log) return;
    char text[TC_ADDRESS];
    mask(d, raw, text, sizeof(text));
    SYSTEMTIME t; GetLocalTime(&t);
    char line[160], n[8];
    line[0] = 0;
    const unsigned parts[3] = {t.hour, t.minute, t.second};
    for (unsigned i = 0; i < 3; i++) {
        tc_utoa(n, sizeof(n), parts[i]);
        if (parts[i] < 10) tc_append(line, sizeof(line), "0");
        tc_append(line, sizeof(line), n); tc_append(line, sizeof(line), i < 2 ? ":" : ".");
    }
    tc_utoa(n, sizeof(n), t.milliseconds);
    if (t.milliseconds < 100) tc_append(line, sizeof(line), "0");
    if (t.milliseconds < 10) tc_append(line, sizeof(line), "0");
    tc_append(line, sizeof(line), n);
    tc_append(line, sizeof(line), outgoing ? " - Send: " : " - Recv: ");
    unsigned at = tc_len(line);
    for (const char *p = text; *p && at + 8 < sizeof(line); p++) {
        if (*p == '\r') { tc_append(line, sizeof(line), "<cr>"); at += 4; }
        else if (*p == '\n') { tc_append(line, sizeof(line), "<lf>"); at += 4; }
        else { line[at++] = (unsigned char)*p < 32 ? '.' : *p; line[at] = 0; }
    }
    tc_append(line, sizeof(line), "\r\n");
    log_line(d, line);
}
int tapi_log_path(const char *name, char *path, unsigned cap)
{
    DWORD n = GetWindowsDirectoryA(path, cap > 80 ? cap - 80 : 0);
    if (!n || n >= cap - 80) return 0;
    if (path[n - 1] != '\\') tc_append(path, cap, "\\");
    unsigned at = tc_len(path);
    for (const char *p = name; *p && at + 6 < cap; p++)
        path[at++] = (*p == '\\' || *p == '/' || *p == ':' || *p == '*' || *p == '?' || *p == '"' || *p == '<' || *p == '>' || *p == '|') ? '_' : *p;
    path[at] = 0;
    tc_append(path, cap, ".txt");
    return 1;
}
static void open_log(struct tapi_device *d)
{
    if (d->log) { CloseHandle(d->log); d->log = 0; }
    char path[300];
    if (!tapi_log_path(d->snap.name, path, sizeof(path))) return;
    int append = d->snap.append_log;
    HANDLE h = CreateFileA(path, 0x40000000u, 1, 0, append ? 4 : 2, 0x80, 0);   /* OPEN_ALWAYS : CREATE_ALWAYS */
    if (!h || h == (HANDLE)(intptr_t)-1) return;
    if (append) SetFilePointer(h, 0, 0, 2);
    d->log = h;
    SYSTEMTIME t; GetLocalTime(&t);
    char head[120], v[8]; head[0] = 0;
    const unsigned date[3] = {t.month, t.day, t.year};
    for (unsigned i = 0; i < 3; i++) { tc_utoa(v, sizeof(v), date[i]); if (date[i] < 10) tc_append(head, sizeof(head), "0"); tc_append(head, sizeof(head), v); if (i < 2) tc_append(head, sizeof(head), "-"); }
    tc_append(head, sizeof(head), " - "); tc_append(head, sizeof(head), d->snap.name); tc_append(head, sizeof(head), " in use.\r\n");
    log_line(d, head);
}
static void io_progress(void *ctx, unsigned stage)
{
    struct tapi_device *d = ctx;
    EnterCriticalSection(&tapi_lock);
    struct tapi_call *c = d->active;
    if (c && c->used && !c->drop_requested) {
        DWORD v = c->line ? c->line->version : TAPI_LOW_VERSION;
        if (stage == TC_STAGE_DIALTONE) tapi_call_state(c, LINECALLSTATE_DIALTONE, LINEDIALTONEMODE_NORMAL);
        else if (stage == TC_STAGE_DIALING) tapi_call_state(c, LINECALLSTATE_DIALING, 0);
        else if (stage == TC_STAGE_PROCEEDING) tapi_call_state(c, LINECALLSTATE_PROCEEDING, 0);
        else if (stage == TC_STAGE_CONNECTED) tapi_call_state(c, LINECALLSTATE_CONNECTED, v >= 0x00010004u ? LINECONNECTEDMODE_ACTIVE : 0);
    }
    LeaveCriticalSection(&tapi_lock);
}
static void io_sleep(void *ctx, uint32_t ms) { (void)ctx; Sleep(ms); }
static struct tc_io make_io(struct tapi_device *d)
{
    struct tc_io io = {d, io_write, io_read_line, io_cancelled, io_dtr, io_log, io_progress, io_sleep};
    return io;
}
static DWORD disconnect_mode(int e)
{
    switch (e) {
    case TC_CALL_BUSY: return LINEDISCONNECTMODE_BUSY;
    case TC_CALL_NOANSWER: case TC_CALL_TIMEOUT: return LINEDISCONNECTMODE_NOANSWER;
    case TC_CALL_NODIALTONE: return LINEDISCONNECTMODE_NODIALTONE;
    case TC_CALL_NOCARRIER: return LINEDISCONNECTMODE_NOANSWER;
    case TC_CALL_BADADDRESS: return LINEDISCONNECTMODE_BADADDRESS;
    case TC_CALL_IO: return LINEDISCONNECTMODE_OUTOFORDER;
    default: return LINEDISCONNECTMODE_UNAVAIL;
    }
}
/* Completion of a dial/answer attempt, under the lock. */
static void finish(struct tapi_device *d, struct tapi_call *c, int e, const struct tc_connect *conn, int voice, int partial)
{
    if (!c || !c->used) return;
    if (!e) {
        if (partial) { d->state = DEV_OFFHOOK; return; }
        c->connect = *conn; c->rate = conn->dce;
        d->state = voice ? DEV_VOICE : DEV_DATA;
        if (c->rate && !c->deallocated) tapi_post(c->line->app, c->handle, LINE_CALLINFO, c->line->instance, LINECALLINFOSTATE_RATE, 0, 0);
        return;
    }
    if (c->drop_requested || e == TC_CALL_CANCELLED) return;   /* the queued drop finishes the call */
    d->state = e == TC_CALL_IO ? DEV_OFFHOOK : DEV_IDLE;
    tapi_call_state(c, LINECALLSTATE_DISCONNECTED, disconnect_mode(e));
}
/* The user's calling-card numbers, and whether this call dials one. */
static void load_secrets(struct tapi_device *d, const char *dialable)
{
    d->secret_count = 0; d->withhold = 0;
    struct tc_settings *s = tapi_alloc(sizeof(*s));
    if (!s) return;
    char digits[TC_ADDRESS];
    if (tc_dial_digits(dialable, digits, sizeof(digits))) digits[0] = 0;
    if (!tapi_settings_load(s)) for (unsigned i = 0; i < s->cards && d->secret_count < TC_CARDS; i++) {
        const char *number = s->card[i].number;
        if (tc_len(number) < 4) continue;
        tc_copy(d->secrets[d->secret_count++], sizeof(d->secrets[0]), number);
        unsigned n = tc_len(number);
        for (const char *p = digits; *p && !d->withhold; p++) {
            unsigned k = 0; while (k < n && p[k] == number[k]) k++;
            d->withhold = k == n;
        }
    }
    tapi_fill_secret(s, sizeof(*s)); tapi_free(s);
}
static void run_call(struct tapi_device *d, unsigned command, struct tapi_call *c, const char *digits)
{
    struct tc_io io = make_io(d);
    const struct tc_modem *m = &d->snap;
    struct tc_connect conn = {0};
    char full[TC_ADDRESS];
    EnterCriticalSection(&tapi_lock);
    int e, voice = c->voice, partial = 0;
    DWORD request = command == CMD_DIAL ? c->dial_request : 0;
    tc_copy(full, sizeof(full), c->dialable);
    LeaveCriticalSection(&tapi_lock);
    if (command == CMD_ANSWER) { d->secret_count = 0; d->withhold = 0; }
    else load_secrets(d, full);
    if (port_open(d)) {
        /* lineMakeCall completes asynchronously: the COM lease refused the port */
        EnterCriticalSection(&tapi_lock);
        if (request) {
            struct tapi_line *l = c->line;
            tapi_reply(l, request, LINEERR_RESOURCEUNAVAIL);
            if (d->active == c) d->active = 0;
            d->state = DEV_IDLE;
            w32_fill(c, 0, sizeof(*c));
        } else finish(d, c, TC_CALL_IO, &conn, voice, 0);
        LeaveCriticalSection(&tapi_lock);
        return;
    }
    if (request) {
        EnterCriticalSection(&tapi_lock);
        if (c->used) tapi_reply(c->line, request, 0);
        LeaveCriticalSection(&tapi_lock);
    }
    {
        if (command != CMD_DIALMORE) open_log(d);
        if (command == CMD_ANSWER) e = tc_modem_answer(m, &io, &conn);
        else if (command == CMD_DIALMORE) {
            char buf[TC_ADDRESS]; tc_copy(buf, sizeof(buf), digits);
            unsigned n = tc_len(buf);
            partial = n && buf[n - 1] == ';';
            if (partial) buf[n - 1] = 0;
            e = tc_modem_dial_digits(m, &io, buf, voice, partial, &conn);
        } else if (!digits[0]) { e = tc_modem_offhook(m, &io); partial = 1; }
        else {
            char buf[TC_ADDRESS]; tc_copy(buf, sizeof(buf), digits);
            unsigned n = tc_len(buf);
            partial = n && buf[n - 1] == ';';
            if (partial) buf[n - 1] = 0;
            if (partial) {
                io_progress(d, TC_STAGE_INIT);
                e = tc_modem_prepare(m, &io);
                if (!e) { io_progress(d, TC_STAGE_DIALTONE); e = tc_modem_dial_digits(m, &io, buf, voice, 1, &conn); }
            } else e = tc_modem_dial(m, &io, buf, voice, &conn);
        }
    }
    EnterCriticalSection(&tapi_lock);
    finish(d, c, e, &conn, voice, partial);
    LeaveCriticalSection(&tapi_lock);
}
static void free_call(struct tapi_call *c) { w32_fill(c, 0, sizeof(*c)); }
static void run_drop(struct tapi_device *d, struct tapi_call *c)
{
    struct tc_io io = make_io(d);
    int offhook;
    EnterCriticalSection(&tapi_lock);
    offhook = d->state != DEV_IDLE;
    LeaveCriticalSection(&tapi_lock);
    if (offhook && d->port) {
        d->hanging_up = 1;   /* the hang-up is not cancelled by the drop itself */
        tc_modem_hangup(&d->snap, &io);
        d->hanging_up = 0;
    }
    EnterCriticalSection(&tapi_lock);
    d->state = DEV_IDLE;
    d->monitoring = 0;   /* re-arm auto-answer off and monitoring after the call */
    if (c && c->used) {
        DWORD request = c->drop_request;
        struct tapi_line *l = c->line;
        c->drop_request = 0;
        tapi_call_state(c, LINECALLSTATE_IDLE, 0);
        if (request) tapi_reply(l, request, 0);
        if (c->deallocated) free_call(c);
    }
    if (d->active == c) d->active = 0;
    LeaveCriticalSection(&tapi_lock);
}
/* Inbound: a RING offers a call to the first owner line of the device. */
static void ring(struct tapi_device *d)
{
    unsigned index = (unsigned)(d - tapi_devices);
    DWORD now = GetTickCount();
    if (d->active && d->active->inbound && d->active->state == LINECALLSTATE_OFFERING) d->rings++;
    else if (!d->active) {
        struct tapi_line *owner = 0;
        for (unsigned i = 0; i < TAPI_LINES && !owner; i++) {
            struct tapi_line *l = &tapi_lines[i];
            if (l->used && l->device == index && (l->privileges & LINECALLPRIVILEGE_OWNER) && (l->media_modes & LINEMEDIAMODE_DATAMODEM)) owner = l;
        }
        struct tapi_call *c = 0;
        for (unsigned i = 0; owner && i < TAPI_CALLS && !c; i++) if (!tapi_calls[i].used) c = &tapi_calls[i];
        if (!c) return;
        w32_fill(c, 0, sizeof(*c));
        c->used = 1; c->handle = tapi_new_handle(TAPI_HANDLE_CALL);
        c->line = owner; c->inbound = 1; c->origin = LINECALLORIGIN_INBOUND; c->reason = LINECALLREASON_DIRECT;
        c->privilege = LINECALLPRIVILEGE_OWNER; c->media_mode = LINEMEDIAMODE_DATAMODEM; c->bearer_mode = LINEBEARERMODE_VOICE;
        d->active = c; d->rings = 1;
        if (owner->version >= 0x00020000u) tapi_post(owner->app, owner->handle, LINE_APPNEWCALL, owner->instance, 0, c->handle, LINECALLPRIVILEGE_OWNER);
        c->state = LINECALLSTATE_OFFERING; GetLocalTime(&c->entered);
        tapi_post(owner->app, c->handle, LINE_CALLSTATE, owner->instance, LINECALLSTATE_OFFERING, 0, LINECALLPRIVILEGE_OWNER);
    } else return;
    d->last_ring = now;
    for (unsigned i = 0; i < TAPI_LINES; i++) {
        struct tapi_line *l = &tapi_lines[i];
        if (l->used && l->device == index && (l->line_states & LINEDEVSTATE_RINGING))
            tapi_post_line(l, LINE_LINEDEVSTATE, LINEDEVSTATE_RINGING, 0, d->rings);
    }
}
static DWORD W32API worker(void *arg)
{
    struct tapi_device *d = arg;
    struct tc_io io = make_io(d);
    int carrier_seen = 0, monitor_failures = 0;
    for (;;) {
        EnterCriticalSection(&tapi_lock);
        if (d->stopping) { LeaveCriticalSection(&tapi_lock); break; }
        unsigned command = d->command; d->command = CMD_NONE;
        struct tapi_call *c = d->active;
        char digits[TC_ADDRESS]; tc_copy(digits, sizeof(digits), d->command_digits);
        int state = d->state, monitor = d->monitors > 0;
        LeaveCriticalSection(&tapi_lock);
        if (command == CMD_DROP) { run_drop(d, c); carrier_seen = 0; continue; }
        if ((command == CMD_DIAL || command == CMD_DIALMORE || command == CMD_ANSWER) && c) {
            carrier_seen = 0;
            if (command != CMD_DIALMORE) snapshot(d);
            run_call(d, command, c, digits);
            continue;
        }
        if (state == DEV_DATA && d->port) {
            DWORD status = 0;
            if (GetCommModemStatus(d->port, &status)) {
                if (status & MS_RLSD_ON) carrier_seen = 1;
                else if (carrier_seen) {
                    EnterCriticalSection(&tapi_lock);
                    if (d->state == DEV_DATA && d->active) { d->state = DEV_IDLE; tapi_call_state(d->active, LINECALLSTATE_DISCONNECTED, LINEDISCONNECTMODE_NORMAL); }
                    LeaveCriticalSection(&tapi_lock);
                    carrier_seen = 0;
                }
            }
            WaitForSingleObject(d->wake, 500);
            continue;
        }
        if (monitor && state == DEV_IDLE) {
            if (!d->monitoring) {
                snapshot(d);
                int e = port_open(d) ? TC_CALL_IO : tc_modem_monitor(&d->snap, &io);
                if (e) { if (++monitor_failures > 3) { port_close(d); WaitForSingleObject(d->wake, 5000); } continue; }
                monitor_failures = 0; d->monitoring = 1;
            }
            char line[96];
            int r = io_read_line(d, line, sizeof(line), 250);
            EnterCriticalSection(&tapi_lock);
            if (r > 0 && tc_classify(&d->snap, line, 0) == TC_MSS_RING) ring(d);
            else if (r < 0) { d->monitoring = 0; }
            if (d->active && d->active->inbound && d->active->state == LINECALLSTATE_OFFERING && GetTickCount() - d->last_ring > 8000)
                tapi_call_state(d->active, LINECALLSTATE_DISCONNECTED, LINEDISCONNECTMODE_NORMAL);   /* the caller gave up */
            LeaveCriticalSection(&tapi_lock);
            if (r < 0) { port_close(d); WaitForSingleObject(d->wake, 1000); }
            continue;
        }
        /* idle: release the COM port to other programs (under the lock, so
         * lineMakeCall never sees a handle being closed) */
        EnterCriticalSection(&tapi_lock);
        int idle = !d->active && d->state == DEV_IDLE && !d->command && !d->monitors && d->port;
        LeaveCriticalSection(&tapi_lock);
        if (idle) { port_close(d); d->monitoring = 0; }
        WaitForSingleObject(d->wake, 0xffffffffu);
    }
    if (d->port && d->state != DEV_IDLE) { d->hanging_up = 1; tc_modem_hangup(&d->snap, &io); d->hanging_up = 0; }
    port_close(d);
    /* tapi_device_stop gave up waiting: release the device here */
    EnterCriticalSection(&tapi_lock);
    d->exited = 1;
    HANDLE self = 0;
    if (d->abandoned) {
        self = d->worker;
        if (d->wake) CloseHandle(d->wake);
        d->worker = 0; d->wake = 0; d->stopping = 0; d->abandoned = 0; d->exited = 0;
        d->monitoring = 0; d->state = DEV_IDLE; d->active = 0;
    }
    LeaveCriticalSection(&tapi_lock);
    if (self) CloseHandle(self);
    return 0;
}
LONG tapi_device_start(struct tapi_device *d)
{
    /* caller holds the lock */
    if (d->worker) return d->stopping ? (LONG)LINEERR_RESOURCEUNAVAIL : 0;   /* still shutting down */
    d->wake = CreateEventA(0, 0, 0, 0);
    if (!d->wake) return LINEERR_NOMEM;
    d->stopping = 0; d->exited = 0; d->abandoned = 0;
    d->worker = CreateThread(0, 0, worker, d, 0, 0);
    if (!d->worker) { CloseHandle(d->wake); d->wake = 0; return LINEERR_NOMEM; }
    return 0;
}
void tapi_device_wake(struct tapi_device *d) { if (d->wake) SetEvent(d->wake); }
DWORD tapi_stop_timeout = 15000;
void tapi_device_stop(struct tapi_device *d)
{
    /* caller does not hold the lock */
    EnterCriticalSection(&tapi_lock);
    HANDLE w = d->worker, wake = d->wake;
    d->stopping = 1;
    if (wake) SetEvent(wake);
    LeaveCriticalSection(&tapi_lock);
    if (!w || d->abandoned) return;
    DWORD r = WaitForSingleObject(w, tapi_stop_timeout);
    EnterCriticalSection(&tapi_lock);
    if (r != 0 && !d->exited) {
        /* a modem conversation outlived the timeout: the device stays
         * stopping (no second worker) and the worker releases it */
        d->abandoned = 1;
        LeaveCriticalSection(&tapi_lock);
        return;
    }
    if (d->wake) CloseHandle(d->wake);
    d->worker = 0; d->wake = 0; d->stopping = 0; d->exited = 0; d->monitoring = 0; d->state = DEV_IDLE; d->active = 0;
    LeaveCriticalSection(&tapi_lock);
    CloseHandle(w);
}
void tapi_device_monitor(struct tapi_device *d, int on)
{
    if (on) d->monitors++;
    else if (d->monitors) d->monitors--;
    if (!d->monitors) d->monitoring = 0;
    tapi_device_wake(d);
}

/* Detection and Diagnostics > More Info: talk to whatever answers on PORT. */
int tapi_port_identify(const char *port, char *out, unsigned cap)
{
    struct tapi_device *d = tapi_alloc(sizeof(*d));
    if (!d) return TC_CALL_IO;
    w32_fill(d, 0, sizeof(*d));
    tc_copy(d->snap.port, sizeof(d->snap.port), port);
    d->snap.baud = 9600; d->snap.data_bits = 8;
    tc_copy(d->snap.name, sizeof(d->snap.name), port);
    int e = TC_CALL_IO;
    if (!port_open(d)) {
        struct tc_io io = make_io(d);
        io.log = 0; io.progress = 0;
        EscapeCommFunction(d->port, SETDTR);
        e = tc_modem_identify(&io, out, cap);
        port_close(d);
    }
    tapi_free(d);
    return e;
}
