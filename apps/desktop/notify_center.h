/* SPDX-License-Identifier: MIT
 * fx-notify: the desktop's notification service, as a pure state machine
 * (docs/design/notifications.md). No I/O, no allocation, no clock reads:
 * the shell (shell_notify.h) feeds it the time, the pointer and the
 * full-screen state, draws what it reports and delivers its events.
 *
 * Model: freedesktop Desktop Notifications 1.2 (Notify with app name,
 * replaces id, icon, summary, body, actions, urgency, expire timeout;
 * CloseNotification; ActionInvoked; NotificationClosed reasons 1 expired,
 * 2 dismissed, 3 closed by a call, 4 undefined) merged with the Windows
 * notification-area balloon rules (one queue, timeouts not counted while
 * the user is away, nothing shown over a full-screen program).
 *
 * At most NC_VISIBLE notifications are on screen, newest first; the rest
 * wait in a bounded FIFO queue (oldest low urgency dropped first when it is
 * full). A notification posted with the replaces token of a live one
 * updates it in place; an identical consecutive one coalesces into a
 * repeat count. fx-areafix2 item 2: every notification on screen expires
 * by the Windows balloon rule (NOTIFYICONDATA uTimeout, Wine explorer
 * systray.c BALLOON_SHOW_MIN/MAX_TIMEOUT): NC_DEFAULT_MS when the sender
 * says -1, any requested time clamped to NC_MIN_MS..NC_MAX_MS, and a
 * "never" (0) or a critical notification gets the longest, NC_MAX_MS; a
 * ScanDisk result stayed on screen for minutes with timeout 0 (trial
 * upd12j). The time does not run while the pointer is over the notification
 * or while the user is idle. Every notification, expired ones included,
 * is also recorded in a session history (memory only), where it can be
 * read and acted on again. */
#ifndef CIUKI_NOTIFY_CENTER_H
#define CIUKI_NOTIFY_CENTER_H
#include <stdint.h>
#include <stddef.h>
#include <string.h>

#define NC_VISIBLE 4u
#define NC_QUEUE 32u
#define NC_HISTORY 32u
#define NC_ACTIONS 2u
#define NC_MUTES 8u
#define NC_EVENTS 32u
#define NC_DEFAULT_MS 10000           /* the balloon default and minimum (Windows 2000/XP, Wine) */
#define NC_MIN_MS 10000
#define NC_MAX_MS 30000
#define NC_IDLE_NS 30000000000ull    /* no input for 30 s: the user is away, timeouts pause */
#define NC_ENTER_NS 150000000ull     /* slide in from the right edge */
#define NC_EXIT_NS 120000000ull      /* slide out */
#define NC_APP_MAX 32u
#define NC_ICON_MAX 48u
#define NC_CATEGORY_MAX 32u
#define NC_SUMMARY_MAX 64u
#define NC_BODY_MAX 320u
#define NC_KEY_MAX 24u
#define NC_LABEL_MAX 32u
/* Per-sender quotas for program senders (visible + queued): a program
 * cannot fill the stack or the queue (review fx-notify, flooding). The
 * shell's own notifications (system sources) are never counted, keep the
 * last visible slot and NC_RESERVED queue slots, and are never dropped for
 * a program's notification. */
#define NC_SENDER_MAX 4u
#define NC_SENDER_CRITICAL 2u
#define NC_RESERVED 8u

enum nc_urgency { NC_LOW, NC_NORMAL, NC_CRITICAL };
enum nc_reason { NC_EXPIRED = 1, NC_DISMISSED = 2, NC_CLOSED_BY_CALL = 3, NC_UNDEFINED = 4 };
enum nc_source { NC_SRC_SHELL, NC_SRC_NATIVE, NC_SRC_WIN32 };
enum nc_event_kind { NC_EV_SHOWN = 1, NC_EV_ACTION, NC_EV_CLOSED };
#define NC_ACTION_DEFAULT 0xffu      /* a click on the body: the "default" action */
/* Shell sources' replaces tokens: one live notification per subject. */
#define NC_TAG_VOLUME 1u
#define NC_TAG_NETWORK 2u
#define NC_TAG_UPDATE 3u
#define NC_TAG_POWER 4u
/* Sender flags. */
#define NC_F_SYSTEM 1u               /* a system source: critical ones pass full screen and mutes */
#define NC_F_NOSOUND 2u              /* NIIF_NOSOUND */
#define NC_F_TRANSIENT 4u            /* not kept in the history (freedesktop "transient" hint) */
#define NC_F_SENDER 7u
/* Service state flags (nc_note.state). */
#define NC_S_SUPPRESSED 1u           /* never shown: full screen, notifications off or muted */

