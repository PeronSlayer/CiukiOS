/* fx-hungdump: pure decisions and record formats of the hung-task detector
 * and the task-state dump (host-tested by tests/host/hungtask_test.c); no
 * kernel objects, no I/O. Sources and decisions: ciuki/hungtask.h and
 * docs/validation/fx-hungdump.md.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/hungtask.h>
#include <stdarg.h>

int kvsnprintf(char *buf, size_t size, const char *fmt, va_list ap); /* core/lib fmt.c */

/* task.h enum task_state, repeated so this file needs no kernel header. */
enum { HT_T_READY, HT_T_RUNNING, HT_T_BLOCKED, HT_T_ZOMBIE, HT_T_DEAD };

static bool ht_prefix(const char *s, const char *p)
{
    for (; *p; s++, p++) if (*s != *p) return false;
    return true;
}
/* The session's own processes (user names are the executable's: desktop,
 * w32srv, logon, logon-ui) and the kernel's storage tasks (storage-io,
 * storage-writer...), registry and accounts: a freeze of any of them
 * freezes desktop or logon requests. */
bool ht_critical(const char *name)
{
    if (!name) return false;
    return ht_prefix(name, "desktop") || ht_prefix(name, "w32srv") || ht_prefix(name, "logon") ||
           ht_prefix(name, "storage-") || ht_prefix(name, "registry") || ht_prefix(name, "accounts");
}
uint32_t ht_threshold_ms(const char *name) { return ht_critical(name) ? HT_CRITICAL_MS : HT_DEFAULT_MS; }

bool ht_dependent(const struct ht_view *v)
{
    if (!v || v->state != HT_T_BLOCKED) return false;
    if (v->holder_id) return true;                       /* kwait owner or ksync dependency */
    if (v->wait_kind == HT_WAIT_MUTEX) return true;      /* owner left: still a lock wait */
    if (v->wait_note == HT_NOTE_CHANNEL_SEND) return true;
    if (v->wait_note == HT_NOTE_CHANNEL_RECV && v->wait_request) return true;
    return false;
}
char ht_state_char(const struct ht_view *v)
{
    switch (v->state) {
    case HT_T_READY: case HT_T_RUNNING: return 'R';
    case HT_T_BLOCKED: return ht_dependent(v) ? 'D' : 'S';
    case HT_T_ZOMBIE: return 'Z';
    default: return 'X';
    }
}
const char *ht_wait_name(unsigned kind)
{
    static const char *const names[HT_WAIT_COUNT] = { "none", "other", "kwait", "mutex", "sleep", "word" };
    return kind < HT_WAIT_COUNT ? names[kind] : "unknown";
}
const char *ht_note_name(unsigned note)
{
    static const char *const names[HT_NOTE_COUNT] = { "", "channel-recv", "channel-send" };
    return note < HT_NOTE_COUNT ? names[note] : "unknown";
}
/* sync.h: KSYNC_DEPEND_DRIVE 1, CACHE 2, IO 3, CHANNEL 4. */
const char *ht_holder_name(unsigned reason)
{
    static const char *const names[] = { "owner", "drive", "cache", "io", "channel" };
    return reason < sizeof(names) / sizeof(names[0]) ? names[reason] : "depend";
}
uint64_t ht_blocked_ms(const struct ht_view *v, uint64_t now)
{
    if (!v || v->state != HT_T_BLOCKED) return 0;
    uint64_t start = v->blocked_since > v->seen ? v->blocked_since : v->seen;
    return now > start ? now - start : 0;
}

/* Linux v6.12 check_hung_task: a task whose context-switch count has not
 * moved since the last scan keeps its last_switch_time; one that reaches the
 * timeout in an uninterruptible wait is reported. The report here is once
 * per episode (Linux: once per task while warnings last), and the episode's
 * end is recorded so a slow wait can be told from a deadlock. */
uint64_t ht_track_floor(const struct ht_track *k, uint64_t blocked_since)
{
    return k->seen ? k->seen : blocked_since ? 0 : k->first;
}
enum ht_event ht_check(struct ht_track *k, struct ht_view *v, uint64_t now, uint32_t threshold,
                       uint64_t *blocked_ms)
{
    /* The first sight trusts the scheduler's block time; afterwards a
     * changed dispatch count proves the task ran (Linux last_switch_time). */
    if (!k->first) { k->first = now ? now : 1; k->dispatches = v->dispatches; }
    else if (k->dispatches != v->dispatches) { k->dispatches = v->dispatches; k->seen = now; }
    v->seen = ht_track_floor(k, v->blocked_since);
    bool blocked = v->state == HT_T_BLOCKED;
    uint64_t dependent = blocked && ht_dependent(v) ? (v->blocked_since > v->seen ? v->blocked_since : v->seen) : 0;
    if (v->depend_holder != k->dep_holder || v->depend_object != k->dep_object) {
        k->dep_holder = v->depend_holder; k->dep_object = v->depend_object;
        k->dep_since = !v->depend_holder ? 0 : dependent ? dependent : now;
    }
    v->depend_since = k->dep_since;
    /* The edge, when there is one, names the episode: it survives the polls. */
    uint64_t start = k->dep_since ? k->dep_since : dependent;
    if (k->reported && start != k->reported_since) {
        if (blocked_ms) *blocked_ms = now > k->reported_since ? now - k->reported_since : 0;
        k->reported = false; k->reported_since = 0;
        return HT_UNBLOCKED;
    }
    if (!start || k->reported) return HT_NONE;
    uint64_t ms = now > start ? now - start : 0;
    if (ms < threshold) return HT_NONE;
    k->reported = true; k->reported_since = start;
    if (blocked_ms) *blocked_ms = ms;
    return HT_HUNG;
}

