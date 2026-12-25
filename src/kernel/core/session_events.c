/* fx-idlework2: /dev/session, the desktop's wait for session state changes
 * (screen-saver policy and display inhibition, power status and events,
 * panel backlight). The model is fx-26's /dev/mixer and /dev/media: a
 * description is readable (POLLIN) while it has not read the current
 * serials; SESSION_GET_EVENTS returns them and marks them read. The
 * producers move a serial only when their content changed
 * (power_source.c power_changed, backlight.c published, display.c
 * screen_control), so an idle session sleeps; Windows 98 delivers the same
 * facts as messages (WM_POWERBROADCAST PBT_APMPOWERSTATUSCHANGE, the
 * screen saver's SC_SCREENSAVE from USER's idle timer).
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/abi.h>
#include <ciuki/files.h>
#include <ciuki/uaddr.h>
#include <ciuki/session_events.h>

/* fx-pollherd round 2: /dev/session's own poll head (ciuki/pollwait.h). */
#include <ciuki/pollwait.h>
static struct poll_head session_poll;
struct poll_head *session_poll_head(void) { return &session_poll; }
static uint32_t serials[SESSION_SOURCES];

void session_event_signal(enum session_source source)
{
    if ((unsigned)source >= SESSION_SOURCES) return;
    __atomic_add_fetch(&serials[source], 1u, __ATOMIC_RELEASE);
    if (net_poll_publish) net_poll_publish(&session_poll, POLLIN);
}
void session_event_recheck(void)
{
    if (net_poll_publish) net_poll_publish(&session_poll, POLLIN);
}
void session_events_snapshot(struct ciuki_session_events *out)
{
    *out = (struct ciuki_session_events){ .version = CIUKI_SESSION_VERSION, .size = sizeof(*out) };
    /* The inhibition is a state, not an event: fold it into the screen
     * serial (bit 31), so its end makes the description readable even
     * when the transition itself only re-evaluated the waiters. */
    bool inhibited = display_screen_inhibited && display_screen_inhibited();
    out->screen = (__atomic_load_n(&serials[SESSION_SCREEN], __ATOMIC_ACQUIRE) & 0x7fffffffu) | (inhibited ? 0x80000000u : 0);
    out->power = __atomic_load_n(&serials[SESSION_POWER], __ATOMIC_ACQUIRE);
    out->backlight = __atomic_load_n(&serials[SESSION_BACKLIGHT], __ATOMIC_ACQUIRE);
    /* FNV-1a over the three words: a change of any one changes it. */
    const uint32_t words[3] = { out->screen, out->power, out->backlight };
    uint32_t h = 2166136261u;
    for (unsigned i = 0; i < 12; i++) h = (h ^ ((words[i / 4] >> (8 * (i % 4))) & 0xffu)) * 16777619u;
    out->serial = h;
}
int session_poll_events(struct file_description *f)
{
    struct ciuki_session_events now;
    session_events_snapshot(&now);
    return !f->observed_valid || f->observed != now.serial ? POLLIN : 0;
}
int session_devctl(struct process *p, int32_t fd, uint32_t op, uint32_t address, uint32_t bytes)
{
    if (!file_fd_object(p, fd)) return -EBADF;
    struct file_description *f = file_fd(p, fd);
    if (!f || !f->node || f->node->kind != PX_SESSION) return -ENOTTY;
    if (op != SESSION_GET_EVENTS) return -ENOTTY;
    if (bytes != sizeof(struct ciuki_session_events)) return -EINVAL;
    struct ciuki_session_events q;
    int e = copy_from_user(&q, address, sizeof(q));
    if (e) return e;
    if (q.version != CIUKI_SESSION_VERSION) return -EOPNOTSUPP;
    if (q.size != sizeof(q) || q.reserved[0] || q.reserved[1]) return -EINVAL;
    /* Taken before the reader looks at the facts: a change after this
     * snapshot leaves the description readable again. */
    session_events_snapshot(&q);
    f->observed = q.serial; f->observed_valid = true;
    return copy_to_user(address, &q, sizeof(q));
}
