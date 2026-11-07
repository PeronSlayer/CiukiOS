/* Telephony core: the Unimodem AT conversation over a byte stream.
 *
 * Commands come from the modem's class key (INF Init/Settings/Hangup/Answer/
 * Monitor), as the Windows 98 universal modem driver builds them: the init
 * strings, one settings command composed of the Settings fragments for the
 * user's connection preferences (blind dial, speaker, flow control, error
 * control, compression, modulation, S7 call-setup timer), the "Extra
 * settings" (UserInit), then Prefix+DialPrefix+number+DialSuffix. Long
 * numbers are dialed in parts ending with ";" (V.250 6.3.1: ";" returns to
 * command state after dialing); a voice call ends with ";" so the modem goes
 * back to command state and the user talks on the handset.
 * Result codes: ITU-T V.250 6.2.6 and the Unimodem Responses MSS states.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "core.h"

#define LINE_MAX 96
static int expand(const char *in, uint32_t number, char *out, unsigned cap)
{
    unsigned n = 0;
    for (const char *p = in; *p; ) {
        const char *x = 0; char num[12];
        if (tc_starts_nocase(p, "<cr>")) { x = "\r"; p += 4; }
        else if (tc_starts_nocase(p, "<lf>")) { x = "\n"; p += 4; }
        else if (tc_starts_nocase(p, "<#>")) { tc_utoa(num, sizeof(num), number); x = num; p += 3; }
        else if (tc_starts_nocase(p, "<h") && p[2] && p[3] && p[4] == '>') {
            unsigned v = 0;
            for (unsigned k = 2; k < 4; k++) { char c = p[k]; v = v * 16 + (unsigned)(c <= '9' ? c - '0' : (c | 32) - 'a' + 10); }
            num[0] = (char)v; num[1] = 0; x = num; p += 5;
        } else { if (n + 1 >= cap) return TC_ERANGE; out[n++] = *p++; continue; }
        for (; *x; x++) { if (n + 1 >= cap) return TC_ERANGE; out[n++] = *x; }
    }
    out[n] = 0;
    return (int)n;
}
int tc_build_init(const struct tc_modem *m, unsigned index, char *out, unsigned cap)
{
    if (index >= m->inits) return TC_ENOENT;
    return expand(m->init[index], 0, out, cap);
}
static const char *setting(const struct tc_modem *m, unsigned i) { return m->settings[i]; }
/* Fragments of the settings command; packed so that each command keeps the
 * 40-character limit of Hayes command buffers. */