struct nc_action { char key[NC_KEY_MAX], label[NC_LABEL_MAX]; };
/* What a sender posts. owner/token identify it (native: the client's window
 * id and its own notification id; Win32: the window and the icon uID;
 * shell: 0 and a small tag such as NC_TAG_VOLUME, 0 for none). */
struct nc_spec {
    uint32_t owner, token, replaces, flags;
    int32_t timeout_ms;              /* -1 server default, 0 never */
    uint8_t source, urgency, action_count;
    int8_t dlg_icon;                 /* DU_DLG_ICON_* fallback when icon is empty */
    int kind;                        /* shell sources: the SH_NOTIFY_* default action */
    char app[NC_APP_MAX], icon[NC_ICON_MAX], category[NC_CATEGORY_MAX];
    char sender[NC_APP_MAX];         /* the desktop's identity of the sender (image or module name);
                                      * app is only a display label. Mutes and quotas use sender. */
    char summary[NC_SUMMARY_MAX], body[NC_BODY_MAX];
    struct nc_action actions[NC_ACTIONS];
};
struct nc_note {
    struct nc_spec s;
    uint32_t id, state;
    unsigned repeat;                 /* coalesced identical posts beyond the first */
    uint64_t posted, shown, remaining, closing;   /* closing: exit animation start, 0 none */
    uint64_t counted;                /* the timeout has been counted up to this time */
    uint8_t reason;                  /* NC_* close reason while closing */
    uint64_t wall;                   /* sender time stamp for the history (opaque, seconds) */
};
struct nc_history {
    struct nc_note note;
    uint8_t live;                    /* the actions can still be invoked */
};
struct nc_event {
    uint32_t id, owner, token;
    uint8_t source, kind, reason, action;   /* action: index or NC_ACTION_DEFAULT */
    int legacy;                      /* shell sources: the SH_NOTIFY_* kind */
};
/* Zero is the default everywhere (a zeroed center is a valid one):
 * notifications shown, sounds on, do-not-disturb in full screen on. */
struct nc_settings {
    uint8_t disabled, silent, fullscreen_popups;
    char mutes[NC_MUTES][NC_APP_MAX];
};
struct nc_center {
    struct nc_note visible[NC_VISIBLE];   /* [0] newest, top of the stack */
    unsigned visible_count;
    struct nc_note queue[NC_QUEUE];       /* FIFO, [0] oldest */
    unsigned queue_count;
    struct nc_history history[NC_HISTORY];/* [0] newest */
    unsigned history_count, unread;
    struct nc_event events[NC_EVENTS];
    unsigned event_head, event_count;
    struct nc_settings cfg;
    uint32_t next_id, hover;              /* hover: id under the pointer, 0 none */
    uint64_t last_tick, wall;             /* wall: the sender's clock for new history entries */
    uint8_t was_idle;                     /* the previous tick saw an idle user */
    unsigned dropped;                     /* queue overflow count (diagnostics) */
};

