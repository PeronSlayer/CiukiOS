/* SPDX-License-Identifier: LGPL-2.1-or-later
 * fx-bc-net7 (AX-8): TAPI line calls of the Serial Terminal (serial_tapi.h). */
#include "serial.h"
#include "serial_tapi.h"
#include <errno.h>
#include <string.h>
#include <time.h>

int serial_tapi_initialize(struct serial_tapi *s, const struct tc_registry *registry)
{
    memset(s, 0, sizeof(*s));
    s->registry = *registry;
    int n = tc_modem_list(&s->registry, s->modem, TC_MODEMS);
    if (n < 0) return -EIO;
    unsigned kept = 0;
    for (int i = 0; i < n; i++) if (tc_modem_valid(&s->modem[i])) { if (kept != (unsigned)i) s->modem[kept] = s->modem[i]; kept++; }
    s->count = kept;
    return kept ? 0 : -ENODEV;
}
const char *serial_tapi_device_name(const struct serial_tapi *s, unsigned device)
{ return device < s->count ? s->modem[device].name : NULL; }
int serial_tapi_open(struct serial_tapi *s, unsigned device)
{
    if (device >= s->count) return -ENODEV;
    if (s->running) return -EBUSY;
    s->device = device; s->opened = 1;
    return 0;
}
int serial_tapi_translate(struct serial_tapi *s, const char *address, char *dialable, unsigned dialable_cap,
                          char *displayable, unsigned displayable_cap)
{
    static struct tc_settings settings;            /* about 13 KiB: outside the 4 KiB frame */
    static struct tc_translation translation;
    static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
    pthread_mutex_lock(&lock);
    /* Dialing Properties of the user; a user without locations gets the
     * machine default or the regional one (TAPI seeds it the same way). */
    if (tc_load(&s->registry, &settings, 39)) tc_defaults(&settings, 39);
    int e = tc_translate(&settings, address, 0, 0, &translation);
    if (!e && (strlen(translation.dialable) >= dialable_cap || strlen(translation.displayable) >= displayable_cap)) e = TC_ERANGE;
    if (!e) { strcpy(dialable, translation.dialable); strcpy(displayable, translation.displayable); }
    pthread_mutex_unlock(&lock);
    return e ? -EINVAL : 0;
}

/* ---- tc_io over the terminal's port ---- */
static uint64_t now_ms(void)
{ struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint64_t)t.tv_sec * 1000u + (uint64_t)t.tv_nsec / 1000000u; }
static void pause_ms(uint32_t ms)
{ struct timespec p = {.tv_sec = ms / 1000u, .tv_nsec = (long)(ms % 1000u) * 1000000L}; nanosleep(&p, NULL); }
static int io_cancelled(void *ctx) { return atomic_load(&((struct serial_tapi *)ctx)->cancel); }
static int io_write(void *ctx, const char *bytes, unsigned length)
{
    struct serial_tapi *s = ctx; struct serial_term *t = s->term;
    uint64_t deadline = now_ms() + 2000u;
    for (unsigned at = 0; at < length;) {
        int n = t->ops.write(t->ops.ctx, (const uint8_t *)bytes + at, length - at);
        if (n < 0) return n;
        if (!n) { if (now_ms() >= deadline || io_cancelled(s)) return -EIO; pause_ms(5); continue; }
        at += (unsigned)n; t->transmitted += (uint64_t)n;
    }
    return (int)length;
}
static int io_read_line(void *ctx, char *out, unsigned cap, uint32_t timeout_ms)
{
    struct serial_tapi *s = ctx; struct serial_term *t = s->term;
    uint64_t deadline = now_ms() + timeout_ms;
    for (;;) {
        for (unsigned i = 0; i < s->line_used; i++) if (s->line[i] == '\r' || s->line[i] == '\n') {
            unsigned n = i < cap - 1 ? i : cap - 1;
            memcpy(out, s->line, n); out[n] = 0;
            memmove(s->line, s->line + i + 1, s->line_used - i - 1); s->line_used -= i + 1;
            if (n) return 1;
            i = (unsigned)-1;                       /* an empty line: look again */
        }
        if (s->line_used == sizeof(s->line)) s->line_used = 0;   /* a runaway line is not a result code */
        uint8_t byte[64];
        int n = t->ops.read(t->ops.ctx, byte, sizeof(byte) < sizeof(s->line) - s->line_used ? sizeof(byte) : sizeof(s->line) - s->line_used);
        if (n < 0) return n;
        if (n) { memcpy(s->line + s->line_used, byte, (size_t)n); s->line_used += (unsigned)n; t->received += (uint64_t)n; continue; }
        if (now_ms() >= deadline || io_cancelled(s)) return 0;
        pause_ms(5);
    }
}
static int io_dtr(void *ctx, int on)
{
    struct serial_term *t = ((struct serial_tapi *)ctx)->term;
    unsigned outputs = on ? t->outputs | SERIAL_DTR : t->outputs & ~(unsigned)SERIAL_DTR;
    return t->ops.modem ? t->ops.modem(t->ops.ctx, outputs) : -ENOSYS;
}
static void io_progress(void *ctx, unsigned stage) { atomic_store(&((struct serial_tapi *)ctx)->stage, (int)stage); }
static void io_sleep(void *ctx, uint32_t ms) { (void)ctx; pause_ms(ms); }

