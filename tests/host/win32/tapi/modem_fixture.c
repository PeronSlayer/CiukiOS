#define _POSIX_C_SOURCE 200809L
/* Simulated V.250 modem (command/online states, E/V/Q, D with ';', A, H,
 * I, S registers, +++ escape, &D2 DTR hang-up, RING). ITU-T V.250 sections
 * 5 and 6. SPDX-License-Identifier: LGPL-2.1-or-later */
#include "modem_fixture.h"
#include <ctype.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <errno.h>
#include <stdio.h>
struct fake_modem {
    pthread_mutex_t lock; pthread_cond_t ready;
    char out[65536]; size_t head, tail;
    char line[256]; size_t length;
    char transcript[16384]; size_t used;
    char dialed[128]; char connect[64]; char reject[32];
    int echo, verbose, quiet, online, offhook, outcome, plus, dtr, mute; unsigned drops;
};
struct fake_modem *fm_new(void)
{
    struct fake_modem *m = calloc(1, sizeof(*m));
    pthread_mutex_init(&m->lock, 0); pthread_cond_init(&m->ready, 0);
    m->echo = 1; m->verbose = 1; m->dtr = 1; m->outcome = FM_OUTCOME_CONNECT;
    strcpy(m->connect, "CONNECT 28800/ARQ/V34/LAPM/V42BIS");
    return m;
}
void fm_free(struct fake_modem *m) { if (!m) return; pthread_mutex_destroy(&m->lock); pthread_cond_destroy(&m->ready); free(m); }
void fm_outcome(struct fake_modem *m, int outcome, const char *text)
{ pthread_mutex_lock(&m->lock); m->outcome = outcome; if (text) snprintf(m->connect, sizeof(m->connect), "%s", text); pthread_mutex_unlock(&m->lock); }
void fm_numeric(struct fake_modem *m, int numeric) { pthread_mutex_lock(&m->lock); m->verbose = !numeric; pthread_mutex_unlock(&m->lock); }
void fm_reject(struct fake_modem *m, const char *p) { pthread_mutex_lock(&m->lock); snprintf(m->reject, sizeof(m->reject), "%s", p ? p : ""); pthread_mutex_unlock(&m->lock); }
void fm_mute(struct fake_modem *m, int mute) { pthread_mutex_lock(&m->lock); m->mute = mute; pthread_mutex_unlock(&m->lock); }
static void emit(struct fake_modem *m, const char *s, size_t n)
{
    if (m->mute) return;
    for (size_t i = 0; i < n && m->tail - m->head < sizeof(m->out); i++) m->out[m->tail++ % sizeof(m->out)] = s[i];
    pthread_cond_broadcast(&m->ready);
}
static void result(struct fake_modem *m, int code, const char *text)
{
    if (m->quiet) return;
    char buf[96];
    int n = m->verbose ? snprintf(buf, sizeof(buf), "\r\n%s\r\n", text) : snprintf(buf, sizeof(buf), "%d\r", code);
    emit(m, buf, (size_t)n);
}
static void log_command(struct fake_modem *m, const char *s)
{
    size_t n = strlen(s);
    if (m->used + n + 2 < sizeof(m->transcript)) { memcpy(m->transcript + m->used, s, n); m->used += n; m->transcript[m->used++] = '\n'; m->transcript[m->used] = 0; }
}
static void command(struct fake_modem *m, const char *raw)
{
    char c[256]; size_t n = 0;
    for (const char *p = raw; *p && n + 1 < sizeof(c); p++) if (*p != ' ') c[n++] = *p;
    c[n] = 0;
    if (strncasecmp(c, "AT", 2)) return;
    log_command(m, raw);
    const char *p = c + 2;
    if (m->reject[0] && !strncasecmp(p, m->reject, strlen(m->reject))) { result(m, 4, "ERROR"); return; }
    while (*p) {
        char k = (char)toupper((unsigned char)*p++);
        if (k == 'D') {
            snprintf(m->dialed, sizeof(m->dialed), "%s", p);
            size_t l = strlen(m->dialed);
            m->offhook = 1;
            if (l && m->dialed[l - 1] == ';') { result(m, 0, "OK"); return; }
            switch (m->outcome) {
            case FM_OUTCOME_CONNECT: m->online = 1; result(m, 1, m->connect); break;
            case FM_OUTCOME_BUSY: m->offhook = 0; result(m, 7, "BUSY"); break;
            case FM_OUTCOME_NOANSWER: m->offhook = 0; result(m, 8, "NO ANSWER"); break;
            case FM_OUTCOME_NODIALTONE: m->offhook = 0; result(m, 6, "NO DIALTONE"); break;
            case FM_OUTCOME_NOCARRIER: m->offhook = 0; result(m, 3, "NO CARRIER"); break;
            default: break;   /* silent */
            }
            return;
        }
        if (k == 'A') { m->offhook = 1; m->online = 1; result(m, 1, m->connect); return; }
        if (k == 'H') { m->online = 0; m->offhook = 0; while (isdigit((unsigned char)*p)) p++; continue; }
        if (k == 'Z') { m->echo = 1; m->verbose = 1; m->quiet = 0; while (isdigit((unsigned char)*p)) p++; continue; }
        if (k == 'E') { m->echo = *p == '1'; if (isdigit((unsigned char)*p)) p++; continue; }
        if (k == 'V') { m->verbose = *p == '1'; if (isdigit((unsigned char)*p)) p++; continue; }
        if (k == 'Q') { m->quiet = *p == '1'; if (isdigit((unsigned char)*p)) p++; continue; }
        if (k == 'I') {
            int i = isdigit((unsigned char)*p) ? *p++ - '0' : 0;
            const char *t = i == 0 ? "56000" : i == 3 ? "CiukiOS Test Modem V.90" : i == 4 ? "Hayes compatible" : "OK";
            if (strcmp(t, "OK")) { char b[96]; int l = snprintf(b, sizeof(b), "\r\n%s\r\n", t); emit(m, b, (size_t)l); }
            continue;
        }
        if (k == '&') {
            char x = (char)toupper((unsigned char)*p); if (*p) p++;
            if (x == 'F') { m->echo = 1; m->verbose = 1; m->quiet = 0; }
            while (isdigit((unsigned char)*p)) p++;
            continue;
        }
        if (k == '\\' || k == '%') { if (*p) p++; while (isdigit((unsigned char)*p)) p++; continue; }
        if (k == 'S') { while (isdigit((unsigned char)*p)) p++; if (*p == '=') { p++; while (isdigit((unsigned char)*p)) p++; } else if (*p == '?') { p++; emit(m, "\r\n000\r\n", 7); } continue; }
        while (isdigit((unsigned char)*p)) p++;   /* B L M N W X and the rest */
    }
    result(m, 0, "OK");
}
void fm_write(struct fake_modem *m, const void *data, size_t n)
{
    pthread_mutex_lock(&m->lock);
    const char *s = data;
    for (size_t i = 0; i < n; i++) {
        char ch = s[i];
        if (m->online) {
            m->plus = ch == '+' ? m->plus + 1 : 0;
            if (m->plus == 3) { m->online = 0; m->plus = 0; result(m, 0, "OK"); }
            continue;
        }
        if (m->offhook && m->outcome == FM_OUTCOME_SILENT && ch == '\r' && !m->length) {
            /* a character aborts a dial attempt in progress */
            m->offhook = 0; result(m, 3, "NO CARRIER"); continue;
        }
        if (m->echo) emit(m, &ch, 1);
        if (ch == '\r') { m->line[m->length] = 0; command(m, m->line); m->length = 0; continue; }
        if (ch == '\n') continue;
        if (m->length + 1 < sizeof(m->line)) m->line[m->length++] = ch;
    }
    pthread_mutex_unlock(&m->lock);
}
size_t fm_read(struct fake_modem *m, void *buffer, size_t cap, unsigned timeout_ms)
{
    pthread_mutex_lock(&m->lock);
    struct timespec until; clock_gettime(CLOCK_REALTIME, &until);
    until.tv_sec += timeout_ms / 1000; until.tv_nsec += (long)(timeout_ms % 1000) * 1000000L;
    if (until.tv_nsec >= 1000000000L) { until.tv_sec++; until.tv_nsec -= 1000000000L; }
    while (m->head == m->tail && timeout_ms) if (pthread_cond_timedwait(&m->ready, &m->lock, &until) == ETIMEDOUT) break;
    size_t n = 0;
    char *b = buffer;
    while (n < cap && m->head < m->tail) b[n++] = m->out[m->head++ % sizeof(m->out)];
    pthread_mutex_unlock(&m->lock);
    return n;
}
void fm_dtr(struct fake_modem *m, int on)
{
    pthread_mutex_lock(&m->lock);
    if (!on && m->dtr) {
        m->drops++;
        if (m->online || m->offhook) { int was = m->online; m->online = 0; m->offhook = 0; if (was) result(m, 3, "NO CARRIER"); }
    }
    m->dtr = on;
    pthread_mutex_unlock(&m->lock);
}
void fm_ring(struct fake_modem *m) { pthread_mutex_lock(&m->lock); result(m, 2, "RING"); pthread_mutex_unlock(&m->lock); }
void fm_remote_hangup(struct fake_modem *m)
{ pthread_mutex_lock(&m->lock); if (m->online) { m->online = 0; m->offhook = 0; result(m, 3, "NO CARRIER"); } pthread_mutex_unlock(&m->lock); }
int fm_online(struct fake_modem *m) { pthread_mutex_lock(&m->lock); int v = m->online; pthread_mutex_unlock(&m->lock); return v; }
int fm_offhook(struct fake_modem *m) { pthread_mutex_lock(&m->lock); int v = m->offhook; pthread_mutex_unlock(&m->lock); return v; }
unsigned fm_commands(struct fake_modem *m, char *out, size_t cap)
{ pthread_mutex_lock(&m->lock); snprintf(out, cap, "%s", m->transcript); pthread_mutex_unlock(&m->lock); return (unsigned)strlen(out); }
int fm_saw(struct fake_modem *m, const char *c)
{
    pthread_mutex_lock(&m->lock);
    int found = 0; size_t n = strlen(c);
    for (const char *p = m->transcript; *p; ) {
        const char *e = strchr(p, '\n'); size_t l = e ? (size_t)(e - p) : strlen(p);
        if (l == n && !strncasecmp(p, c, n)) { found = 1; break; }
        p += l + (e ? 1 : 0);
    }
    pthread_mutex_unlock(&m->lock);
    return found;
}
const char *fm_last_dial(struct fake_modem *m) { return m->dialed; }
unsigned fm_dtr_drops(struct fake_modem *m) { return m->drops; }