static inline void nc_copy(char *out, size_t size, const char *in)
{
    size_t n = 0;
    if (!size) return;
    if (in) while (in[n] && n + 1 < size) n++;
    /* never cut a UTF-8 sequence in half */
    while (n && in && ((unsigned char)in[n] & 0xc0u) == 0x80u && n + 1 >= size) n--;
    if (n) memcpy(out, in, n);
    out[n] = 0;
}
static inline void nc_init(struct nc_center *c) { memset(c, 0, sizeof(*c)); }
static inline uint64_t nc_timeout_ns(const struct nc_spec *s)
{
    int32_t ms = s->urgency == NC_CRITICAL || s->timeout_ms == 0 ? NC_MAX_MS :
                 s->timeout_ms < 0 ? NC_DEFAULT_MS : s->timeout_ms;
    if (ms < NC_MIN_MS) ms = NC_MIN_MS;
    if (ms > NC_MAX_MS) ms = NC_MAX_MS;
    return (uint64_t)ms * 1000000ull;
}
static inline int nc_muted(const struct nc_center *c, const char *app)
{
    if (!app || !app[0]) return 0;
    for (unsigned k = 0; k < NC_MUTES; k++) if (c->cfg.mutes[k][0] && !strcmp(c->cfg.mutes[k], app)) return 1;
    return 0;
}
static inline int nc_mute(struct nc_center *c, const char *app)
{
    if (!app || !app[0]) return -1;
    if (nc_muted(c, app)) return 0;
    for (unsigned k = 0; k < NC_MUTES; k++) if (!c->cfg.mutes[k][0]) { nc_copy(c->cfg.mutes[k], NC_APP_MAX, app); return 1; }
    return -1;
}
static inline void nc_event(struct nc_center *c, const struct nc_note *n, unsigned kind, unsigned reason, unsigned action)
{
    if (c->event_count == NC_EVENTS) { c->event_head = (c->event_head + 1) % NC_EVENTS; c->event_count--; }
    struct nc_event *e = &c->events[(c->event_head + c->event_count++) % NC_EVENTS];
    *e = (struct nc_event){n->id, n->s.owner, n->s.token, n->s.source, (uint8_t)kind, (uint8_t)reason, (uint8_t)action, n->s.kind};
}
static inline int nc_next_event(struct nc_center *c, struct nc_event *out)
{
    if (!c->event_count) return 0;
    *out = c->events[c->event_head]; c->event_head = (c->event_head + 1) % NC_EVENTS; c->event_count--;
    return 1;
}
static inline int nc_same(const struct nc_spec *a, const struct nc_spec *b)
{
    /* Only the same sender token coalesces (a program's every serial keeps
     * its own notification, so closing or acting on one reports that one),
     * with the same actions. */
    if (a->token != b->token || a->action_count != b->action_count) return 0;
    for (unsigned k = 0; k < a->action_count && k < NC_ACTIONS; k++)
        if (strcmp(a->actions[k].key, b->actions[k].key) || strcmp(a->actions[k].label, b->actions[k].label)) return 0;
    return a->source == b->source && a->owner == b->owner && a->urgency == b->urgency &&
           !strcmp(a->app, b->app) && !strcmp(a->summary, b->summary) && !strcmp(a->body, b->body) &&
           !strcmp(a->icon, b->icon) && a->dlg_icon == b->dlg_icon;
}
/* The live notification a sender's token names: visible (not closing) or queued. */
static inline struct nc_note *nc_find_token(struct nc_center *c, unsigned source, uint32_t owner, uint32_t token)
{
    if (!token) return NULL;
    for (unsigned k = 0; k < c->visible_count; k++) {
        struct nc_note *n = &c->visible[k];
        if (!n->closing && n->s.source == source && n->s.owner == owner && n->s.token == token) return n;
    }
    for (unsigned k = 0; k < c->queue_count; k++) {
        struct nc_note *n = &c->queue[k];
        if (n->s.source == source && n->s.owner == owner && n->s.token == token) return n;
    }
    return NULL;
}
static inline struct nc_note *nc_find(struct nc_center *c, uint32_t id)
{
    for (unsigned k = 0; k < c->visible_count; k++) if (c->visible[k].id == id) return &c->visible[k];
    for (unsigned k = 0; k < c->queue_count; k++) if (c->queue[k].id == id) return &c->queue[k];
    return NULL;
}
static inline int nc_visible_index(const struct nc_center *c, uint32_t id)
{
    for (unsigned k = 0; k < c->visible_count; k++) if (c->visible[k].id == id) return (int)k;
    return -1;
}
static inline struct nc_history *nc_history_find(struct nc_center *c, uint32_t id)
{
    for (unsigned k = 0; k < c->history_count; k++) if (c->history[k].note.id == id) return &c->history[k];
    return NULL;
}
static inline void nc_history_add(struct nc_center *c, const struct nc_note *n, int live, int unread)
{
    if (n->s.flags & NC_F_TRANSIENT) return;
    struct nc_history *h = nc_history_find(c, n->id);
    if (!h) {
        if (c->history_count == NC_HISTORY) c->history_count--;
        memmove(c->history + 1, c->history, c->history_count * sizeof(c->history[0]));
        c->history_count++; h = &c->history[0];
        if (unread) c->unread++;
    }
    h->note = *n; h->live = (uint8_t)live;
    if (c->unread > c->history_count) c->unread = c->history_count;
}
static inline void nc_history_remove(struct nc_center *c, uint32_t id)
{
    for (unsigned k = 0; k < c->history_count; k++) if (c->history[k].note.id == id) {
        memmove(c->history + k, c->history + k + 1, (c->history_count - k - 1) * sizeof(c->history[0]));
        c->history_count--;
        if (c->unread > c->history_count) c->unread = c->history_count;
        return;
    }
}
/* Native senders' actions stay valid only while the notification lives;
 * the shell can always perform its own (it owns the action). */