static unsigned fragments(const struct tc_modem *m, const char *out[12], uint32_t values[12])
{
    unsigned n = 0;
#define ADD(s, v) do { const char *f_ = (s); if (f_ && f_[0]) { values[n] = (v); out[n++] = f_; } } while (0)
    ADD(setting(m, (m->options & TC_MDM_BLIND_DIAL) ? TC_SET_BLIND_ON : TC_SET_BLIND_OFF), 0);
    ADD(setting(m, TC_SET_VOL_LOW + (m->volume > 2 ? 2 : m->volume)), 0);
    ADD(setting(m, TC_SET_MODE_OFF + (m->speaker_mode > 3 ? 3 : m->speaker_mode)), 0);
    ADD(setting(m, (m->options & TC_MDM_FLOWCONTROL_HARD) ? TC_SET_FLOW_HARD : (m->options & TC_MDM_FLOWCONTROL_SOFT) ? TC_SET_FLOW_SOFT : TC_SET_FLOW_OFF), 0);
    if (setting(m, TC_SET_EC_ON)[0] || setting(m, TC_SET_EC_OFF)[0])
        ADD(setting(m, !(m->options & TC_MDM_ERROR_CONTROL) ? TC_SET_EC_OFF : (m->options & TC_MDM_FORCED_EC) ? TC_SET_EC_FORCED : TC_SET_EC_ON), 0);
    if (setting(m, TC_SET_COMP_ON)[0] || setting(m, TC_SET_COMP_OFF)[0])
        ADD(setting(m, (m->options & TC_MDM_COMPRESSION) ? TC_SET_COMP_ON : TC_SET_COMP_OFF), 0);
    if (setting(m, TC_SET_CELL_ON)[0] || setting(m, TC_SET_CELL_OFF)[0])
        ADD(setting(m, (m->options & TC_MDM_CELLULAR) ? TC_SET_CELL_ON : TC_SET_CELL_OFF), 0);
    if (setting(m, TC_SET_MOD_CCITT)[0] && setting(m, TC_SET_MOD_BELL)[0])
        ADD(setting(m, (m->options & TC_MDM_CCITT_OVERRIDE) ? TC_SET_MOD_CCITT : TC_SET_MOD_BELL), 0);
    if (m->call_setup_fail) ADD(setting(m, TC_SET_CALL_SETUP), m->call_setup_fail > 255 ? 255 : m->call_setup_fail);
    /* Hayes S30 counts tens of seconds; Unimodem stores seconds. */
    if (m->inactivity) ADD(setting(m, TC_SET_INACTIVITY), (m->inactivity + 9) / 10 > 255 ? 255 : (m->inactivity + 9) / 10);
#undef ADD
    return n;
}
/* Settings command PART (0..). Returns length, 0 after the last part. */
static int settings_part(const struct tc_modem *m, unsigned part, char *out, unsigned cap)
{
    const char *f[12]; uint32_t v[12]; unsigned count = fragments(m, f, v), at = 0;
    char prefix[16], terminator[8], piece[TC_SHORT * 2];
    if (expand(setting(m, TC_SET_PREFIX), 0, prefix, sizeof(prefix)) < 0 ||
        expand(setting(m, TC_SET_TERMINATOR), 0, terminator, sizeof(terminator)) < 0) return TC_ERANGE;
    for (unsigned p = 0; at < count; p++) {
        unsigned n = 0; out[0] = 0;
        tc_copy(out, cap, prefix); n = tc_len(out);
        unsigned used = 0;
        while (at < count) {
            int k = expand(f[at], v[at], piece, sizeof(piece));
            if (k < 0) return k;
            if (used && n + (unsigned)k > 40) break;
            tc_append(out, cap, piece); n += (unsigned)k; at++; used++;
        }
        tc_append(out, cap, terminator);
        if (tc_len(out) + 1 >= cap) return TC_ERANGE;
        if (p == part) return (int)tc_len(out);
    }
    return 0;
}
int tc_build_settings(const struct tc_modem *m, char *out, unsigned cap) { return settings_part(m, 0, out, cap); }
int tc_build_dial(const struct tc_modem *m, const char *digits, int voice, unsigned part, char *out, unsigned cap)
{
    char prefix[16], dial[16], suffix[16], terminator[8];
    if (expand(setting(m, TC_SET_PREFIX), 0, prefix, sizeof(prefix)) < 0 || expand(setting(m, TC_SET_DIAL_PREFIX), 0, dial, sizeof(dial)) < 0 ||
        expand(setting(m, TC_SET_DIAL_SUFFIX), 0, suffix, sizeof(suffix)) < 0 || expand(setting(m, TC_SET_TERMINATOR), 0, terminator, sizeof(terminator)) < 0)
        return TC_ERANGE;
    unsigned length = tc_len(digits), start = part * TC_DIAL_PART;
    if (!length || start >= length) return TC_ENOENT;
    unsigned end = start + TC_DIAL_PART < length ? start + TC_DIAL_PART : length;
    tc_copy(out, cap, prefix); tc_append(out, cap, dial);
    unsigned n = tc_len(out);
    for (unsigned i = start; i < end; i++) { if (n + 1 >= cap) return TC_ERANGE; out[n++] = digits[i]; out[n] = 0; }
    int more = end < length;
    tc_append(out, cap, more || voice ? ";" : suffix);
    tc_append(out, cap, terminator);
    if (tc_len(out) + 1 >= cap) return TC_ERANGE;
    return more ? 1 : 0;
}
static void trim(const char *in, char *out, unsigned cap)
{
    unsigned n = 0;
    for (const char *p = in; *p; ) {
        if (tc_starts_nocase(p, "<cr>") || tc_starts_nocase(p, "<lf>")) { p += 4; continue; }
        if (*p == '\r' || *p == '\n') { p++; continue; }
        if (n + 1 < cap) out[n++] = *p;
        p++;
    }
    while (n && out[n - 1] == ' ') n--;
    unsigned s = 0; while (s < n && out[s] == ' ') s++;
    tc_move(out, out + s, n - s); out[n - s] = 0;
}
static uint32_t rate_after(const char *s)
{
    uint32_t v = 0; unsigned digits = 0;
    while (*s == ' ') s++;
    while (*s >= '0' && *s <= '9' && digits < 9) { v = v * 10 + (uint32_t)(*s++ - '0'); digits++; }
    return v;
}
static int contains_nocase(const char *s, const char *what)
{ for (; *s; s++) if (tc_starts_nocase(s, what)) return 1; return 0; }
int tc_classify(const struct tc_modem *m, const char *line, struct tc_connect *c)
{
    char t[LINE_MAX], k[64];
    trim(line, t, sizeof(t));
    if (!t[0]) return -1;
    for (unsigned i = 0; m && i < m->responses; i++) {
        trim(m->response[i].text, k, sizeof(k));
        if (!k[0] || !tc_equal_nocase(k, t)) continue;
        const struct tc_response *r = &m->response[i];
        if (r->state == TC_MSS_LOOP) return -1;
        if (r->state == TC_MSS_CONNECT && c) {
            c->dce = r->dce ? r->dce : rate_after(t + (tc_starts_nocase(t, "CONNECT") ? 7 : tc_len(t)));
            c->dte = r->dte; c->options = (r->options & 2 ? TC_MDM_ERROR_CONTROL : 0) | (r->options & 1 ? TC_MDM_COMPRESSION : 0);
            tc_copy(c->text, sizeof(c->text), t);
        }
        return r->state;
    }
    static const struct { const char *text; int state; } words[] = {
        {"OK", TC_MSS_OK}, {"0", TC_MSS_OK}, {"RING", TC_MSS_RING}, {"2", TC_MSS_RING},
        {"NO CARRIER", TC_MSS_NOCARRIER}, {"3", TC_MSS_NOCARRIER}, {"ERROR", TC_MSS_ERROR}, {"4", TC_MSS_ERROR},
        {"NO DIALTONE", TC_MSS_NODIALTONE}, {"NO DIAL TONE", TC_MSS_NODIALTONE}, {"6", TC_MSS_NODIALTONE},
        {"BUSY", TC_MSS_BUSY}, {"7", TC_MSS_BUSY}, {"NO ANSWER", TC_MSS_NOANSWER}, {"8", TC_MSS_NOANSWER},
        {"DELAYED", TC_MSS_ERROR}, {"BLACKLISTED", TC_MSS_ERROR}};
    for (unsigned i = 0; i < sizeof(words) / sizeof(words[0]); i++) if (tc_equal_nocase(t, words[i].text)) return words[i].state;
    if (tc_equal_nocase(t, "1") || tc_equal_nocase(t, "5") || tc_starts_nocase(t, "CONNECT")) {
        if (c) {
            c->dce = tc_equal_nocase(t, "1") ? 300 : tc_equal_nocase(t, "5") ? 1200 : rate_after(t + 7);
            if (!c->dce && tc_starts_nocase(t, "CONNECT")) c->dce = 300;
            c->dte = 0;
            c->options = (contains_nocase(t, "LAPM") || contains_nocase(t, "MNP") || contains_nocase(t, "ARQ") || contains_nocase(t, "REL") ? TC_MDM_ERROR_CONTROL : 0) |
                (contains_nocase(t, "V42BIS") || contains_nocase(t, "V.42BIS") || contains_nocase(t, "MNP5") || contains_nocase(t, "COMP") ? TC_MDM_COMPRESSION : 0);
            tc_copy(c->text, sizeof(c->text), t);
        }
        return TC_MSS_CONNECT;
    }
    return -1;   /* informational: CARRIER, PROTOCOL, COMPRESSION, echo */
}

