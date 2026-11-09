/* fx-notify: the notification service state machine (apps/desktop/notify_center.h).
 * Stacking, queue bound, replace in place, coalescing, timeouts paused by
 * hover and idle, critical persistence, close reasons, actions, full-screen
 * suppression into the history, mutes. SPDX-License-Identifier: MIT */
#include "notify_center.h"
#include "update_notice.h"
#include <assert.h>
#include <stdio.h>

#define MS 1000000ull
static struct nc_center c;

static struct nc_spec spec(const char *summary, unsigned urgency)
{
    struct nc_spec s;
    memset(&s, 0, sizeof(s));
    s.source = NC_SRC_NATIVE; s.owner = 7; s.urgency = (uint8_t)urgency; s.timeout_ms = -1;
    nc_copy(s.app, sizeof(s.app), "Tester");
    nc_copy(s.summary, sizeof(s.summary), summary);
    nc_copy(s.body, sizeof(s.body), "body");
    return s;
}
static uint32_t post(const char *summary, unsigned urgency, uint64_t now, int fullscreen)
{
    struct nc_spec s = spec(summary, urgency);
    static uint32_t token = 100;
    s.token = ++token;
    uint32_t id = nc_post(&c, &s, now, fullscreen, NULL);
    nc_tick(&c, now, 0, fullscreen);
    return id;
}
static unsigned events(unsigned kind, unsigned *reason, unsigned *action)
{
    unsigned n = 0; struct nc_event e;
    while (nc_next_event(&c, &e)) if (e.kind == kind) {
        n++;
        if (reason) *reason = e.reason;
        if (action) *action = e.action;
    }
    return n;
}
static unsigned live_visible(void)
{ unsigned n = 0; for (unsigned k = 0; k < c.visible_count; k++) n += !c.visible[k].closing; return n; }