static inline void nc_history_dead(struct nc_center *c, uint32_t id)
{
    struct nc_history *h = nc_history_find(c, id);
    if (h && h->note.s.source != NC_SRC_SHELL) h->live = 0;
}
static inline void nc_remove_visible(struct nc_center *c, unsigned k)
{
    memmove(c->visible + k, c->visible + k + 1, (c->visible_count - k - 1) * sizeof(c->visible[0]));
    c->visible_count--;
}
/* Close a live notification: visible ones slide out (closing), queued ones
 * leave at once. The sender gets NotificationClosed(reason). */
static inline int nc_close(struct nc_center *c, uint32_t id, unsigned reason, uint64_t now)
{
    for (unsigned k = 0; k < c->visible_count; k++) {
        struct nc_note *n = &c->visible[k];
        if (n->id != id) continue;
        if (n->closing) return -1;   /* already leaving: one Closed per notification */
        n->closing = now ? now : 1; n->reason = (uint8_t)reason;
        if (c->hover == id) c->hover = 0;
        nc_event(c, n, NC_EV_CLOSED, reason, 0);
        /* Expired and dismissed ones stay in the history (as Windows keeps
         * a closed toast in its notification centre); a sender's actions die
         * with its id. Withdrawn ones (CloseNotification) are gone. */
        if (reason != NC_CLOSED_BY_CALL) nc_history_dead(c, id);
        else nc_history_remove(c, id);
        return 0;
    }
    for (unsigned k = 0; k < c->queue_count; k++) if (c->queue[k].id == id) {
        nc_event(c, &c->queue[k], NC_EV_CLOSED, reason, 0);
        if (reason != NC_CLOSED_BY_CALL) nc_history_dead(c, id);
        else nc_history_remove(c, id);
        memmove(c->queue + k, c->queue + k + 1, (c->queue_count - k - 1) * sizeof(c->queue[0]));
        c->queue_count--;
        return 0;
    }
    /* A suppressed notification lives only in the history. */
    struct nc_history *h = nc_history_find(c, id);
    if (h && h->live) {
        nc_event(c, &h->note, NC_EV_CLOSED, reason, 0);
        if (reason == NC_CLOSED_BY_CALL || reason == NC_DISMISSED) nc_history_remove(c, id);
        else h->live = 0;
        return 0;
    }
    return -1;
}
/* The user clicked an action (index) or the body (NC_ACTION_DEFAULT): the
 * sender gets ActionInvoked, then the notification closes as dismissed. */
