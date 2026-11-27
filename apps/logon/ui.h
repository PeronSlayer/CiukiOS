/* SPDX-License-Identifier: MIT
 * LOGON_UI model and view (/System/Services/logon-ui), sec-user-03.
 *
 * The trusted logon screen: Welcome with the enabled accounts the account
 * service lists, a typed-name alternative, password entry, the locked screen
 * (owner password only), the Ctrl+Alt+Del security menu, waiting screens and
 * the "logon is not available" screen. It owns no authority: every request
 * goes to LOGON (service 5) or AUTH LIST (service 1) through the host seam,
 * which the native adapter binds to the kernel-installed links and the host
 * tests to a scripted LOGON. Secrets live only in struct lui and are wiped
 * after every submission, cancel and screen change; they are never painted
 * (masked), logged or copied elsewhere. English copy (owner rule).
 */
#ifndef CIUKI_LOGON_UI_H
#define CIUKI_LOGON_UI_H
#include "logon_proto.h"
#include "../libdeskui/deskui.h"
#include "motion.h"
/* fx-acctpics: account picture source (du_account_picture in libdeskui), set by the native entry point;
 * NULL in host harnesses, which then show the coloured letter. */
extern const struct du_icon *(*lui_account_picture)(const char *, uint32_t, unsigned, unsigned);
#include <ciuki/abi.h>

#define LUI_W 640
#define LUI_H 480
/* fx-logonfs: design rows [0,LUI_TOP) and [LUI_BOTTOM,LUI_H) are the bands
 * (separator lines included); the native screen pins them to the screen's
 * top and bottom edges at full width (frame.c).
 * fx-logonui: the top band is the session top bar, the bottom band the
 * footer (tagline, Safe Mode). Band columns form three zones: [0,LUI_ZONE_L)
 * stays at the left edge, [LUI_ZONE_R,LUI_W) at the right edge and
 * [LUI_ZONE_L,LUI_ZONE_R) is centred on the screen (the clock); the gaps
 * repeat design column LUI_ZONE_L, which the view keeps plain. Rows between
 * the bands are centred; around them the screen repeats design row LUI_TOP
 * (plain background), and beside them design column 0 (plain background). */
#define LUI_TOP 32
#define LUI_BOTTOM 456
#define LUI_ZONE_L 160
#define LUI_ZONE_R 480
/* fx-logonui: the view paints the session palette (look.h); the host clock
 * hook drives the top bar's date and time. */
#define LUI_PALETTES 3
#define LUI_CLOCK 1
#define LUI_LINES 40
#define LUI_ACCOUNTS 18u
#define LUI_ITEMS 28u   /* sec-user-04: enrollment rows (16 -> 28) */
#define LUI_QUERY_MS 250u
#define LUI_HIDDEN_QUERY_MS 2000u
/* fx-logon-latency: after a RESYNC/ATTENTION the trusted domain owns the
 * console, so a HIDDEN answer is LOGON not having seen the transition yet
 * (T23: every logoff waited one LUI_HIDDEN_QUERY_MS, trusted_ms=2150).
 * Re-query at LUI_SETTLE_QUERY_MS for at most LUI_SETTLE_MS. Visible
 * progress screens (please wait, logging off, shutting down) re-query at
 * LUI_PROGRESS_QUERY_MS so their successor appears without a 250 ms step. */
#define LUI_SETTLE_QUERY_MS 10u
#define LUI_SETTLE_MS 3000u
#define LUI_PROGRESS_QUERY_MS 50u