/* ---- conversation ----------------------------------------------------- */
static int cancelled(const struct tc_io *io) { return io->cancelled && io->cancelled(io->ctx); }
static int send(const struct tc_io *io, const char *s)
{
    if (io->log) io->log(io->ctx, 1, s);
    return io->write(io->ctx, s, tc_len(s)) < 0 ? TC_CALL_IO : 0;
}
static int map_state(int state)
{
    switch (state) {
    case TC_MSS_BUSY: return TC_CALL_BUSY;
    case TC_MSS_NOANSWER: return TC_CALL_NOANSWER;
    case TC_MSS_NODIALTONE: return TC_CALL_NODIALTONE;
    case TC_MSS_NOCARRIER: return TC_CALL_NOCARRIER;
    case TC_MSS_RING: return TC_CALL_RING;
    default: return TC_CALL_ERROR;
    }
}
/* Wait for a final result: OK (want_connect=0) or CONNECT (1). Returns
 * TC_CALL_OK, a failure code, or TC_CALL_TIMEOUT/CANCELLED/IO. */
static int await(const struct tc_modem *m, const struct tc_io *io, const char *echo, int want_connect, uint32_t timeout_ms, struct tc_connect *c)
{
    char line[LINE_MAX], cmd[LINE_MAX];
    trim(echo ? echo : "", cmd, sizeof(cmd));
    uint32_t waited = 0;
    while (waited < timeout_ms) {
        if (cancelled(io)) return TC_CALL_CANCELLED;
        uint32_t slice = timeout_ms - waited < 250 ? timeout_ms - waited : 250;
        int r = io->read_line(io->ctx, line, sizeof(line), slice);
        if (r < 0) return TC_CALL_IO;
        if (!r) { waited += slice; continue; }
        if (io->log) io->log(io->ctx, 0, line);
        char t[LINE_MAX]; trim(line, t, sizeof(t));
        if (cmd[0] && tc_equal_nocase(t, cmd)) continue;   /* command echo */
        int state = tc_classify(m, line, c);
        if (state < 0) continue;
        if (state == TC_MSS_OK) {
            if (!want_connect) return TC_CALL_OK;
            continue;
        }
        if (state == TC_MSS_CONNECT) return want_connect ? TC_CALL_OK : TC_CALL_ERROR;
        if (state == TC_MSS_RING && !want_connect) continue;
        return map_state(state);
    }
    return TC_CALL_TIMEOUT;
}
static int command(const struct tc_modem *m, const struct tc_io *io, const char *s, uint32_t timeout)
{
    int e = send(io, s);
    return e ? e : await(m, io, s, 0, timeout, 0);
}
/* Discard stale result codes (a late NO CARRIER, RING) before a new
 * conversation, as Unimodem purges the port. */