static inline int nc_invoke(struct nc_center *c, uint32_t id, unsigned action, uint64_t now)
{
    struct nc_note *n = nc_find(c, id);
    struct nc_history *h = nc_history_find(c, id);
    if (!n || n->closing) {
        if (!h || !h->live) return -1;
        if (action != NC_ACTION_DEFAULT && action >= h->note.s.action_count) return -1;
        nc_event(c, &h->note, NC_EV_ACTION, 0, action);
        if (h->note.s.source != NC_SRC_SHELL) nc_event(c, &h->note, NC_EV_CLOSED, NC_DISMISSED, 0);
        nc_history_remove(c, id);
        return 0;
    }
    if (action != NC_ACTION_DEFAULT && action >= n->s.action_count) return -1;
    nc_event(c, n, NC_EV_ACTION, 0, action);
    nc_close(c, id, NC_DISMISSED, now);
    nc_history_remove(c, id);   /* acted on: read and gone */
    return 0;
}
static inline void nc_drop_queued(struct nc_center *c, int for_system)
{
    /* Oldest low urgency first, then oldest normal; critical ones are kept,
     * except a program's when the shell needs the slot. A shell (system)
     * notification is never dropped. */
    for (unsigned urgency = NC_LOW; urgency <= (for_system ? NC_CRITICAL : NC_NORMAL); urgency++)
        for (unsigned k = 0; k < c->queue_count; k++) if (c->queue[k].s.urgency == urgency && c->queue[k].s.source != NC_SRC_SHELL) {
            struct nc_note dropped = c->queue[k];
            memmove(c->queue + k, c->queue + k + 1, (c->queue_count - k - 1) * sizeof(c->queue[0]));
            c->queue_count--; c->dropped++;
            nc_history_add(c, &dropped, 0, 1);
            nc_event(c, &dropped, NC_EV_CLOSED, NC_UNDEFINED, 0);
            return;
        }
}
/* Whether a new notification may appear now. */
static inline int nc_suppressed(const struct nc_center *c, const struct nc_spec *s, int fullscreen)
{
    int system_critical = (s->flags & NC_F_SYSTEM) && s->urgency == NC_CRITICAL;
    if (system_critical) return 0;
    if (nc_muted(c, s->sender[0] ? s->sender : s->app)) return 1;
    if (c->cfg.disabled) return 1;
    return fullscreen && !c->cfg.fullscreen_popups;
}
/* Post: returns the service id (> 0), or 0 when the notification was
 * dropped (muted, or the queue holds only critical ones). *coalesced tells
 * whether it updated or repeated an existing notification. */
/* Live (visible, not closing, or queued) notifications of s's sender, its
 * critical ones, and all program-sent ones waiting in the queue. */
