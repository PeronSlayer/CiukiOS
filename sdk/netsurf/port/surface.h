/* SPDX-License-Identifier: MIT */
#ifndef CIUKI_NETSURF_SURFACE_H
#define CIUKI_NETSURF_SURFACE_H
#include <stdbool.h>
#include <stdint.h>
#include <libnsfb.h>
#include <libnsfb_event.h>
#include "apps/libdeskui/v3.h"
#include "help_embed.h"
struct ciuki_web_geometry { unsigned slot, x, y, width, height; };
extern struct ciuki_web_geometry ciuki_web_component __attribute__((weak));
static inline bool ciuki_browser_web(void) { return &ciuki_web_component && ciuki_web_component.slot; }
int ciuki_browser_web_argument(const char *) __attribute__((weak));
static inline bool ciuki_browser_chromeless(void) { return ciuki_browser_web() || ciuki_browser_embedded(); }
/* fx-browser2-ui: the tab strip (22) above the toolbar (36) */
#define CIUKI_BROWSER_TOP (ciuki_browser_chromeless() ? 0 : 58)
#define CIUKI_BROWSER_STATUS (ciuki_browser_chromeless() ? 0 : 22)
#define CIUKI_BROWSER_EVENTS 544
/* f6-20: packets read from the desktop channel while the UI thread is busy
 * (long layout or first paint), kept unprocessed until the next UI turn.
 * The desktop drops a v3 client whose 64-message queue fills; consecutive
 * pointer motion is coalesced, so this ring rarely holds more than input
 * edges, pings and replies. Each UI turn drains at most CIUKI_BROWSER_DRAIN. */
#define CIUKI_BROWSER_HELD 64
#define CIUKI_BROWSER_DRAIN 256
/* Every desktop launch maps the window channel at fd 3 (apps/desktop launch_program,
 * the SDK convention of sdk/samples/HelloWindow); --channel-fd=N overrides it. */
#define CIUKI_BROWSER_CHANNEL_FD 3
struct ciuki_browser_storage {
    int fd;
    struct ciuki_surface_info info;
    uint32_t *map, *back;
};
/* fx-nsperf: what the present path did, for the exit record and the host
 * frame bench (framebench.c). Pixels, not bytes; messages are DAMAGE sends. */
struct ciuki_present_stats {
    uint64_t presents, messages, damage_px, compared_px, copied_px, refused;
    uint64_t scrolls;   /* fx-deskaccel round 3: DESK_SCROLL sends */
    uint64_t scroll_px; /* fx-nsresponsive round 2: pixels those moved */
};
/* fx-deskaccel round 3: libnsfb pan copies (fb_pan's nsfb_plot_copy) of
 * one UI turn, replayed on the shared surface and sent as DESK_SCROLL. */
#define CIUKI_BROWSER_SCROLLS 4
struct ciuki_browser_scroll { nsfb_bbox_t dest; int dx, dy; };
struct ciuki_browser_ops {
    struct du3_transport transport;
    int (*create)(uint32_t,uint32_t,uint32_t);
    void *(*map)(int,int);
    int (*unmap)(void *,size_t);
};
struct ciuki_browser_surface {
    struct du3_connection connection;
    struct ciuki_browser_ops ops;
    struct ciuki_browser_storage current, pending;
    uint32_t window, generation, create_request, swap_request, ping;
    uint32_t configure, last_configure, want_width, want_height;
    bool ready, closed, dirty, resized;
    /* f6-20: the first reason the surface closed (static string) and its
     * errno/result detail; event-queue overflows resynchronise, never close. */
    const char *close_reason;
    int close_detail;
    unsigned overflows;
    nsfb_bbox_t damage;
    void *damage_region; /* private pixman region; bounds above are diagnostic */
    nsfb_bbox_t retry_damage; /* copied before a refused channel send */
    bool retry_present;
    int mouse_x, mouse_y;
    unsigned buttons;
    unsigned cursor_shape;
    bool cursor_valid;
    unsigned keys[0x201];
    nsfb_event_t events[CIUKI_BROWSER_EVENTS];
    unsigned head, count;
    struct desk_packet held[CIUKI_BROWSER_HELD];
    unsigned held_head, held_count, pumps;
    bool in_input;
    bool held_resync; /* fx-11: held input was dropped; release keys after the layout */
    struct ciuki_present_stats stats;
    struct ciuki_browser_scroll scrolls[CIUKI_BROWSER_SCROLLS];
    unsigned scroll_count;
    bool scroll_overflow;
    bool in_copy;   /* fx-nsresponsive round 2: inside the pan copy (no update damage) */
    /* Browser area round 4: the desktop's input time of each queued event
     * (ciuki_input_event.monotonic_ns, 0 unknown), and the oldest handled
     * input not yet presented (input-to-screen lag, ciuki_browser_lag). */
    uint64_t event_ns[CIUKI_BROWSER_EVENTS];
    uint64_t lag_since;
    bool lag_scroll;
};
/* Browser area round 4: input-to-screen lag of this process, from the input
 * time the desktop stamps on every input packet (the kernel's event time,
 * apps/desktop/protocol.c) to the present that shows its effect (the
 * browser's own present; the desktop composes it on its next frame). A
 * sample covers every input handled since the previous present: chrome
 * input when the chrome took it, page input when the frontend took it from
 * the queue, a scroll of the last frame in a yield turn. */