enum ht_desk_event ht_desktop_check(struct ht_desktop *d, const struct ht_desktop_sample *s, uint32_t threshold)
{
    uint64_t progress = s->last_frame > s->last_input ? s->last_frame : s->last_input;
    if (d->stalled) {
        if (progress == d->since) return HT_DESK_NONE;
        d->stalled = false;
        return HT_DESK_RECOVERED;
    }
    if (!progress || s->now < progress || s->now - progress < threshold) return HT_DESK_NONE;
    uint64_t input = s->input_pending ? s->input_age : 0, backlog = s->backlog ? s->backlog_age : 0;
    uint64_t pending = input > backlog ? input : backlog;
    if (pending < threshold) return HT_DESK_NONE;
    d->stalled = true; d->since = progress; d->episodes++;
    return HT_DESK_STALL;
}

bool ht_budget_take(struct ht_budget *b, uint64_t now)
{
    if (!b->window || now - b->window >= HT_REPORT_WINDOW_MS) { b->window = now ? now : 1; b->used = 0; }
    if (b->used >= HT_REPORTS_PER_WINDOW) { b->suppressed++; return false; }
    b->used++;
    return true;
}
bool ht_dump_auto_ok(struct ht_dump_gate *g, uint64_t now)
{
    if (g->autos >= HT_AUTO_DUMPS_MAX || (g->any_auto && now - g->last_auto < HT_AUTO_DUMP_GAP_MS)) {
        g->refused++;
        return false;
    }
    g->any_auto = true; g->last_auto = now; g->autos++;
    return true;
}
bool ht_dump_log_ok(struct ht_dump_gate *g, uint64_t now)
{
    if (g->any_log && now - g->last_log < HT_LOG_DUMP_GAP_MS) { g->refused++; return false; }
    g->any_log = true; g->last_log = now;
    return true;
}

/* drivers/tty/sysrq.c (v6.12) sysrq_handle_keypress: Alt press/release
 * tracked (KEY_LEFTALT/KEY_RIGHTALT, repeats ignored), KEY_SYSRQ pressed
 * with Alt held enters SysRq mode, released Alt leaves it; in the mode a
 * key press (not a repeat) is the command. */
enum ht_sysrq_action ht_sysrq_key(struct ht_sysrq *s, uint16_t code, int32_t value)
{
    if (code == HT_KEY_ALT || code == HT_KEY_ALTGR) {
        if (value != 2) {
            if (code == HT_KEY_ALT) s->alt_left = value != 0;
            else s->alt_right = value != 0;
        }
        if (!s->alt_left && !s->alt_right) s->active = false;
        return HT_SYSRQ_PASS;
    }
    if (s->swallow && code == s->swallow) {
        if (!value) s->swallow = 0;
        return HT_SYSRQ_SWALLOW;
    }
    bool alt = s->alt_left || s->alt_right;
    if (code == HT_KEY_SYSRQ || (code == HT_KEY_PRINT && alt)) {
        if (value == 1 && alt) s->active = true;
        return HT_SYSRQ_PASS;
    }
    if (!s->active || value != 1) return HT_SYSRQ_PASS;
    if (code == HT_KEY_T) { s->swallow = code; return HT_SYSRQ_DUMP_ALL; }
    if (code == HT_KEY_W) { s->swallow = code; return HT_SYSRQ_DUMP_BLOCKED; }
    return HT_SYSRQ_PASS;
}

/* ---- formats ---- */
struct ht_out { char *b; size_t cap, n; };
static void ht_put(struct ht_out *o, const char *fmt, ...)
{
    if (o->n + 1 >= o->cap) return;
    va_list ap; va_start(ap, fmt);
    int r = kvsnprintf(o->b + o->n, o->cap - o->n, fmt, ap);
    va_end(ap);
    if (r < 0) return;
    o->n += (size_t)r < o->cap - o->n ? (size_t)r : o->cap - o->n - 1;
}
static size_t ht_finish(struct ht_out *o)
{
    if (!o->cap) return 0;
    if (o->n >= o->cap) o->n = o->cap - 1;
    o->b[o->n] = 0;
    return o->n;
}
static size_t ht_limit(size_t cap) { return cap > HT_LINE_MAX + 1 ? HT_LINE_MAX + 1 : cap; }
static const char *ht_name_of(const char *n) { return n && n[0] ? n : "?"; }