struct lui_host {
    void *ctx;
    uint64_t (*now_ms)(void *);
    /* One CSC1 request on the UI's link to service (LGN_SERVICE_LOGON or
     * LGN_SERVICE_AUTH): 0 with *status the frame status, or -errno. */
    int (*call)(void *, unsigned service, uint32_t operation, const void *body, size_t bytes,
                void *reply, size_t capacity, size_t *used, int *status);
    void (*log)(void *, const char *);
    /* fx-logon-latency: optional microsecond clock for the frame cost
     * record (NULL: costs are not measured). */
    uint64_t (*now_us)(void *);
    /* fx-logonframe: optional asynchronous LOGON request for the periodic
     * state poll and (round 2) the automatic follow-ups: ACKNOWLEDGE after a
     * state with a one-shot notice, ENROLL_SOURCE on entering enrollment,
     * POWER_PRESENTED after the shutdown screen was presented (NULL: they use
     * call). send posts one request without waiting: -EAGAIN when the
     * kernel refused it for backpressure (nothing sent; lui sends it again
     * on a later tick). collect returns -EAGAIN until its reply arrived
     * (wait 0) or waits for it (wait 1), otherwise as call. A paint loop
     * never waits for LOGON, which runs a session's SESSION_CREATE/LAUNCH
     * synchronously. */
    int (*send)(void *, uint32_t operation, const void *body, size_t bytes);
    int (*collect)(void *, void *reply, size_t capacity, size_t *used, int *status, int wait);
};
/* fx-logon-latency: costs accumulated since the last lui_cost_take. */
struct lui_cost {
    uint64_t query_us, list_us, static_us, view_us;
    unsigned queries, lists, static_builds;
};
enum lui_view { LUI_VIEW_LIST, LUI_VIEW_PASSWORD, LUI_VIEW_TYPED, LUI_VIEW_CONFIRM_LOGOFF, LUI_VIEW_CONFIRM_POWER,
                LUI_VIEW_BLANK_LOCK, LUI_VIEW_MENU,
                /* sec-user-04 */ LUI_VIEW_OVERRIDE, LUI_VIEW_ENROLL_PLAN, LUI_VIEW_ENROLL_PASSWORD };
enum lui_action {
    LUI_NONE, LUI_TILE, LUI_FIELD_NAME, LUI_FIELD_PASSWORD, LUI_OK, LUI_BACK, LUI_TYPED, LUI_SHUTDOWN, LUI_RESTART,
    LUI_RETRY, LUI_LOCK, LUI_LOGOFF, LUI_POWER_MENU, LUI_TASKMGR, LUI_CANCEL, LUI_LOGOFF_CONFIRM, LUI_END_SESSION,
    LUI_SET_PASSWORD, LUI_DISMISS,
    /* sec-user-04: administrator log-off of a locked session, G32 enrollment */
    LUI_OVERRIDE, LUI_OVERRIDE_OK, LUI_FIELD_OLD, LUI_FIELD_CONFIRM, LUI_FIELD_LABEL, LUI_ROW, LUI_PLAN_OK, LUI_ENROLL_OK,
    /* fx-diskresize: read-only C: offers on the welcome screen */
    LUI_SCANDISK, LUI_REPAIR,
    /* fx-sessionend: a control of the desktop's session-end card (index = button slot) */
    LUI_SE_BUTTON
};
/* fx-logonui: how an item is drawn; behaviour depends only on action. */
enum lui_style { LUI_STYLE_BUTTON, LUI_STYLE_PRIMARY, LUI_STYLE_LINK, LUI_STYLE_TILE, LUI_STYLE_ROW, LUI_STYLE_FIELD,
                 LUI_STYLE_ICON, LUI_STYLE_CHOICE };
struct lui_item { int action, index; struct du_rect box; const char *label; int style; };
/* fx-logonui: one laid-out line of text (layout checker and painter). */
enum lui_role { LUI_TEXT_TITLE, LUI_TEXT_BODY, LUI_TEXT_SOFT, LUI_TEXT_LABEL, LUI_TEXT_STATUS, LUI_TEXT_AVATAR, LUI_TEXT_PILL,
                LUI_TEXT_SAFE, LUI_TEXT_HEAD /* a title too wide for the large face */,
                LUI_TEXT_PROGRESS /* fx-sessionend: a progress bar; text "done/total" */ };
struct lui_text { struct du_rect box; int font, role; char text[128]; uint32_t uid; /* LUI_TEXT_AVATAR: the account, 0 = Ciuki */ };
/* fx-sessionend: the desktop's phase of Log Off, Shut Down and Restart
 * (closing programs, a program that does not respond, a veto, saving
 * settings) painted by this view with LOGON's own session-end layout, so
 * that LOGON_UI's ending and power screens continue it with the same
 * top bar, card, medallion and title. The desktop owns the content and the
 * actions (desk_sescreen in apps/desktop/session_screen.c); the view never
 * calls LOGON for it. Zero-initialise before filling: lui_session_show
 * compares whole records. */