static inline void nc_sender_count(const struct nc_center *c, const struct nc_spec *s, unsigned *all, unsigned *critical, unsigned *programs)
{
    for (unsigned pass = 0; pass < 2; pass++)
        for (unsigned k = 0; k < (pass ? c->queue_count : c->visible_count); k++) {
            const struct nc_note *n = pass ? &c->queue[k] : &c->visible[k];
            if (n->closing) continue;
            if (pass && n->s.source != NC_SRC_SHELL) (*programs)++;
            if (n->s.source != s->source || n->s.owner != s->owner || strcmp(n->s.sender, s->sender)) continue;
            (*all)++;
            if (n->s.urgency == NC_CRITICAL) (*critical)++;
        }
}
static inline uint32_t nc_post(struct nc_center *c, const struct nc_spec *spec, uint64_t now, int fullscreen, int *updated)
{
    if (updated) *updated = 0;
    struct nc_spec s = *spec;
    if (s.urgency > NC_CRITICAL) s.urgency = NC_NORMAL;
    if (s.action_count > NC_ACTIONS) s.action_count = NC_ACTIONS;
    s.flags &= NC_F_SENDER;
    /* replaces: update a live notification in place (freedesktop: atomic,
     * same id). The timeout restarts; the entry animation does not. */
    struct nc_note *old = s.replaces ? nc_find_token(c, s.source, s.owner, s.replaces) : NULL;
    if (old) {
        uint32_t token = old->s.token;
        old->s = s; old->s.token = token; old->repeat = 0;
        old->remaining = nc_timeout_ns(&old->s);
        if (old->shown) old->counted = now;   /* the timeout restarts now, not at the last tick */
        struct nc_history *h = nc_history_find(c, old->id);
        if (h) { h->note = *old; }
        else nc_history_add(c, old, 1, 0);   /* a transient progress panel replaced by its kept result */
        if (updated) *updated = 1;
        return old->id;
    }
    if (s.replaces) s.token = s.replaces;
    /* Identical consecutive notifications coalesce into the newest one. */
    struct nc_note *newest = c->queue_count ? &c->queue[c->queue_count - 1] :
                             c->visible_count && !c->visible[0].closing ? &c->visible[0] : NULL;
    if (newest && nc_same(&newest->s, &s)) {
        newest->repeat++; newest->remaining = nc_timeout_ns(&newest->s);
        if (newest->shown) newest->counted = now;
        struct nc_history *h = nc_history_find(c, newest->id);
        if (h) h->note.repeat = newest->repeat;
        if (updated) *updated = 1;
        return newest->id;
    }
    if (!s.sender[0]) nc_copy(s.sender, sizeof(s.sender), s.app);
    if (nc_muted(c, s.sender) && !((s.flags & NC_F_SYSTEM) && s.urgency == NC_CRITICAL)) return 0;
    /* Program senders: per-sender quota; refused posts tell the sender. */
    if (s.source != NC_SRC_SHELL) {
        unsigned all = 0, critical = 0, programs = 0;
        nc_sender_count(c, &s, &all, &critical, &programs);
        if (all >= NC_SENDER_MAX || (s.urgency == NC_CRITICAL && critical >= NC_SENDER_CRITICAL) ||
            programs >= NC_QUEUE - NC_RESERVED) {
            struct nc_note refused; memset(&refused, 0, sizeof(refused)); refused.s = s;
            nc_event(c, &refused, NC_EV_CLOSED, NC_UNDEFINED, 0);
            c->dropped++;
            return 0;
        }
    }
    struct nc_note n;
    memset(&n, 0, sizeof(n));
    n.s = s; n.id = c->next_id ? c->next_id : 1;
    c->next_id = n.id + 1 ? n.id + 1 : 1;
    n.posted = now; n.wall = c->wall; n.remaining = nc_timeout_ns(&s);
    if (nc_suppressed(c, &s, fullscreen)) {
        /* Full screen or notifications off: straight to the history, the
         * actions stay valid there; no popup and no sound. */
        n.state = NC_S_SUPPRESSED;
        nc_history_add(c, &n, 1, 1);
        return n.id;
    }
    if (c->queue_count == NC_QUEUE) nc_drop_queued(c, s.source == NC_SRC_SHELL);
    if (c->queue_count == NC_QUEUE) return 0;
    c->queue[c->queue_count++] = n;
    nc_history_add(c, &n, 1, 0);
    return n.id;
}
static inline int nc_paused(const struct nc_center *c, const struct nc_note *n, int idle)
{ return idle || c->hover == n->id; }
/* Advance time: retire finished exit animations, expire timeouts (not
 * counted while hovered or while the user is idle), promote queued
 * notifications into free slots. Returns nonzero when the stack changed. */