size_t ht_format_task(char *out, size_t cap, const struct ht_view *v, uint64_t now)
{
    struct ht_out o = { out, ht_limit(cap), 0 };
    if (!o.cap) return 0;
    out[0] = 0;
    ht_put(&o, "[hungtask] task %s#%u pid=%u tid=%u state=%c prio=%u/%u/%u cpu_ms=%u/%u runs=%u",
        ht_name_of(v->name), v->id, v->pid, v->tid, ht_state_char(v), v->cls, v->base, v->effective,
        v->user_ms, v->kernel_ms, v->dispatches);
    if (v->current) ht_put(&o, " current=1");
    if (v->sys_nr || v->sys_tick)
        ht_put(&o, " sys=%u:%u sys_age_ms=%llu in_sys=%u", v->sys_nr, v->sys_op,
            (unsigned long long)(now > v->sys_tick ? now - v->sys_tick : 0), v->sys_inside ? 1u : 0u);
    return ht_finish(&o);
}
size_t ht_format_wait(char *out, size_t cap, const struct ht_view *v, uint64_t now)
{
    struct ht_out o = { out, ht_limit(cap), 0 };
    if (!o.cap) return 0;
    out[0] = 0;
    if (v->state != HT_T_BLOCKED && !v->depend_holder) return 0;
    ht_put(&o, "[hungtask] wait %s#%u for_ms=%llu kind=%s", ht_name_of(v->name), v->id,
        (unsigned long long)ht_blocked_ms(v, now), ht_wait_name(v->state == HT_T_BLOCKED ? v->wait_kind : HT_WAIT_NONE));
    if (v->wait_note) ht_put(&o, "/%s%s", ht_note_name(v->wait_note), v->wait_request ? "+request" : "");
    ht_put(&o, " site=%08x object=%08x", v->wait_site, v->wait_object);
    if (v->wait_peer) ht_put(&o, " peer=%u", v->wait_peer);
    if (v->holder_id) ht_put(&o, " holder=%s#%u/%s", ht_name_of(v->holder_name), v->holder_id, ht_holder_name(v->holder_reason));
    if (v->depend_since) ht_put(&o, " depend_ms=%llu", (unsigned long long)(now > v->depend_since ? now - v->depend_since : 0));
    if (v->deadline) ht_put(&o, " deadline_ms=%llu", (unsigned long long)(v->deadline > now ? v->deadline - now : 0));
    else ht_put(&o, " deadline_ms=none");
    if (v->w32_wait || v->w32_deliberate) ht_put(&o, " w32=%u%s", v->w32_wait, v->w32_deliberate ? "/declared" : "");
    if (v->stack_n) {
        ht_put(&o, " stack=");
        for (unsigned i = 0; i < v->stack_n && i < HT_STACK_MAX; i++) ht_put(&o, i ? ",%08x" : "%08x", v->stack[i]);
    }
    return ht_finish(&o);
}
size_t ht_request_text(char *out, size_t cap, const uint32_t w[HT_REQUEST_WORDS], uint32_t length)
{
    struct ht_out o = { out, cap, 0 };
    if (!cap) return 0;
    out[0] = 0;
    /* struct w32r_packet: version, id, kind, total, offset, error, bytes;
     * BEGIN's bytes start with struct w32r_request: version, op. */
    bool w32r = length == 256 && (w[0] == HT_W32R_PACKET || w[0] == HT_W32R_PACKET_INLINE) &&
                w[2] >= HT_W32R_BEGIN && w[2] <= HT_W32R_CALLER && !w[5];
    if (w32r && w[2] == HT_W32R_BEGIN && !w[4] && w[6] == HT_W32R_REQUEST)
        ht_put(&o, "w32r=begin:op=%u:id=%u:total=%u", w[7], w[1], w[3]);
    else if (w32r) {
        static const char *const kinds[] = { "", "begin", "write", "read", "caller" };
        ht_put(&o, "w32r=%s:id=%u:offset=%u", kinds[w[2]], w[1], w[4]);
    } else
        ht_put(&o, "head=%08x", w[0]);
    return ht_finish(&o);
}
size_t ht_format_request(char *out, size_t cap, const struct ht_view *v, uint64_t now)
{
    struct ht_out o = { out, ht_limit(cap), 0 };
    if (!o.cap) return 0;
    out[0] = 0;
    if (!v->request_valid) return 0;
    char text[64];
    ht_request_text(text, sizeof(text), v->request_words, v->request_length);
    ht_put(&o, "[hungtask] request %s#%u peer=%u age_ms=%llu len=%u %s", ht_name_of(v->name), v->id, v->request_peer,
        (unsigned long long)(now > v->request_tick ? now - v->request_tick : 0), v->request_length, text);
    return ht_finish(&o);
}