enum { LUI_SE_NONE, LUI_SE_LOGOFF, LUI_SE_SHUTDOWN, LUI_SE_RESTART };
#define LUI_SE_BUTTONS 3
struct lui_session {
    int action;                  /* LUI_SE_*; LUI_SE_NONE: LOGON's own screens */
    int safe;                    /* Safe Mode in the footer, as LOGON shows it */
    char title[96];              /* "": the action's title (LOGON's ending/power title) */
    char body[400];              /* the status text; '\n' breaks lines */
    unsigned done, total;        /* progress bar: done of total; total 0: none */
    unsigned buttons, focus;     /* focus: the button focused when the set appears */
    int cancel;                  /* the button id Esc activates, -1 none */
    struct { int id; unsigned key; int primary; char label[48]; } button[LUI_SE_BUTTONS];   /* key: access-key scan code, 0 none */
};
/* fx-logonframe round 2: what an asynchronous LOGON request is (lui.query_pending, lui.follow). */
enum { LUI_ASYNC_NONE, LUI_ASYNC_POLL, LUI_ASYNC_ACK, LUI_ASYNC_SOURCE, LUI_ASYNC_POWER };
struct lui {
    const struct lui_host *host;
    struct lgn_state state;
    int state_valid, visible, dirty, view, focus, selected, busy;
    uint64_t next_query, retry_until, last_generation;
    /* fx-logonframe: the asynchronous LOGON request sent through host->send
     * that awaits its reply (LUI_ASYNC_*, 0 none), its reply collected across
     * ticks, and (round 2) the automatic follow-ups queued behind it, sent
     * one at a time in order before the next state poll. power_generation:
     * the presented state generation a POWER_PRESENTED reports. */
    int query_pending;
    uint64_t query_generation;
    uint8_t query_reply[LGN_SOURCE_BYTES(LGN_SOURCE_MAX)];
    uint8_t follow[3];
    unsigned follow_count;
    uint64_t follow_generation;
    unsigned caret_blink_ms;
    int caret_on;
    uint64_t caret_next;
    struct { uint32_t uid; int blank_logon; char name[32]; char picture[96]; /* fx-acctpics: AUTH LIST offset 48, "" = default */ } accounts[LUI_ACCOUNTS];
    unsigned count;
    int list_valid;
    char name[32], password[LGN_SECRET_BYTES], status[256];   /* fx-l10n: room for the longer Italian texts; fx-accounts2: 127-character passwords */
    struct lui_item items[LUI_ITEMS];
    unsigned item_count;
    int mouse_x, mouse_y, layout;
    unsigned modifiers;
    const uint32_t *portrait;             /* 256x256 XRGB approved Ciuki portrait, or NULL */
    /* sec-user-04: second secrets of the enrollment form, the protected G32
     * source (names and ids only), the operator's labels and choice, and the
     * catalogue record being enrolled. Secrets are wiped like password. */
    char old_password[LGN_SECRET_BYTES], confirm[LGN_SECRET_BYTES];
    struct lgn_source source;
    int source_valid, first_admin, enroll_record;
    char labels[LGN_SOURCE_MAX][32];
    /* sec-user-06: the last painted view the serial record named. */
    uint32_t recorded[5];
    int recorded_valid;
    int input_ready, ready_view;
    uint32_t ready_mode, ready_console;
    /* fx-logon-latency: fast re-query window after a domain switch, the
     * hover set of the last painted frame (a motion that keeps it repaints
     * nothing) and the measured costs. */
    uint64_t settle_until;
    uint64_t power_presented_generation;
    uint32_t hot;
    struct lui_cost cost;
    /* fx-logonui: the laid-out view (texts, the top bar's chrome buttons,
     * the clock), valid until the next full repaint; the pending partial
     * repaint rectangle (dirty==2); the last minute the clock showed. */
    struct lui_text texts[LUI_LINES];
    unsigned text_count;
    struct lui_item chrome[2];
    unsigned chrome_count;
    int laid, avatar;
    struct du_rect damage[4], card;
    unsigned damage_count;
    int64_t clock_minute;
    int64_t (*wall_s)(void *);
    struct lui_session se;   /* fx-sessionend: action LUI_SE_NONE in LOGON_UI */
    /* fx-animfluid: the direction of the last user-driven screen change (+1
     * forward, -1 Back/Cancel; 0 none, read and cleared by the native loop)
     * and the clock of the progress marquee (motion.h). */
    int motion_dir;
    uint64_t marquee_ms;
};

void lui_init(struct lui *, const struct lui_host *, const uint32_t *portrait, int layout);
/* fx-logonui: the top bar clock's source: local wall time in seconds since
 * 1970 (the system time zone applied), negative when unknown; the host
 * context is passed. Without it the bar shows no clock. Polled by lui_tick;
 * a new minute repaints only the clock. */
void lui_set_clock(struct lui *, int64_t (*wall_s)(void *));
/* fx-logonui: the design rectangle lui_paint must repaint for the pending
 * change: the whole canvas, or (dirty==2) only the changed controls, the
 * caret or the clock. Empty when nothing is pending. */