static int port_number(const char *port)
{
    if ((port[0] | 32) != 'c' || (port[1] | 32) != 'o' || (port[2] | 32) != 'm' || port[3] < '1' || port[3] > '8' || port[4]) return 0;
    return port[3] - '0';
}
/* The modem's DCB line settings (Unimodem DCB value). */
static struct serial_line modem_line(const struct tc_modem *m)
{
    struct serial_line line = {serial_baud_valid(m->baud) ? m->baud : 57600, m->data_bits >= 5 && m->data_bits <= 8 ? m->data_bits : 8,
                               m->parity <= 4 ? m->parity : 0, m->stop_bits == 2 ? 2 : 1};
    return line;
}
static void *worker(void *arg)
{
    struct serial_tapi *s = arg; struct serial_term *t = s->term;
    const struct tc_modem *m = &s->modem[s->device];
    struct tc_io io = {s, io_write, io_read_line, io_cancelled, io_dtr, NULL, io_progress, io_sleep};
    int e = TC_CALL_OK;
    struct serial_line line = modem_line(m);
    t->outputs = SERIAL_DTR | SERIAL_RTS | ((m->options & TC_MDM_FLOWCONTROL_HARD) ? SERIAL_RTS_CTS : 0);
    if (t->ops.open(t->ops.ctx, t->port) || t->ops.configure(t->ops.ctx, &line) ||
        (t->ops.modem && t->ops.modem(t->ops.ctx, t->outputs))) {
        e = TC_CALL_IO;
        t->ops.close(t->ops.ctx);
    } else {
        t->line = line;
        if (!s->answering) e = tc_modem_dial(m, &io, s->dialable, 0, &s->connect);
        else if (!(e = tc_modem_monitor(m, &io))) {
            /* LINECALLSTATE_OFFERING: the modem reports RING; then lineAnswer. */
            char text[96]; uint64_t limit = s->answer_wait_ms ? now_ms() + s->answer_wait_ms : 0;
            for (e = TC_CALL_CANCELLED; !io_cancelled(s) && (!limit || now_ms() < limit);) {
                int r = io_read_line(s, text, sizeof(text), 250);
                if (r < 0) { e = TC_CALL_IO; break; }
                if (r && tc_classify(m, text, NULL) == TC_MSS_RING) {
                    atomic_store(&s->stage, TC_STAGE_PROCEEDING);
                    e = tc_modem_answer(m, &io, &s->connect);
                    break;
                }
            }
            if (e == TC_CALL_CANCELLED && !io_cancelled(s)) e = TC_CALL_NOANSWER;
        }
        if (e) {
            /* The modem returns to command state; DTR low leaves it on hook (&D2). */
            if (t->ops.modem) t->ops.modem(t->ops.ctx, t->outputs & ~(unsigned)SERIAL_DTR);
            t->ops.close(t->ops.ctx);
        }
    }
    atomic_store(&s->result, e);
    atomic_store(&s->done, 1);
    return NULL;
}
static int start(struct serial_tapi *s, struct serial_term *t, int answering)
{
    if (!s->opened || s->device >= s->count) return -ENODEV;
    if (s->running) return -EBUSY;
    int port = port_number(s->modem[s->device].port);
    if (!port) return -ENODEV;
    s->term = t; s->answering = answering; s->line_used = 0;
    memset(&s->connect, 0, sizeof(s->connect));
    atomic_store(&s->cancel, 0); atomic_store(&s->stage, 0); atomic_store(&s->done, 0); atomic_store(&s->result, 0);
    t->port = (unsigned)port;
    if (pthread_create(&s->thread, NULL, worker, s)) return -EAGAIN;
    s->running = 1;
    return 0;
}
int serial_tapi_make_call(struct serial_tapi *s, struct serial_term *t, const char *address)
{
    if (!s->opened) return -ENODEV;
    if (s->running) return -EBUSY;
    int e = serial_tapi_translate(s, address, s->dialable, sizeof(s->dialable), s->displayable, sizeof(s->displayable));
    char digits[TC_ADDRESS];
    if (e || tc_dial_digits(s->dialable, digits, sizeof(digits)) || !digits[0]) return -EINVAL;
    return start(s, t, 0);
}
int serial_tapi_answer(struct serial_tapi *s, struct serial_term *t)
{ s->dialable[0] = s->displayable[0] = 0; return start(s, t, 1); }
int serial_tapi_finished(struct serial_tapi *s, int *result)
{
    if (!s->running || !atomic_load(&s->done)) return 0;
    pthread_join(s->thread, NULL); s->running = 0;
    if (result) *result = atomic_load(&s->result);
    return 1;
}
void serial_tapi_drop(struct serial_tapi *s)
{
    if (!s->running) return;
    atomic_store(&s->cancel, 1);
    pthread_join(s->thread, NULL); s->running = 0;
    /* Connected just before the drop: the port is still open and off hook. */
    struct serial_term *t = s->term;
    if (atomic_load(&s->result) == TC_CALL_OK) {
        if (t->ops.modem) t->ops.modem(t->ops.ctx, t->outputs & ~(unsigned)SERIAL_DTR);
        t->ops.close(t->ops.ctx);
    }
}
unsigned serial_tapi_stage(const struct serial_tapi *s) { return (unsigned)atomic_load(&((struct serial_tapi *)s)->stage); }