static void drain(const struct tc_io *io)
{
    char line[LINE_MAX];
    for (unsigned i = 0; i < 64; i++) {
        int r = io->read_line(io->ctx, line, sizeof(line), 0);
        if (r <= 0) break;
        if (io->log) io->log(io->ctx, 0, line);
    }
}
int tc_modem_prepare(const struct tc_modem *m, const struct tc_io *io)
{
    char buf[TC_COMMAND + 16];
    drain(io);
    if (io->dtr && io->dtr(io->ctx, 1) < 0) return TC_CALL_IO;
    for (unsigned i = 0; i < m->inits; i++) {
        if (tc_build_init(m, i, buf, sizeof(buf)) < 0) return TC_CALL_ERROR;
        int e = command(m, io, buf, 5000);
        /* A first "AT" may be eaten by a modem waking up: retry once. */
        if (e == TC_CALL_TIMEOUT && !i) e = command(m, io, buf, 5000);
        if (e) return e;
    }
    for (unsigned p = 0;; p++) {
        int n = settings_part(m, p, buf, sizeof(buf));
        if (n < 0) return TC_CALL_ERROR;
        if (!n) break;
        int e = command(m, io, buf, 5000);
        if (e) return e;
    }
    if (m->extra[0]) {
        char prefix[16], terminator[8];
        expand(m->settings[TC_SET_PREFIX], 0, prefix, sizeof(prefix));
        expand(m->settings[TC_SET_TERMINATOR], 0, terminator, sizeof(terminator));
        tc_copy(buf, sizeof(buf), prefix); tc_append(buf, sizeof(buf), m->extra); tc_append(buf, sizeof(buf), terminator);
        int e = command(m, io, buf, 5000);
        if (e) return e;
    }
    return 0;
}
static void stage(const struct tc_io *io, unsigned s) { if (io->progress) io->progress(io->ctx, s); }
/* Dial DIALABLE (TAPI dialable string) from command state. MORE keeps the
 * modem in command state after the digits (partial dialing, lineDial). */