struct du_rect lui_repaint_area(const struct lui *);
/* The same as up to four separate rectangles (a focus move between two
 * distant controls repaints the two, not the space between them).
 * Returns the count; one full-canvas rectangle unless dirty==2. */
unsigned lui_repaint_areas(const struct lui *, struct du_rect out[4]);
/* The top bar clock's rectangle (design pixels) and its text for a local
 * minute since 1970 ("Tuesday 17 November   23:47"). */
struct du_rect lui_clock_rect(void);
void lui_clock_text(int64_t minute, char *out, size_t bytes);
/* An account tile's name within width: the largest face that fits on one
 * line, else two lines of the UI face (*split bytes on the first). 0 when
 * even that does not fit. */
int lui_tile_name(const char *name, int width, int *font, size_t *split);
/* sec-user-04 G32 row text as drawn: the name (or its new label), " *"
 * when it must be renamed and, on the first administrator's row, "  -
 * administrator" or (when that does not fit width) *tick set: the row then
 * shows the accent tick. */
void lui_row_text(const struct lui *, int index, const char *label, char *out, size_t bytes, int width, int *tick);
/* fx-logonui: session palette (0 is the default; LUI_PALETTES in all). */
int lui_palette_use(int index);
const char *lui_palette_name(int index);
struct lui_palette;   /* look.h */
const struct lui_palette *lui_palette_get(int index);
/* Periodic work: state queries and account list. now in ms. */
void lui_tick(struct lui *);
/* fx-animfluid: a progress marquee is on the screen: the native loop paces
 * its frames at 60 Hz while it is. */
int lui_animating(const struct lui *);
struct du_rect lui_caret_rect(struct lui *);
/* One input event from the trusted grant (MOTION already in design pixels). */
void lui_input(struct lui *, const struct ciuki_input_event *);
/* Paints the design canvas (LUI_W x LUI_H) when visible. */
void lui_paint(struct lui *, struct du_canvas *);
/* Commit a composed frame after its actual present. A failed present keeps
 * ordinary input disabled; only a successful present emits the view record. */
void lui_presented(struct lui *, int error);
/* Word-wrapped text within w; '\n' breaks the line (fx-logonfs). Returns the next y. */
int lui_paragraph(struct du_canvas *, int x, int y, int w, const char *, uint32_t ink);
/* Forces a state query now (domain switch seen by the native loop). */
void lui_wake(struct lui *);
void lui_wipe(struct lui *);
/* fx-logon-latency: the static layer (bands, separators, portrait, name and
 * tagline) is painted once into a design-sized cache and copied into every
 * full-canvas frame. The cache is keyed by the theme, appearance, logical
 * flag and portrait; lui_static_invalidate forces a rebuild (mode or theme
 * change). Output is byte-identical to painting the layer directly. */
void lui_static_invalidate(void);
/* fx-animfluid: the static layer itself (the bare card a SHOW dissolve starts
 * from), built first when stale. Call with desk_theme_logical(1) set, as
 * lui_paint runs. */
const uint32_t *lui_static_pixels(struct lui *);
/* fx-animfluid: the static layer is built and current (same flag rule). */
int lui_static_current(const struct lui *);
/* fx-animfluid: the design rectangles holding everything drawn over the
 * static layer (clock, texts, controls, top bar buttons, 3 px margin): [0]
 * what starts in the top bar, [1] the rest (empty: w 0); a pending full
 * repaint is laid out first. Outside them the design is the static layer,
 * so a screen change repaints and compares only the old and new bounds. */
void lui_content_bounds(struct lui *, struct du_rect out[2]);
/* Bit i set: item i is drawn hot (tile, row or link under the pointer). */
uint32_t lui_hot(const struct lui *);
void lui_cost_take(struct lui *, struct lui_cost *);
/* fx-sessionend: show (or update) the desktop's session-end card. The
 * first call lays out and repaints everything; a later one repaints only
 * the texts and controls that changed (the status, the progress bar, the
 * buttons). */
void lui_session_show(struct lui *, const struct lui_session *);
/* One input event for the session-end card (MOTION in design pixels):
 * Tab/Shift+Tab move the focus, Enter/Space activate it, Esc the cancel
 * button, a button's access key or a click activates that button. Returns
 * the activated button's id, or -1. */
int lui_session_input(struct lui *, const struct ciuki_input_event *);
/* Serial names of the modes and views (view and frame records). */
const char *lui_mode_name(uint32_t);
const char *lui_view_name(int);
#endif