#define CIUKI_BROWSER_FRAME_NS 16667000u   /* one frame of a 60 Hz desktop */
struct ciuki_browser_lag_stats {
    uint64_t samples, max_ns, over_frame;
    uint64_t scroll_samples, scroll_max_ns, scroll_over_frame;
};
extern struct ciuki_browser_lag_stats ciuki_browser_lag;
void ciuki_browser_input_handled(struct ciuki_browser_surface *,uint64_t event_ns,bool scroll);
/* A marker behind the queued events (responsive.h ciuki_frontend_post_marker):
 * false when the queue is empty. */
bool ciuki_browser_post_marker(struct ciuki_browser_surface *,int dx,int dy);
/* Page button presses or releases waiting in the frontend queue. */
bool ciuki_browser_queued_clicks(const struct ciuki_browser_surface *);
/* The i-th held packet (0 oldest), NULL past the last. */
const struct desk_packet *ciuki_browser_held_at(const struct ciuki_browser_surface *,unsigned i);
int ciuki_browser_open(struct ciuki_browser_surface *,const struct ciuki_browser_ops *,int,int,int);
void ciuki_browser_close(struct ciuki_browser_surface *);
void ciuki_browser_damage(struct ciuki_browser_surface *,nsfb_bbox_t);
int ciuki_browser_present(struct ciuki_browser_surface *);
/* libnsfb's update routine for the Ciuki surface (nsfb_surface.c). */
int ciuki_browser_update(struct ciuki_browser_surface *,nsfb_bbox_t);
/* fx-deskaccel round 3: back's `dest` (surface coordinates) now holds what
 * was at dest - (dx, dy) (a libnsfb copy within back). */
void ciuki_browser_scroll(struct ciuki_browser_surface *,nsfb_bbox_t dest,int dx,int dy);
int ciuki_browser_cursor(struct ciuki_browser_surface *,unsigned shape);
int ciuki_browser_packet(struct ciuki_browser_surface *,const struct desk_packet *);
bool ciuki_browser_event(struct ciuki_browser_surface *,nsfb_event_t *);
void ciuki_browser_input(struct ciuki_browser_surface *,const struct ciuki_input_event *);
void ciuki_browser_release(struct ciuki_browser_surface *);
void ciuki_browser_mark_closed(struct ciuki_browser_surface *,const char *reason,int detail);
/* Hold a packet for the next UI turn; take it back in order. fx-11: with
 * room (ciuki_browser_held_room) a hold always succeeds: input beyond a full
 * ring is dropped (counted in overflows, held_resync set) and a control packet
 * replaces the newest held input packet. False only without room. */
bool ciuki_browser_held_room(const struct ciuki_browser_surface *);
bool ciuki_browser_hold(struct ciuki_browser_surface *,const struct desk_packet *);
bool ciuki_browser_unhold(struct ciuki_browser_surface *,struct desk_packet *);
/* Browser area round 3 (yield turns, responsive.h): the oldest held packet
 * (NULL when none); take the oldest held packet with this opcode, keeping
 * the others in order. */
const struct desk_packet *ciuki_browser_held_peek(const struct ciuki_browser_surface *);
bool ciuki_browser_held_take(struct ciuki_browser_surface *,unsigned opcode,struct desk_packet *);
/* Bound to the framebuffer frontend's sole UI thread. */
extern struct ciuki_browser_surface *ciuki_browser_active;
extern int ciuki_browser_channel;   /* --channel-fd=N, or -1: use CIUKI_BROWSER_CHANNEL_FD */
void ciuki_chrome_init(struct ciuki_browser_surface *);
void ciuki_chrome_resize(void);
void ciuki_chrome_render(void);
bool ciuki_chrome_input(const struct ciuki_input_event *);
/* Route client coordinates before converting page Y to viewport coordinates. */
void ciuki_chrome_dispatch(struct ciuki_browser_surface *,const struct ciuki_input_event *);
void ciuki_chrome_release(void);
/* Browser area round 3 (yield turns, responsive.h): true when the chrome can
 * take this held input packet now, inside a layout pass or a paint: the
 * packet changes only chrome state (hover, a pressed toolbar button, the
 * address being edited) or is queued for the page. False for anything that
 * could run a command. yield_render repaints only the chrome strips. */
bool ciuki_chrome_yield_safe(const struct ciuki_browser_surface *,const struct desk_packet *);
void ciuki_chrome_yield_render(void);
/* Browser area round 4: whether this held packet runs a command
 * (responsive.h, cancellation). Round 5 (every command cancels): ALL for a
 * command that does not read the page's layout (the pass may be cut),
 * KEEP_LAYOUT for one that does (the selection, a page field, printing:
 * scripts and paints end, the pass finishes), NONE for no command. The
 * held packets before it have not reached the chrome: the scan state is
 * what they leave (pointer in client coordinates, modifiers, a held left
 * press), started by cancel_scan_begin and advanced by every call. */
enum { CIUKI_CHROME_CANCEL_NONE, CIUKI_CHROME_CANCEL_KEEP_LAYOUT, CIUKI_CHROME_CANCEL_ALL };
struct ciuki_cancel_scan { int x, y; unsigned modifiers; bool altgr; int pressed; };
void ciuki_chrome_cancel_scan_begin(const struct ciuki_browser_surface *,struct ciuki_cancel_scan *);
int ciuki_chrome_yield_cancels(const struct ciuki_browser_surface *,const struct desk_packet *,struct ciuki_cancel_scan *);
/* True while chrome code is on the stack: the yield turn then does nothing. */
bool ciuki_chrome_reentered(void);
#endif