int tc_modem_dial_digits(const struct tc_modem *m, const struct tc_io *io, const char *dialable, int voice, int more, struct tc_connect *c)
{
    char digits[TC_ADDRESS], buf[TC_COMMAND + 16];
    if (c) tc_fill(c, 0, sizeof(*c));
    if (tc_dial_digits(dialable, digits, sizeof(digits))) return TC_CALL_BADADDRESS;
    for (const char *p = digits; *p; p++) if (*p == '?') return TC_CALL_BADADDRESS;
    stage(io, TC_STAGE_DIALING);
    uint32_t setup = (m->call_setup_fail ? m->call_setup_fail : 60) * 1000u + 5000u;
    int e;
    for (unsigned part = 0;; part++) {
        int next = tc_build_dial(m, digits, voice || more, part, buf, sizeof(buf));
        if (next < 0) return TC_CALL_BADADDRESS;
        if ((e = send(io, buf))) return e;
        if (!next) break;
        if ((e = await(m, io, buf, 0, setup, 0))) return e;
    }
    if (more) return await(m, io, buf, 0, setup, 0);
    stage(io, TC_STAGE_PROCEEDING);
    e = await(m, io, buf, !voice, setup, c);
    if (e == TC_CALL_CANCELLED || e == TC_CALL_TIMEOUT) {
        /* Any character aborts dialing (V.250 6.3.1); take its result. */
        (void)io->write(io->ctx, "\r", 1);
        struct tc_io quiet = *io; quiet.cancelled = 0;
        (void)await(m, &quiet, 0, 0, 1000, 0);
        return e;
    }
    if (e) return e;
    if (voice && c) tc_copy(c->text, sizeof(c->text), "VOICE");
    stage(io, TC_STAGE_CONNECTED);
    return 0;
}
int tc_modem_dial(const struct tc_modem *m, const struct tc_io *io, const char *dialable, int voice, struct tc_connect *c)
{
    char digits[TC_ADDRESS];
    if (c) tc_fill(c, 0, sizeof(*c));
    if (tc_dial_digits(dialable, digits, sizeof(digits))) return TC_CALL_BADADDRESS;
    for (const char *p = digits; *p; p++) if (*p == '?') return TC_CALL_BADADDRESS;
    stage(io, TC_STAGE_INIT);
    int e = tc_modem_prepare(m, io);
    if (e) return e;
    stage(io, TC_STAGE_DIALTONE);
    return tc_modem_dial_digits(m, io, dialable, voice, 0, c);
}
/* Off hook with dial tone and no digits ("ATD;"), for lineMakeCall without
 * an address; lineDial supplies the digits later. */