static inline int nc_tick(struct nc_center *c, uint64_t now, int idle, int fullscreen)
{
    int changed = 0;
    /* Each notification counts its own time since it appeared or was last
     * ticked; an interval counts only when the user was present at both
     * ends and the pointer was not over it. */
    int present = !idle && !c->was_idle;
    c->last_tick = now; c->was_idle = (uint8_t)!!idle;
    for (unsigned k = 0; k < c->visible_count;) {
        struct nc_note *n = &c->visible[k];
        if (n->closing) {
            if (now - n->closing >= NC_EXIT_NS || now < n->closing) { nc_remove_visible(c, k); changed = 1; continue; }
        } else if (n->remaining) {
            uint64_t elapsed = present && c->hover != n->id && now > n->counted ? now - n->counted : 0;
            if (elapsed >= n->remaining) {
                n->remaining = 0;
                if (nc_history_find(c, n->id)) c->unread++;      /* expired unread: counted in the tray */
                nc_close(c, n->id, NC_EXPIRED, now); changed = 1;
            } else n->remaining -= elapsed;
        }
        n->counted = now;
        k++;
    }
    /* Full screen started while some were waiting: they go to the history. */
    if (fullscreen && !c->cfg.fullscreen_popups) {
        for (unsigned k = 0; k < c->queue_count;) {
            struct nc_note *n = &c->queue[k];
            if (!nc_suppressed(c, &n->s, 1)) { k++; continue; }
            n->state = NC_S_SUPPRESSED;
            nc_history_add(c, n, 1, 0); c->unread++;
            memmove(c->queue + k, c->queue + k + 1, (c->queue_count - k - 1) * sizeof(c->queue[0]));
            c->queue_count--;
        }
    }
    while (c->queue_count && c->visible_count < NC_VISIBLE) {
        /* The shell's notifications first (FIFO among them); programs may
         * hold at most NC_VISIBLE-1 panels, so a system notification (battery
         * critical) always finds the last slot. */
        unsigned programs = 0, pick = c->queue_count;
        for (unsigned k = 0; k < c->visible_count; k++) programs += c->visible[k].s.source != NC_SRC_SHELL;
        for (unsigned k = 0; k < c->queue_count && pick == c->queue_count; k++) if (c->queue[k].s.source == NC_SRC_SHELL) pick = k;
        if (pick == c->queue_count && programs < NC_VISIBLE - 1) pick = 0;
        if (pick == c->queue_count) break;
        struct nc_note n = c->queue[pick];
        memmove(c->queue + pick, c->queue + pick + 1, (c->queue_count - pick - 1) * sizeof(c->queue[0]));
        c->queue_count--;
        n.shown = now ? now : 1; n.counted = now; n.remaining = nc_timeout_ns(&n.s);
        memmove(c->visible + 1, c->visible, c->visible_count * sizeof(c->visible[0]));
        c->visible[0] = n; c->visible_count++;
        nc_event(c, &n, NC_EV_SHOWN, 0, 0);
        changed = 1;
    }
    return changed;
}
/* The next time nc_tick has something to do (0: nothing timed). */
static inline uint64_t nc_deadline(const struct nc_center *c, uint64_t now, int idle)
{
    uint64_t next = 0;
#define NC_SOONER(t) do { uint64_t t_ = (t); if (!next || t_ < next) next = t_; } while (0)
    if (c->queue_count && c->visible_count < NC_VISIBLE) {
        unsigned programs = 0, system = 0;
        for (unsigned k = 0; k < c->visible_count; k++) programs += c->visible[k].s.source != NC_SRC_SHELL;
        for (unsigned k = 0; k < c->queue_count; k++) system += c->queue[k].s.source == NC_SRC_SHELL;
        if (system || programs < NC_VISIBLE - 1) NC_SOONER(now);
    }
    for (unsigned k = 0; k < c->visible_count; k++) {
        const struct nc_note *n = &c->visible[k];
        if (n->closing) {   /* exit animation: a frame every 8 ms, then the removal */
            uint64_t end = n->closing + NC_EXIT_NS;
            NC_SOONER(now >= end ? now : now + 8000000ull < end ? now + 8000000ull : end);
            continue;
        }
        if (n->shown && now >= n->shown && now - n->shown < NC_ENTER_NS) NC_SOONER(now + 8000000ull);
        if (n->remaining && !nc_paused(c, n, idle)) NC_SOONER(n->counted + n->remaining > now ? n->counted + n->remaining : now);
    }
#undef NC_SOONER
    return next;
}
/* Clear the history ("Clear all"): live native entries are closed. */
static inline void nc_history_clear(struct nc_center *c)
{
    for (unsigned k = 0; k < c->history_count; k++) {
        struct nc_history *h = &c->history[k];
        if (h->live && h->note.state == NC_S_SUPPRESSED) nc_event(c, &h->note, NC_EV_CLOSED, NC_DISMISSED, 0);
    }
    c->history_count = 0; c->unread = 0;
}
/* A sender went away (window closed): its notifications go without events. */
static inline void nc_forget_owner(struct nc_center *c, unsigned source, uint32_t owner, uint64_t now)
{
    for (unsigned k = 0; k < c->visible_count; k++) {
        struct nc_note *n = &c->visible[k];
        if (n->s.source == source && n->s.owner == owner && !n->closing) { n->closing = now ? now : 1; n->reason = NC_UNDEFINED; }
    }
    for (unsigned k = 0; k < c->queue_count;) {
        if (c->queue[k].s.source == source && c->queue[k].s.owner == owner) {
            memmove(c->queue + k, c->queue + k + 1, (c->queue_count - k - 1) * sizeof(c->queue[0]));
            c->queue_count--;
        } else k++;
    }
    for (unsigned k = 0; k < c->history_count; k++)
        if (c->history[k].note.s.source == source && c->history[k].note.s.owner == owner) c->history[k].live = 0;
}
#endif