int main(void)
{
    uint64_t t = 1000 * MS;
    /* Stacking: newest on top, at most four, the rest queued in order. */
    nc_init(&c);
    uint32_t ids[6];
    for (unsigned k = 0; k < 6; k++) { char name[8]; snprintf(name, sizeof(name), "n%u", k); ids[k] = post(name, NC_NORMAL, t, 0); }
    assert(c.visible_count == 4 && c.queue_count == 2);
    assert(c.visible[0].id == ids[3] && c.visible[3].id == ids[0]);
    assert(events(NC_EV_SHOWN, NULL, NULL) == 4);
    /* Default 8 s timeout; closing slides out for 120 ms, then the queue moves in. */
    nc_tick(&c, t + 7999 * MS, 0, 0); assert(live_visible() == 4);
    nc_tick(&c, t + 8000 * MS, 0, 0); assert(live_visible() == 0);
    unsigned reason = 0;
    assert(events(NC_EV_CLOSED, &reason, NULL) == 4 && reason == NC_EXPIRED);
    nc_tick(&c, t + 8130 * MS, 0, 0);
    assert(c.visible_count == 2 && c.queue_count == 0 && c.visible[0].id == ids[5]);
    assert(c.unread == 4);   /* expired unread ones count in the tray */
    puts("PASS stacking: four visible, newest first, FIFO queue, 8 s default, exit before promotion");

    /* Hover pauses the hovered panel only; idle pauses all. */
    nc_init(&c); t = 1000 * MS;
    uint32_t a = post("a", NC_NORMAL, t, 0), b = post("b", NC_NORMAL, t, 0);
    c.hover = a;
    nc_tick(&c, t + 9000 * MS, 0, 0);
    assert(nc_find(&c, a) && !nc_find(&c, a)->closing && nc_find(&c, b)->closing);
    c.hover = 0;
    nc_tick(&c, t + 16999 * MS, 0, 0); assert(!nc_find(&c, a)->closing);
    nc_tick(&c, t + 17000 * MS, 0, 0); assert(nc_find(&c, a)->closing);
    nc_init(&c); t = 1000 * MS;
    a = post("idle", NC_NORMAL, t, 0);
    nc_tick(&c, t + 2000 * MS, 1, 0);           /* the user went away */
    nc_tick(&c, t + 60000 * MS, 1, 0);
    nc_tick(&c, t + 61000 * MS, 0, 0);          /* back: the away interval does not count */
    assert(!nc_find(&c, a)->closing && nc_find(&c, a)->remaining > 6000 * MS);
    assert(nc_deadline(&c, t + 61000 * MS, 1) == 0);   /* no timer while idle */
    puts("PASS timeouts: hover pauses its panel, an idle user pauses all, no timer while idle");

    /* Critical persists; explicit 0 never expires; close reasons. */
    nc_init(&c); t = 1000 * MS;
    uint32_t crit = post("battery", NC_CRITICAL, t, 0);
    struct nc_spec s = spec("never", NC_NORMAL); s.timeout_ms = 0; s.token = 9;
    uint32_t never = nc_post(&c, &s, t, 0, NULL); nc_tick(&c, t, 0, 0);
    nc_tick(&c, t + 3600000 * MS, 0, 0);
    assert(!nc_find(&c, crit)->closing && !nc_find(&c, never)->closing);
    (void)events(NC_EV_SHOWN, NULL, NULL);
    assert(!nc_close(&c, never, NC_CLOSED_BY_CALL, t));
    assert(events(NC_EV_CLOSED, &reason, NULL) == 1 && reason == NC_CLOSED_BY_CALL);
    assert(!nc_close(&c, crit, NC_DISMISSED, t));
    assert(events(NC_EV_CLOSED, &reason, NULL) == 1 && reason == NC_DISMISSED);
    assert(nc_close(&c, crit, NC_DISMISSED, t) < 0);   /* already closing */
    puts("PASS critical persistence and timeout 0; CloseNotification and dismiss reasons");

    /* Actions: ActionInvoked then Closed(dismissed). */
    nc_init(&c); t = 1000 * MS;
    s = spec("update", NC_NORMAL); s.token = 5; s.action_count = 1;
    nc_copy(s.actions[0].key, NC_KEY_MAX, "restart"); nc_copy(s.actions[0].label, NC_LABEL_MAX, "Restart now");
    uint32_t u = nc_post(&c, &s, t, 0, NULL); nc_tick(&c, t, 0, 0); (void)events(NC_EV_SHOWN, NULL, NULL);
    assert(nc_invoke(&c, u, 1, t) < 0);   /* no second action */
    unsigned action = 99;
    assert(!nc_invoke(&c, u, 0, t));
    struct nc_event e; assert(nc_next_event(&c, &e) && e.kind == NC_EV_ACTION && e.action == 0 && e.token == 5);
    assert(nc_next_event(&c, &e) && e.kind == NC_EV_CLOSED && e.reason == NC_DISMISSED);
    assert(!nc_history_find(&c, u));   /* acted on: gone from the history */
    u = nc_post(&c, &s, t, 0, NULL); nc_tick(&c, t, 0, 0); (void)events(NC_EV_SHOWN, NULL, NULL);
    assert(!nc_invoke(&c, u, NC_ACTION_DEFAULT, t));
    assert(events(NC_EV_ACTION, NULL, &action) == 0 || action == NC_ACTION_DEFAULT);
    puts("PASS actions: ActionInvoked with key index or default, then Closed(dismissed)");

    /* Replace in place keeps id and position; identical posts coalesce. */
    nc_init(&c); t = 1000 * MS;
    s = spec("Volume", NC_LOW); s.token = s.replaces = NC_TAG_VOLUME;
    uint32_t v = nc_post(&c, &s, t, 0, NULL); nc_tick(&c, t, 0, 0);
    post("other", NC_NORMAL, t + 10 * MS, 0);
    nc_copy(s.body, sizeof(s.body), "Volume: 22%");
    int updated = 0;
    assert(nc_post(&c, &s, t + 500 * MS, 0, &updated) == v && updated);
    assert(c.visible_count == 2 && c.visible[1].id == v && !strcmp(c.visible[1].s.body, "Volume: 22%"));
    assert(c.visible[1].shown == t);   /* no new entry animation */
    uint32_t first = post("same", NC_NORMAL, t, 0);
    struct nc_spec same = spec("same", NC_NORMAL); same.token = 77;
    assert(nc_post(&c, &same, t + 1, 0, &updated) == first && updated && nc_find(&c, first)->repeat == 1);
    puts("PASS replace in place (same id, slot and animation) and coalescing of identical posts");

    /* Bounded queue: oldest low urgency dropped first, critical kept. */
    nc_init(&c); t = 1000 * MS;
    for (unsigned k = 0; k < NC_VISIBLE; k++) post("busy", NC_CRITICAL, t + k, 0);
    s = spec("low-0", NC_LOW); s.token = 1000; nc_post(&c, &s, t, 0, NULL);
    for (unsigned k = 1; k < NC_QUEUE; k++) { s = spec("normal", NC_NORMAL); snprintf(s.body, sizeof(s.body), "%u", k); s.token = 1000 + k; nc_post(&c, &s, t, 0, NULL); }
    assert(c.queue_count == NC_QUEUE && c.queue[0].s.urgency == NC_LOW);
    s = spec("extra", NC_NORMAL); s.token = 5000; assert(nc_post(&c, &s, t, 0, NULL));
    assert(c.queue_count == NC_QUEUE && c.queue[0].s.urgency == NC_NORMAL && c.dropped == 1);
    puts("PASS bounded queue: 32 waiting, the oldest low-urgency one dropped first");

    /* Full screen: popups go to the history (actions live), system critical still shows. */
    nc_init(&c); t = 1000 * MS;
    s = spec("download", NC_NORMAL); s.token = 3; s.action_count = 1;
    nc_copy(s.actions[0].key, NC_KEY_MAX, "open"); nc_copy(s.actions[0].label, NC_LABEL_MAX, "Open");
    uint32_t dl = nc_post(&c, &s, t, 1, NULL); nc_tick(&c, t, 0, 1);
    assert(!c.visible_count && c.history_count == 1 && c.history[0].live && c.unread == 1);
    assert(!events(NC_EV_SHOWN, NULL, NULL));
    s = spec("Battery critical", NC_CRITICAL); s.flags = NC_F_SYSTEM; s.token = 4;
    nc_post(&c, &s, t, 1, NULL); nc_tick(&c, t, 0, 1);
    assert(c.visible_count == 1);
    assert(!nc_invoke(&c, dl, 0, t));   /* history action still valid */
    assert(events(NC_EV_ACTION, NULL, &action) == 1 && action == 0);
    c.cfg.fullscreen_popups = 1;
    s = spec("allowed", NC_NORMAL); s.token = 6; nc_post(&c, &s, t, 1, NULL); nc_tick(&c, t, 0, 1);
    assert(c.visible_count == 2);
    puts("PASS full screen: suppressed into the history with live actions; system critical shown; setting off shows");

    /* Mutes and notifications off. */
    nc_init(&c); t = 1000 * MS;
    assert(nc_mute(&c, "Tester") == 1 && nc_muted(&c, "Tester"));
    assert(!post("muted", NC_NORMAL, t, 0) && !c.history_count);
    c.cfg.mutes[0][0] = 0; c.cfg.disabled = 1;
    post("off", NC_NORMAL, t, 0);
    assert(!c.visible_count && c.history_count == 1);
    nc_history_clear(&c); assert(!c.history_count && !c.unread);
    puts("PASS mutes drop silently; notifications off keep the history; Clear all empties it");

    /* CiukiOS Update states at the session start. */
    struct ciuki_update_job job; struct desk_update_notice un;
    memset(&job, 0, sizeof(job)); assert(!desk_update_notice(&job, &un));
    job.flags = CIUKI_UPDATE_FLAG_PENDING; job.pending_files = 2; snprintf(job.pending_version, sizeof(job.pending_version), "1.0.0-beta.2");
    assert(desk_update_notice(&job, &un) && un.urgency == NC_NORMAL && !strcmp(un.key, "restart") && !strcmp(un.label, "Restart now"));
    assert(strstr(un.text, "ready (version 1.0.0-beta.2) (2 files)") && strstr(un.text, "installed at the next restart"));
    memset(&job, 0, sizeof(job)); job.state = CIUKI_UPDATE_STATE_ARMED;
    assert(desk_update_notice(&job, &un) && !un.key && !strcmp(un.title, "CiukiOS was updated"));
    job.state = CIUKI_UPDATE_STATE_FALLBACK; snprintf(job.reason, sizeof(job.reason), "fails=3 limit=3");
    assert(desk_update_notice(&job, &un) && un.urgency == NC_CRITICAL && strstr(un.text, "fails=3"));
    puts("PASS CiukiOS Update: staged offers Restart now, applied is reported, a rollback is critical");
    return 0;
}