int tc_modem_offhook(const struct tc_modem *m, const struct tc_io *io)
{
    char prefix[16], dial[16], terminator[8], buf[48];
    stage(io, TC_STAGE_INIT);
    int e = tc_modem_prepare(m, io);
    if (e) return e;
    if (expand(m->settings[TC_SET_PREFIX], 0, prefix, sizeof(prefix)) < 0 || expand(m->settings[TC_SET_DIAL_PREFIX], 0, dial, sizeof(dial)) < 0 ||
        expand(m->settings[TC_SET_TERMINATOR], 0, terminator, sizeof(terminator)) < 0) return TC_CALL_ERROR;
    tc_copy(buf, sizeof(buf), prefix); tc_append(buf, sizeof(buf), dial); tc_append(buf, sizeof(buf), ";"); tc_append(buf, sizeof(buf), terminator);
    e = command(m, io, buf, (m->call_setup_fail ? m->call_setup_fail : 60) * 1000u);
    if (!e) stage(io, TC_STAGE_DIALTONE);
    return e;
}
int tc_modem_answer(const struct tc_modem *m, const struct tc_io *io, struct tc_connect *c)
{
    char buf[TC_COMMAND + 16];
    if (c) tc_fill(c, 0, sizeof(*c));
    if (expand(m->answer, 0, buf, sizeof(buf)) <= 0) return TC_CALL_ERROR;
    int e = send(io, buf);
    if (e) return e;
    e = await(m, io, buf, 1, (m->call_setup_fail ? m->call_setup_fail : 60) * 1000u + 5000u, c);
    if (!e) stage(io, TC_STAGE_CONNECTED);
    return e;
}
int tc_modem_monitor(const struct tc_modem *m, const struct tc_io *io)
{
    char buf[TC_COMMAND + 16];
    int e = tc_modem_prepare(m, io);
    if (e) return e;
    if (!m->monitor[0] || tc_equal_nocase(m->monitor, "None")) return 0;
    if (expand(m->monitor, 0, buf, sizeof(buf)) <= 0) return TC_CALL_ERROR;
    return command(m, io, buf, 5000);
}
int tc_modem_hangup(const struct tc_modem *m, const struct tc_io *io)
{
    char buf[TC_COMMAND + 16];
    /* &D2: DTR off hangs up; then the Hangup command confirms on-hook. */
    if (io->dtr) {
        io->dtr(io->ctx, 0);
        if (io->sleep) io->sleep(io->ctx, 250);
        io->dtr(io->ctx, 1);
        if (io->sleep) io->sleep(io->ctx, 250);
    }
    drain(io);   /* the NO CARRIER of the DTR hang-up */
    if (expand(m->hangup[0] ? m->hangup : "ATH<cr>", 0, buf, sizeof(buf)) <= 0) return TC_CALL_ERROR;
    struct tc_io quiet = *io; quiet.cancelled = 0;
    int e = command(m, &quiet, buf, 3000);
    if (e == TC_CALL_TIMEOUT || e == TC_CALL_NOCARRIER) {
        /* Still online: escape with guard times (V.250 "+++" is modem
         * specific; Hayes S2/S12 guard time 1 s), then hang up. */
        if (e == TC_CALL_NOCARRIER) return 0;
        if (io->sleep) io->sleep(io->ctx, 1100);
        if (send(&quiet, "+++")) return TC_CALL_IO;
        if (io->sleep) io->sleep(io->ctx, 1100);
        await(m, &quiet, "+++", 0, 2000, 0);
        e = command(m, &quiet, buf, 3000);
    }
    return e == TC_CALL_NOCARRIER ? 0 : e;
}
int tc_modem_identify(const struct tc_io *io, char *out, unsigned cap)
{
    char line[LINE_MAX];
    if (cap) out[0] = 0;
    drain(io);
    int e = TC_CALL_TIMEOUT;
    for (unsigned attempt = 0; attempt < 3 && e; attempt++) e = command(0, io, "AT\r", 1000);
    if (e) return e;
    (void)command(0, io, "ATE0V1\r", 1000);
    for (unsigned i = 0; i <= 4; i++) {
        char cmd[8] = "ATI0\r"; cmd[3] = (char)('0' + i);
        if (send(io, cmd)) return TC_CALL_IO;
        uint32_t waited = 0;
        while (waited < 2000) {
            int r = io->read_line(io->ctx, line, sizeof(line), 250);
            if (r < 0) return TC_CALL_IO;
            if (!r) { waited += 250; continue; }
            if (io->log) io->log(io->ctx, 0, line);
            char t[LINE_MAX]; trim(line, t, sizeof(t));
            if (!t[0] || tc_equal_nocase(t, "ATI0") || (t[0] == 'A' && t[1] == 'T')) continue;
            int s = tc_classify(0, t, 0);
            if (s == TC_MSS_OK || s == TC_MSS_ERROR) break;
            if (out[0]) tc_append(out, cap, " | ");
            tc_append(out, cap, t);
        }
    }
    return 0;
}
